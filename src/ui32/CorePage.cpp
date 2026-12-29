#include "CorePage.h"
#include "ui/Ui.h"
#include "ui/Widgets.h"
#include <QHeaderView>
#include <QLineEdit>
#include <QTableWidget>
#include <QVBoxLayout>

namespace ast {

using namespace stm32;

CorePage::CorePage(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 10);
    root->setSpacing(10);
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr("Core"));
    title->setObjectName("h1");
    m_state = new QLabel;
    m_state->setObjectName("chip");
    head->addWidget(title);
    head->addSpacing(8);
    head->addWidget(m_state);
    head->addStretch();
    static const struct { const char *icon, *text, *tip; } b[] = {
        {"stop", QT_TR_NOOP("Halt"), QT_TR_NOOP("Stop the core")}, {"auto", QT_TR_NOOP("Run"), QT_TR_NOOP("Continue")},
        {"goto", QT_TR_NOOP("Step"), QT_TR_NOOP("Execute one instruction")}, {"refresh", QT_TR_NOOP("Reset"), QT_TR_NOOP("Restart the firmware")},
        {"refresh", QT_TR_NOOP("Reset and halt"), QT_TR_NOOP("Stop before the first instruction")}};
    for (int i = 0; i < 5; ++i) {
        m_buttons[i] = ui::button(b[i].icon, tr(b[i].text), tr(b[i].tip), "plain");
        head->addWidget(m_buttons[i]);
        connect(m_buttons[i], &QPushButton::clicked, this, [this, i] { perform(Action(i)); });
    }
    root->addLayout(head);
    m_hint = ui::muted();
    root->addWidget(m_hint);
    m_empty = new EmptyState("chip", tr("Look inside the running device"), {}, tr("Connect"));
    root->addWidget(m_empty, 1);
    connect(m_empty, &EmptyState::clicked, this, &CorePage::connectRequested);
    m_body = new QWidget;
    auto *body = new QHBoxLayout(m_body);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(14);
    m_regs = new QTableWidget(0, 4);
    m_regs->setHorizontalHeaderLabels({tr("Register"), tr("Value"), tr("Register"), tr("Value")});
    m_regs->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_regs->horizontalHeader()->setHighlightSections(false);
    m_regs->verticalHeader()->hide();
    m_regs->verticalHeader()->setDefaultSectionSize(28);
    m_regs->setFont(Theme::monoFont(10));
    m_regs->setShowGrid(false);
    m_regs->setSelectionMode(QAbstractItemView::SingleSelection);
    m_regs->horizontalHeader()->setStretchLastSection(true);
    m_regs->setColumnWidth(1, 150);
    body->addWidget(m_regs, 3);
    auto *card = ui::card();
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(14, 12, 14, 12);
    cl->addWidget(ui::section(tr("Fault analysis")));
    m_fault = new QLabel;
    m_fault->setWordWrap(true);
    m_fault->setTextFormat(Qt::RichText);
    m_fault->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cl->addWidget(m_fault);
    cl->addStretch();
    card->setMinimumWidth(300);
    body->addWidget(card, 2);
    root->addWidget(m_body, 1);

    connect(m_regs, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (m_updating || !(it->column() & 1)) return;
        const QString name = m_regs->item(it->row(), it->column() - 1)->text();
        uint32_t v;
        if (!ui::parse(it->text(), &v)) { emit message(int(LogLevel::Warning), tr("Enter a hexadecimal value")); m_last.clear(); return; }
        m_engine->run(tr("Set %1").arg(name), [name, v](Target &t, OpContext &) { dynamic_cast<CortexTarget &>(t).setRegister(name, v); }, [this](bool) { m_last.clear(); });
    });
    m_timer.setInterval(300);
    connect(&m_timer, &QTimer::timeout, this, [this] { if (isVisible() && !m_engine->busy()) refresh(); });
    m_timer.start();
    connect(m_engine, &Engine::stateChanged, this, [this] { m_last.clear(); updateButtons(); });
    connect(m_engine, &Engine::infoChanged, this, &CorePage::updateButtons);
    connect(m_engine, &Engine::started, this, &CorePage::updateButtons);
    connect(m_engine, &Engine::finished, this, &CorePage::updateButtons);
    updateButtons();
}

