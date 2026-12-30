#include "MainWindow.h"
#include "CommandPalette.h"
#include "HexView.h"
#include "Icons.h"
#include "LogView.h"
#include "MemoryPage.h"
#include "OptionBytesView.h"
#include "ProductionPanel.h"
#include "TargetPanel.h"
#include "Theme.h"
#include "Ui.h"
#include "Widgets.h"
#include "hw/Stm8Target.h"
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMenu>
#include <QVBoxLayout>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QCheckBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QPointer>
#include <QThread>
#include <QToolBar>
#include <QToolButton>
#include <QRandomGenerator>
#include <array>

namespace ast {

static const char *kFileFilter = "Firmware images (*.hex *.ihx *.s19 *.s28 *.s37 *.srec *.mot *.bin *.elf *.out);;"
                                 "Intel HEX (*.hex *.ihx);;Motorola S-record (*.s19 *.s28 *.s37 *.srec *.mot);;"
                                 "Binary (*.bin);;All files (*)";

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowIcon(Icons::appIcon());
    setAcceptDrops(true);
    setDockNestingEnabled(true);
    setDocumentMode(true);
    m_dark = Theme::isDark();

    // central tabs
    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(false);
    m_pages[0] = new MemoryPage(&m_session, AreaKind::Program);
    m_pages[1] = new MemoryPage(&m_session, AreaKind::Data);
    m_options = new OptionBytesView(&m_session);
    m_tabs->addTab(m_pages[0], Devices::areaName(AreaKind::Program));
    m_tabs->addTab(m_pages[1], Devices::areaName(AreaKind::Data));
    m_tabs->addTab(m_options, Devices::areaName(AreaKind::Option));
    auto *centralWrap = new QWidget;
    auto *cl = new QVBoxLayout(centralWrap);
    cl->setContentsMargins(4, 0, 4, 0);
    cl->addWidget(m_tabs);
    setCentralWidget(centralWrap);

    m_palette = new CommandPalette(this);

    buildDocks();
    buildActions();
    buildMenus();
    buildToolbar();
    buildStatusBar();

    for (auto *page : m_pages) {
        connect(page, &MemoryPage::loadRequested, this, [this](AreaKind k) { openFileDialog(int(k)); });
        connect(page, &MemoryPage::openRequested, this, [this] { openFileDialog(-1); });
        connect(page, &MemoryPage::saveRequested, this, &MainWindow::saveAreaDialog);
        connect(page, &MemoryPage::readRequested, this, [this](AreaKind k) { readAreas({k}); });
        connect(page, &MemoryPage::programRequested, this, [this](AreaKind k) { programAreas({k}, false); });
        connect(page, &MemoryPage::verifyRequested, this, [this](AreaKind k) { verifyAreas({k}); });
        connect(page, &MemoryPage::status, this, [this](const QString &m) { toast(m, LogLevel::Warning); });
        connect(page->view(), &HexView::cursorMoved, this, [this](uint32_t a, int v) {
            m_cursorInfo->setText(QStringLiteral("<span style='font-family:Consolas'>0x%1</span> = <b style='font-family:Consolas'>0x%2</b> (%3)")
                                      .arg(a, 6, 16, QChar('0')).arg(v, 2, 16, QChar('0')).arg(v));
        });
        connect(page->view(), &HexView::selectionChanged, this, [this](uint32_t, int len) {
            if (len > 1) m_cursorInfo->setText(m_cursorInfo->text() + tr("  ·  %1 bytes selected").arg(len));
        });
        connect(page->view()->undoStack(), &QUndoStack::indexChanged, this, &MainWindow::updateActions);
    }
    connect(m_options, &OptionBytesView::readRequested, this, [this] { readAreas({AreaKind::Option}); });
    connect(m_options, &OptionBytesView::programRequested, this, [this] { programAreas({AreaKind::Option}, false); });
    connect(m_options, &OptionBytesView::verifyRequested, this, [this] { verifyAreas({AreaKind::Option}); });
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::updateActions);

    connect(&m_session, &Session::deviceChanged, this, [this] {
        for (auto *p : m_pages) p->refresh();
        m_options->rebuild();
        m_target->refreshDevice();
        m_target->refreshSequence();
        m_production->refreshSerial();
        updateTitle();
        log(LogLevel::Info, tr("Target device: %1 (%2)").arg(m_session.device().name, m_session.device().line));
    });
    connect(&m_session, &Session::areaChanged, this, [this](AreaKind k) {
        if (k == AreaKind::Option) m_options->refreshValues();
        else m_pages[int(k)]->refresh();
        updateTitle();
        updateActions();
    });
    connect(&m_session, &Session::probesChanged, this, [this] { m_target->refreshProbes(); updateTitle(); updateActions(); });

    connect(m_target, &TargetPanel::refreshProbesRequested, this, [this] {
        m_session.refreshProbes();
        int n = 0;
        for (const auto &p : m_session.probes()) n += p.kind == ProbeInfo::StLink;
        log(n ? LogLevel::Success : LogLevel::Warning, n ? tr("Found %1 ST-LINK probe(s)").arg(n) : tr("No ST-LINK probe found on USB"));
    });
    connect(m_target, &TargetPanel::testConnectionRequested, this, &MainWindow::testConnection);
    connect(m_target, &TargetPanel::unprotectRequested, this, &MainWindow::removeProtection);
    connect(m_target, &TargetPanel::sequenceChanged, this, [this] { m_action->clearResult(); updateActions(); });
    connect(m_action, &ActionPanel::triggered, m_actions["auto"], &QAction::trigger);
    connect(m_action, &ActionPanel::cancelRequested, m_actions["cancel"], &QAction::trigger);
    connect(m_action, &ActionPanel::detailsRequested, this, [this] { m_logDock->show(); m_logDock->raise(); });
    // Without the panel the toolbar has the main button, and the status bar shows the progress.
    connect(m_targetDock, &QDockWidget::visibilityChanged, this, [this] { updateActions(); });
    connect(m_production, &ProductionPanel::runRequested, this, [this] {
        m_productionRun = true;
        programAreas(selectedAreas(), true);
    });
    connect(m_production, &ProductionPanel::autoModeToggled, this, &MainWindow::setAutoMode);
    m_autoTimer = new QTimer(this);
    m_autoTimer->setInterval(250);
    connect(m_autoTimer, &QTimer::timeout, this, &MainWindow::autoPoll);

    // job feedback
    connect(&m_jobs, &JobRunner::started, this, [this](const QString &title) {
        m_action->begin(title + QStringLiteral("…"));
        const bool bar = m_targetDock->isHidden();
        m_progress->setRange(0, 0);
        m_progress->setVisible(bar);
        m_progressLabel->setText(title);
        m_progressLabel->setVisible(bar);
        m_cancel->setVisible(bar);
        m_target->setBusy(true);
        m_production->setBusy(true);
        updateActions();
    });
    connect(&m_jobs, &JobRunner::logMessage, this, [this](int lvl, const QString &m) { log(LogLevel(lvl), m); });
    connect(&m_jobs, &JobRunner::progress, this, [this](qint64 d, qint64 t, const QString &stage) {
        m_progress->setRange(0, 1000);
        m_progress->setValue(t > 0 ? int(1000 * d / t) : 0);
        const QString text = t > 0 ? QStringLiteral("%1  %2%").arg(stage).arg(100 * d / t) : stage + QStringLiteral("…");
        m_progressLabel->setText(text);
        m_action->setProgress(d, t, text);
    });
    connect(&m_jobs, &JobRunner::finished, this, [this](bool ok, const QString &title, const QString &err, qint64 ms) {
        m_progress->hide();
        m_progressLabel->hide();
        m_cancel->hide();
        m_target->setBusy(false);
        m_production->setBusy(false);
        if (!ok && m_jobs.stoppedByProtection()) {
            // Not a failure: the device is protected and the user was asked whether to unlock it.
            log(LogLevel::Warning, tr("%1 stopped: device is read-out protected — nothing was written").arg(title));
            m_action->end(false, tr("The device is read-out protected. Nothing was written."));
            updateActions();
            // The unlock question may have started the same job again; if not, this chip is done.
            QTimer::singleShot(0, this, [this] { if (!m_jobs.busy()) autoJobFinished(false); });
            return;
        }
        autoJobFinished(ok);
        if (ok) log(LogLevel::Success, tr("%1 completed in %2 s").arg(title).arg(ms / 1000.0, 0, 'f', 2));
        else log(LogLevel::Error, tr("%1 failed: %2").arg(title, err));
        const QString done = tr("%1: done in %2 s").arg(title).arg(ms / 1000.0, 0, 'f', 2);
        m_action->end(ok, ok ? done : err);
        // The panel tells the outcome already.
        if (m_targetDock->isHidden()) toast(ok ? done : tr("%1: %2").arg(title, err), ok ? LogLevel::Success : LogLevel::Error);
        updateActions();
    });

    loadSettings();
    m_session.refreshProbes();
    m_target->refreshProbes();
    refreshAll();
    log(LogLevel::Info, tr("Ready"));
}

