#include "ProductionPage.h"
#include "ui/Ui.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace ast {

using namespace stm32;

static QFrame *counter(const QString &title, QLabel **value, const QColor &color) {
    auto *f = ui::card();
    auto *l = new QVBoxLayout(f);
    l->setContentsMargins(16, 10, 16, 10);
    l->addWidget(ui::section(title));
    *value = new QLabel("0");
    (*value)->setStyleSheet(QStringLiteral("color:%1; font-size:24pt; font-weight:600;").arg(color.name()));
    l->addWidget(*value);
    return f;
}

ProductionPage::ProductionPage(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    const auto &c = Theme::colors();
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(16);
    auto *left = new QVBoxLayout;
    left->setSpacing(10);
    root->addLayout(left, 3);
    auto *counts = new QHBoxLayout;
    counts->addWidget(counter(tr("Pass"), &m_passL, c.success));
    counts->addWidget(counter(tr("Fail"), &m_failL, c.danger));
    counts->addWidget(counter(tr("Yield"), &m_yieldL, c.text));
    left->addLayout(counts);
    m_status = new QLabel;
    m_status->setAlignment(Qt::AlignCenter);
    m_status->setWordWrap(true);
    m_status->setMinimumHeight(84);
    left->addWidget(m_status);
    auto *buttons = new QHBoxLayout;
    m_go = ui::button("auto", tr("  Program this board"), tr("Uses the files and options of the program page (F5)"), "primary");
    m_auto = ui::button("production", tr("  Automatic mode"), tr("Every board that is connected is programmed once, without a key press (Ctrl+M)"), "plain");
    for (auto *b : {m_go, m_auto}) { b->setMinimumHeight(46); buttons->addWidget(b, 1); }
    left->addLayout(buttons);
    auto *hh = new QHBoxLayout;
    hh->addWidget(ui::section(tr("History")));
    hh->addStretch();
    auto *reset = ui::button("clear", tr("Reset counters"));
    hh->addWidget(reset);
    left->addLayout(hh);
    m_history = new QListWidget;
    m_history->setFont(Theme::monoFont(9));
    m_history->setMinimumHeight(60);
    left->addWidget(m_history, 1);

    auto *card = ui::card();
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(16, 14, 16, 14);
    m_ser = new QCheckBox(tr("Write a serial number"));
    cl->addWidget(m_ser);
    auto *form = new QFormLayout;
    m_serAddr = new QLineEdit("0x0800FFF0");
    m_serAddr->setFont(Theme::monoFont(9));
    m_serBytes = new QSpinBox;
    m_serBytes->setRange(1, 32);
    m_serBytes->setValue(4);
    m_serFormat = new QComboBox;
    m_serFormat->addItem(tr("Number, little endian (as uint32_t)"), int(SerialNumber::LittleEndian));
    m_serFormat->addItem(tr("Number, big endian"), int(SerialNumber::BigEndian));
    m_serFormat->addItem(tr("Text with leading zeros"), int(SerialNumber::Text));
    m_serNext = new QLineEdit("1");
    m_serStep = new QSpinBox;
    m_serStep->setRange(1, 1000000);
    form->addRow(tr("Address"), m_serAddr);
    form->addRow(tr("Bytes"), m_serBytes);
    form->addRow(tr("Format"), m_serFormat);
    form->addRow(tr("Next number"), m_serNext);
    form->addRow(tr("Increment"), m_serStep);
    cl->addLayout(form);
    cl->addWidget(ui::muted(tr("The number counts up only after a board has passed. Put it into a flash sector that the firmware file covers or leaves free.")));
    cl->addStretch();
    card->setMinimumWidth(320);
    root->addWidget(card, 2);

    connect(m_go, &QPushButton::clicked, this, &ProductionPage::program);
    connect(m_auto, &QPushButton::clicked, this, [this] { setAuto(!autoMode()); });
    connect(reset, &QPushButton::clicked, this, [this] { m_pass = m_fail = 0; m_history->clear(); updateCounters(); });
    connect(m_engine, &Engine::started, this, [this] { m_go->setEnabled(false); });
    connect(m_engine, &Engine::finished, this, [this] { m_go->setEnabled(!autoMode()); });
    m_timer.setInterval(300);
    connect(&m_timer, &QTimer::timeout, this, &ProductionPage::tick);
    updateCounters();
    status(tr("Connect a board and press F5, or switch the automatic mode on."), 0);
}

SerialNumber ProductionPage::serial() const {
    SerialNumber s;
    s.enabled = m_ser->isChecked();
    if (!s.enabled) return s;
    bool ok;
    s.next = m_serNext->text().trimmed().toULongLong(&ok);
    if (!ui::parse(m_serAddr->text(), &s.address) || !ok) throw LinkError(tr("Check the serial number settings on the production page"));
    s.bytes = m_serBytes->value();
    s.format = SerialNumber::Format(m_serFormat->currentData().toInt());
    s.step = quint64(m_serStep->value());
    return s;
}

void ProductionPage::prepare(ProgramJob &job) const {
    const SerialNumber s = serial();
    if (s.enabled) job.image = HexFile::normalize(job.image + Image{{s.address, s.encode()}});
}

void ProductionPage::program() {
    if (m_engine->busy()) return;
    m_lastUid = m_engine->isConnected() ? m_engine->info().uid : QByteArray();
    if (autoMode()) m_state = State::Programming;
    status(tr("Programming…\nKeep the board connected."), 3);
    bool started = false;
    emit programRequested(&started);
    if (!started) { status(tr("Nothing was programmed. See the program page."), 2); setAuto(false); }
}

