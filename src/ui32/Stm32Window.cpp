#include "Stm32Window.h"
#include "ConnectPanel.h"
#include "CorePage.h"
#include "MemoryPage32.h"
#include "OptionsPage.h"
#include "ProductionPage.h"
#include "ProgramPage.h"
#include "TracePage.h"
#include "ui/Ui.h"
#include "ui/CommandPalette.h"
#include "ui/HexView.h"
#include "ui/LogView.h"
#include "ui/Widgets.h"
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QThread>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace ast {

using namespace stm32;

static const char *kFilter = QT_TRANSLATE_NOOP("Stm32Window", "Firmware (*.hex *.ihx *.s19 *.s28 *.s37 *.srec *.mot *.bin *.elf *.axf *.out);;All files (*)");

static const char *kProjectFilter = QT_TRANSLATE_NOOP("Stm32Window", "AST project (*.astp)");
static const char *kProjectFormat = "ast-programmer-stm32-project";

Stm32Window::Stm32Window(QWidget *parent) : QMainWindow(parent) {
    setAcceptDrops(true);
    setDocumentMode(true);
    m_engine = new Engine(this);
    m_tabs = new QTabWidget;
    m_program = new ProgramPage(m_engine);
    m_memory = new MemoryPage32(m_engine);
    m_options = new OptionsPage(m_engine);
    m_core = new CorePage(m_engine);
    m_trace = new TracePage(m_engine);
    m_production = new ProductionPage(m_engine);
    m_tabs->addTab(m_program, tr("Program"));
    m_tabs->addTab(m_memory, tr("Memory"));
    m_tabs->addTab(m_options, tr("Option bytes"));
    m_tabs->addTab(m_core, tr("Core"));
    m_tabs->addTab(m_trace, tr("SWO console"));
    m_tabs->addTab(m_production, tr("Production"));
    auto *wrap = new QWidget;
    auto *wl = new QVBoxLayout(wrap);
    wl->setContentsMargins(4, 0, 4, 0);
    wl->addWidget(m_tabs);
    setCentralWidget(wrap);
    m_palette = new CommandPalette(this);

    auto dock = [this](const QString &title, const QString &name, QWidget *w, Qt::DockWidgetArea area) {
        auto *d = new QDockWidget(title, this);
        d->setObjectName(name);
        d->setWidget(w);
        setDockTitle(d);
        addDockWidget(area, d);
        return d;
    };
    m_connect = new ConnectPanel(m_engine);
    m_action = new ActionPanel(tr("  Program && Verify"), tr("Writes the ticked files to the device and checks them (F5)"));
    auto *side = new QWidget;
    side->setObjectName("dockBody");
    side->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(1, 1, 1, 1);
    sl->setSpacing(0);
    sl->addWidget(m_connect, 1);
    sl->addWidget(m_action);
    m_connectDock = dock(tr("Target"), "stm32Connect", side, Qt::LeftDockWidgetArea);
    m_connectDock->setMinimumWidth(330);
    m_log = new LogView;
    m_logDock = dock(tr("Log"), "stm32Log", m_log, Qt::BottomDockWidgetArea);
    resizeDocks({m_logDock}, {150}, Qt::Vertical);
    resizeDocks({m_connectDock}, {340}, Qt::Horizontal);

    buildActions();
    buildMenus();
    buildToolbar();
    buildStatusBar();

    connect(m_connect, &ConnectPanel::connectRequested, this, &Stm32Window::connectTarget);
    connect(m_connect, &ConnectPanel::disconnectRequested, this, [this] { m_production->setAuto(false); m_engine->disconnectTarget(); });
    connect(m_connect, &ConnectPanel::rescanRequested, this, &Stm32Window::rescan);
    connect(m_connect, &ConnectPanel::unprotectRequested, this, &Stm32Window::removeProtection);
    connect(m_program, &ProgramPage::addFilesRequested, this, &Stm32Window::openFiles);
    connect(m_program, &ProgramPage::programRequested, this, [this] { programNow(); });
    connect(m_program, &ProgramPage::externalLoaderRequested, this, &Stm32Window::chooseExternalLoader);
    connect(m_program, &ProgramPage::externalLoaderChanged, this, [this](const QString &p) {
        m_engine->setExternalLoader(p);
        // Loaded on the next connection; do that right away if a device is connected.
        if (m_engine->isConnected() && !m_engine->busy()) m_engine->disconnectTarget(false, [this](bool) { QTimer::singleShot(0, this, &Stm32Window::connectTarget); });
    });
    connect(m_program, &ProgramPage::filesChanged, this, [this] { m_action->clearResult(); updateActions(); updateTitle(); });
    connect(m_connect, &ConnectPanel::selectionChanged, this, [this] { m_action->clearResult(); updateActions(); });
    connect(m_action, &ActionPanel::triggered, m_actions["program"], &QAction::trigger);
    connect(m_action, &ActionPanel::cancelRequested, m_actions["cancel"], &QAction::trigger);
    connect(m_action, &ActionPanel::detailsRequested, this, [this] { m_logDock->show(); m_logDock->raise(); });
    // Without the panel the toolbar has the main button, and the status bar shows the progress.
    connect(m_connectDock, &QDockWidget::visibilityChanged, this, [this] { updateActions(); });
    connect(m_options, &OptionsPage::connectRequested, this, &Stm32Window::connectTarget);
    connect(m_memory, &MemoryPage32::wholeFlashRequested, this, &Stm32Window::readWholeFlash);
    connect(m_core, &CorePage::connectRequested, this, &Stm32Window::connectTarget);
    auto show = [this](int level, const QString &m) { log(level, m); toast(m, level); };
    connect(m_program, &ProgramPage::message, this, show);
    connect(m_memory, &MemoryPage32::message, this, show);
    connect(m_options, &OptionsPage::message, this, show);
    connect(m_core, &CorePage::message, this, show);
    connect(m_production, &ProductionPage::message, this, show);
    connect(m_production, &ProductionPage::message, this, &Stm32Window::updateActions); // automatic mode on or off
    connect(m_options, &OptionsPage::useWhenProgramming, this, [this](const QString &t) {
        m_program->setOptionBytes(t);
        showTab(0);
        toast(tr("These option bytes are now written after every programming"), int(LogLevel::Info));
    });
    connect(m_production, &ProductionPage::serialUsed, this, &Stm32Window::updateProjectSerial);
    connect(m_production, &ProductionPage::programRequested, this, [this](bool *started) { programNow(true, started); });
    connect(m_tabs, &QTabWidget::currentChanged, this, &Stm32Window::updateActions);

    connect(m_engine, &Engine::started, this, [this](const QString &title) {
        m_action->begin(title + QStringLiteral("…"));
        m_done.clear();
        const bool bar = m_connectDock->isHidden();
        m_progress->setRange(0, 0);
        m_progress->setVisible(bar);
        m_progressText->setText(title);
        m_progressText->setVisible(bar);
        m_cancel->setEnabled(true);
        m_cancel->setVisible(bar);
        m_program->setBusy(true);
        updateActions();
    });
    connect(m_engine, &Engine::logMessage, this, &Stm32Window::log);
    connect(m_engine, &Engine::progress, this, [this](qint64 d, qint64 t, const QString &stage, double speed, double left) {
        if (t <= 0) { m_progress->setRange(0, 0); m_progressText->setText(stage); m_action->setProgress(0, 0, stage); return; }
        m_progress->setRange(0, 1000);
        m_progress->setValue(int(1000 * d / t));
        QString s = QStringLiteral("%1  %2%").arg(stage).arg(100 * d / t);
        if (speed > 0) s += tr("  ·  %1 KB/s").arg(speed / 1024, 0, 'f', speed < 10240 ? 1 : 0);
        if (left >= 1.5) s += tr("  ·  %1 s left").arg(qRound(left));
        m_progressText->setText(s);
        m_action->setProgress(d, t, s);
    });
    connect(m_engine, &Engine::finished, this, [this](bool ok, const QString &title, const QString &err, qint64 ms) {
        m_progress->hide();
        m_progressText->hide();
        m_cancel->hide();
        m_program->setBusy(false);
        const QString time = QStringLiteral("%1 s").arg(ms / 1000.0, 0, 'f', 2);
        const QString m = ok ? tr("%1: done in %2").arg(title, time) : tr("%1: %2").arg(title, err);
        log(int(ok ? LogLevel::Success : LogLevel::Error), m);
        const bool noDevice = !ok && m_engine->state() == Engine::State::Disconnected && err != tr("Cancelled");
        if (noDevice) m_connect->setError(err, true);
        m_action->end(ok, ok ? m_done : noDevice ? tr("No connection to the device. The reason is shown above.") : err);
        // The panel tells the outcome already; the status bar only what is not there.
        if (m_connectDock->isHidden() || (ok && m_done.isEmpty())) toast(m, int(ok ? LogLevel::Success : LogLevel::Error));
        else m_statusMsg->clear();
        updateActions();
    });
    connect(m_engine, &Engine::stateChanged, this, [this] {
        updateActions();
        updateTitle();
        // Changes that were noticed while connected are shown now.
        if (m_listStale && m_engine->state() == Engine::State::Disconnected) rescan();
    });
    connect(m_engine, &Engine::infoChanged, this, &Stm32Window::updateTitle);
    connect(m_engine, &Engine::connectionLost, this, [this] {
        if (m_production->autoMode()) return;
        const QString m = tr("The connection to the device was lost");
        log(int(LogLevel::Warning), m);
        toast(m, int(LogLevel::Warning));
        m_connect->setError(m);
        rescan();
    });

    loadSettings();
    updateActions();
    updateTitle();
    rescan();
    // The device list is read in the background: the window is there at once.
    auto *t = QThread::create([this] {
        Database &db = Database::instance();
        const bool ok = db.isAvailable();
        const auto devices = db.index();
        const QString root = db.root();
        const QStringList ext = db.externalLoaders();
        QMetaObject::invokeMethod(this, [this, ok, devices, root, ext] {
            m_externalLoaders = ext;
            m_connect->setDevices(devices);
            if (ok) log(int(LogLevel::Info), tr("%1 STM32 device types, definitions from %2").arg(devices.size()).arg(QDir::toNativeSeparators(root)));
            else {
                const QString m = tr("The STM32 device files were not found. Install STM32CubeProgrammer or put the \"stm32pack\" folder next to the program.");
                log(int(LogLevel::Error), m);
                m_connect->setError(m);
            }
        });
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

// ------------------------------------------------------------------------------------------------ construction

QAction *Stm32Window::act(const QString &key, const QString &category, const QString &text, const QString &icon, const QKeySequence &shortcut, std::function<void()> fn, const QString &tip) {
    auto *a = new QAction(text, this);
    if (!icon.isEmpty()) { a->setIcon(Icons::get(icon)); m_iconNames.insert(a, icon); }
    a->setShortcut(shortcut);
    a->setProperty("category", category);
    QString t = tip.isEmpty() ? QString(text).remove('&') : tip;
    if (!shortcut.isEmpty()) t += QStringLiteral("  (%1)").arg(shortcut.toString(QKeySequence::NativeText));
    a->setToolTip(t);
    connect(a, &QAction::triggered, this, [fn] { fn(); });
    addAction(a);
    m_allActions << a;
    m_actions.insert(key, a);
    return a;
}

void Stm32Window::buildActions() {
    const QString file = tr("File"), target = tr("Target"), core = tr("Core"), view = tr("View"), help = tr("Help");
    act("new", file, tr("New project"), "new", QKeySequence::New, [this] { newProject(); });
    act("openProject", file, tr("Open project…"), "project", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), [this] { openProjectDialog(); });
    act("saveProject", file, tr("Save project"), "save", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), [this] { saveProjectDialog(false); },
        tr("Save the files, option bytes and all settings, to continue with them another time"));
    act("saveProjectAs", file, tr("Save project as…"), "", {}, [this] { saveProjectDialog(true); });
    act("open", file, tr("Add firmware files…"), "open", QKeySequence::Open, [this] { openFiles(); });
    act("save", file, tr("Save memory as…"), "save", QKeySequence::Save, [this] { showTab(1); m_memory->saveAs(); }, tr("Save what is shown on the memory page"));
    act("quit", file, tr("Exit"), "", QKeySequence::Quit, [this] { emit quitRequested(); });
    act("connect", target, tr("Connect"), "connect", Qt::Key_F9, [this] { m_engine->isConnected() ? m_engine->disconnectTarget() : connectTarget(); }, tr("Connect or disconnect"));
    act("program", target, tr("Program && Verify"), "auto", Qt::Key_F5, [this] { programNow(m_tabs->currentWidget() == m_production); });
    act("verify", target, tr("Compare device with files"), "verify", Qt::Key_F8, [this] { verifyFiles(); });
    act("read", target, tr("Read"), "read", Qt::Key_F6, [this] { m_tabs->currentWidget() == m_options ? m_options->read() : (showTab(1), m_memory->read()); }, tr("Read the shown memory range or option bytes"));
    act("readFlash", target, tr("Read the whole flash"), "read", QKeySequence(Qt::CTRL | Qt::Key_R), [this] { readWholeFlash(); });
    act("eraseUsed", target, tr("Erase the sectors the files use…"), "erase", {}, [this] { eraseUsedSectors(); });
    act("eraseChip", target, tr("Erase the whole chip…"), "erase", {}, [this] { eraseChip(); });
    act("blank", target, tr("Blank check"), "blank", {}, [this] { blankCheck(); });
    act("unprotect", target, tr("Remove read-out protection…"), "unlock", {}, [this] { removeProtection(); });
    act("external", target, tr("External memory…"), "memory", {}, [this] { chooseExternalLoader(); });
    act("auto", target, tr("Automatic mode: program every new board"), "production", QKeySequence(Qt::CTRL | Qt::Key_M), [this] { showTab(5); m_production->setAuto(!m_production->autoMode()); });
    act("rescan", target, tr("Search for probes and ports"), "refresh", {}, [this] { rescan(); });
    act("cancel", target, tr("Cancel"), "stop", Qt::Key_Escape, [this] { m_cancel->setEnabled(false); m_action->cancelling(); m_engine->cancel(); });
    act("halt", core, tr("Halt"), "stop", {}, [this] { m_core->perform(CorePage::Halt); });
    act("run", core, tr("Run"), "auto", {}, [this] { m_core->perform(CorePage::Run); });
    act("step", core, tr("Step"), "goto", Qt::Key_F10, [this] { m_core->perform(CorePage::Step); });
    act("reset", core, tr("Reset and run"), "refresh", QKeySequence(Qt::CTRL | Qt::Key_F5), [this] {
        if (ensureTarget()) m_engine->run(tr("Reset"), [](Target &t, OpContext &ctx) { t.run(ctx); });
    });
    act("resetHalt", core, tr("Reset and halt"), "refresh", {}, [this] { m_core->perform(CorePage::ResetHalt); });
    act("goto", view, tr("Go to address…"), "goto", QKeySequence(Qt::CTRL | Qt::Key_G), [this] { showTab(1); m_memory->focusAddress(); });
    act("find", view, tr("Find bytes…"), "search", QKeySequence::Find, [this] { showTab(1); m_memory->focusFind(); });
    act("undo", view, tr("Undo edit"), "undo", QKeySequence::Undo, [this] { m_memory->view()->undoStack()->undo(); });
    act("redo", view, tr("Redo edit"), "redo", QKeySequence::Redo, [this] { m_memory->view()->undoStack()->redo(); });
    act("palette", view, tr("Command palette…"), "palette", QKeySequence(Qt::CTRL | Qt::Key_K), [this] { m_palette->setActions(m_allActions); m_palette->popup(); });
    act("theme", view, tr("Toggle light / dark theme"), "theme", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), [this] { emit themeToggleRequested(); });
    for (int i = 0; i < m_tabs->count(); ++i)
        act(QStringLiteral("tab%1").arg(i), view, tr("Show page: %1").arg(m_tabs->tabText(i)), "", QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)), [this, i] { showTab(i); });
    for (auto *d : {m_connectDock, m_logDock}) {
        QAction *a = d->toggleViewAction();
        a->setText(d == m_logDock ? tr("Log panel") : tr("Connection panel"));
        a->setProperty("category", view);
        m_actions.insert(d == m_logDock ? "logDock" : "connectDock", a);
        m_allActions << a;
    }
    act("shortcuts", help, tr("Keyboard shortcuts"), "keyboard", Qt::Key_F1, [this] { showShortcuts(this, m_allActions); });
    act("guide", help, tr("User guide (online)"), "help", {}, [] { openGuide(true); });
    act("about", help, tr("About STM32 support"), "info", {}, [this] {
        QMessageBox::about(this, tr("STM32 support"),
            tr("<h3>STM32 programming</h3><p>AST Programmer %1 talks to ST-LINK probes, UART and USB bootloaders with its own drivers.</p>"
               "<p>The device descriptions and flash algorithms are files by STMicroelectronics (licence SLA0048). They may only be used with devices made by or for "
               "STMicroelectronics.</p><p>J-Link needs SEGGER's library; I2C, SPI and CAN need an STLINK-V3 and an installed STM32CubeProgrammer.</p>"
               "<p>Developed by <b>Y. AlMustafa</b>.</p>"
               "<p>Uses Qt %2, © The Qt Company Ltd. and other contributors, under the GNU LGPL version 3. The licence texts are in the folder "
               "<i>licenses</i> next to the program.</p>").arg(QApplication::applicationVersion(), qVersion()));
    });
}

