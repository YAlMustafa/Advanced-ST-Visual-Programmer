#include "ProductionPanel.h"
#include "Icons.h"
#include "Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

namespace ast {

static QFrame *counter(const QString &title, QLabel **value, const QColor &color) {
    auto *f = new QFrame;
    f->setObjectName("card");
    auto *l = new QVBoxLayout(f);
    l->setContentsMargins(12, 8, 12, 8);
    l->setSpacing(0);
    auto *t = new QLabel(title.toUpper());
    t->setObjectName("sectionTitle");
    *value = new QLabel("0");
    (*value)->setStyleSheet(QStringLiteral("color:%1; font-size:20pt; font-weight:600;").arg(color.name()));
    l->addWidget(t);
    l->addWidget(*value);
    return f;
}

ProductionPanel::ProductionPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    setObjectName("dockBody");
    setAttribute(Qt::WA_StyledBackground);
    const auto &c = Theme::colors();
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(1, 1, 1, 1);
    auto *page = new QScrollArea; // small windows
    page->setWidgetResizable(true);
    page->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget;
    page->setWidget(content);
    outer->addWidget(page);
    auto *root = new QVBoxLayout(content);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    auto *grid = new QHBoxLayout;
    grid->addWidget(counter(tr("Pass"), &m_pass, c.success));
    grid->addWidget(counter(tr("Fail"), &m_fail, c.danger));
    grid->addWidget(counter(tr("Yield"), &m_yield, c.text));
    root->addLayout(grid);
    m_last = new QLabel(tr("Ready. Connect a board and press Space or F5."));
    m_last->setObjectName("muted");
    m_last->setWordWrap(true);
    root->addWidget(m_last);

    m_run = new QPushButton(Icons::get("auto", c.accentText), tr("  Program next board"));
    m_run->setObjectName("primary");
    m_run->setMinimumHeight(48);
    m_run->setToolTip(tr("Runs the program sequence (Space when this panel has focus, or F5)"));
    m_run->setShortcut(Qt::Key_Space);
    root->addWidget(m_run);
    connect(m_run, &QPushButton::clicked, this, &ProductionPanel::runRequested);

    // auto mode: program every chip that is connected, one after another
    auto *autoCard = new QFrame;
    autoCard->setObjectName("card");
    auto *al = new QVBoxLayout(autoCard);
    al->setContentsMargins(12, 10, 12, 10);
    al->setSpacing(6);
    m_auto = new QPushButton(Icons::get("auto", c.textMuted), tr("  Automatic mode"));
    m_auto->setCheckable(true);
    m_auto->setMinimumHeight(40);
    m_auto->setToolTip(tr("Program each chip automatically as soon as it is connected.\n"
                          "Touch the programming pins to a chip: it is programmed once, then the\n"
                          "next chip is armed when this one is removed. (Ctrl+M)"));
    al->addWidget(m_auto);
    m_autoStatus = new QLabel(tr("Turn on to program every new chip automatically."));
    m_autoStatus->setWordWrap(true);
    m_autoStatus->setAlignment(Qt::AlignCenter);
    m_autoStatus->setMinimumHeight(44);
    al->addWidget(m_autoStatus);
    root->addWidget(autoCard);
    connect(m_auto, &QPushButton::toggled, this, &ProductionPanel::autoModeToggled);

    // serialization
    auto *ser = new QFrame;
    ser->setObjectName("card");
    auto *sl = new QVBoxLayout(ser);
    sl->setContentsMargins(12, 10, 12, 10);
    m_serEnable = new QCheckBox(tr("Write a serial number"));
    sl->addWidget(m_serEnable);
    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft);
    m_serArea = new QComboBox;
    m_serArea->addItem(Devices::areaName(AreaKind::Program), int(AreaKind::Program));
    m_serArea->addItem(Devices::areaName(AreaKind::Data), int(AreaKind::Data));
    m_serAddr = new QLineEdit;
    m_serAddr->setFont(Theme::monoFont(9));
    m_serBytes = new QSpinBox;
    m_serBytes->setRange(1, 8);
    m_serEndian = new QComboBox;
    m_serEndian->addItems({tr("Big endian"), tr("Little endian")});
    m_serNext = new QLineEdit;
    m_serNext->setFont(Theme::monoFont(9));
    m_serStep = new QSpinBox;
    m_serStep->setRange(1, 1000000);
    form->addRow(tr("Area"), m_serArea);
    form->addRow(tr("Address"), m_serAddr);
    form->addRow(tr("Bytes"), m_serBytes);
    form->addRow(tr("Byte order"), m_serEndian);
    form->addRow(tr("Next number"), m_serNext);
    form->addRow(tr("Increment"), m_serStep);
    sl->addLayout(form);
    root->addWidget(ser);

    auto apply = [this] {
        if (m_updating) return;
        auto &s = m_session->serialization();
        s.enabled = m_serEnable->isChecked();
        s.area = AreaKind(m_serArea->currentData().toInt());
        bool ok;
        uint32_t a = m_serAddr->text().trimmed().remove("0x").toUInt(&ok, 16);
        if (ok) s.address = a;
        s.bytes = m_serBytes->value();
        s.bigEndian = m_serEndian->currentIndex() == 0;
        quint64 n = m_serNext->text().trimmed().toULongLong(&ok);
        if (ok) s.next = n;
        s.step = quint64(m_serStep->value());
    };
    connect(m_serEnable, &QCheckBox::toggled, this, apply);
    connect(m_serArea, qOverload<int>(&QComboBox::currentIndexChanged), this, apply);
    connect(m_serAddr, &QLineEdit::editingFinished, this, apply);
    connect(m_serBytes, qOverload<int>(&QSpinBox::valueChanged), this, apply);
    connect(m_serEndian, qOverload<int>(&QComboBox::currentIndexChanged), this, apply);
    connect(m_serNext, &QLineEdit::editingFinished, this, apply);
    connect(m_serStep, qOverload<int>(&QSpinBox::valueChanged), this, apply);

    auto *hl = new QHBoxLayout;
    auto *ht = new QLabel(tr("HISTORY"));
    ht->setObjectName("sectionTitle");
    auto *reset = new QPushButton(tr("Reset counters"));
    reset->setObjectName("ghost");
    hl->addWidget(ht);
    hl->addStretch();
    hl->addWidget(reset);
    root->addLayout(hl);
    m_history = new QListWidget;
    m_history->setFont(Theme::monoFont(9));
    m_history->setMinimumHeight(90);
    root->addWidget(m_history, 1);
    connect(reset, &QPushButton::clicked, this, [this] {
        m_nPass = m_nFail = 0;
        m_history->clear();
        updateCounters();
    });
    setMinimumWidth(280);
    updateCounters();
    refreshSerial();
}