MainWindow::~MainWindow() = default;

// =============================================================================================
// auto mode
// =============================================================================================
void MainWindow::selectProbe(const QString &id) {
    m_session.setProbe(id);
    m_target->refreshProbes();
}

void MainWindow::setAutoMode(bool on) {
    if (on == (m_autoState != AutoState::Off)) {
        m_production->setAutoMode(on);
        return;
    }
    if (on) {
        const ProbeInfo *p = m_session.probe();
        if (!p) {
            m_production->setAutoMode(false);
            QMessageBox::information(this, tr("No probe"), tr("Select an ST-LINK probe (or the simulator) in the Target panel."));
            return;
        }
        bool any = false;
        for (auto k : selectedAreas()) any |= k == AreaKind::Option || m_session.area(k).anyDefined();
        if (!any) {
            m_production->setAutoMode(false);
            toast(tr("Load a firmware file and tick the areas to program before starting the automatic mode"), LogLevel::Warning);
            return;
        }
        m_prodDock->show();
        m_prodDock->raise();
        m_autoState = AutoState::Armed;
        m_autoHits = m_autoMisses = 0;
        m_autoSim = p->kind == ProbeInfo::Simulator;
        m_production->setAutoMode(true);
        m_production->setAutoStatus(m_autoSim ? tr("SIMULATOR selected — no real chip will be programmed.\nWaiting for a virtual chip…")
                                              : tr("Waiting for a chip…\nTouch the pins to the next chip."),
                                    m_autoSim ? 2 : 3);
        if (m_autoSim)
            log(LogLevel::Warning, tr("Automatic mode uses the SIMULATOR — select the ST-LINK in the Target panel to program real chips"));
        log(LogLevel::Info, tr("Automatic mode on: every chip that is connected gets programmed once (%1 via %2)")
                                .arg(m_session.device().name, p->name));
        m_autoTimer->start();
    } else {
        m_autoTimer->stop();
        m_autoState = AutoState::Off;
        m_production->setAutoMode(false);
        log(LogLevel::Info, tr("Automatic mode off"));
    }
    updateActions();
}

void MainWindow::autoPoll() {
    if (m_autoState == AutoState::Off || m_autoState == AutoState::Programming) return;
    if (m_autoPolling || m_jobs.busy()) return;
    const ProbeInfo *p = m_session.probe();
    if (!p) return;
    m_autoPolling = true;
    const ProbeInfo probe = *p;
    const Device dev = m_session.device();
    QPointer<MainWindow> self(this);
    QThread *t = QThread::create([self, probe, dev] {
        bool present = false;
        QString err;
        try {
            auto link = Probes::open(probe, dev);
            present = link->detectTarget();
        } catch (const std::exception &e) {
            err = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(qApp, [self, present, err] {
            if (self) self->autoOnPoll(present, err);
        }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void MainWindow::autoOnPoll(bool present, const QString &probeError) {
    m_autoPolling = false;
    if (m_autoState == AutoState::Off || m_autoState == AutoState::Programming) return;
    if (!probeError.isEmpty()) {
        m_production->setAutoStatus(tr("Probe problem — %1").arg(probeError), 2);
        m_autoHits = 0;
        return;
    }
    switch (m_autoState) {
    case AutoState::Armed:
    case AutoState::Confirming:
        if (!present) {
            if (m_autoState == AutoState::Confirming)
                m_production->setAutoStatus(tr("Waiting for a chip…\nTouch the pins to the next chip."), 3);
            m_autoState = AutoState::Armed;
            m_autoHits = 0;
            return;
        }
        // Two answers in a row: the pins have settled on the chip.
        if (++m_autoHits < 2) {
            m_autoState = AutoState::Confirming;
            return;
        }
        m_autoState = AutoState::Programming;
        m_production->setAutoStatus(tr("Chip detected — programming…\nKeep the pins on the chip."), 3);
        log(LogLevel::Info, tr("Automatic mode: chip detected"));
        m_productionRun = true;
        programAreas(selectedAreas(), true);
        if (!m_jobs.busy()) {
            // nothing could start (nothing to program, or a question was cancelled)
            m_productionRun = false;
            setAutoMode(false);
        }
        return;
    case AutoState::WaitRemoval:
        if (present) {
            m_autoMisses = 0;
            return;
        }
        // Several misses in a row: the chip is really gone (not just a bouncing contact).
        if (++m_autoMisses < 3) return;
        m_autoState = AutoState::Armed;
        m_autoHits = 0;
        log(LogLevel::Info, tr("Automatic mode: chip removed — ready for the next one"));
        m_production->setAutoStatus(m_autoSim ? tr("SIMULATOR — waiting for the next virtual chip") : tr("Ready — touch the pins to the next chip."),
                                    m_autoSim ? 2 : 3);
        return;
    default:
        return;
    }
}

void MainWindow::autoJobFinished(bool ok) {
    if (m_autoState != AutoState::Programming) return;
    m_autoState = AutoState::WaitRemoval;
    m_autoMisses = 0;
    if (ok) {
        m_production->setAutoStatus(m_autoSim ? tr("✓ PASS (SIMULATOR, not a real chip)") : tr("✓ PASS — remove the chip"), m_autoSim ? 2 : 1);
    } else {
        QApplication::beep();
        m_production->setAutoStatus(tr("✗ FAIL — remove the chip (see log)"), 2);
    }
}

// =============================================================================================
// UI construction
// =============================================================================================
QAction *MainWindow::act(const QString &cat, const QString &text, const QString &icon, const QKeySequence &key,
                         const std::function<void()> &fn, const QString &tip) {
    auto *a = new QAction(text, this);
    if (!icon.isEmpty()) {
        a->setIcon(Icons::get(icon));
        m_iconNames.insert(a, icon);
    }
    if (!key.isEmpty()) a->setShortcut(key);
    a->setShortcutContext(Qt::WindowShortcut);
    a->setToolTip(tip.isEmpty() ? text : tip);
    if (!key.isEmpty()) a->setToolTip(a->toolTip() + QStringLiteral("  (%1)").arg(key.toString(QKeySequence::NativeText)));
    a->setProperty("category", cat);
    connect(a, &QAction::triggered, this, fn);
    addAction(a);
    m_allActions << a;
    return a;
}

void MainWindow::buildActions() {
    auto &A = m_actions;
    // File
    A["new"] = act(tr("File"), tr("New project"), "new", QKeySequence::New, [this] { newProject(); });
    A["open"] = act(tr("File"), tr("Open firmware…"), "open", QKeySequence::Open, [this] { openFileDialog(-1); },
                    tr("Open a HEX/S19/BIN file; data is placed into Flash, EEPROM and option bytes by address"));
    A["openProject"] = act(tr("File"), tr("Open project…"), "project", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), [this] { openProjectDialog(); });
    A["saveProject"] = act(tr("File"), tr("Save project"), "save", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), [this] { saveProject(false); });
    A["saveProjectAs"] = act(tr("File"), tr("Save project as…"), "", {}, [this] { saveProject(true); });
    A["saveArea"] = act(tr("File"), tr("Save current memory as…"), "export", QKeySequence::Save, [this] {
        if (currentArea() == AreaKind::Option) saveAreaDialog(AreaKind::Option);
        else saveAreaDialog(currentArea());
    });
    A["quit"] = act(tr("File"), tr("Exit"), "", QKeySequence::Quit, [this] { window()->close(); });
    // Edit
    A["undo"] = act(tr("Edit"), tr("Undo"), "undo", QKeySequence::Undo, [this] { if (auto *h = currentHex()) h->undoStack()->undo(); });
    A["redo"] = act(tr("Edit"), tr("Redo"), "redo", QKeySequence::Redo, [this] { if (auto *h = currentHex()) h->undoStack()->redo(); });
    A["copy"] = act(tr("Edit"), tr("Copy as hex"), "copy", {}, [this] { if (auto *h = currentHex()) h->copySelection(false); });
    A["copyC"] = act(tr("Edit"), tr("Copy as C array"), "copy", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), [this] { if (auto *h = currentHex()) h->copySelection(true); });
    A["paste"] = act(tr("Edit"), tr("Paste"), "", {}, [this] { if (auto *h = currentHex()) h->paste(); });
    A["selectAll"] = act(tr("Edit"), tr("Select all"), "selectall", {}, [this] { if (auto *h = currentHex()) h->selectAll(); });
    A["fill"] = act(tr("Edit"), tr("Fill selection…"), "fill", QKeySequence(Qt::CTRL | Qt::Key_L), [this] {
        if (currentArea() != AreaKind::Option) m_pages[int(currentArea())]->fillDialog();
    });
    A["goto"] = act(tr("Edit"), tr("Go to address…"), "goto", QKeySequence(Qt::CTRL | Qt::Key_G), [this] {
        if (currentArea() != AreaKind::Option) m_pages[int(currentArea())]->focusGoto();
    });
    A["find"] = act(tr("Edit"), tr("Find bytes…"), "search", QKeySequence::Find, [this] {
        if (currentArea() != AreaKind::Option) m_pages[int(currentArea())]->focusFind();
    });
    // Target
    A["auto"] = act(tr("Target"), tr("Program && Verify"), "auto", QKeySequence(Qt::Key_F5), [this] { programAreas(selectedAreas(), true); },
                    tr("Run the full program sequence on the areas ticked in the sidebar"));
    A["readAll"] = act(tr("Target"), tr("Read all areas"), "read", QKeySequence(Qt::CTRL | Qt::Key_R),
                       [this] { readAreas({AreaKind::Program, AreaKind::Data, AreaKind::Option}); });
    A["readCurrent"] = act(tr("Target"), tr("Read current area"), "read", QKeySequence(Qt::Key_F6), [this] { readAreas({currentArea()}); });
    A["program"] = act(tr("Target"), tr("Program current area"), "program", QKeySequence(Qt::Key_F7), [this] { programAreas({currentArea()}, false); });
    A["verify"] = act(tr("Target"), tr("Verify selected areas"), "verify", QKeySequence(Qt::Key_F8), [this] { verifyAreas(selectedAreas()); });
    A["erase"] = act(tr("Target"), tr("Erase selected areas…"), "erase", {}, [this] { eraseAreas(selectedAreas()); });
    A["blank"] = act(tr("Target"), tr("Blank check"), "blank", {}, [this] { blankCheckAreas(selectedAreas()); });
    A["test"] = act(tr("Target"), tr("Test connection"), "plug", QKeySequence(Qt::Key_F9), [this] { testConnection(); });
    A["unprotect"] = act(tr("Target"), tr("Remove read-out protection…"), "unlock", {}, [this] { removeProtection(); });
    A["autoMode"] = act(tr("Target"), tr("Automatic mode: program every new chip"), "auto", QKeySequence(Qt::CTRL | Qt::Key_M),
                        [this] { setAutoMode(m_autoState == AutoState::Off); },
                        tr("Program every chip automatically as soon as it is connected"));
    A["probes"] = act(tr("Target"), tr("Rescan probes"), "refresh", {}, [this] { emit m_target->refreshProbesRequested(); });
    A["cancel"] = act(tr("Target"), tr("Cancel operation"), "stop", QKeySequence(Qt::Key_Escape), [this] { m_jobs.cancel(); });
    // View
    A["palette"] = act(tr("View"), tr("Command palette…"), "palette", QKeySequence(Qt::CTRL | Qt::Key_K), [this] {
        m_palette->setActions(m_allActions);
        m_palette->popup();
    });
    auto *pal2 = new QAction(this);
    pal2->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P));
    connect(pal2, &QAction::triggered, A["palette"], &QAction::trigger);
    addAction(pal2);
    A["theme"] = act(tr("View"), tr("Toggle light / dark theme"), "theme", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), [this] { toggleTheme(); });
    A["tab1"] = act(tr("View"), tr("Show program memory"), "memory", QKeySequence(Qt::CTRL | Qt::Key_1), [this] { showTab(0); });
    A["tab2"] = act(tr("View"), tr("Show data EEPROM"), "eeprom", QKeySequence(Qt::CTRL | Qt::Key_2), [this] { showTab(1); });
    A["tab3"] = act(tr("View"), tr("Show option bytes"), "options", QKeySequence(Qt::CTRL | Qt::Key_3), [this] { showTab(2); });
    A["logDock"] = m_logDock->toggleViewAction();
    A["logDock"]->setText(tr("Log panel"));
    A["logDock"]->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft));
    A["logDock"]->setProperty("category", tr("View"));
    A["prodDock"] = m_prodDock->toggleViewAction();
    A["prodDock"]->setText(tr("Production panel"));
    A["prodDock"]->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    A["prodDock"]->setProperty("category", tr("View"));
    A["targetDock"] = m_targetDock->toggleViewAction();
    A["targetDock"]->setText(tr("Target panel"));
    A["targetDock"]->setProperty("category", tr("View"));
    m_allActions << A["logDock"] << A["prodDock"] << A["targetDock"];
    // Help
    A["shortcuts"] = act(tr("Help"), tr("Keyboard shortcuts"), "keyboard", QKeySequence(Qt::Key_F1), [this] {
        showShortcuts(this, m_allActions, {{"Tab", tr("Switch between hex and text")}, {"Del", tr("Clear the selected bytes")}});
    });
    A["guide"] = act(tr("Help"), tr("User guide (online)"), "help", {}, [] { openGuide(false); });
    A["about"] = act(tr("Help"), tr("About AST Programmer"), "info", {}, [this] {
        QMessageBox::about(this, tr("About AST Programmer"),
                           tr("<h3>AST Programmer %1</h3><p>A modern STM8 programming workstation.</p>"
                              "<p>Talks to ST-LINK/V2, V2-1 and V3 probes directly over USB (WinUSB) using the SWIM "
                              "protocol — no STVP, STM8 toolset or ST DLLs required.</p>"
                              "<p>Developed by <b>Y. AlMustafa</b>.</p>"
                              "<p>Uses Qt %2, © The Qt Company Ltd. and other contributors, under the GNU LGPL version 3. "
                              "The licence texts are in the folder <i>licenses</i> next to the program.</p>").arg(QApplication::applicationVersion(), qVersion()));
    });
}