void ProductionPage::jobFinished(bool ok, const QString &error, qint64 ms) {
    ok ? ++m_pass : ++m_fail;
    m_lastUid = m_engine->info().uid;
    QString detail = error;
    if (ok && m_ser->isChecked()) {
        const SerialNumber s = serial();
        detail = tr("serial number %1").arg(s.next);
        m_serNext->setText(QString::number(s.next + s.step));
        saveSettings(); // never use a number twice, not even after a crash
        emit serialUsed();
    }
    auto *it = new QListWidgetItem(QStringLiteral("%1  %2  %3 s  %4  %5").arg(QTime::currentTime().toString("HH:mm:ss"), ok ? "PASS" : "FAIL").arg(ms / 1000.0, 5, 'f', 2)
                                       .arg(QString::fromLatin1(m_lastUid.toHex().toUpper()), detail));
    it->setForeground(ok ? Theme::colors().success : Theme::colors().danger);
    m_history->insertItem(0, it);
    updateCounters();
    if (!ok) QApplication::beep();
    const QString next = autoMode() ? tr("\nTake the board off.") : QString();
    status(ok ? tr("PASS") + next : tr("FAIL: %1").arg(error) + next, ok ? 1 : 2);
    if (autoMode()) { m_state = State::Removal; m_misses = 0; }
}

void ProductionPage::setAuto(bool on) {
    if (on == autoMode()) return;
    m_state = on ? State::Waiting : State::Off;
    m_misses = 0;
    m_lastUid.clear();
    on ? m_timer.start() : m_timer.stop();
    ui::setStyleName(m_auto, on ? "primary" : "plain");
    m_auto->setText(on ? tr("  Automatic mode is on") : tr("  Automatic mode"));
    m_auto->setIcon(Icons::get("production", on ? Theme::colors().accentText : Theme::colors().textMuted));
    m_go->setEnabled(!on && !m_engine->busy());
    if (on) status(tr("Waiting for a board…"), 3);
    else if (!m_engine->busy()) status(tr("Connect a board and press F5, or switch the automatic mode on."), 0);
    emit message(int(LogLevel::Info), on ? tr("Automatic mode on: every board that is connected gets programmed once") : tr("Automatic mode off"));
}

void ProductionPage::tick() {
    if (m_engine->busy()) return;
    switch (m_state) {
    case State::Waiting:
        if (m_engine->isConnected()) { program(); return; }
        m_engine->tryConnect([this](bool ok) {
            if (!ok || m_state != State::Waiting) return;
            // A board that only slept for a moment is not a new one.
            const QByteArray uid = m_engine->info().uid;
            if (!uid.isEmpty() && uid == m_lastUid) { m_state = State::Removal; m_misses = 0; return; }
            program();
        });
        return;
    case State::Removal: {
        auto gone = [this](bool ok) {
            if (ok) { m_misses = 0; return; }
            if (++m_misses < 3 || m_state != State::Removal) return;
            m_state = State::Waiting;
            status(tr("Ready for the next board"), 3);
        };
        if (m_engine->isConnected()) m_engine->peek([](Target &t, OpContext &) { if (!t.alive()) throw LinkError("gone"); }, gone);
        else m_engine->tryConnect(gone);
        return;
    }
    default: return;
    }
}

void ProductionPage::status(const QString &text, int tone) {
    const auto &c = Theme::colors();
    const QColor col = tone == 1 ? c.success : tone == 2 ? c.danger : tone == 3 ? c.accent : c.textMuted;
    m_status->setText(text);
    m_status->setStyleSheet(QStringLiteral("color:%1; font-size:%2pt; font-weight:600; border:1px solid %3; border-radius:10px; padding:10px;")
                                .arg(col.name()).arg(tone == 1 || (tone == 2 && text.size() < 40) ? 22 : tone ? 14 : 11).arg(tone ? col.name() : c.border.name()));
}

void ProductionPage::updateCounters() {
    const int n = m_pass + m_fail;
    m_passL->setText(QString::number(m_pass));
    m_failL->setText(QString::number(m_fail));
    m_yieldL->setText(n ? QStringLiteral("%1%").arg(100.0 * m_pass / n, 0, 'f', n < 100 ? 0 : 1) : QStringLiteral("–"));
}

QJsonObject ProductionPage::toJson() const {
    return {{"enabled", m_ser->isChecked()}, {"address", m_serAddr->text()}, {"bytes", m_serBytes->value()},
            {"format", m_serFormat->currentIndex()}, {"next", m_serNext->text()}, {"step", m_serStep->value()}};
}

void ProductionPage::fromJson(const QJsonObject &o) {
    m_ser->setChecked(o["enabled"].toBool());
    m_serAddr->setText(o["address"].toString("0x0800FFF0"));
    m_serBytes->setValue(o["bytes"].toInt(4));
    m_serFormat->setCurrentIndex(o["format"].toInt());
    m_serNext->setText(o["next"].toString("1"));
    m_serStep->setValue(o["step"].toInt(1));
}

void ProductionPage::loadSettings() {
    QSettings s;
    s.beginGroup("stm32/serial");
    m_ser->setChecked(s.value("enabled", false).toBool());
    m_serAddr->setText(s.value("address", "0x0800FFF0").toString());
    m_serBytes->setValue(s.value("bytes", 4).toInt());
    m_serFormat->setCurrentIndex(s.value("format", 0).toInt());
    m_serNext->setText(s.value("next", "1").toString());
    m_serStep->setValue(s.value("step", 1).toInt());
}

void ProductionPage::saveSettings() const {
    QSettings s;
    s.beginGroup("stm32/serial");
    s.setValue("enabled", m_ser->isChecked());
    s.setValue("address", m_serAddr->text());
    s.setValue("bytes", m_serBytes->value());
    s.setValue("format", m_serFormat->currentIndex());
    s.setValue("next", m_serNext->text());
    s.setValue("step", m_serStep->value());
}

} // namespace ast
