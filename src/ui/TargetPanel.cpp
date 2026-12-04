#include "TargetPanel.h"
#include "Icons.h"
#include "Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>

namespace ast {

static QLabel *section(const QString &t) {
    auto *l = new QLabel(t.toUpper());
    l->setObjectName("sectionTitle");
    return l;
}

static QString sizeText(uint32_t bytes) {
    if (bytes >= 1024 && bytes % 1024 == 0) return QStringLiteral("%1 KB").arg(bytes / 1024);
    return QStringLiteral("%1 B").arg(bytes);
}

TargetPanel::TargetPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    setObjectName("dockBody");
    setAttribute(Qt::WA_StyledBackground);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget;
    auto *root = new QVBoxLayout(body);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(8);
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);
    const auto &c = Theme::colors();

    // ------------------------------------------------------------------ probe
    root->addWidget(section(tr("Probe")));
    auto *prow = new QHBoxLayout;
    m_probe = new QComboBox;
    m_probe->setMinimumHeight(32);
    auto *refresh = new QPushButton(Icons::get("refresh", c.textMuted), QString());
    refresh->setObjectName("ghost");
    refresh->setToolTip(tr("Rescan USB for ST-LINK probes"));
    prow->addWidget(m_probe, 1);
    prow->addWidget(refresh);
    root->addLayout(prow);
    m_probeInfo = new QLabel;
    m_probeInfo->setObjectName("muted");
    m_probeInfo->setWordWrap(true);
    root->addWidget(m_probeInfo);
    auto *crow = new QHBoxLayout;
    m_conn = new QLabel(tr("Not connected yet"));
    m_conn->setObjectName("chip");
    m_conn->setWordWrap(true);
    m_test = new QPushButton(Icons::get("plug", c.textMuted), tr("Test"));
    m_test->setToolTip(tr("Connect to the target, read voltage and protection state (F9)"));
    m_unlock = new QPushButton(Icons::get("unlock", c.textMuted), tr("Unlock"));
    m_unlock->setToolTip(tr("Remove read-out protection now.\nThe device mass-erases program memory and data EEPROM."));
    crow->addWidget(m_conn, 1);
    auto *btns = new QVBoxLayout;
    btns->setSpacing(4);
    btns->addWidget(m_test);
    btns->addWidget(m_unlock);
    crow->addLayout(btns);
    root->addLayout(crow);
    connect(refresh, &QPushButton::clicked, this, &TargetPanel::refreshProbesRequested);
    connect(m_test, &QPushButton::clicked, this, &TargetPanel::testConnectionRequested);
    connect(m_unlock, &QPushButton::clicked, this, &TargetPanel::unprotectRequested);
    connect(m_probe, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        m_session->setProbe(m_probe->itemData(i).toString());
    });

    root->addSpacing(10);
    // ------------------------------------------------------------------ device
    root->addWidget(section(tr("Target device")));
    m_device = new QComboBox;
    m_device->setEditable(true);
    m_device->setInsertPolicy(QComboBox::NoInsert);
    m_device->setMinimumHeight(32);
    m_device->setMaxVisibleItems(18);
    for (const auto &d : Devices::all()) m_device->addItem(Icons::get("chip", c.textMuted), d.name);
    m_device->completer()->setFilterMode(Qt::MatchContains);
    m_device->completer()->setCompletionMode(QCompleter::PopupCompletion);
    m_device->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    m_device->lineEdit()->setPlaceholderText(tr("Search devices…"));
    root->addWidget(m_device);
    connect(m_device, qOverload<int>(&QComboBox::activated), this, [this](int) {
        if (m_updating) return;
        const QString name = m_device->currentText().trimmed();
        if (Devices::find(name) && name.compare(m_session->device().name, Qt::CaseInsensitive) != 0)
            m_session->setDevice(name);
    });

    auto *card = new QFrame;
    card->setObjectName("card");
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(12, 10, 12, 10);
    cl->setSpacing(4);
    auto *fl = new QHBoxLayout;
    m_devFamily = new QLabel;
    m_devFamily->setObjectName("chipAccent");
    fl->addWidget(m_devFamily);
    fl->addStretch();
    cl->addLayout(fl);
    m_devLine = new QLabel;
    m_devLine->setObjectName("muted");
    m_devLine->setWordWrap(true);
    cl->addWidget(m_devLine);
    m_devSpecs = new QLabel;
    m_devSpecs->setTextFormat(Qt::RichText);
    cl->addWidget(m_devSpecs);
    root->addWidget(card);

    root->addSpacing(10);
    // ------------------------------------------------------------------ sequence
    root->addWidget(section(tr("Program sequence")));
    auto *areas = new QFrame;
    areas->setObjectName("card");
    auto *al = new QVBoxLayout(areas);
    al->setContentsMargins(12, 8, 12, 8);
    al->setSpacing(2);
    for (int k = 0; k < AreaCount; ++k) {
        m_area[k] = new QCheckBox(Devices::areaName(AreaKind(k)));
        al->addWidget(m_area[k]);
    }
    root->addWidget(areas);
    m_erase = new QCheckBox(tr("Erase before programming"));
    m_blank = new QCheckBox(tr("Blank check before programming"));
    m_verify = new QCheckBox(tr("Verify after programming"));
    m_run = new QCheckBox(tr("Reset && run target when done"));
    m_hs = new QCheckBox(tr("High-speed SWIM"));
    m_hs->setToolTip(tr("Faster transfers. Disable if the connection is unreliable (long wires, low voltage)."));
    root->addWidget(m_erase);
    root->addWidget(m_blank);
    root->addWidget(m_verify);
    // What to do when verify finds differences
    auto *diffRow = new QHBoxLayout;
    diffRow->setContentsMargins(24, 0, 0, 4);
    auto *diffLbl = new QLabel(tr("On difference"));
    diffLbl->setObjectName("muted");
    m_onDiff = new QComboBox;
    m_onDiff->addItem(tr("Continue & highlight"), false);
    m_onDiff->addItem(tr("Stop the sequence"), true);
    m_onDiff->setItemData(0, tr("Verify every area, finish all remaining steps (option bytes, reset & run),\n"
                                "highlight differing bytes in red and report the failure at the end."), Qt::ToolTipRole);
    m_onDiff->setItemData(1, tr("Abort immediately at the first area that differs.\n"
                                "Remaining areas, option bytes and reset & run are skipped."), Qt::ToolTipRole);
    m_onDiff->setToolTip(tr("What happens when verify finds bytes that differ from the buffer"));
    diffRow->addWidget(diffLbl);
    diffRow->addWidget(m_onDiff, 1);
    root->addLayout(diffRow);
    root->addWidget(m_run);
    m_autoUnprotect = new QCheckBox(tr("Unlock read-out protection automatically"));
    m_autoUnprotect->setToolTip(tr("On (default): a read-out protected device is unlocked automatically before programming,\n"
                                   "with no confirmation. Unlocking mass-erases program memory and data EEPROM.\n"
                                   "Off: you are asked each time before a protected device is unlocked."));
    root->addWidget(m_autoUnprotect);
    root->addWidget(m_hs);
    connect(m_verify, &QCheckBox::toggled, m_onDiff, &QWidget::setEnabled);
    connect(m_onDiff, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        if (!m_updating) m_session->sequence().stopOnVerifyFail = m_onDiff->itemData(i).toBool();
    });

    auto onSeq = [this] {
        if (m_updating) return;
        auto &s = m_session->sequence();
        for (int k = 0; k < AreaCount; ++k) s.areas[k] = m_area[k]->isChecked();
        s.eraseBefore = m_erase->isChecked();
        s.blankCheck = m_blank->isChecked();
        s.verifyAfter = m_verify->isChecked();
        s.runAfter = m_run->isChecked();
        s.highSpeed = m_hs->isChecked();
        s.autoUnprotect = m_autoUnprotect->isChecked();
    };
    for (auto *cb : {m_area[0], m_area[1], m_area[2], m_erase, m_blank, m_verify, m_run, m_hs, m_autoUnprotect})
        connect(cb, &QCheckBox::toggled, this, onSeq);

    root->addStretch();
    m_auto = new QPushButton(Icons::get("auto", c.accentText), tr("  Program && Verify"));
    m_auto->setObjectName("primary");
    m_auto->setMinimumHeight(42);
    m_auto->setToolTip(tr("Run the full sequence on the selected areas (F5)"));
    root->addWidget(m_auto);
    auto *hint = new QLabel(tr("F5 runs the sequence · Ctrl+K opens commands"));
    hint->setObjectName("faint");
    hint->setAlignment(Qt::AlignCenter);
    root->addWidget(hint);
    connect(m_auto, &QPushButton::clicked, this, &TargetPanel::autoProgramRequested);

    setMinimumWidth(290);
    refreshDevice();
    refreshSequence();
}