void MainWindow::buildMenus() {
    auto &A = m_actions;
    auto *file = menuBar()->addMenu(tr("&File"));
    file->addActions({A["new"], A["open"], A["openProject"]});
    m_recentMenu = file->addMenu(Icons::get("folder"), tr("Open recent"));
    file->addSeparator();
    file->addActions({A["saveProject"], A["saveProjectAs"], A["saveArea"]});
    file->addSeparator();
    file->addAction(A["quit"]);
    auto *edit = menuBar()->addMenu(tr("&Edit"));
    edit->addActions({A["undo"], A["redo"]});
    edit->addSeparator();
    edit->addActions({A["copy"], A["copyC"], A["paste"], A["selectAll"]});
    edit->addSeparator();
    edit->addActions({A["fill"], A["goto"], A["find"]});
    auto *target = menuBar()->addMenu(tr("&Target"));
    target->addAction(A["auto"]);
    target->addSeparator();
    target->addActions({A["readAll"], A["readCurrent"], A["program"], A["verify"], A["erase"], A["blank"]});
    target->addSeparator();
    target->addActions({A["test"], A["probes"], A["unprotect"]});
    target->addSeparator();
    target->addAction(A["autoMode"]);
    target->addSeparator();
    target->addAction(A["cancel"]);
    auto *view = menuBar()->addMenu(tr("&View"));
    view->addActions({A["palette"], A["theme"]});
    view->addSeparator();
    view->addActions({A["tab1"], A["tab2"], A["tab3"]});
    view->addSeparator();
    view->addActions({A["targetDock"], A["logDock"], A["prodDock"]});
    auto *help = menuBar()->addMenu(tr("&Help"));
    help->addActions({A["guide"], A["shortcuts"]});
    help->addSeparator();
    help->addAction(A["about"]);
}

void MainWindow::buildToolbar() {
    auto &A = m_actions;
    // short labels for toolbar buttons (menus keep the descriptive text)
    A["open"]->setIconText(tr("Open"));
    A["saveArea"]->setIconText(tr("Save"));
    A["readAll"]->setIconText(tr("Read all"));
    A["verify"]->setIconText(tr("Compare"));
    auto *tb = addToolBar(tr("Main"));
    tb->setObjectName("mainToolbar");
    tb->setMovable(false);
    tb->setIconSize(QSize(18, 18));
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tb->addAction(A["open"]);
    tb->addAction(A["saveArea"]);
    tb->addSeparator();
    // read with dropdown
    auto *readBtn = new QToolButton;
    readBtn->setDefaultAction(A["readAll"]);
    readBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    readBtn->setPopupMode(QToolButton::MenuButtonPopup);
    auto *readMenu = new QMenu(readBtn);
    readMenu->addAction(A["readAll"]);
    readMenu->addAction(A["readCurrent"]);
    readBtn->setMenu(readMenu);
    tb->addWidget(readBtn);
    tb->addAction(A["verify"]);
    auto *erase = new QToolButton;
    erase->setObjectName("eraseMenu");
    erase->setIcon(Icons::get("erase"));
    erase->setText(tr("Erase"));
    erase->setToolTip(tr("Erase or check the memories that are ticked on the left"));
    erase->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    erase->setPopupMode(QToolButton::InstantPopup);
    auto *em = new QMenu(erase);
    em->addActions({A["erase"], A["blank"]});
    erase->setMenu(em);
    tb->addWidget(erase);
    tb->addSeparator();
    auto *autoBtn = new QToolButton;
    autoBtn->setDefaultAction(A["auto"]);
    autoBtn->setObjectName("primaryAction");
    autoBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_toolbarGo = tb->addWidget(autoBtn);
    m_toolbarGo->setVisible(false);
    auto *spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    auto *search = new QPushButton(Icons::get("search", Theme::colors().textMuted), tr("Search commands…        Ctrl+K"));
    search->setObjectName("ghost");
    search->setProperty("uiIcon", "search");
    search->setMinimumWidth(240);
    search->setStyleSheet("text-align:left;");
    connect(search, &QPushButton::clicked, A["palette"], &QAction::trigger);
    tb->addWidget(search);
    tb->addAction(A["theme"]);
    for (auto *b : tb->findChildren<QToolButton *>())
        if (b->defaultAction() == A["theme"]) b->setToolButtonStyle(Qt::ToolButtonIconOnly);
}

