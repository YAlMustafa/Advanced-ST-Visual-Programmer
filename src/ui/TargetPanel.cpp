#include "TargetPanel.h"
#include "Icons.h"
#include "Theme.h"
#include "Ui.h"
#include "Widgets.h"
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

using ui::section;

static QString sizeText(uint32_t bytes) {
    if (bytes >= 1024 && bytes % 1024 == 0) return QStringLiteral("%1 KB").arg(bytes / 1024);
    return QStringLiteral("%1 B").arg(bytes);
}

TargetPanel::TargetPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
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
    refresh->setProperty("uiIcon", "refresh");
    refresh->setToolTip(tr("Rescan USB for ST-LINK probes"));
    prow->addWidget(m_probe, 1);
    prow->addWidget(refresh);
    root->addLayout(prow);
    m_probeInfo = new QLabel;
    m_probeInfo->setObjectName("muted");
    m_probeInfo->setWordWrap(true);
    root->addWidget(m_probeInfo);
    m_conn = new QLabel;
    m_conn->setObjectName("chip");
    m_conn->setWordWrap(true);
    m_conn->hide();
    m_test = ui::button("plug", tr("  Test connection"), {}, "plain");
    m_test->setMinimumHeight(34);
    m_test->setToolTip(tr("Connect to the target, read voltage and protection state (F9)"));
    m_unlock = ui::button("unlock", tr("Remove protection…"), {}, "danger");
    m_unlock->hide(); // appears when a protected device was found
    m_unlock->setToolTip(tr("Remove read-out protection now.\nThe device mass-erases program memory and data EEPROM."));
    root->addWidget(m_conn);
    root->addWidget(m_unlock);
    root->addWidget(m_test);
    connect(refresh, &QPushButton::clicked, this, &TargetPanel::refreshProbesRequested);
    connect(m_test, &QPushButton::clicked, this, &TargetPanel::testConnectionRequested);
    connect(m_unlock, &QPushButton::clicked, this, &TargetPanel::unprotectRequested);
    connect(m_probe, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        m_session->setProbe(m_probe->itemData(i).toString());
    });

    root->addSpacing(4);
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
    m_devLine = new QLabel;
    m_devLine->setObjectName("muted");
    m_devLine->setWordWrap(true);
    fl->addWidget(m_devFamily, 0, Qt::AlignTop);
    fl->addWidget(m_devLine, 1);
    cl->addLayout(fl);
    m_devSpecs = new QLabel;
    m_devSpecs->setTextFormat(Qt::RichText);
    cl->addWidget(m_devSpecs);
    root->addWidget(card);

    root->addSpacing(4);
    // ------------------------------------------------------------------ sequence
    root->addWidget(section(tr("What to program")));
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
    m_verify = new QCheckBox(tr("Verify"));
    m_verify->setToolTip(tr("Reads everything back after programming and compares it"));
    m_run = new QCheckBox(tr("Start the firmware when done"));
    m_hs = new QCheckBox(tr("High speed SWIM"));
    m_hs->setToolTip(tr("Faster transfers. Disable if the connection is unreliable (long wires, low voltage)."));
    root->addWidget(m_verify);
    root->addWidget(m_run);
    m_more = new Disclosure(tr("More options"));
    auto *more = m_more->body();
    more->addWidget(m_erase);
    more->addWidget(m_blank);
    // What to do when verify finds differences
    auto *diffRow = new QHBoxLayout;
    diffRow->setContentsMargins(0, 0, 0, 0);
    auto *diffLbl = new QLabel(tr("If verify fails"));
    diffLbl->setObjectName("muted");
    m_onDiff = new QComboBox;
    m_onDiff->addItem(tr("Finish, then report"), false);
    m_onDiff->addItem(tr("Stop the sequence"), true);
    m_onDiff->setItemData(0, tr("Verify every area, finish all remaining steps (option bytes, reset & run),\n"
                                "highlight differing bytes in red and report the failure at the end."), Qt::ToolTipRole);
    m_onDiff->setItemData(1, tr("Abort immediately at the first area that differs.\n"
                                "Remaining areas, option bytes and reset & run are skipped."), Qt::ToolTipRole);
    m_onDiff->setToolTip(tr("What happens when verify finds bytes that differ from the buffer"));
    diffRow->addWidget(diffLbl);
    diffRow->addWidget(m_onDiff, 1);
    m_autoUnprotect = new QCheckBox(tr("Remove read-out protection if set"));
    m_autoUnprotect->setToolTip(tr("On (default): a read-out protected device is unlocked automatically before programming,\n"
                                   "with no confirmation. Unlocking mass-erases program memory and data EEPROM.\n"
                                   "Off: you are asked each time before a protected device is unlocked."));
    more->addWidget(m_autoUnprotect);
    more->addWidget(m_hs);
    more->addLayout(diffRow);
    root->addWidget(m_more);
    connect(m_verify, &QCheckBox::toggled, m_onDiff, &QWidget::setEnabled);
    connect(m_onDiff, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        if (!m_updating) m_session->sequence().stopOnVerifyFail = m_onDiff->itemData(i).toBool();
        updateSummary();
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
        updateSummary();
        emit sequenceChanged();
    };
    for (auto *cb : {m_area[0], m_area[1], m_area[2], m_erase, m_blank, m_verify, m_run, m_hs, m_autoUnprotect})
        connect(cb, &QCheckBox::toggled, this, onSeq);

    root->addStretch();
    setMinimumWidth(300);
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
    QString info; // the USB address is only interesting with several probes; it is in the list's tooltip
    if (!real) info = tr("No ST-LINK found. Plug one in and press ⟳. The simulator programs nothing real.");
    m_probeInfo->setText(info);
    m_probeInfo->setVisible(!info.isEmpty());
    m_probe->setToolTip(p ? p->detail : QString());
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
    t += row(tr("RAM"), sizeText(d.ramSize));
    m_devSpecs->setText(tr("<b>%1</b> flash · <b>%2</b> EEPROM · <b>%3</b> RAM").arg(sizeText(d.flash.size), sizeText(d.eeprom.size), sizeText(d.ramSize)));
    t += row(tr("Option bytes"), sizeText(d.option.size), hx(d.option.start));
    t += row(tr("Flash block"), QStringLiteral("%1 B").arg(d.blockSize));
    if (d.pins) t += row(tr("Package"), tr("%1 pins").arg(d.pins));
    m_devSpecs->setToolTip(t + "</table>");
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
    updateSummary();
}