void ProductionPanel::refreshSerial() {
    m_updating = true;
    const auto &s = m_session->serialization();
    m_serEnable->setChecked(s.enabled);
    m_serArea->setCurrentIndex(m_serArea->findData(int(s.area)));
    m_serAddr->setText(QStringLiteral("0x%1").arg(s.address, 4, 16, QChar('0')).toUpper().replace("0X", "0x"));
    m_serBytes->setValue(s.bytes);
    m_serEndian->setCurrentIndex(s.bigEndian ? 0 : 1);
    m_serNext->setText(QString::number(s.next));
    m_serStep->setValue(int(s.step));
    m_updating = false;
}

void ProductionPanel::updateCounters() {
    m_pass->setText(QString::number(m_nPass));
    m_fail->setText(QString::number(m_nFail));
    const int total = m_nPass + m_nFail;
    m_yield->setText(total ? QStringLiteral("%1%").arg(100.0 * m_nPass / total, 0, 'f', total < 100 ? 0 : 1) : QStringLiteral("—"));
}

void ProductionPanel::recordResult(bool ok, qint64 ms, const QString &detail) {
    ok ? ++m_nPass : ++m_nFail;
    updateCounters();
    const auto &c = Theme::colors();
    auto *it = new QListWidgetItem(QStringLiteral("%1  %2  %3s  %4")
                                       .arg(QTime::currentTime().toString("HH:mm:ss"), ok ? "PASS" : "FAIL")
                                       .arg(ms / 1000.0, 0, 'f', 1).arg(detail));
    it->setForeground(ok ? c.success : c.danger);
    m_history->insertItem(0, it);
    m_last->setText(ok ? tr("Board #%1 passed in %2 s. Next board ready.").arg(m_nPass + m_nFail).arg(ms / 1000.0, 0, 'f', 1)
                       : tr("Board failed: %1").arg(detail));
    refreshSerial();
}

void ProductionPanel::refreshTheme() {
    const auto &c = Theme::colors();
    m_run->setIcon(Icons::get("auto", c.accentText));
    m_auto->setIcon(Icons::get("auto", m_auto->isChecked() ? c.accentText : c.textMuted));
}

void ProductionPanel::setBusy(bool busy) { m_run->setEnabled(!busy && !m_auto->isChecked()); }

void ProductionPanel::setAutoMode(bool on) {
    const auto &c = Theme::colors();
    {
        QSignalBlocker b(m_auto);
        m_auto->setChecked(on);
    }
    m_auto->setText(on ? tr("  Automatic mode is on") : tr("  Automatic mode"));
    m_auto->setObjectName(on ? "primary" : "");
    m_auto->setIcon(Icons::get("auto", on ? c.accentText : c.textMuted));
    m_auto->style()->unpolish(m_auto);
    m_auto->style()->polish(m_auto);
    m_run->setEnabled(!on);
    if (!on) setAutoStatus(tr("Turn on to program every new chip automatically."), 0);
}

void ProductionPanel::setAutoStatus(const QString &text, int tone) {
    const auto &c = Theme::colors();
    const QColor col = tone == 1 ? c.success : tone == 2 ? c.danger : tone == 3 ? c.accent : c.textMuted;
    m_autoStatus->setStyleSheet(QStringLiteral("color:%1; font-size:%2pt; font-weight:%3;")
                                    .arg(col.name()).arg(tone ? 12 : 9).arg(tone ? 600 : 400));
    m_autoStatus->setText(text);
}

} // namespace ast