void MainWindow::buildDocks() {
    auto mkDock = [this](const QString &title, const QString &name, QWidget *w, Qt::DockWidgetArea area) {
        auto *d = new QDockWidget(title, this);
        d->setObjectName(name);
        d->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
        d->setWidget(w);
        setDockTitle(d);
        addDockWidget(area, d);
        return d;
    };
    m_target = new TargetPanel(&m_session);
    m_action = new ActionPanel(tr("  Program && Verify"), tr("Writes the ticked memories to the device and checks them (F5)"));
    auto *side = new QWidget;
    side->setObjectName("dockBody");
    side->setAttribute(Qt::WA_StyledBackground);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(1, 1, 1, 1);
    sl->setSpacing(0);
    sl->addWidget(m_target, 1);
    sl->addWidget(m_action);
    m_targetDock = mkDock(tr("Target"), "targetDock", side, Qt::LeftDockWidgetArea);
    m_log = new LogView;
    m_logDock = mkDock(tr("Log"), "logDock", m_log, Qt::BottomDockWidgetArea);
    m_production = new ProductionPanel(&m_session);
    m_prodDock = mkDock(tr("Production"), "prodDock", m_production, Qt::RightDockWidgetArea);
    m_prodDock->hide();
    resizeDocks({m_logDock}, {150}, Qt::Vertical);
    m_targetDock->setMinimumWidth(330);
    resizeDocks({m_targetDock}, {340}, Qt::Horizontal);
}

void MainWindow::buildStatusBar() {
    auto *sb = statusBar();
    sb->setSizeGripEnabled(false);
    m_statusMsg = new QLabel;
    m_statusMsg->setTextFormat(Qt::RichText);
    m_cursorInfo = new QLabel;
    m_cursorInfo->setObjectName("muted");
    m_deviceInfo = new QLabel;
    m_deviceInfo->setObjectName("chip");
    m_progressLabel = new QLabel;
    m_progressLabel->setObjectName("muted");
    m_progress = new QProgressBar;
    m_progress->setFixedWidth(200);
    m_progress->setFixedHeight(8);
    m_progress->setTextVisible(false);
    m_cancel = new QPushButton(tr("Cancel"));
    m_cancel->setObjectName("ghost");
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_jobs.cancel(); });
    sb->addWidget(m_statusMsg, 1);
    sb->addPermanentWidget(m_cursorInfo);
    sb->addPermanentWidget(m_progressLabel);
    sb->addPermanentWidget(m_progress);
    sb->addPermanentWidget(m_cancel);
    sb->addPermanentWidget(m_deviceInfo);
    m_progress->hide();
    m_progressLabel->hide();
    m_cancel->hide();
}

void MainWindow::refreshIcons() {
    for (auto it = m_iconNames.begin(); it != m_iconNames.end(); ++it) it.key()->setIcon(Icons::get(it.value()));
    m_actions["auto"]->setIcon(Icons::get("auto", Theme::colors().accentText));
    if (auto *b = findChild<QToolButton *>("eraseMenu")) b->setIcon(Icons::get("erase"));
    ui::refreshIcons(this);
    m_action->refreshTheme();
    m_production->refreshTheme();
    for (auto *d : findChildren<Disclosure *>()) d->refreshTheme();
    for (auto *s : findChildren<EmptyState *>()) s->refreshTheme();
}

// =============================================================================================
// helpers
// =============================================================================================
HexView *MainWindow::currentHex() const {
    int i = m_tabs->currentIndex();
    return i >= 0 && i < 2 ? m_pages[i]->view() : nullptr;
}

AreaKind MainWindow::currentArea() const { return AreaKind(std::clamp(m_tabs->currentIndex(), 0, 2)); }

QVector<AreaKind> MainWindow::selectedAreas() const {
    QVector<AreaKind> v;
    for (int k = 0; k < AreaCount; ++k)
        if (const_cast<Session &>(m_session).sequence().areas[k]) v << AreaKind(k);
    return v;
}

void MainWindow::showTab(int i) { m_tabs->setCurrentIndex(i); }

void MainWindow::log(LogLevel l, const QString &m) { m_log->append(l, m); }

void MainWindow::toast(const QString &msg, LogLevel level) {
    const auto &c = Theme::colors();
    QColor col = level == LogLevel::Error ? c.danger : level == LogLevel::Warning ? c.warning
                 : level == LogLevel::Success ? c.success : c.info;
    m_statusMsg->setText(QStringLiteral("<span style='color:%1'>●</span>&nbsp; %2").arg(col.name(), msg.toHtmlEscaped()));
    QTimer::singleShot(12000, m_statusMsg, [this, msg] {
        if (m_statusMsg->text().contains(msg.toHtmlEscaped())) m_statusMsg->clear();
    });
}

void MainWindow::updateTitle() {
    QString doc;
    if (!m_session.projectPath().isEmpty()) doc = QFileInfo(m_session.projectPath()).completeBaseName();
    else if (!m_session.area(AreaKind::Program).filePath.isEmpty()) doc = QFileInfo(m_session.area(AreaKind::Program).filePath).fileName();
    else doc = tr("Untitled");
    setWindowTitle(QStringLiteral("%1 — %2 — AST Programmer").arg(doc, m_session.device().name));
    const ProbeInfo *p = m_session.probe();
    m_deviceInfo->setText(QStringLiteral("%1  ·  %2").arg(m_session.device().name, p ? p->name : tr("no probe")));
}

void MainWindow::updateActions() {
    const bool busy = m_jobs.busy();
    for (const char *k : {"readAll", "readCurrent", "program", "verify", "erase", "blank", "test", "unprotect",
                          "new", "open", "openProject", "probes"})
        m_actions[k]->setEnabled(!busy);
    m_actions["cancel"]->setEnabled(busy);
    // What is missing is said where the button is.
    const ProbeInfo *p = m_session.probe();
    QStringList parts, empty;
    QString file;
    for (AreaKind k : selectedAreas()) {
        const MemoryArea &a = m_session.area(k);
        if (k == AreaKind::Option || a.anyDefined()) parts << Devices::areaShortName(k);
        else empty << Devices::areaShortName(k);
        if (k != AreaKind::Option && file.isEmpty() && a.anyDefined() && !a.filePath.isEmpty()) file = QFileInfo(a.filePath).fileName();
    }
    QString hint;
    // Ticked together with a memory that is still empty, the option bytes alone are hardly what is wanted.
    const bool onlyOptions = parts.size() == 1 && selectedAreas().contains(AreaKind::Option);
    if (onlyOptions && !empty.isEmpty()) parts.clear();
    if (parts.isEmpty()) hint = empty.isEmpty() ? tr("Tick what to program.") : tr("Open a firmware file to begin.");
    else if (!p) hint = tr("Plug in an ST-LINK and choose it above.");
    else {
        hint = tr("%1  →  %2\n%3").arg(file.isEmpty() ? tr("Edited data") : file, m_session.device().name, parts.join(", "));
        if (onlyOptions) hint = tr("Option bytes only  →  %1").arg(m_session.device().name);
        if (p->kind == ProbeInfo::Simulator) hint += tr("\nSimulator: nothing real is programmed.");
    }
    const bool automatic = m_autoState != AutoState::Off;
    if (automatic) hint = tr("Automatic mode is on: every new chip is programmed by itself.");
    const bool ready = !parts.isEmpty() && p && !automatic;
    m_action->setReady(ready, hint);
    m_actions["auto"]->setEnabled(!busy && ready);
    if (auto *b = findChild<QToolButton *>("eraseMenu")) b->setEnabled(!busy);
    m_toolbarGo->setVisible(m_targetDock->isHidden());
    auto *h = currentHex();
    m_actions["undo"]->setEnabled(h && h->undoStack()->canUndo());
    m_actions["redo"]->setEnabled(h && h->undoStack()->canRedo());
    for (const char *k : {"copy", "copyC", "paste", "selectAll", "fill", "goto", "find"}) m_actions[k]->setEnabled(h != nullptr);
}

void MainWindow::refreshAll() {
    for (auto *p : m_pages) p->refresh();
    m_options->rebuild();
    m_target->refreshDevice();
    m_target->refreshSequence();
    m_target->refreshProbes();
    m_production->refreshSerial();
    updateTitle();
    updateActions();
}