void Stm32Window::buildMenus() {
    auto &A = m_actions;
    auto add = [&](const QString &title, std::initializer_list<const char *> keys) {
        auto *m = menuBar()->addMenu(title);
        for (const char *k : keys) { if (*k) m->addAction(A[k]); else m->addSeparator(); }
        return m;
    };
    auto *file = add(tr("&File"), {"new", "open", "openProject", "", "saveProject", "saveProjectAs", "save", "", "quit"});
    m_recentMenu = new QMenu(tr("Open recent"), file);
    m_recentMenu->setIcon(Icons::get("folder"));
    file->insertMenu(file->actions().at(3), m_recentMenu);
    add(tr("&Target"), {"connect", "rescan", "", "program", "verify", "", "read", "readFlash", "", "eraseUsed", "eraseChip", "blank", "", "unprotect", "external", "", "auto", "", "cancel"});
    add(tr("&Core"), {"halt", "run", "step", "", "reset", "resetHalt"});
    add(tr("&View"), {"palette", "theme", "", "tab0", "tab1", "tab2", "tab3", "tab4", "tab5", "", "goto", "find", "undo", "redo", "", "connectDock", "logDock"});
    add(tr("&Help"), {"guide", "shortcuts", "", "about"});
}

void Stm32Window::buildToolbar() {
    auto &A = m_actions;
    A["open"]->setIconText(tr("Add files"));
    A["verify"]->setIconText(tr("Compare"));
    A["readFlash"]->setIconText(tr("Read all"));
    A["reset"]->setIconText(tr("Reset"));
    auto *tb = addToolBar(tr("Main"));
    tb->setObjectName("stm32Toolbar");
    tb->setMovable(false);
    tb->setIconSize(QSize(18, 18));
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tb->addAction(A["open"]);
    tb->addSeparator();
    tb->addAction(A["readFlash"]);
    tb->addAction(A["verify"]);
    auto *erase = new QToolButton;
    erase->setObjectName("eraseMenu");
    erase->setIcon(Icons::get("erase"));
    erase->setText(tr("Erase"));
    erase->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    erase->setPopupMode(QToolButton::InstantPopup);
    auto *em = new QMenu(erase);
    em->addActions({A["eraseUsed"], A["eraseChip"], A["blank"]});
    erase->setMenu(em);
    tb->addWidget(erase);
    tb->addAction(A["reset"]);
    tb->addSeparator();
    auto *go = new QToolButton;
    go->setDefaultAction(A["program"]);
    go->setObjectName("primaryAction");
    go->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_toolbarGo = tb->addWidget(go);
    m_toolbarGo->setVisible(false);
    auto *space = new QWidget;
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(space);
    auto *search = ui::button("search", tr("Search commands…        Ctrl+K"));
    search->setMinimumWidth(240);
    search->setStyleSheet("text-align:left;");
    connect(search, &QPushButton::clicked, A["palette"], &QAction::trigger);
    tb->addWidget(search);
    tb->addAction(A["theme"]);
    for (auto *b : tb->findChildren<QToolButton *>()) if (b->defaultAction() == A["theme"]) b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    applyTheme();
}