void CorePage::updateButtons() {
    const bool on = m_engine->canDebug(), idle = !m_engine->busy();
    m_empty->setVisible(!on);
    m_body->setVisible(on);
    m_hint->setVisible(on);
    m_state->setVisible(on);
    for (auto *b : m_buttons) b->setVisible(on);
    for (int i = 0; i < 5; ++i) m_buttons[i]->setEnabled(on && idle && (i == Halt ? !m_halted : i == Run || i == Step ? m_halted : true));
    if (!on) {
        m_state->setText(tr("not connected"));
        ui::setStyleName(m_state, "chip");
        m_empty->setText(m_engine->isConnected() ? tr("The core can only be controlled with a debug probe (SWD or JTAG).") : tr("Connect with a debug probe to stop the core, step through instructions and see why a firmware crashed.\nThe connection mode \"Hot plug\" examines a crashed device without a reset."));
        m_empty->setButton(tr("Connect"), idle && !m_engine->isConnected());
        m_regs->setRowCount(0);
        m_fault->clear();
    } else m_hint->setText(m_halted ? tr("Double-click a value to change it. Values that changed are highlighted.") : tr("Registers are shown while the core is halted."));
}

void CorePage::perform(Action a) {
    if (!m_engine->canDebug()) return;
    static const char *names[] = {QT_TR_NOOP("Halt"), QT_TR_NOOP("Run"), QT_TR_NOOP("Step"), QT_TR_NOOP("Reset"), QT_TR_NOOP("Reset and halt")};
    auto out = std::make_shared<CoreState>();
    auto work = [a, out](Target &t, OpContext &) {
        auto &c = dynamic_cast<CortexTarget &>(t);
        switch (a) {
        case Halt: c.halt(); break;
        case Run: c.resume(); break;
        case Step: c.step(); break;
        case Reset: c.reset(false); break;
        case ResetHalt: c.reset(true); break;
        }
        *out = c.coreState();
    };
    auto done = [this, out](bool ok) { if (ok) show(*out); };
    // Steps are frequent: no entry in the log for each of them.
    if (a == Step) m_engine->peek(work, done);
    else m_engine->run(tr(names[a]), work, done);
}

void CorePage::refresh() {
    if (!m_engine->canDebug() || m_regs->findChild<QLineEdit *>()) return;
    auto out = std::make_shared<CoreState>();
    m_engine->peek([out](Target &t, OpContext &) { *out = dynamic_cast<CortexTarget &>(t).coreState(); }, [this, out](bool ok) { if (ok && !m_engine->busy()) show(*out); });
}

void CorePage::show(const CoreState &s) {
    const auto &c = Theme::colors();
    m_halted = s.halted;
    m_state->setText(s.lockup ? tr("locked up after a fault") : s.halted ? tr("halted") : s.sleeping ? tr("running, asleep") : tr("running"));
    ui::setStyleName(m_state, s.lockup ? "chipDanger" : s.halted ? "chipWarn" : "chipOk");
    if (s.fault.isEmpty()) m_fault->setText(QStringLiteral("<span style='color:%1'>%2</span>").arg(c.success.name(), tr("No fault recorded.")));
    else m_fault->setText(QStringLiteral("<p style='color:%1'><b>%2</b></p><p style='font-family:Consolas'>CFSR %3<br>HFSR %4<br>MMFAR %5<br>BFAR %6</p><p style='color:%7'>%8</p>")
                              .arg(c.danger.name(), s.fault.toHtmlEscaped(), ui::hex(s.cfsr), ui::hex(s.hfsr), ui::hex(s.mmfar), ui::hex(s.bfar), c.textMuted.name(),
                                   tr("Halt the core and look at PC and LR: they show where it happened.")));
    updateButtons();
    if (!s.halted) { m_regs->setRowCount(0); m_last.clear(); return; }
    if (m_regs->rowCount() && m_last.size() == s.regs.size()) {
        bool same = true;
        for (int i = 0; i < s.regs.size(); ++i) same &= m_last[i] == s.regs[i].second;
        if (same) return;
    }
    m_updating = true;
    const int n = int(s.regs.size()), rows = (n + 1) / 2;
    m_regs->setRowCount(rows);
    for (int i = 0; i < n; ++i) {
        const int r = i % rows, col = i / rows * 2;
        auto *name = new QTableWidgetItem(s.regs[i].first);
        name->setFlags(Qt::ItemIsEnabled);
        name->setForeground(c.textMuted);
        auto *val = new QTableWidgetItem(ui::hex(s.regs[i].second));
        val->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
        val->setToolTip(QString::number(s.regs[i].second));
        if (i < m_last.size() && m_last[i] != s.regs[i].second) val->setForeground(c.warning);
        m_regs->setItem(r, col, name);
        m_regs->setItem(r, col + 1, val);
    }
    m_updating = false;
    m_last.clear();
    for (const auto &r : s.regs) m_last << r.second;
}

} // namespace ast