// =============================================================================================
// settings / files / projects
// =============================================================================================
void MainWindow::loadSettings() {
    QSettings s;
    m_recent = s.value("recentFiles").toStringList();
    m_lastDir = s.value("lastDir").toString();
    const QString dev = s.value("device").toString();
    if (!dev.isEmpty()) m_session.setDevice(dev);
    m_session.setProbe(s.value("probe").toString());
    auto &q = m_session.sequence();
    q.areas[0] = s.value("seq/flash", true).toBool();
    q.areas[1] = s.value("seq/eeprom", true).toBool();
    q.areas[2] = s.value("seq/options", false).toBool();
    q.eraseBefore = s.value("seq/erase", false).toBool();
    q.blankCheck = s.value("seq/blank", false).toBool();
    q.verifyAfter = s.value("seq/verify", true).toBool();
    q.runAfter = s.value("seq/run", true).toBool();
    q.highSpeed = s.value("seq/hs", false).toBool();
    q.stopOnVerifyFail = s.value("seq/stopOnVerifyFail", false).toBool();
    q.autoUnprotect = s.value("seq/autoUnprotect", true).toBool();
    if (!restoreGeometry(s.value("geometry").toByteArray())) resize(1440, 900);
    m_target->setMoreOpen(s.value("seq/moreOpen", false).toBool());
    // Version 2: the main button moved into the left panel, which must not stay hidden from before.
    restoreState(s.value("windowState").toByteArray(), 2);
    rebuildRecentMenu();
}

void MainWindow::saveSettings() {
    if (!m_persist) return;
    QSettings s;
    s.setValue("recentFiles", m_recent);
    s.setValue("lastDir", m_lastDir);
    s.setValue("device", m_session.device().name);
    if (!m_session.preferredProbeId().isEmpty()) s.setValue("probe", m_session.preferredProbeId());
    s.setValue("theme", m_dark ? "dark" : "light");
    const auto &q = m_session.sequence();
    s.setValue("seq/flash", q.areas[0]);
    s.setValue("seq/eeprom", q.areas[1]);
    s.setValue("seq/options", q.areas[2]);
    s.setValue("seq/erase", q.eraseBefore);
    s.setValue("seq/blank", q.blankCheck);
    s.setValue("seq/verify", q.verifyAfter);
    s.setValue("seq/run", q.runAfter);
    s.setValue("seq/hs", q.highSpeed);
    s.setValue("seq/stopOnVerifyFail", q.stopOnVerifyFail);
    s.setValue("seq/autoUnprotect", q.autoUnprotect);
    if (isWindow()) s.setValue("geometry", saveGeometry()); // inside the shell window that one stores it
    s.setValue("seq/moreOpen", m_target->moreOpen());
    s.setValue("windowState", saveState(2));
}

void MainWindow::addRecent(const QString &path) {
    m_recent.removeAll(path);
    m_recent.prepend(path);
    while (m_recent.size() > 10) m_recent.removeLast();
    m_lastDir = QFileInfo(path).absolutePath();
    rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu() {
    if (!m_recentMenu) return;
    m_recentMenu->clear();
    for (const QString &p : m_recent) {
        auto *a = m_recentMenu->addAction(QFileInfo(p).fileName());
        a->setToolTip(p);
        connect(a, &QAction::triggered, this, [this, p] { openPath(p); });
    }
    if (m_recent.isEmpty()) m_recentMenu->addAction(tr("(empty)"))->setEnabled(false);
}

void MainWindow::newProject() {
    if (m_jobs.busy()) return;
    m_session.setProjectPath({});
    m_session.setDevice(m_session.device().name);
    log(LogLevel::Info, tr("New project"));
}

void MainWindow::openPath(const QString &path, int target) {
    if (path.endsWith(".astp", Qt::CaseInsensitive)) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) { toast(f.errorString(), LogLevel::Error); return; }
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (doc["format"].toString() == "ast-programmer-stm32-project") { emit stm32ProjectOpened(path); return; }
        if (doc["format"].toString() != "ast-programmer-project") { toast(tr("Not an AST Programmer project"), LogLevel::Error); return; }
        m_session.fromJson(doc.object());
        m_session.setProjectPath(path);
        addRecent(path);
        refreshAll();
        log(LogLevel::Success, tr("Project loaded: %1").arg(path));
        for (const QJsonValue &v : doc["files"].toArray()) {
            if (v.toString().isEmpty() || QFileInfo::exists(v.toString())) continue;
            const QString m = tr("File of the project not found: %1").arg(QDir::toNativeSeparators(v.toString()));
            log(LogLevel::Error, m);
            toast(m, LogLevel::Error);
        }
        return;
    }
    QString err;
    const QString summary = m_session.loadFile(path, target, &err);
    if (summary.isEmpty()) {
        log(LogLevel::Error, tr("Cannot load %1: %2").arg(QFileInfo(path).fileName(), err));
        QMessageBox::warning(this, tr("Load failed"), tr("<b>%1</b><br><br>%2").arg(QFileInfo(path).fileName(), err.toHtmlEscaped()));
        return;
    }
    addRecent(path);
    m_action->clearResult();
    log(LogLevel::Success, tr("Loaded %1").arg(summary));
    toast(summary, LogLevel::Success);
    if (target >= 0) showTab(target);
    for (auto *p : m_pages) p->view()->undoStack()->clear();
    updateTitle();
}

void MainWindow::openFileDialog(int target) {
    const QString title = target < 0 ? tr("Open firmware") : tr("Load into %1").arg(Devices::areaName(AreaKind(target)));
    const QString p = QFileDialog::getOpenFileName(this, title, m_lastDir,
                                                   QString(kFileFilter) + ";;AST project (*.astp)");
    if (!p.isEmpty()) openPath(p, target);
}

void MainWindow::saveAreaDialog(AreaKind k) {
    const MemoryArea &a = m_session.area(k);
    QString suggested = a.filePath.isEmpty()
                            ? QStringLiteral("%1_%2.hex").arg(m_session.device().name, Devices::areaShortName(k).toLower())
                            : QFileInfo(a.filePath).fileName();
    const QString p = QFileDialog::getSaveFileName(this, tr("Save %1").arg(Devices::areaName(k)),
                                                   QDir(m_lastDir).filePath(suggested),
                                                   tr("Intel HEX (*.hex);;Motorola S19 (*.s19);;Binary (*.bin)"));
    if (p.isEmpty()) return;
    QString err;
    if (m_session.saveArea(k, p, &err)) {
        m_lastDir = QFileInfo(p).absolutePath();
        log(LogLevel::Success, tr("Saved %1 to %2").arg(Devices::areaName(k), p));
        toast(tr("Saved %1").arg(QFileInfo(p).fileName()), LogLevel::Success);
    } else {
        QMessageBox::warning(this, tr("Save failed"), err);
    }
}

void MainWindow::openProjectDialog() {
    const QString p = QFileDialog::getOpenFileName(this, tr("Open project"), m_lastDir, tr("AST project (*.astp)"));
    if (!p.isEmpty()) openPath(p);
}

void MainWindow::saveProject(bool saveAs) {
    QString p = m_session.projectPath();
    if (p.isEmpty() || saveAs) {
        p = QFileDialog::getSaveFileName(this, tr("Save project"),
                                         QDir(m_lastDir).filePath(m_session.device().name + ".astp"), tr("AST project (*.astp)"));
        if (p.isEmpty()) return;
    }
    QFile f(p);
    if (!f.open(QIODevice::WriteOnly)) { QMessageBox::warning(this, tr("Save failed"), f.errorString()); return; }
    f.write(QJsonDocument(m_session.toJson()).toJson());
    m_session.setProjectPath(p);
    addRecent(p);
    updateTitle();
    log(LogLevel::Success, tr("Project saved: %1").arg(p));
    toast(tr("Project saved"), LogLevel::Success);
}

void MainWindow::toggleTheme() {
    m_dark = !m_dark;
    Theme::apply(*qApp, m_dark);
    refreshIcons();
    refreshAll();
    m_log->refresh();
    QSettings().setValue("theme", m_dark ? "dark" : "light");
    emit themeChanged();
}

// =============================================================================================
// target operations
// =============================================================================================
void MainWindow::waitForAutoPoll() {
    // A presence check (auto mode) may hold the probe for a moment; never open it twice.
    QElapsedTimer t;
    t.start();
    while (m_autoPolling && t.elapsed() < 2000) QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
}