void Stm32Window::buildStatusBar() {
    auto *sb = statusBar();
    sb->setSizeGripEnabled(false);
    m_statusMsg = new QLabel;
    m_statusMsg->setTextFormat(Qt::RichText);
    m_progressText = new QLabel;
    m_progressText->setObjectName("muted");
    m_progress = new QProgressBar;
    m_progress->setFixedSize(220, 8);
    m_progress->setTextVisible(false);
    m_cancel = new QPushButton(tr("Cancel"));
    m_cancel->setObjectName("ghost");
    connect(m_cancel, &QPushButton::clicked, m_actions["cancel"], &QAction::trigger);
    m_device = new QLabel;
    m_device->setObjectName("chip");
    sb->addWidget(m_statusMsg, 1);
    for (QWidget *w : {(QWidget *)m_progressText, (QWidget *)m_progress, (QWidget *)m_cancel, (QWidget *)m_device}) sb->addPermanentWidget(w);
    m_progress->hide();
    m_progressText->hide();
    m_cancel->hide();
}

void Stm32Window::applyTheme() {
    for (auto it = m_iconNames.begin(); it != m_iconNames.end(); ++it) it.key()->setIcon(Icons::get(it.value()));
    m_actions["program"]->setIcon(Icons::get("auto", Theme::colors().accentText));
    if (auto *b = findChild<QToolButton *>("eraseMenu")) b->setIcon(Icons::get("erase"));
    ui::refreshIcons(this);
    m_log->refresh();
    m_program->refreshTheme();
    m_action->refreshTheme();
    for (auto *d : findChildren<Disclosure *>()) d->refreshTheme();
    for (auto *s : findChildren<EmptyState *>()) s->refreshTheme();
    m_connect->refreshState(); // after the icons: its button changes them
}