void TargetPanel::refreshProbes() {
    m_updating = true;
    m_probe->clear();
    const auto &c = Theme::colors();
    int sel = 0;
    const auto probes = m_session->probes();
    for (int i = 0; i < probes.size(); ++i) {
        const auto &p = probes[i];
        m_probe->addItem(Icons::get(p.kind == ProbeInfo::Simulator ? "chip" : "usb", p.kind == ProbeInfo::Simulator ? c.textMuted : c.accent),
                         p.name, p.id);
        m_probe->setItemData(i, p.detail, Qt::ToolTipRole);
        if (p.id == m_session->probeId()) sel = i;
    }
    m_probe->setCurrentIndex(sel);
    const ProbeInfo *p = m_session->probe();
    const int real = int(std::count_if(probes.begin(), probes.end(), [](const ProbeInfo &x) { return x.kind == ProbeInfo::StLink; }));
    QString info = p ? p->detail : QString();
    if (!real) info += tr("<br>No ST-LINK detected — plug one in and press ⟳.");
    m_probeInfo->setText(info);
    m_updating = false;
}

void TargetPanel::refreshDevice() {
    m_updating = true;
    const Device &d = m_session->device();
    m_device->setCurrentText(d.name);
    m_devFamily->setText(d.familyName());
    m_devLine->setText(d.line);
    const auto &c = Theme::colors();
    auto row = [&](const QString &k, const QString &v, const QString &a = {}) {
        return QStringLiteral("<tr><td style='color:%1;padding-right:12px'>%2</td><td><b>%3</b></td>"
                              "<td style='color:%4;padding-left:10px;font-family:Consolas'>%5</td></tr>")
            .arg(c.textMuted.name(), k, v, c.textFaint.name(), a);
    };
    auto hx = [](uint32_t v) { return QStringLiteral("0x%1").arg(v, 4, 16, QChar('0')).toUpper().replace("0X", "0x"); };
    QString t = "<table cellspacing=0 cellpadding=2>";
    t += row(tr("Flash"), sizeText(d.flash.size), hx(d.flash.start));
    t += row(tr("EEPROM"), sizeText(d.eeprom.size), hx(d.eeprom.start));
    t += row(tr("Options"), sizeText(d.option.size), hx(d.option.start));
    t += row(tr("RAM"), sizeText(d.ramSize));
    t += row(tr("Block"), QStringLiteral("%1 B").arg(d.blockSize));
    if (d.pins) t += row(tr("Package"), tr("%1 pins").arg(d.pins));
    t += "</table>";
    m_devSpecs->setText(t);
    m_updating = false;
}