bool MainWindow::runOnTarget(const QString &title, TargetBody body, std::function<void(bool)> done, bool runAfter) {
    if (m_jobs.busy()) return false;
    waitForAutoPoll();
    const ProbeInfo *p = m_session.probe();
    if (!p) {
        QMessageBox::information(this, tr("No probe"), tr("Select an ST-LINK probe (or the simulator) in the Target panel."));
        return false;
    }
    const ProbeInfo probe = *p;
    const Device dev = m_session.device();
    const bool hs = m_session.sequence().highSpeed;
    log(LogLevel::Info, tr("── %1 · %2 via %3").arg(title, dev.name, probe.name));
    m_jobs.start(title, [probe, dev, hs, body, runAfter](OpContext &ctx) {
        auto link = Probes::open(probe, dev);
        ctx.progress(0, 0, QObject::tr("Connecting"));
        link->connect(hs, ctx);
        Stm8Target target(*link, dev, ctx);
        QString deferred;
        try {
            body(target, ctx, deferred);
        } catch (...) {
            link->disconnect(false);
            throw;
        }
        link->disconnect(runAfter);
        if (runAfter) ctx.log(LogLevel::Debug, QObject::tr("Target reset and running"));
        // Everything ran; now report problems that were allowed to continue.
        if (!deferred.isEmpty()) throw LinkError(deferred);
    }, std::move(done));
    return true;
}

void MainWindow::readAreas(QVector<AreaKind> kinds) {
    if (kinds.isEmpty()) return;
    int modified = 0;
    for (auto k : kinds) modified += m_session.area(k).modifiedCount();
    if (modified && QMessageBox::question(this, tr("Replace buffer?"),
                                          tr("%1 byte(s) were edited and not programmed. Reading will replace them with device content.")
                                              .arg(modified)) != QMessageBox::Yes)
        return;
    auto res = std::make_shared<std::array<QByteArray, AreaCount>>();
    auto prot = std::make_shared<bool>(false);
    const Device dev = m_session.device();
    runOnTarget(kinds.size() == 1 ? tr("Read %1").arg(Devices::areaName(kinds[0])) : tr("Read device"),
                [kinds, res, prot, dev](Stm8Target &t, OpContext &ctx, QString &) {
                    *prot = t.isReadoutProtected();
                    if (*prot) ctx.log(LogLevel::Warning, QObject::tr("Device is read-out protected — flash/EEPROM content is not readable"));
                    // options first (tiny), then data, then program
                    QVector<AreaKind> order = kinds;
                    std::sort(order.begin(), order.end(), [](AreaKind a, AreaKind b) { return int(a) > int(b); });
                    for (auto k : order) (*res)[size_t(k)] = t.read(k);
                },
                [this, kinds, res, prot](bool ok) {
                    if (!ok) return;
                    for (auto k : kinds) {
                        MemoryArea &a = m_session.area(k);
                        a.setFromDevice((*res)[size_t(k)]);
                        a.filePath.clear();
                        a.fileFormat.clear();
                        if (k != AreaKind::Option) m_pages[int(k)]->view()->undoStack()->clear();
                        m_session.notifyChanged(k);
                    }
                    if (kinds.size() == 1) showTab(int(kinds[0]));
                    if (*prot) m_target->setConnectionInfo(tr("Read-out protected"), 2, true);
                },
                false);
}