// ------------------------------------------------------------------------------------------------ state

void Stm32Window::log(int level, const QString &m) { m_log->append(LogLevel(level), m); }

void Stm32Window::toast(const QString &m, int level) {
    const auto &c = Theme::colors();
    const QColor col = level == int(LogLevel::Error) ? c.danger : level == int(LogLevel::Warning) ? c.warning : level == int(LogLevel::Success) ? c.success : c.info;
    const QString html = QStringLiteral("<span style='color:%1'>●</span>&nbsp; %2").arg(col.name(), m.toHtmlEscaped());
    m_statusMsg->setText(html);
    QTimer::singleShot(12000, m_statusMsg, [this, html] { if (m_statusMsg->text() == html) m_statusMsg->clear(); });
}

void Stm32Window::updateActions() {
    const bool idle = !m_engine->busy(), on = m_engine->isConnected();
    const bool files = std::any_of(m_program->files().begin(), m_program->files().end(), [](const FirmwareFile &f) { return f.enabled; });
    for (const char *k : {"connect", "read", "readFlash", "eraseChip", "blank", "rescan", "reset", "external", "auto", "open", "new", "openProject"}) m_actions[k]->setEnabled(idle);
    if (m_recentMenu) m_recentMenu->setEnabled(idle);
    for (const char *k : {"verify", "eraseUsed"}) m_actions[k]->setEnabled(idle && files);
    // What is missing is said where the button is.
    const QString file = m_program->summary();
    const ConnectionInfo *c = m_connect->current();
    QString hint;
    if (file.isEmpty()) hint = tr("Add a firmware file to begin.");
    else if (!c && !on) hint = tr("Plug in an ST-LINK or choose a connection above.");
    else {
        hint = on ? tr("%1  →  %2").arg(file, ui::deviceName(m_engine->info().name)) : tr("%1  →  %2").arg(file, c->name);
        if (c && c->kind == ConnectionInfo::Simulator) hint += tr("\nSimulator: nothing real is programmed.");
    }
    const bool ready = !file.isEmpty() && (c || on) && !m_production->autoMode();
    if (m_production->autoMode()) hint = tr("Automatic mode is on: every new board is programmed by itself.");
    if (auto *b = findChild<QToolButton *>("eraseMenu")) b->setEnabled(idle);
    m_actions["program"]->setEnabled(idle && ready);
    m_action->setReady(ready, hint);
    m_toolbarGo->setVisible(m_connectDock->isHidden());
    m_actions["unprotect"]->setEnabled(idle && on && m_engine->info().rdpLevel == 1);
    for (const char *k : {"halt", "run", "step", "resetHalt"}) m_actions[k]->setEnabled(idle && m_engine->canDebug());
    m_actions["cancel"]->setEnabled(!idle);
    m_actions["connect"]->setText(on ? tr("Disconnect") : tr("Connect"));
}