void TargetPanel::updateSummary() {
    // Hidden settings must never be a surprise.
    const auto &s = m_session->sequence();
    QStringList on;
    if (s.eraseBefore) on << tr("erases first");
    if (s.blankCheck) on << tr("blank check");
    if (s.stopOnVerifyFail) on << tr("stops at a difference");
    if (!s.autoUnprotect) on << tr("asks before removing protection");
    if (s.highSpeed) on << tr("high speed");
    m_more->setSummary(on.isEmpty() ? QString() : tr("In use: %1").arg(on.join(", ")), !on.isEmpty());
}

void TargetPanel::setMoreOpen(bool on) { m_more->setOpen(on); }
bool TargetPanel::moreOpen() const { return m_more->isOpen(); }

void TargetPanel::setConnectionInfo(const QString &html, int state, bool isProtected) {
    ui::setStyleName(m_conn, state == 1 ? "chipOk" : state == 2 ? isProtected ? "chipWarn" : "chipDanger" : "chip");
    m_conn->setText(html);
    m_conn->setVisible(!html.isEmpty());
    m_unlock->setVisible(isProtected);
}

void TargetPanel::setBusy(bool busy) {
    m_test->setEnabled(!busy);
    m_unlock->setEnabled(!busy);
    m_device->setEnabled(!busy);
    m_probe->setEnabled(!busy);
}

} // namespace ast