void MainWindow::programAreas(QVector<AreaKind> kinds, bool fullSequence) {
    if (m_jobs.busy()) return;
    const auto seq = m_session.sequence();
    const Device dev = m_session.device();
    // serial number injection (production)
    QString serialDesc;
    if (fullSequence && m_session.serialization().enabled) {
        serialDesc = m_session.applySerial(false);
        if (serialDesc.startsWith("serial address outside")) {
            QMessageBox::warning(this, tr("Serialization"), serialDesc);
            return;
        }
        const AreaKind sa = m_session.serialization().area;
        if (!kinds.contains(sa)) kinds << sa;
    }
    QVector<AreaKind> todo;
    for (auto k : kinds) {
        if (k != AreaKind::Option && !m_session.area(k).anyDefined()) {
            log(LogLevel::Warning, tr("%1 is empty — skipped (load a file first)").arg(Devices::areaName(k)));
            continue;
        }
        todo << k;
    }
    if (todo.isEmpty()) {
        toast(tr("Nothing to program — load a firmware file or tick areas in the sidebar"), LogLevel::Warning);
        if (m_productionRun) m_productionRun = false;
        return;
    }
    bool allowProtect = false;
    if (todo.contains(AreaKind::Option)) {
        const QByteArray &opt = m_session.area(AreaKind::Option).data;
        const auto bad = m_session.optionSpec().invalidComplements(opt, dev.option.start);
        if (!bad.isEmpty() &&
            QMessageBox::warning(this, tr("Invalid option bytes"),
                                 tr("Complement bytes do not match for %1. The device would load factory defaults for those. Continue?").arg(bad.join(", ")),
                                 QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
            return;
        // The option bytes are written exactly as in the buffer, ROP included. Protection is
        // confirmed once for these option bytes, not for every chip (auto / production mode).
        if (OptionBytes::readoutProtected(dev, opt)) {
            if (opt != m_protectConfirmed) {
                QMessageBox box(QMessageBox::Warning, tr("Enable read-out protection?"),
                                tr("<b>The option bytes enable read-out protection.</b><br><br>After programming, the firmware "
                                   "cannot be read back or modified. Removing protection later erases the whole device."
                                   "<br><br>You are not asked again for these option bytes."),
                                QMessageBox::Cancel, this);
                auto *yes = box.addButton(tr("Protect device"), QMessageBox::DestructiveRole);
                box.exec();
                if (box.clickedButton() != yes) return;
                m_protectConfirmed = opt;
            }
            allowProtect = true;
        }
    }
    std::array<MemoryArea, AreaCount> areas;
    for (int k = 0; k < AreaCount; ++k) areas[size_t(k)] = m_session.area(AreaKind(k));
    auto devOut = std::make_shared<std::array<QByteArray, AreaCount>>();
    auto verified = std::make_shared<std::array<bool, AreaCount>>();
    verified->fill(false);
    const bool production = m_productionRun;
    m_productionRun = false;
    const QString title = fullSequence ? tr("Program & verify") : tr("Program %1").arg(todo.size() == 1 ? Devices::areaName(todo[0]) : tr("device"));
    auto started = std::make_shared<QElapsedTimer>();
    started->start();
    const bool autoUnlock = seq.autoUnprotect || std::exchange(m_unlockOnce, false);
    auto needUnlock = std::make_shared<bool>(false);
    auto unlocked = std::make_shared<bool>(false);
    auto reprotected = std::make_shared<bool>(false);

    const bool ok = runOnTarget(title,
        [todo, areas, seq, dev, fullSequence, allowProtect, devOut, verified, autoUnlock, needUnlock, unlocked, reprotected](Stm8Target &t, OpContext &ctx, QString &deferred) {
            const bool doVerify = !fullSequence || seq.verifyAfter;
            QStringList differences;
            // Verify one area. Differences either stop the sequence or are collected and reported at the end.
            auto verifyArea = [&](AreaKind k, const MemoryArea &area) {
                const int bad = t.verify(area, &(*devOut)[size_t(k)]);
                (*verified)[size_t(k)] = true;
                if (!bad) {
                    ctx.log(LogLevel::Success, QObject::tr("%1 verified OK").arg(Devices::areaName(k)));
                    return;
                }
                const QString what = QObject::tr("%1: %2 byte(s) differ").arg(Devices::areaName(k)).arg(bad);
                if (seq.stopOnVerifyFail)
                    throw LinkError(QObject::tr("Verify failed — %1. Sequence stopped (change \"On difference\" in the sidebar to continue instead).").arg(what));
                ctx.log(LogLevel::Warning, QObject::tr("%1 — highlighted, continuing with the sequence").arg(what));
                differences << what;
            };
            // Remember the protection state so it can end as it started.
            const uint8_t originalRop = t.readRopByte();
            // Any write needs an unprotected device (option bytes included: ROP blocks them too).
            try {
                *unlocked = t.ensureUnprotected(autoUnlock, seq.highSpeed);
            } catch (const ProtectedError &) {
                *needUnlock = true;
                throw;
            }
            // After an automatic unlock the device is protected again, unless the option bytes are
            // programmed in this run: then their ROP byte decides. A failed run always restores it.
            const bool optionsDecide = todo.contains(AreaKind::Option);
            auto restoreRop = [&](bool failed) {
                if (*unlocked && (failed || !optionsDecide) && t.readRopByte() != originalRop) {
                    t.writeRopByte(originalRop);
                    *reprotected = true;
                }
            };
            try {
                for (AreaKind k : {AreaKind::Program, AreaKind::Data}) {
                    if (!todo.contains(k)) continue;
                    const MemoryArea &a = areas[size_t(k)];
                    if (fullSequence && seq.eraseBefore) t.erase(k);
                    if (fullSequence && seq.blankCheck) {
                        uint32_t dirty = 0;
                        if (!t.blankCheck(k, &dirty, nullptr))
                            throw LinkError(QObject::tr("%1 is not blank (first non-erased byte at 0x%2)")
                                                .arg(Devices::areaName(k)).arg(dirty, 4, 16, QChar('0')));
                        ctx.log(LogLevel::Success, QObject::tr("%1 is blank").arg(Devices::areaName(k)));
                    }
                    t.program(a);
                }
                for (AreaKind k : {AreaKind::Program, AreaKind::Data})
                    if (todo.contains(k) && doVerify) verifyArea(k, areas[size_t(k)]);
                if (todo.contains(AreaKind::Option)) {
                    const MemoryArea &opt = areas[size_t(AreaKind::Option)];
                    t.programOptions(opt.data, allowProtect);
                    if (doVerify) verifyArea(AreaKind::Option, opt);
                    ctx.log(LogLevel::Info, OptionBytes::readoutProtected(dev, opt.data)
                                                ? QObject::tr("Read-out protection: ON (from the option bytes)")
                                                : QObject::tr("Read-out protection: OFF (from the option bytes)"));
                }
                restoreRop(false);
            } catch (const Cancelled &) {
                try { restoreRop(true); } catch (...) {}
                throw;
            } catch (const LinkError &) {
                // Don't leave a previously protected device unprotected just because a step failed.
                try { restoreRop(true); } catch (...) {}
                throw;
            }
            if (!differences.isEmpty())
                deferred = QObject::tr("Sequence finished but verify found differences — %1").arg(differences.join("; "));
        },
        [this, devOut, verified, production, started, serialDesc, todo, kinds, fullSequence, needUnlock, unlocked, reprotected](bool ok) {
            if (*needUnlock) {
                // Protected device and automatic unlock is off: ask, then run the same job again.
                QMessageBox box(QMessageBox::Warning, tr("Device is read-out protected"),
                                tr("<b>The device is read-out protected.</b><br><br>To program it, the protection must be removed. "
                                   "The device then <b>mass-erases program memory and data EEPROM</b>.%1")
                                    .arg(todo.contains(AreaKind::Option)
                                             ? tr("<br><br>Read-out protection is then set as in the option bytes tab.")
                                             : tr("<br><br>Protection is enabled again after programming.")),
                                QMessageBox::Cancel, this);
                auto *go = box.addButton(tr("Unlock && Program"), QMessageBox::DestructiveRole);
                auto *always = new QCheckBox(tr("Always unlock automatically"));
                box.setCheckBox(always);
                box.exec();
                if (box.clickedButton() != go) {
                    if (production || m_prodDock->isVisible()) m_production->recordResult(false, started->elapsed(), tr("read-out protected"));
                    return;
                }
                if (always->isChecked()) {
                    m_session.sequence().autoUnprotect = true;
                    m_target->refreshSequence();
                }
                m_unlockOnce = true;
                if (production) m_productionRun = true;
                QTimer::singleShot(0, this, [this, kinds, fullSequence] { programAreas(kinds, fullSequence); });
                return;
            }
            if (*unlocked) {
                // The mass erase wiped every area that was not programmed in this run.
                for (AreaKind k : {AreaKind::Program, AreaKind::Data}) {
                    if ((*verified)[size_t(k)]) continue;
                    MemoryArea &a = m_session.area(k);
                    a.device = QByteArray(int(a.range.size), MemoryArea::kErased);
                    a.hasDevice = true;
                    m_session.notifyChanged(k);
                }
                if (*reprotected) m_target->setConnectionInfo(tr("Programmed — read-out protection restored"), 1);
                else if (todo.contains(AreaKind::Option)) m_target->setConnectionInfo(tr("Programmed — protection set from the option bytes"), 1);
                else m_target->setConnectionInfo(tr("Unlocked (protection removed)"), 1);
            }
            for (int k = 0; k < AreaCount; ++k) {
                if (!(*verified)[size_t(k)]) continue;
                MemoryArea &a = m_session.area(AreaKind(k));
                a.device = (*devOut)[size_t(k)];
                a.hasDevice = true;
                m_session.notifyChanged(AreaKind(k));
            }
            if (ok) {
                for (auto k : todo) {
                    m_session.area(k).markBaseline();
                    m_session.notifyChanged(k);
                }
                // An earlier "not protected" is out of date now.
                if (!*unlocked && todo.contains(AreaKind::Option) && OptionBytes::readoutProtected(m_session.device(), m_session.area(AreaKind::Option).data))
                    m_target->setConnectionInfo(tr("Programmed. Read-out protection is on."), 1, true);
                if (!serialDesc.isEmpty()) {
                    m_session.serialization().next += m_session.serialization().step;
                    QString problem;
                    if (!m_session.saveNextSerial(&problem)) log(LogLevel::Warning, tr("The next serial number could not be saved in the project: %1").arg(problem));
                }
            }
            if (production || m_prodDock->isVisible())
                m_production->recordResult(ok, started->elapsed(), ok ? (serialDesc.isEmpty() ? tr("ok") : serialDesc) : tr("see log"));
            else
                m_production->refreshSerial();
            if (!ok) revealDifferences();
        },
        seq.runAfter);
    if (!ok && production) m_productionRun = false;
}

void MainWindow::verifyAreas(QVector<AreaKind> kinds) {
    if (kinds.isEmpty()) return;
    std::array<MemoryArea, AreaCount> areas;
    for (int k = 0; k < AreaCount; ++k) areas[size_t(k)] = m_session.area(AreaKind(k));
    auto devOut = std::make_shared<std::array<QByteArray, AreaCount>>();
    auto bad = std::make_shared<std::array<int, AreaCount>>();
    bad->fill(-1);
    const bool stopOnDiff = m_session.sequence().stopOnVerifyFail;
    runOnTarget(tr("Verify"),
                [kinds, areas, devOut, bad, stopOnDiff](Stm8Target &t, OpContext &ctx, QString &deferred) {
                    int total = 0;
                    for (auto k : kinds) {
                        if (k != AreaKind::Option && !areas[size_t(k)].anyDefined()) {
                            ctx.log(LogLevel::Warning, QObject::tr("%1 is empty — nothing to verify").arg(Devices::areaName(k)));
                            continue;
                        }
                        const int n = t.verify(areas[size_t(k)], &(*devOut)[size_t(k)]);
                        (*bad)[size_t(k)] = n;
                        total += n;
                        if (!n) ctx.log(LogLevel::Success, QObject::tr("%1 matches").arg(Devices::areaName(k)));
                        else if (stopOnDiff)
                            throw LinkError(QObject::tr("%1: %2 byte(s) differ — verify stopped").arg(Devices::areaName(k)).arg(n));
                    }
                    if (total) deferred = QObject::tr("%1 byte(s) differ — highlighted in red").arg(total);
                },
                [this, devOut, bad](bool ok) {
                    for (int k = 0; k < AreaCount; ++k) {
                        if ((*bad)[size_t(k)] < 0) continue;
                        MemoryArea &a = m_session.area(AreaKind(k));
                        a.device = (*devOut)[size_t(k)];
                        a.hasDevice = true;
                        m_session.notifyChanged(AreaKind(k));
                    }
                    if (!ok) revealDifferences();
                },
                false);
}

void MainWindow::setStopOnVerifyFail(bool stop) {
    m_session.sequence().stopOnVerifyFail = stop;
    m_target->refreshSequence();
}

void MainWindow::revealDifferences() {
    for (int k = 0; k < AreaCount; ++k) {
        const MemoryArea &a = m_session.area(AreaKind(k));
        if (!a.hasDevice || !a.mismatchCount()) continue;
        showTab(k);
        if (k < 2) {
            const auto ranges = Stm8Target::diffRanges(a, a.device);
            if (!ranges.isEmpty())
                m_pages[k]->view()->gotoOffset(int(ranges[0].start - a.range.start), true, int(ranges[0].size));
        }
        return;
    }
}

void MainWindow::eraseAreas(QVector<AreaKind> kinds) {
    kinds.removeAll(AreaKind::Option);
    if (kinds.isEmpty()) {
        toast(tr("Tick program memory or data EEPROM on the left to erase it"), LogLevel::Warning);
        return;
    }
    QStringList names;
    for (auto k : kinds) names << Devices::areaName(k);
    if (QMessageBox::warning(this, tr("Erase device"), tr("Erase %1 on the target? This cannot be undone.").arg(names.join(tr(" and "))),
                             QMessageBox::Yes | QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    const bool hs = m_session.sequence().highSpeed;
    auto unlocked = std::make_shared<bool>(false);
    runOnTarget(tr("Erase"), [kinds, hs, unlocked](Stm8Target &t, OpContext &ctx, QString &) {
        // A protected device can't be written; removing protection erases everything anyway,
        // which is what the user just confirmed.
        if (t.isReadoutProtected()) {
            const uint8_t originalRop = t.readRopByte();
            ctx.log(LogLevel::Warning, QObject::tr("Device is read-out protected — erasing by removing the protection"));
            t.removeProtection(hs);
            *unlocked = true;
            t.writeRopByte(originalRop); // erasing does not change the protection
            return;
        }
        for (auto k : kinds) t.erase(k);
    }, [this, kinds, unlocked](bool ok) {
        if (!ok) return;
        if (*unlocked) m_target->setConnectionInfo(tr("Erased — read-out protection restored"), 1);
        for (auto k : *unlocked ? QVector<AreaKind>{AreaKind::Program, AreaKind::Data} : kinds) {
            MemoryArea &a = m_session.area(k);
            a.device = QByteArray(int(a.range.size), MemoryArea::kErased);
            a.hasDevice = true;
            m_session.notifyChanged(k);
        }
    }, false);
}

void MainWindow::blankCheckAreas(QVector<AreaKind> kinds) {
    kinds.removeAll(AreaKind::Option);
    if (kinds.isEmpty()) return;
    runOnTarget(tr("Blank check"), [kinds](Stm8Target &t, OpContext &ctx, QString &) {
        QStringList dirty;
        for (auto k : kinds) {
            uint32_t addr = 0;
            if (t.blankCheck(k, &addr, nullptr)) ctx.log(LogLevel::Success, QObject::tr("%1 is blank").arg(Devices::areaName(k)));
            else {
                ctx.log(LogLevel::Warning, QObject::tr("%1 is NOT blank — first programmed byte at 0x%2").arg(Devices::areaName(k)).arg(addr, 4, 16, QChar('0')));
                dirty << Devices::areaName(k);
            }
        }
        if (!dirty.isEmpty()) throw LinkError(QObject::tr("Not blank: %1").arg(dirty.join(", ")));
    }, {}, false);
}

void MainWindow::removeProtection() {
    if (QMessageBox::warning(this, tr("Remove read-out protection"),
                             tr("Removing read-out protection <b>mass-erases program memory and data EEPROM</b>. Continue?"),
                             QMessageBox::Yes | QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    const bool hs = m_session.sequence().highSpeed;
    auto wasProtected = std::make_shared<bool>(false);
    auto opt = std::make_shared<QByteArray>();
    runOnTarget(tr("Remove protection"), [hs, wasProtected, opt](Stm8Target &t, OpContext &ctx, QString &) {
        *wasProtected = t.isReadoutProtected();
        if (!*wasProtected)
            ctx.log(LogLevel::Info, QObject::tr("Device is not protected — nothing to do"));
        else
            t.removeProtection(hs);
        *opt = t.read(AreaKind::Option);
    }, [this, wasProtected, opt](bool ok) {
        if (!ok) return;
        m_target->setConnectionInfo(*wasProtected ? tr("Unlocked — device erased") : tr("Not protected"), 1);
        MemoryArea &o = m_session.area(AreaKind::Option);
        o.device = *opt;
        o.hasDevice = true;
        m_session.notifyChanged(AreaKind::Option);
        if (!*wasProtected) return;
        for (AreaKind k : {AreaKind::Program, AreaKind::Data}) {
            MemoryArea &a = m_session.area(k);
            a.device = QByteArray(int(a.range.size), MemoryArea::kErased);
            a.hasDevice = true;
            m_session.notifyChanged(k);
        }
        toast(tr("Read-out protection removed — the device is erased and unlocked"), LogLevel::Success);
    }, false);
}

void MainWindow::testConnection() {
    auto status = std::make_shared<ProbeStatus>();
    auto prot = std::make_shared<bool>(false);
    auto opt = std::make_shared<QByteArray>();
    const ProbeInfo *p = m_session.probe();
    if (!p) return;
    const ProbeInfo probe = *p;
    const Device dev = m_session.device();
    const bool hs = m_session.sequence().highSpeed;
    m_target->setConnectionInfo(tr("Connecting…"), 0);
    waitForAutoPoll();
    m_jobs.start(tr("Test connection"), [=](OpContext &ctx) {
        auto link = Probes::open(probe, dev);
        link->connect(hs, ctx);
        *status = link->status();
        Stm8Target t(*link, dev, ctx);
        *prot = t.isReadoutProtected();
        *opt = t.read(AreaKind::Option);
        link->disconnect(false);
        ctx.log(LogLevel::Success, QObject::tr("%1 (%2) connected to %3 — %4")
                                       .arg(status->name, status->firmware, dev.name,
                                            *prot ? QObject::tr("read-out PROTECTED") : QObject::tr("not protected")));
    }, [=](bool ok) {
        if (!ok) {
            m_target->setConnectionInfo(tr("No answer from the device. Check the wires and its supply."), 2);
            return;
        }
        QString v = status->targetVolts >= 0 ? QStringLiteral("%1 V").arg(status->targetVolts, 0, 'f', 2) : QString();
        m_target->setConnectionInfo(QStringLiteral("<b>%1</b> · %2%3<br>%4").arg(status->name, status->firmware, v.isEmpty() ? v : QStringLiteral(" · ") + v,
                                                                                   *prot ? tr("read-out protected") : tr("not protected")),
                                    *prot ? 2 : 1, *prot);
        MemoryArea &o = m_session.area(AreaKind::Option);
        o.device = *opt;
        o.hasDevice = true;
        m_session.notifyChanged(AreaKind::Option);
    });
}

// =============================================================================================
// demo (used for screenshots / first-run exploration)
// =============================================================================================
void MainWindow::runDemo(std::function<void()> then) {
    m_session.setDevice("STM8S105K6");
    for (const auto &p : m_session.probes())
        if (p.kind == ProbeInfo::Simulator) m_session.setProbe(p.id);
    // synthesize a plausible firmware image
    MemoryArea &f = m_session.area(AreaKind::Program);
    QRandomGenerator rng(0x5108);
    const uint8_t vec[] = {0x82, 0x00, 0x80, 0x80};
    for (int v = 0; v < 32; ++v)
        for (int i = 0; i < 4; ++i) f.setByte(v * 4 + i, i == 3 ? uint8_t(0x80 + v * 3) : vec[i]);
    for (int i = 0x80; i < 0x1A40; ++i) f.setByte(i, uint8_t(rng.bounded(256)));
    const QByteArray banner("AST Programmer demo firmware v1.4.2 (c) 2026");
    for (int i = 0; i < banner.size(); ++i) f.setByte(0x1A40 + i, uint8_t(banner[i]));
    f.filePath = QStringLiteral("C:/Projects/thermostat/Release/thermostat.hex");
    f.fileFormat = HexFile::formatName(ImageFormat::IntelHex);
    MemoryArea &e = m_session.area(AreaKind::Data);
    const QByteArray cal("CAL\x01\x10\x27\x00\x64", 8);
    for (int i = 0; i < cal.size(); ++i) e.setByte(i, uint8_t(cal[i]));
    for (int i = 0; i < 64; ++i) e.setByte(0x40 + i, uint8_t(i * 4));
    e.filePath = QStringLiteral("C:/Projects/thermostat/Release/calibration.s19");
    e.fileFormat = HexFile::formatName(ImageFormat::SRecord);
    f.markBaseline();
    e.markBaseline();
    m_session.notifyChanged(AreaKind::Program);
    m_session.notifyChanged(AreaKind::Data);
    m_session.sequence().areas[0] = m_session.sequence().areas[1] = true;
    m_target->refreshSequence();
    refreshAll();
    programAreas({AreaKind::Program, AreaKind::Data}, true);
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(&m_jobs, &JobRunner::finished, this, [this, conn, then](bool, const QString &, const QString &, qint64) {
        disconnect(*conn);
        // show some live edits after verification: amber = edited, red = differs from device
        MemoryArea &fa = m_session.area(AreaKind::Program);
        for (int i = 0x1A40 + 31; i < 0x1A40 + 36; ++i) fa.setByte(i, uint8_t("1.5.0"[i - 0x1A40 - 31]));
        m_session.notifyChanged(AreaKind::Program);
        m_pages[0]->view()->gotoOffset(0x1A00);
        m_pages[0]->view()->gotoOffset(0x1A40 + 28, true, 8);
        if (then) then();
    });
}

// =============================================================================================
// events
// =============================================================================================
void MainWindow::closeEvent(QCloseEvent *e) {
    if (m_jobs.busy()) {
        if (QMessageBox::question(this, tr("Operation running"), tr("An operation is still running. Cancel it and exit?")) != QMessageBox::Yes) {
            e->ignore();
            return;
        }
        m_jobs.cancel();
        // give the worker a moment to unwind cleanly
        QElapsedTimer t;
        t.start();
        while (m_jobs.busy() && t.elapsed() < 3000) QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    // stop auto mode and let a presence check that is in flight release the probe
    if (m_autoState != AutoState::Off) setAutoMode(false);
    {
        QElapsedTimer t;
        t.start();
        while (m_autoPolling && t.elapsed() < 2000) QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    saveSettings();
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (!e->mimeData()->hasUrls()) return;
    e->acceptProposedAction();
    for (auto *p : m_pages) p->setDropHighlight(true);
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent *) {
    for (auto *p : m_pages) p->setDropHighlight(false);
}

void MainWindow::dropEvent(QDropEvent *e) {
    for (auto *p : m_pages) p->setDropHighlight(false);
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile()) openPath(u.toLocalFile());
}

} // namespace ast