void TargetPanel::refreshSequence() {
    m_updating = true;
    const auto &s = m_session->sequence();
    for (int k = 0; k < AreaCount; ++k) m_area[k]->setChecked(s.areas[k]);
    m_erase->setChecked(s.eraseBefore);
    m_blank->setChecked(s.blankCheck);
    m_verify->setChecked(s.verifyAfter);
    m_run->setChecked(s.runAfter);
    m_hs->setChecked(s.highSpeed);
    m_autoUnprotect->setChecked(s.autoUnprotect);
    m_onDiff->setCurrentIndex(s.stopOnVerifyFail ? 1 : 0);
    m_onDiff->setEnabled(s.verifyAfter);
    m_updating = false;
}

void TargetPanel::setConnectionInfo(const QString &html, int state) {
    m_conn->setText(html);
    m_conn->setObjectName(state == 1 ? "chipOk" : state == 2 ? "chipDanger" : "chip");
    m_conn->style()->unpolish(m_conn);
    m_conn->style()->polish(m_conn);
}

void TargetPanel::setBusy(bool busy) {
    m_auto->setEnabled(!busy);
    m_test->setEnabled(!busy);
    m_unlock->setEnabled(!busy);
    m_device->setEnabled(!busy);
    m_probe->setEnabled(!busy);
}

} // namespace ast
