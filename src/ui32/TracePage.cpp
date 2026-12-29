#include "TracePage.h"
#include "ui/Ui.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSettings>
#include <QVBoxLayout>

namespace ast {

using namespace stm32;

TracePage::TracePage(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 10);
    root->setSpacing(8);
    auto *row = new QHBoxLayout;
    m_clock = new QDoubleSpinBox;
    m_clock->setLocale(QLocale::c()); // "16.000 MHz" everywhere, never "16,000"
    m_clock->setRange(0.1, 1000);
    m_clock->setDecimals(3);
    m_clock->setSuffix(" MHz");
    m_clock->setValue(QSettings().value("stm32/trace/clock", 16.0).toDouble());
    m_clock->setToolTip(tr("Core clock your firmware uses (SystemCoreClock). With a wrong value the text is garbled."));
    m_rate = new QComboBox;
    for (int k : {2000, 1000, 500, 250, 115}) m_rate->addItem(QStringLiteral("%1 kBaud").arg(k), k * 1000);
    m_rate->setCurrentIndex(std::max(0, m_rate->findData(QSettings().value("stm32/trace/rate", 2000000))));
    m_port = new QComboBox;
    m_port->addItem(tr("Port 0 (printf)"), 0);
    m_port->addItem(tr("All ports"), -1);
    for (int i = 1; i < 32; ++i) m_port->addItem(tr("Port %1").arg(i), i);
    m_time = new QCheckBox(tr("Time stamps"));
    m_start = ui::button("auto", tr("  Start"), {}, "primary");
    auto *clear = ui::button("clear", tr("Clear"), tr("Remove the shown text"));
    auto *save = ui::button("save", tr("Save as…"), tr("Save the text"));
    row->addWidget(new QLabel(tr("Core clock")));
    row->addWidget(m_clock);
    row->addWidget(m_rate);
    row->addWidget(m_port);
    row->addWidget(m_time);
    row->addStretch();
    row->addWidget(clear);
    row->addWidget(save);
    row->addWidget(m_start);
    root->addLayout(row);
    m_state = ui::muted();
    root->addWidget(m_state);
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setFont(Theme::monoFont(10));
    m_text->setMaximumBlockCount(20000);
    m_text->setPlaceholderText(tr("Shows what the firmware sends with ITM_SendChar (printf over SWO)."));
    root->addWidget(m_text, 1);

    connect(m_start, &QPushButton::clicked, this, [this] { m_running ? stop() : start(); });
    connect(clear, &QPushButton::clicked, m_text, &QPlainTextEdit::clear);
    connect(save, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getSaveFileName(this, tr("Save trace"), "trace.txt", tr("Text (*.txt *.log)"));
        QFile f(p);
        if (!p.isEmpty() && f.open(QIODevice::WriteOnly)) f.write(m_text->toPlainText().toUtf8());
    });
    m_timer.setInterval(40);
    connect(&m_timer, &QTimer::timeout, this, &TracePage::poll);
    connect(m_engine, &Engine::stateChanged, this, [this] { if (!m_engine->isConnected()) { m_running = false; m_timer.stop(); } updateButtons(); });
    connect(m_engine, &Engine::started, this, &TracePage::updateButtons);
    connect(m_engine, &Engine::finished, this, &TracePage::updateButtons);
    updateButtons();
}

void TracePage::updateButtons() {
    m_start->setText(m_running ? tr("  Stop") : tr("  Start"));
    m_start->setIcon(Icons::get(m_running ? "stop" : "auto", Theme::colors().accentText));
    m_start->setEnabled(!m_engine->busy());
    for (QWidget *w : {(QWidget *)m_clock, (QWidget *)m_rate}) w->setEnabled(!m_running);
    if (!m_running) m_state->setText(tr("Needs an ST-LINK whose SWO wire is connected, and a core from Cortex-M3 upwards."));
}

void TracePage::start() {
    const int hz = int(m_clock->value() * 1e6), baud = m_rate->currentData().toInt();
    QSettings().setValue("stm32/trace/clock", m_clock->value());
    QSettings().setValue("stm32/trace/rate", baud);
    auto real = std::make_shared<int>(0);
    m_engine->run(tr("Start SWO console"), [hz, baud, real](Target &t, OpContext &) {
        auto *c = dynamic_cast<CortexTarget *>(&t);
        if (!c) throw LinkError(tr("The SWO console needs a debug probe connection"));
        *real = startSwo(*c, hz, baud);
        if (c->isHalted()) c->resume();
    }, [this, real](bool ok) {
        if (!ok) { m_state->setText(m_engine->lastError()); return; }
        m_running = true;
        m_received = 0;
        m_decoder.reset();
        m_lineStart = true;
        m_timer.start();
        m_state->setText(tr("Listening at %1 kBaud").arg(*real / 1000));
        updateButtons();
    });
}

void TracePage::stop() {
    m_running = false;
    m_timer.stop();
    m_engine->run(tr("Stop SWO console"), [](Target &t, OpContext &) { if (auto *c = dynamic_cast<CortexTarget *>(&t)) stopSwo(*c); });
}

void TracePage::poll() {
    if (!m_running || m_engine->busy()) return;
    auto raw = std::make_shared<QByteArray>();
    m_engine->peek([raw](Target &t, OpContext &) { if (auto *c = dynamic_cast<CortexTarget *>(&t)) *raw = c->link().readSwo(); }, [this, raw](bool ok) {
        if (!ok || raw->isEmpty()) return;
        m_received += raw->size();
        const int want = m_port->currentData().toInt();
        QString text;
        for (const auto &c : m_decoder.feed(*raw)) {
            if (want >= 0 && c.port != want) continue;
            for (const QChar ch : QString::fromUtf8(c.data)) {
                if (ch == '\r' || ch == QChar(0)) continue;
                if (m_lineStart && m_time->isChecked()) text += QTime::currentTime().toString("HH:mm:ss.zzz  ");
                m_lineStart = ch == '\n';
                text += ch;
            }
        }
        m_state->setText(tr("%1 received%2").arg(ui::size(m_received), m_decoder.overflows() ? tr(", the firmware sent faster than the pin allows (%1 overflows)").arg(m_decoder.overflows()) : QString()));
        if (text.isEmpty()) return;
        auto *sb = m_text->verticalScrollBar();
        const bool follow = sb->value() >= sb->maximum() - 2;
        QTextCursor cur(m_text->document());
        cur.movePosition(QTextCursor::End);
        cur.insertText(text);
        if (follow) sb->setValue(sb->maximum());
    });
}

} // namespace ast