void Stm32Window::updateTitle() {
    const QString dev = m_engine->isConnected() ? ui::deviceName(m_engine->info().name) : tr("STM32");
    const QString name = !m_project.isEmpty() ? QFileInfo(m_project).completeBaseName() : m_program->files().isEmpty() ? QString() : QFileInfo(m_program->files().first().path).fileName();
    const QString file = name.isEmpty() ? QString() : name + QStringLiteral(" — ");
    setWindowTitle(QStringLiteral("%1%2 — AST Programmer").arg(file, dev));
    m_device->setText(m_engine->isConnected() ? QStringLiteral("%1  ·  %2").arg(dev, m_engine->info().connection) : tr("not connected"));
}

void Stm32Window::showTab(int i) { m_tabs->setCurrentIndex(i); }
bool Stm32Window::selectConnection(const QString &k) { return m_connect->select(k); }
void Stm32Window::setSimulatedDevice(int id) { m_connect->setSimulatedDevice(id); }

void Stm32Window::rescan() {
    if (m_scanning) { m_scanAgain = true; return; }
    m_scanning = true;
    auto *t = QThread::create([this] {
        const auto list = Connections::list();
        QMetaObject::invokeMethod(this, [this, list] {
            m_scanning = false;
            // The panel stays as it is while a device is connected.
            m_listStale = m_engine->state() != Engine::State::Disconnected;
            if (!m_listStale) m_connect->setConnections(list);
            if (m_scanAgain) { m_scanAgain = false; rescan(); }
        });
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

// ------------------------------------------------------------------------------------------------ operations

void Stm32Window::prepareConnection() {
    if (const ConnectionInfo *c = m_connect->current()) m_engine->setConnection(*c, m_connect->settings());
}

bool Stm32Window::ensureTarget() {
    if (m_engine->busy()) return false;
    if (m_engine->isConnected()) return true;
    if (!m_connect->current()) {
        m_connectDock->show();
        const QString m = tr("No connection chosen. Plug in an ST-LINK, or pick another connection on the left.");
        m_connect->setError(m);
        toast(m, int(LogLevel::Warning));
        return false;
    }
    prepareConnection();
    return true;
}

void Stm32Window::connectTarget() { if (!m_engine->isConnected() && ensureTarget()) m_engine->connectTarget(); }

void Stm32Window::programNow(bool production, bool *started) {
    if (started) *started = false;
    if (!ensureTarget()) return;
    ProgramJob job;
    try {
        job = m_program->job();
        if (production) m_production->prepare(job);
        if (job.image.isEmpty() && job.optionBytes.isEmpty()) throw LinkError(tr("Add a firmware file first"));
    } catch (const std::exception &e) {
        const QString m = QString::fromUtf8(e.what());
        m_action->showProblem(m);
        log(int(LogLevel::Error), m);
        if (m_connectDock->isHidden()) toast(m, int(LogLevel::Error));
        return;
    }
    // Permanent settings are confirmed once per automatic run at least; never silently.
    if (const QStringList p = job.irreversible(); !p.isEmpty()) {
        QStringList lines;
        for (auto it = job.optionBytes.begin(); it != job.optionBytes.end(); ++it) lines << QStringLiteral("%1 = 0x%2").arg(it.key()).arg(it.value(), 0, 16);
        if (!OptionsPage::confirm(this, lines, p)) return;
    }
    auto res = std::make_shared<ProgramResult>();
    const bool ran = m_engine->run(tr("Program"), [job, res](Target &t, OpContext &ctx) { *res = job.execute(t, ctx); }, [this, res, production](bool ok) {
        const QString err = m_engine->lastError();
        if (ok) {
            QString s;
            if (res->sectors && res->skipped == res->sectors) s = tr("Already up to date: all %1 sectors were unchanged (%2 s)").arg(res->sectors).arg(res->ms / 1000.0, 0, 'f', 2);
            else {
                s = tr("Done in %1 s: %2 written").arg(res->ms / 1000.0, 0, 'f', 2).arg(ui::size(res->written));
                if (res->skipped) s += tr(", %1 of %2 sectors unchanged").arg(res->skipped).arg(res->sectors);
            }
            m_done = s;
        }
        if (production) m_production->jobFinished(ok, err, res->ms);
        else if (!ok && m_engine->stoppedByProtection() && m_engine->info().rdpLevel == 1) QTimer::singleShot(0, this, &Stm32Window::removeProtection);
    });
    if (started) *started = ran;
}

void Stm32Window::removeProtection() {
    if (!m_engine->isConnected() || m_engine->busy()) return;
    if (QMessageBox::warning(this, tr("Remove read-out protection"),
                             tr("The %1 is read-out protected. Removing the protection erases its whole flash.\n\nErase the flash and remove the protection?").arg(m_engine->info().name),
                             QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    m_engine->run(tr("Remove read-out protection"), [](Target &t, OpContext &ctx) { t.removeProtection(ctx); });
}

void Stm32Window::eraseChip() {
    if (!ensureTarget()) return;
    if (QMessageBox::warning(this, tr("Erase the whole chip"), tr("Everything in the flash of the device is deleted. Continue?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    m_engine->run(tr("Erase chip"), [](Target &t, OpContext &ctx) { t.eraseChip(ctx); });
}

static QVector<Sector> usedSectors(const Target &t, const Image &img) {
    QVector<Sector> out;
    for (const Region &r : t.regions()) {
        if (r.kind != RegionKind::Flash && r.kind != RegionKind::External) continue;
        for (const Sector &s : r.sectors)
            if (std::any_of(img.begin(), img.end(), [&](const Segment &g) { return g.addr < s.end() && quint64(g.addr) + quint64(g.bytes.size()) > s.addr; })) out << s;
    }
    return out;
}

void Stm32Window::eraseUsedSectors() {
    Image img;
    for (const FirmwareFile &f : m_program->files()) if (f.enabled) img += f.image;
    if (img.isEmpty() || !ensureTarget()) return;
    if (QMessageBox::warning(this, tr("Erase sectors"), tr("The flash sectors that your files use are erased. Continue?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    m_engine->run(tr("Erase sectors"), [img](Target &t, OpContext &ctx) {
        const auto s = usedSectors(t, img);
        if (s.isEmpty()) throw LinkError(tr("The files use no sector of this device"));
        t.eraseSectors(s, ctx);
        ctx.log(LogLevel::Success, tr("%1 sectors erased").arg(s.size()));
    });
}

void Stm32Window::blankCheck() {
    if (!ensureTarget()) return;
    m_engine->run(tr("Blank check"), Engine::keepRunning([](Target &t, OpContext &ctx) {
        for (const Region &r : t.regions()) {
            if (r.kind != RegionKind::Flash || r.sectors.isEmpty()) continue;
            const auto used = t.notBlank(r.sectors, ctx);
            if (used.isEmpty()) ctx.log(LogLevel::Success, tr("%1 is blank").arg(r.name));
            else ctx.log(LogLevel::Warning, tr("%1: %2 of %3 sectors are not blank, the first one at %4").arg(r.name).arg(used.size()).arg(r.sectors.size()).arg(ui::hex(used.first().addr)));
        }
    }));
}

void Stm32Window::verifyFiles() {
    if (!ensureTarget()) return;
    ProgramJob job;
    try { job = m_program->job(); } catch (const std::exception &e) { toast(QString::fromUtf8(e.what()), int(LogLevel::Error)); return; }
    if (job.image.isEmpty()) return;
    m_engine->run(tr("Compare"), Engine::keepRunning([img = job.image](Target &t, OpContext &ctx) {
        const auto d = t.verify(img, ctx);
        if (!d.isEmpty()) throw LinkError(tr("The device differs from the files, first at %1").arg(ui::hex(d.first())));
        ctx.log(LogLevel::Success, tr("The device holds exactly this firmware"));
    }), [this](bool ok) { if (ok) m_done = tr("The device holds exactly this firmware"); });
}

void Stm32Window::readWholeFlash() {
    if (!ensureTarget()) return;
    auto go = [this] {
        for (const Region &r : m_engine->regions()) {
            if (r.kind != RegionKind::Flash) continue;
            showTab(1);
            m_memory->readRange(r.addr, r.size);
            return;
        }
    };
    if (m_engine->isConnected()) go();
    else m_engine->connectTarget([this, go](bool ok) { if (ok) QTimer::singleShot(0, this, go); });
}

void Stm32Window::openFiles() {
    const QStringList l = QFileDialog::getOpenFileNames(this, tr("Add firmware files"), m_lastDir, tr(kFilter));
    for (const QString &p : l) openPath(p);
}

void Stm32Window::openPath(const QString &path) {
    if (path.endsWith(".astp", Qt::CaseInsensitive)) { openProject(path); return; }
    m_lastDir = QFileInfo(path).absolutePath();
    if (m_persist) QSettings().setValue("stm32/lastDir", m_lastDir);
    m_program->addFile(path);
}

// ------------------------------------------------------------------------------------------------ projects

void Stm32Window::openProjectDialog() {
    const QString p = QFileDialog::getOpenFileName(this, tr("Open project"), m_lastDir, tr(kProjectFilter));
    if (!p.isEmpty()) openPath(p);
}

void Stm32Window::openProject(const QString &path) {
    const auto problem = [this](const QString &m) { log(int(LogLevel::Error), m); toast(m, int(LogLevel::Error)); };
    if (m_engine->busy()) { problem(tr("Wait for the running operation before you open a project")); return; }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { problem(tr("%1: %2").arg(QDir::toNativeSeparators(path), f.errorString())); return; }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const QString format = o["format"].toString();
    if (format == "ast-programmer-project") { emit stm8ProjectOpened(path); return; }
    if (format != kProjectFormat) { problem(tr("%1 is not an AST Programmer project").arg(QFileInfo(path).fileName())); return; }
    applyProject(o, path);
    addRecent(path);
    const QString m = tr("Project loaded: %1").arg(QDir::toNativeSeparators(path));
    log(int(LogLevel::Success), m);
    // A file that is missing is more important than the good news.
    for (const FirmwareFile &x : m_program->files())
        if (!x.error.isEmpty()) { toast(tr("%1: %2").arg(QFileInfo(x.path).fileName(), x.error), int(LogLevel::Error)); return; }
    toast(m, int(LogLevel::Success));
}

void Stm32Window::newProject() {
    if (m_engine->busy()) return;
    applyProject({}, {});
    log(int(LogLevel::Info), tr("New project"));
}

void Stm32Window::applyProject(const QJsonObject &o, const QString &path) {
    m_production->setAuto(false); // never start with other files than before
    m_project = path;
    m_connect->fromJson(o["connection"].toObject());
    m_program->fromJson(o["program"].toObject());
    m_production->fromJson(o["serial"].toObject());
    m_action->clearResult();
    showTab(0);
    updateTitle();
    updateActions();
}

void Stm32Window::saveProjectDialog(bool saveAs) {
    QString p = m_project;
    if (p.isEmpty() || saveAs) {
        const QString name = !p.isEmpty() ? QFileInfo(p).fileName() : m_program->files().isEmpty() ? tr("STM32") + ".astp" : QFileInfo(m_program->files().first().path).completeBaseName() + ".astp";
        p = QFileDialog::getSaveFileName(this, tr("Save project"), QDir(m_lastDir).filePath(name), tr(kProjectFilter));
        if (p.isEmpty()) return;
    }
    saveProject(p);
}

bool Stm32Window::saveProject(const QString &path) {
    const QJsonObject o{{"format", kProjectFormat}, {"version", 1}, {"connection", m_connect->toJson()}, {"program", m_program->toJson()}, {"serial", m_production->toJson()}};
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit()) {
        QMessageBox::warning(this, tr("Save failed"), tr("%1: %2").arg(QDir::toNativeSeparators(path), f.errorString()));
        return false;
    }
    m_project = path;
    addRecent(path);
    updateTitle();
    log(int(LogLevel::Success), tr("Project saved: %1").arg(QDir::toNativeSeparators(path)));
    toast(tr("Project saved"), int(LogLevel::Success));
    return true;
}

void Stm32Window::updateProjectSerial() {
    // Only the number: other changes are saved when the user says so. Without this, opening the project
    // again would give the same numbers a second time.
    if (m_project.isEmpty()) return;
    QFile in(m_project);
    QJsonObject o = in.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(in.readAll()).object() : QJsonObject();
    in.close();
    QJsonObject s = o["serial"].toObject();
    if (o["format"].toString() != kProjectFormat || !s["enabled"].toBool()) return;
    s["next"] = m_production->toJson()["next"];
    o["serial"] = s;
    QSaveFile f(m_project);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit())
        log(int(LogLevel::Warning), tr("The next serial number could not be saved in the project: %1").arg(f.errorString()));
}

void Stm32Window::addRecent(const QString &path) {
    m_recent.removeAll(path);
    m_recent.prepend(path);
    while (m_recent.size() > 10) m_recent.removeLast();
    m_lastDir = QFileInfo(path).absolutePath();
    if (m_persist) { QSettings s; s.setValue("stm32/recentProjects", m_recent); s.setValue("stm32/lastDir", m_lastDir); }
    rebuildRecentMenu();
}

void Stm32Window::rebuildRecentMenu() {
    m_recentMenu->clear();
    for (const QString &p : std::as_const(m_recent)) {
        auto *a = m_recentMenu->addAction(QFileInfo(p).fileName());
        a->setToolTip(QDir::toNativeSeparators(p));
        connect(a, &QAction::triggered, this, [this, p] { openPath(p); });
    }
    if (m_recent.isEmpty()) m_recentMenu->addAction(tr("(empty)"))->setEnabled(false);
}

void Stm32Window::chooseExternalLoader() {
    QDialog d(this);
    d.setWindowTitle(tr("External memory"));
    d.resize(620, 520);
    auto *l = new QVBoxLayout(&d);
    l->addWidget(ui::muted(tr("Choose the loader that fits the board: device, flash chip and pins. It is used from the next connection on; the memory then appears on the memory page and in the file list addresses.")));
    auto *f = new QLineEdit;
    f->setPlaceholderText(tr("Filter: H743, W25Q, DISCO…"));
    l->addWidget(f);
    auto *list = new QListWidget;
    for (const QString &p : std::as_const(m_externalLoaders)) {
        auto *it = new QListWidgetItem(QFileInfo(p).completeBaseName(), list);
        it->setData(Qt::UserRole, p);
        if (p == m_program->externalLoader()) list->setCurrentItem(it);
    }
    l->addWidget(list, 1);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *browse = b->addButton(tr("Other file…"), QDialogButtonBox::ActionRole);
    l->addWidget(b);
    connect(f, &QLineEdit::textChanged, &d, [list](const QString &t) {
        const QStringList w = t.split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setHidden(!std::all_of(w.begin(), w.end(), [&](const QString &x) { return list->item(i)->text().contains(x, Qt::CaseInsensitive); }));
    });
    QString chosen;
    connect(b, &QDialogButtonBox::accepted, &d, [&] { if (auto *i = list->currentItem()) { chosen = i->data(Qt::UserRole).toString(); d.accept(); } });
    connect(list, &QListWidget::itemDoubleClicked, &d, [&](QListWidgetItem *i) { chosen = i->data(Qt::UserRole).toString(); d.accept(); });
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(browse, &QPushButton::clicked, &d, [&] {
        const QString p = QFileDialog::getOpenFileName(&d, tr("External loader"), m_lastDir, tr("Loaders (*.stldr);;All files (*)"));
        if (!p.isEmpty()) { chosen = p; d.accept(); }
    });
    if (d.exec() == QDialog::Accepted && !chosen.isEmpty()) m_program->setExternalLoader(chosen);
}

// ------------------------------------------------------------------------------------------------ settings, events

void Stm32Window::loadSettings() {
    QSettings s;
    m_lastDir = s.value("stm32/lastDir").toString();
    m_connect->loadSettings();
    m_program->loadSettings();
    m_production->loadSettings();
    m_recent = s.value("stm32/recentProjects").toStringList();
    rebuildRecentMenu();
    // Version 2: the main button moved into the left panel, which must not stay hidden from before.
    restoreState(s.value("stm32/windowState").toByteArray(), 2);
}

void Stm32Window::saveSettings() {
    if (!m_persist) return;
    m_connect->saveSettings();
    m_program->saveSettings();
    m_production->saveSettings();
    QSettings().setValue("stm32/windowState", saveState(2));
}

void Stm32Window::closeEvent(QCloseEvent *e) {
    if (m_engine->busy()) {
        if (QMessageBox::question(this, tr("Operation running"), tr("An operation on the STM32 is still running. Cancel it and exit?")) != QMessageBox::Yes) { e->ignore(); return; }
        m_engine->cancel();
    }
    m_production->setAuto(false);
    saveSettings();
    m_engine->shutdown(4000);
    e->accept();
}

void Stm32Window::dragEnterEvent(QDragEnterEvent *e) {
    if (!e->mimeData()->hasUrls()) return;
    e->acceptProposedAction();
    m_program->setDropHighlight(true);
}

void Stm32Window::dragLeaveEvent(QDragLeaveEvent *) { m_program->setDropHighlight(false); }

void Stm32Window::dropEvent(QDropEvent *e) {
    m_program->setDropHighlight(false);
    for (const QUrl &u : e->mimeData()->urls()) if (u.isLocalFile()) openPath(u.toLocalFile());
    showTab(0);
}

void Stm32Window::runDemo(std::function<void()> then) {
    QByteArray fw(300 * 1024 + 712, 0);
    QRandomGenerator rng(0x32);
    for (char &c : fw) c = char(rng.bounded(256));
    fw.replace(0, 8, QByteArray::fromHex("0000022001020008")); // stack pointer and reset vector
    const QString dir = QDir::tempPath() + "/ast-demo";
    QDir().mkpath(dir);
    const QString p = dir + "/motor-control.hex";
    QFile f(p);
    if (f.open(QIODevice::WriteOnly)) { f.write(HexFile::writeIntelHex({{0x08000000, fw}})); f.close(); }
    m_program->addFile(p);
    m_connect->select("sim");
    m_connect->setSimulatedDevice(0x413);
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_engine, &Engine::finished, this, [this, conn, then] { disconnect(*conn); if (then) then(); });
    programNow();
}

} // namespace ast
