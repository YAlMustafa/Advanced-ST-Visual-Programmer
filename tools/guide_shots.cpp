// Developer tool: renders the usage-guide screenshots in docs/guide.
//
// It drives the real window in-process on Qt's off-screen platform (no real mouse or keyboard
// input, nothing appears on screen). The probe is shown as an ST-LINK but is served by the
// built-in simulator; real USB probes and ports are neither listed nor opened. It writes
//   <out>/raw/NN_name.png  - window contents (popups and dialogs composited in place)
//   <out>/shots.json       - window title and the rectangles to highlight on each shot
// tools/annotate_guide.py then adds the title bar and numbered callouts.
//
//   astguide.exe -platform offscreen:configfile=tools/guide_screen.json stm8|stm32 <out> <example-dir>
#include "Version.h"
#include "hw/Probe.h"
#include "hw/Simulator.h"
#include "stm32/Connections.h"
#include "stm32/CortexTarget.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"
#include "ui32/ConnectPanel.h"
#include "ui32/ShellWindow.h"
#include "ui32/Stm32Window.h"
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <cstdio>
#include <functional>

using namespace ast;

namespace {

QDir g_out;
QJsonArray g_shots;
int g_failures = 0;

void wait(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 15000) {
    QElapsedTimer t;
    t.start();
    while (!pred()) {
        if (t.elapsed() > timeoutMs) return false;
        wait(50);
    }
    return true;
}

void fail(const QString &what) {
    std::fprintf(stderr, "FAILED: %s\n", qPrintable(what));
    ++g_failures;
}

QString plain(QString s) { return s.remove('&').trimmed(); }

template <class T> T *findByText(QWidget *root, const QString &text, bool contains = false) {
    for (T *w : root->findChildren<T *>()) {
        const QString t = plain(w->text());
        if (contains ? t.contains(text) : t == text) return w;
    }
    return nullptr;
}

QComboBox *findCombo(QWidget *root, const std::function<bool(QComboBox *)> &pred) {
    for (QComboBox *c : root->findChildren<QComboBox *>())
        if (pred(c)) return c;
    return nullptr;
}

/// A highlight mark: rectangle in window coordinates plus callout number and text.
struct Mark {
    QRect rect;
    QString note;
};

QRect rectIn(QWidget *win, QWidget *w) {
    if (!w) return {};
    return QRect(w->mapTo(win, QPoint(0, 0)), w->size());
}

QRect globalIn(QWidget *win, const QRect &global) { return global.translated(-win->mapToGlobal(QPoint(0, 0))); }

/// Window contents with every other visible top-level widget (popups, dialogs) painted in place.
QImage composite(QWidget *win) {
    QImage img = win->grab().toImage();
    QPainter p(&img);
    const QPoint origin = win->mapToGlobal(QPoint(0, 0));
    for (QWidget *t : QApplication::topLevelWidgets()) {
        if (t == win || !t->isVisible() || t->windowType() == Qt::Desktop || t->width() < 4) continue;
        QPoint at = t->mapToGlobal(QPoint(0, 0)) - origin;
        if (t->isWindow() && (t->windowType() == Qt::Dialog || qobject_cast<QDialog *>(t))) {
            // dialogs: centre over the window and draw a frame like the OS would
            at = QPoint((win->width() - t->width()) / 2, (win->height() - t->height()) / 2 - 40);
            p.fillRect(QRect(at, t->size()).adjusted(-1, -1, 1, 1), QColor(255, 255, 255, 60));
        }
        p.drawPixmap(at, t->grab());
    }
    return img;
}

QPoint dialogOrigin(QWidget *win, QWidget *dlg) {
    return QPoint((win->width() - dlg->width()) / 2, (win->height() - dlg->height()) / 2 - 40);
}

void shot(QWidget *win, const QString &name, const QString &caption, const QList<Mark> &marks) {
    QApplication::processEvents();
    wait(150);
    const QImage img = composite(win);
    const QString file = QStringLiteral("raw/%1.png").arg(name);
    if (!img.save(g_out.filePath(file))) fail("save " + file);
    QJsonArray jm;
    for (const Mark &m : marks) {
        if (m.rect.isEmpty()) { fail(name + ": empty mark '" + m.note + "'"); continue; }
        jm.append(QJsonObject{{"x", m.rect.x()}, {"y", m.rect.y()}, {"w", m.rect.width()}, {"h", m.rect.height()},
                              {"note", m.note}});
    }
    g_shots.append(QJsonObject{{"name", name}, {"file", file}, {"title", win->windowTitle()},
                               {"caption", caption}, {"marks", jm}});
    std::printf("shot %s\n", qPrintable(name));
    std::fflush(stdout);
}

/// When the next modal file dialog opens, choose `path` in it.
void answerNextFileDialog(const QString &path) {
    auto *timer = new QTimer;
    timer->setInterval(30);
    QObject::connect(timer, &QTimer::timeout, [timer, path] {
        auto *d = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!d) return;
        timer->stop();
        timer->deleteLater();
        // done() instead of accept(): skips the asynchronous "does it exist" check of the
        // file-system model; getOpen/SaveFileName then return the selected file.
        QTimer::singleShot(300, d, [d, path] {
            if (auto *name = d->findChild<QLineEdit *>("fileNameEdit")) name->setText(QDir::toNativeSeparators(path));
            else d->selectFile(path);
            static_cast<QDialog *>(d)->done(QDialog::Accepted);
        });
    });
    timer->start();
}

void typeInto(QWidget *w, const QString &text) {
    for (QChar ch : text) {
        const int key = ch.isDigit() ? Qt::Key_0 + ch.digitValue() : Qt::Key_A + (ch.toUpper().unicode() - 'A');
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(ch));
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, QString(ch));
        QApplication::sendEvent(w, &press);
        QApplication::sendEvent(w, &release);
        wait(40);
    }
}

QAction *findAction(QWidget *win, const QString &text) {
    for (QAction *a : win->findChildren<QAction *>())
        if (plain(a->text()) == text) return a;
    return nullptr;
}

QMenu *openMenu(QMainWindow *win, const QString &title, QAction *highlight) {
    for (QAction *a : win->menuBar()->actions()) {
        if (plain(a->text()) != title || !a->menu()) continue;
        QMenu *m = a->menu();
        const QRect r = win->menuBar()->actionGeometry(a);
        win->menuBar()->setActiveAction(a);
        m->popup(win->menuBar()->mapToGlobal(r.bottomLeft()));
        wait(250);
        if (highlight) m->setActiveAction(highlight);
        wait(100);
        return m;
    }
    return nullptr;
}

QRect menuItemRect(QWidget *win, QMenu *m, QAction *a) {
    return globalIn(win, QRect(m->mapToGlobal(m->actionGeometry(a).topLeft()), m->actionGeometry(a).size()));
}

QWidget *parentCard(QWidget *w) {
    for (QWidget *p = w; p; p = p->parentWidget())
        if (p->objectName().startsWith("card") || p->objectName().startsWith("banner")) return p;
    return w;
}

QRect segment(QWidget *win, QWidget *workspace, const QString &text) {
    for (QAbstractButton *b : workspace->findChildren<QAbstractButton *>())
        if (b->objectName() == "segment" && plain(b->text()) == text) return rectIn(win, b);
    return {};
}

/// Opens a window like the one a user has on a normal screen.
ShellWindow *openWindow(ShellWindow::Family family) {
    auto *shell = new ShellWindow;
    shell->setPersistSettings(false);
    shell->setFamily(family);
    shell->resize(1400, 920);
    shell->move(0, 0);
    return shell;
}

void showWindow(ShellWindow *shell) {
    shell->show();
    QApplication::setActiveWindow(shell);
    wait(600);
}

QRect tabRect(QWidget *win, QTabWidget *tabs, int i) {
    const QRect r = tabs->tabBar()->tabRect(i);
    return globalIn(win, QRect(tabs->tabBar()->mapToGlobal(r.topLeft()), r.size()));
}

QToolButton *toolButton(QWidget *root, const QString &text) {
    for (QToolButton *b : root->findChildren<QToolButton *>())
        if (plain(b->text()) == text && b->isVisibleTo(root)) return b;
    return nullptr;
}

QPushButton *pushButton(QWidget *root, const QString &text) {
    for (QPushButton *b : root->findChildren<QPushButton *>())
        if (plain(b->text()).startsWith(text) && b->isVisibleTo(root)) return b;
    fail("button " + text);
    return nullptr;
}

/// The first visible label that contains one of the texts.
QLabel *labelWith(QWidget *root, const QStringList &texts) {
    for (QLabel *l : root->findChildren<QLabel *>())
        for (const QString &t : texts)
            if (l->isVisible() && l->text().contains(t)) return l;
    return nullptr;
}

QRect counters(QWidget *win, QWidget *root) {
    QRect r;
    for (const char *t : {"PASS", "FAIL", "YIELD"})
        for (QLabel *l : root->findChildren<QLabel *>())
            if (l->isVisible() && l->text().compare(QLatin1String(t), Qt::CaseInsensitive) == 0) { r |= rectIn(win, l->parentWidget()); break; }
    return r;
}

/// Takes a picture of the next message box or dialog (which runs its own event loop) and presses a button.
void answerNextDialog(QWidget *win, const QString &button, const std::function<void(QRect)> &picture, bool *done) {
    auto *watch = new QTimer;
    watch->setInterval(40);
    QObject::connect(watch, &QTimer::timeout, watch, [=] {
        auto *box = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!box) return;
        watch->stop();
        watch->deleteLater();
        QTimer::singleShot(300, box, [=] {
            QAbstractButton *yes = nullptr;
            for (QAbstractButton *b : box->findChildren<QAbstractButton *>())
                if (plain(b->text()) == button) yes = b;
            if (picture) picture(yes ? QRect(dialogOrigin(win, box) + yes->mapTo(box, QPoint(0, 0)), yes->size()) : QRect());
            *done = true;
            if (yes) yes->click(); else { fail("button " + button); box->reject(); }
        });
    });
    watch->start();
}

// ================================================================================================ STM8

void stm8Shots(const QDir &ex) {
    const QString fw = ex.absoluteFilePath("MyProduct_firmware.hex");
    const QString ee = ex.absoluteFilePath("MyProduct_eeprom.hex");
    const QString proj = ex.absoluteFilePath("MyProduct.astp");
    QFile::remove(proj);
    ShellWindow *win = openWindow(ShellWindow::Stm8);
    MainWindow *w = win->stm8();
    w->selectProbe("stlink:guide");
    w->selectDevice("STM8S103F3");
    showWindow(win);

    // ------------------------------------------------------------------ 1. device
    QComboBox *devCombo = findCombo(w, [](QComboBox *c) { return c->isEditable(); });
    if (!devCombo) { fail("device combo"); return; }
    QComboBox *probeCombo = findCombo(w, [](QComboBox *c) { return c->currentText().contains("ST-LINK"); });
    shot(win, "stm8_01_start", "Start the app",
         {{segment(win, w, "STM8"), "STM8"}, {rectIn(win, probeCombo), "Probe: your ST-LINK"}, {rectIn(win, devCombo), "Target device"}});

    devCombo->lineEdit()->setFocus();
    devCombo->lineEdit()->selectAll();
    typeInto(devCombo->lineEdit(), "L151");
    wait(300);
    QAbstractItemView *popup = devCombo->completer()->popup();
    QRect itemRect;
    if (popup && popup->isVisible()) {
        auto *model = popup->model();
        for (int r = 0; r < model->rowCount(); ++r) {
            const QModelIndex i = model->index(r, 0);
            if (i.data().toString() == "STM8L151G6") {
                {   // highlighting completes the text in the box: show what was typed
                    const QSignalBlocker quiet(devCombo->completer());
                    popup->setCurrentIndex(i);
                }
                devCombo->lineEdit()->setText("L151");
                popup->scrollTo(i);
                const QRect vr = popup->visualRect(i);
                itemRect = globalIn(win, QRect(popup->viewport()->mapToGlobal(vr.topLeft()), vr.size()));
            }
        }
    } else {
        fail("completer popup did not open");
    }
    shot(win, "stm8_02_device_search", "Type part of the name and pick the device",
         {{rectIn(win, devCombo), "Type L151"}, {itemRect, "Pick STM8L151G6"}});
    if (popup) popup->hide();
    w->selectDevice("STM8L151G6");
    devCombo->clearFocus();
    wait(400);
    QWidget *devCard = nullptr;
    if (auto *fam = findByText<QLabel>(w, "STM8L")) devCard = parentCard(fam);
    shot(win, "stm8_03_device_selected", "Device selected",
         {{rectIn(win, devCombo), "STM8L151G6"}, {rectIn(win, devCard), "Memories of the device"}});

    // ------------------------------------------------------------------ 2. program file
    QToolButton *openBtn = toolButton(w, "Open");
    auto *tabs = w->findChild<QTabWidget *>();
    answerNextFileDialog(fw);
    if (openBtn) openBtn->click(); else fail("Open button");
    wait(500);
    QLabel *loadedFlash = nullptr;
    for (QLabel *l : tabs->widget(0)->findChildren<QLabel *>())
        if (l->text().startsWith("Loaded")) loadedFlash = l;
    shot(win, "stm8_04_program_file", "Load the program (firmware) file",
         {{rectIn(win, openBtn), "Open"}, {rectIn(win, loadedFlash), "Program file loaded"}});

    // ------------------------------------------------------------------ 3. data file
    // Same Open button as the program file: the file's addresses (0x1000…) put it in the EEPROM.
    answerNextFileDialog(ee);
    if (openBtn) openBtn->click(); else fail("Open button");
    wait(600);
    w->showTab(1);
    wait(300);
    QWidget *eePage = tabs->widget(1);
    QLabel *loadedEe = nullptr;
    for (QLabel *l : eePage->findChildren<QLabel *>())
        if (l->text().startsWith("Loaded")) loadedEe = l;
    if (!loadedEe || loadedEe->text().startsWith("Loaded 0")) fail("EEPROM file did not load into the data EEPROM");
    const QRect eeTab = tabRect(win, tabs, 1);
    shot(win, "stm8_05_data_file", "Load the data (EEPROM) file",
         {{rectIn(win, openBtn), "Open again"}, {eeTab, "Data EEPROM tab"}, {rectIn(win, loadedEe), "Data file loaded"}});

    // ------------------------------------------------------------------ 4. security (ROP)
    w->showTab(2);
    wait(300);
    QComboBox *rop = findCombo(w, [](QComboBox *c) { return c->findText("Disabled (level 0)") >= 0; });
    const QRect optTab = tabRect(win, tabs, 2);
    if (!rop) { fail("ROP combo"); return; }
    const int protIdx = rop->findData(0x00);
    rop->showPopup();
    wait(300);
    QRect protItem;
    if (QAbstractItemView *v = rop->view()) {
        v->setCurrentIndex(v->model()->index(protIdx, 0));
        const QRect vr = v->visualRect(v->model()->index(protIdx, 0));
        protItem = globalIn(win, QRect(v->viewport()->mapToGlobal(vr.topLeft()), vr.size()) & QRect(v->window()->mapToGlobal(QPoint(0, 0)), v->window()->size()));
    }
    shot(win, "stm8_06_rop_choose", "Turn on read-out protection",
         {{optTab, "Option bytes tab"}, {protItem, "Enabled — read-out blocked"}});
    rop->hidePopup();
    rop->setCurrentIndex(protIdx);
    emit rop->activated(protIdx);
    wait(300);
    QCheckBox *seqOpt = findByText<QCheckBox>(w, "Option bytes");
    if (seqOpt && !seqOpt->isChecked()) seqOpt->click();
    wait(300);
    QLabel *banner = findByText<QLabel>(w, "Read-out protection is enabled", true);
    shot(win, "stm8_07_rop_set", "Protection is set; tick Option bytes",
         {{rectIn(win, rop), "ROP enabled"}, {rectIn(win, parentCard(banner)), "Warning shown"},
          {rectIn(win, seqOpt), "Tick Option bytes"}});

    // ------------------------------------------------------------------ 5. test connection
    w->showTab(0);
    QPushButton *testBtn = pushButton(w, "Test connection");
    if (testBtn) testBtn->click(); else fail("Test button");
    QLabel *conn = nullptr;
    waitUntil([&] {
        for (QLabel *l : w->findChildren<QLabel *>())
            if (l->text().contains("ST-LINK") && l->text().contains("protected")) { conn = l; return true; }
        return false;
    });
    wait(300);
    shot(win, "stm8_08_test", "Test the connection to the chip", {{rectIn(win, testBtn), "Test connection (F9)"}, {rectIn(win, conn), "Probe and protection"}});

    // ------------------------------------------------------------------ 6. automatic mode
    QAction *prodAct = findAction(w, "Production panel");
    QMenu *viewMenu = openMenu(w, "View", prodAct);
    shot(win, "stm8_09_production_menu", "Open the production panel", {{viewMenu ? menuItemRect(win, viewMenu, prodAct) : QRect(), "Production panel (Ctrl+P)"}});
    if (viewMenu) viewMenu->hide();
    w->menuBar()->setActiveAction(nullptr);
    if (prodAct) prodAct->trigger();
    wait(400);
    QPushButton *autoBtn = pushButton(w, "Automatic mode");
    if (!autoBtn) { fail("Automatic mode button"); return; }
    // The first chip asks once to confirm read-out protection. That question runs its own
    // modal event loop, so it is captured and answered from a timer.
    bool confirmed = false;
    answerNextDialog(win, "Protect device", [=](QRect yes) {
        shot(win, "stm8_10_auto_confirm", "Automatic mode: confirm protection once", {{rectIn(win, autoBtn), "Automatic mode is on"}, {yes, "BELOW|Protect device"}});
    }, &confirmed);
    autoBtn->click();
    if (!waitUntil([&] { return confirmed; }, 30000)) fail("protection confirmation did not appear");
    QLabel *autoStatus = nullptr;
    QLabel *passValue = nullptr;
    QLabel *passTitle = findByText<QLabel>(w, "PASS"); // counter heading; its value label is next to it
    if (passTitle) passValue = passTitle->parentWidget()->findChildren<QLabel *>().value(1);
    if (!waitUntil([&] { return passValue && passValue->text() == "1"; }, 30000)) fail("first chip did not pass");
    // a second chip: remove the first one, attach the next
    wait(500);
    SimulatedLink::setTargetPresent(false);
    wait(2500);
    SimulatedLink::setTargetPresent(true);
    if (!waitUntil([&] { return passValue && passValue->text() == "2"; }, 40000)) fail("second chip did not pass");
    w->showTab(0);
    wait(800);
    for (QLabel *l : w->findChildren<QLabel *>())
        if (l->text().contains("PASS —") || l->text().contains("PASS (")) autoStatus = l;
    shot(win, "stm8_11_auto_pass", "Each chip that is connected is programmed and verified",
         {{rectIn(win, autoBtn), "Automatic mode is on"}, {rectIn(win, autoStatus), "Result of the last chip"},
          {counters(win, w), "Pass / fail counters"}});
    autoBtn->click(); // automatic mode off
    wait(500);

    // ------------------------------------------------------------------ 7. save project
    QAction *saveAct = findAction(w, "Save project");
    QMenu *fileMenu = openMenu(w, "File", saveAct);
    shot(win, "stm8_12_save_menu", "Save everything as a project", {{fileMenu ? menuItemRect(win, fileMenu, saveAct) : QRect(), "Save project (Ctrl+Shift+S)"}});
    if (fileMenu) fileMenu->hide();
    w->menuBar()->setActiveAction(nullptr);
    answerNextFileDialog(proj);
    if (saveAct) saveAct->trigger(); else fail("Save project action");
    wait(600);
    if (!QFile::exists(proj)) fail("project file was not written");
    shot(win, "stm8_13_saved", "Project saved", {{QRect(0, 0, 1, 1), "TITLE|Project name"}});

    // ------------------------------------------------------------------ 8. reopen (a fresh start)
    delete win;
    wait(300);
    win = openWindow(ShellWindow::Stm8);
    w = win->stm8();
    w->selectProbe("stlink:guide");
    w->selectDevice("STM8S103F3"); // whatever was used last
    showWindow(win);
    QAction *openProj = findAction(w, "Open project…");
    fileMenu = openMenu(w, "File", openProj);
    shot(win, "stm8_14_open_menu", "Next time: open the project", {{fileMenu ? menuItemRect(win, fileMenu, openProj) : QRect(), "Open project… (Ctrl+Shift+O)"}});
    if (fileMenu) fileMenu->hide();
    w->menuBar()->setActiveAction(nullptr);
    answerNextFileDialog(proj);
    if (openProj) openProj->trigger(); else fail("Open project action");
    wait(800);
    for (auto *d : w->findChildren<QDockWidget *>())
        if (d->objectName() == "prodDock") d->show();
    wait(400);
    devCombo = findCombo(w, [](QComboBox *c) { return c->isEditable(); });
    tabs = w->findChild<QTabWidget *>();
    loadedFlash = nullptr;
    for (QLabel *l : tabs->widget(0)->findChildren<QLabel *>())
        if (l->text().startsWith("Loaded")) loadedFlash = l;
    QWidget *seqCard = parentCard(findByText<QCheckBox>(w, "Option bytes"));
    autoBtn = pushButton(w, "Automatic mode");
    shot(win, "stm8_15_ready", "Project opened: everything is ready",
         {{QRect(0, 0, 1, 1), "TITLE|Project loaded"}, {rectIn(win, devCombo), "Device"}, {rectIn(win, loadedFlash), "Files reloaded"},
          {rectIn(win, seqCard), "What to program"}, {rectIn(win, autoBtn), "Start automatic mode"}});

    // ------------------------------------------------------------------ a single board, and the other options
    auto *panel = w->findChild<ActionPanel *>();
    for (auto *d : w->findChildren<QDockWidget *>())
        if (d->objectName() == "prodDock") d->hide();
    Disclosure *more = w->findChild<Disclosure *>();
    more->setOpen(true);
    wait(200);
    confirmed = false;
    answerNextDialog(win, "Protect device", {}, &confirmed); // asked once per start of the program
    panel->button()->click();
    if (!waitUntil([&] { return !panel->isBusy(); }, 30000)) fail("programming one board");
    wait(300);
    QScrollArea *area = nullptr;
    for (QWidget *p = more; p && !area; p = p->parentWidget()) area = qobject_cast<QScrollArea *>(p);
    if (!area) { fail("the left panel does not scroll"); return; }
    area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
    wait(100);
    shot(win, "stm8_16_single", "Program a single board",
         {{rectIn(win, panel->button()), "Program & Verify (F5)"}, {rectIn(win, more) & rectIn(win, area->viewport()), "More options"}});
    delete win;
    QFile::remove(proj); // holds absolute paths of this machine; only needed for the screenshots
}

// ================================================================================================ STM32

void stm32Shots(const QDir &ex) {
    const QString fw = ex.absoluteFilePath("MyProduct_stm32.hex");
    ShellWindow *win = openWindow(ShellWindow::Stm32);
    Stm32Window *w = win->stm32();
    Engine *e = w->engine();
    auto *con = w->findChild<ConnectPanel *>();
    auto *panel = w->findChild<ActionPanel *>();
    auto *tabs = w->findChild<QTabWidget *>();
    auto idle = [&](const QString &what, bool ok = true) {
        wait(100);
        if (!waitUntil([&] { return !e->busy(); }, 30000)) fail(what + ": does not end");
        else if (e->lastError().isEmpty() != ok) fail(what + ": " + e->lastError());
        wait(250);
    };
    showWindow(win);
    w->selectConnection("stlink:guide");
    wait(300);

    // ------------------------------------------------------------------ connection
    QComboBox *probe = findCombo(con, [](QComboBox *c) { return c->currentText().contains("ST-LINK"); });
    shot(win, "stm32_01_start", "Start the app",
         {{segment(win, w, "STM32"), "STM32"}, {rectIn(win, probe), "Connection: your ST-LINK"}, {rectIn(win, tabs->widget(0)->findChild<EmptyState *>()), "CORNER|Drop your firmware here"}});
    Disclosure *settings = con->findChild<Disclosure *>();
    settings->setOpen(true);
    wait(200);
    shot(win, "stm32_02_settings", "Settings of the debug connection", {{rectIn(win, settings), "Settings"}});
    w->selectConnection("uart:com5");
    wait(200);
    shot(win, "stm32_03_uart", "The bootloader over a serial port",
         {{rectIn(win, probe), "The COM port"}, {rectIn(win, settings), "Speed and bootloader start"}});
    settings->setOpen(false);
    w->selectConnection("stlink:guide");

    // ------------------------------------------------------------------ firmware
    answerNextFileDialog(fw);
    if (QToolButton *add = toolButton(w, "Add files")) add->click(); else fail("Add files");
    wait(500);
    QTableWidget *files = nullptr;
    for (auto *t : w->findChildren<QTableWidget *>()) if (t->columnCount() == 5) files = t;
    shot(win, "stm32_04_file", "Add the firmware file",
         {{rectIn(win, toolButton(w, "Add files")), "Add files"}, {rectIn(win, files), "BELOW|The file and its address"}, {rectIn(win, panel->button()), "Ready"}});
    panel->button()->click();
    idle("program");
    QLabel *done = labelWith(panel, {"Done in"});
    QWidget *map = labelWith(w, {"FLASH OF THE DEVICE", "Flash of the device"});
    map = map ? map->parentWidget() : nullptr;
    QWidget *card = nullptr;
    if (QLabel *n = labelWith(con, {"STM32F4"})) card = parentCard(n);
    shot(win, "stm32_05_done", "Programmed and verified",
         {{rectIn(win, panel->button()), "Program & Verify (F5)"}, {rectIn(win, done), "Result"}, {rectIn(win, card), "The device that was found"}, {rectIn(win, map), "CORNER|Sectors of the flash"}});
    Disclosure *more = tabs->widget(0)->findChild<Disclosure *>();
    more->setOpen(true);
    shot(win, "stm32_06_options", "More options for programming", {{rectIn(win, more), "More options"}});
    more->setOpen(false);

    // ------------------------------------------------------------------ option bytes, protection
    w->showTab(2);
    idle("read option bytes");
    QTreeWidget *tree = tabs->widget(2)->findChild<QTreeWidget *>();
    QComboBox *rdp = findCombo(tree, [](QComboBox *c) { return c->findData(0xAAu) >= 0 && c->findData(0xCCu) >= 0; });
    if (!rdp) { fail("RDP"); return; }
    int level1 = -1;
    for (int i = 0; i < rdp->count(); ++i) if (rdp->itemData(i).toUInt() != 0xAA && rdp->itemData(i).toUInt() != 0xCC) level1 = i;
    rdp->setCurrentIndex(level1);
    emit rdp->activated(level1);
    wait(200);
    QPushButton *use = pushButton(w, "Use when programming"), *apply = pushButton(w, "Apply");
    shot(win, "stm32_07_protect", "Turn on read-out protection",
         {{tabRect(win, tabs, 2), "Option bytes tab"}, {rectIn(win, rdp), "RDP: level 1"}, {rectIn(win, use), "For every board"}, {rectIn(win, apply), "Only this board"}});
    bool asked = false;
    answerNextDialog(win, "Write option bytes", {}, &asked);
    apply->click();
    if (!waitUntil([&] { return asked; })) fail("option bytes are not confirmed");
    idle("write option bytes");
    if (e->info().rdpLevel != 1) fail("not protected");
    w->showTab(0);
    wait(300);
    shot(win, "stm32_08_protected", "A protected device", {{rectIn(win, labelWith(con, {"Read-out protected"})), "Protected"}, {rectIn(win, pushButton(con, "Remove protection")), "Remove protection"}});
    asked = false;
    answerNextDialog(win, "Yes", {}, &asked);
    pushButton(con, "Remove protection")->click();
    if (!waitUntil([&] { return asked; })) fail("removing is not confirmed");
    idle("remove protection");
    if (e->info().rdpLevel != 0) fail("still protected");
    panel->button()->click();
    idle("program again");

    // ------------------------------------------------------------------ memory, core, SWO
    w->showTab(1);
    QWidget *mem = tabs->widget(1);
    QLineEdit *addr = nullptr, *size = nullptr;
    for (auto *l : mem->findChildren<QLineEdit *>()) { if (l->text() == "0x08000000") addr = l; if (l->text() == "0x400") size = l; }
    if (!addr || !size) { fail("address fields"); return; }
    addr->setText("0x08000180"); // the program and a text
    pushButton(mem, "Read")->click();
    idle("read memory");
    shot(win, "stm32_09_memory", "Read any memory",
         {{rectIn(win, addr) | rectIn(win, size), "Address and size"}, {rectIn(win, pushButton(mem, "Read")), "Read"}, {rectIn(win, findByText<QCheckBox>(mem, "Live")), "Live"}, {rectIn(win, pushButton(mem, "Compare with file")), "Compare"}});
    w->showTab(3);
    wait(500);
    pushButton(w->findChildren<QTabWidget *>().first()->widget(3), "Halt")->click();
    idle("halt");
    // The simulator does not run user firmware: give the registers values as in a running program.
    e->run("registers", [](stm32::Target &t, OpContext &) {
        const QList<QPair<QString, uint32_t>> values{{"R0", 0x20000000}, {"R1", 0x0001A2C4}, {"R2", 0x35}, {"SP", 0x2001FFC8}, {"LR", 0x080001A9}, {"PC", 0x08000192}};
        for (const auto &v : values) dynamic_cast<stm32::CortexTarget &>(t).setRegister(v.first, v.second);
    });
    idle("set registers");
    wait(500);
    QTableWidget *regs = tabs->widget(3)->findChild<QTableWidget *>();
    QLabel *fault = labelWith(tabs->widget(3), {"FAULT ANALYSIS", "Fault analysis"});
    shot(win, "stm32_10_core", "Stop the core and look inside",
         {{rectIn(win, pushButton(tabs->widget(3), "Halt")) | rectIn(win, pushButton(tabs->widget(3), "Reset and halt")), "Halt, run, step"}, {rectIn(win, regs), "Registers"}, {rectIn(win, parentCard(fault)), "Fault analysis"}});
    pushButton(tabs->widget(3), "Run")->click();
    idle("run");
    w->showTab(4);
    wait(200);
    pushButton(tabs->widget(4), "Start")->click();
    wait(1900);
    shot(win, "stm32_11_swo", "Output of printf", {{rectIn(win, pushButton(tabs->widget(4), "Stop")), "Start / stop"}});
    pushButton(tabs->widget(4), "Stop")->click();
    idle("SWO");
    e->disconnectTarget();
    idle("disconnect");

    // ------------------------------------------------------------------ production
    w->showTab(5);
    QWidget *prod = tabs->widget(5);
    QCheckBox *serial = nullptr;
    for (auto *c : prod->findChildren<QCheckBox *>()) if (c->text().contains("serial number")) serial = c;
    if (!serial) { fail("serial number"); return; }
    serial->setChecked(true);
    for (auto *l : prod->findChildren<QLineEdit *>()) { if (qobject_cast<QAbstractSpinBox *>(l->parentWidget())) continue; if (l->text() == "0x0800FFF0") l->setText("0x0800BFF0"); else if (l->text() == "1") l->setText("1041"); }
    QPushButton *automatic = pushButton(prod, "Automatic mode");
    QListWidget *history = prod->findChild<QListWidget *>();
    for (int board = 1; board <= 3; ++board) {
        stm32::Connections::setStandInBoard(board);
        if (board == 1) automatic->click();
        if (!waitUntil([&] { return history->count() == board; }, 20000)) fail(QStringLiteral("board %1 was not programmed").arg(board));
        wait(300);
        if (board == 3) break;
        stm32::Connections::setStandInBoard(0);
        if (!waitUntil([&] { return labelWith(prod, {"Ready for the next board"}); }, 10000)) fail("the board is not seen as removed");
    }
    shot(win, "stm32_12_production", "One board after another",
         {{rectIn(win, automatic), "Automatic mode"}, {rectIn(win, labelWith(prod, {"PASS\nTake"})), "Result"}, {counters(win, prod), "Counters"}, {rectIn(win, parentCard(serial)), "Serial numbers"}});
    automatic->click();
    e->disconnectTarget();
    wait(300);
    waitUntil([&] { return !e->busy(); });

    // ------------------------------------------------------------------ project
    w->showTab(0);
    QAction *saveAct = findAction(w, "Save project");
    QMenu *fileMenu = openMenu(w, "File", saveAct);
    shot(win, "stm32_14_project", "Save everything as a project",
         {{fileMenu ? menuItemRect(win, fileMenu, saveAct) : QRect(), "Save project (Ctrl+Shift+S)"}, {fileMenu ? menuItemRect(win, fileMenu, findAction(w, "Open project…")) : QRect(), "Next time: Open project…"}});
    if (fileMenu) fileMenu->hide();
    w->menuBar()->setActiveAction(nullptr);

    // ------------------------------------------------------------------ the device does not answer
    stm32::Connections::setStandInBoard(0);
    w->showTab(0);
    pushButton(con, "Connect")->click();
    idle("connect without a board", false);
    settings->setOpen(true);
    wait(200);
    shot(win, "stm32_13_no_answer", "The device does not answer",
         {{rectIn(win, labelWith(con, {"No STM32 found"})), "What is wrong"}, {rectIn(win, settings), "Try mode Under reset"}, {rectIn(win, pushButton(con, "Try again")), "Try again"}});
    delete win;
}

} // namespace

int main(int argc, char *argv[]) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); // Qt dialogs can be answered in-process
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 4 || (args[1] != "stm8" && args[1] != "stm32")) {
        std::fprintf(stderr, "usage: astguide stm8|stm32 <out-dir> <example-dir>\n");
        return 2;
    }
    // Separate settings so the guide never touches (or depends on) the user's own settings.
    QApplication::setOrganizationName("AST-GuideShots");
    QApplication::setApplicationName("AST Programmer " + args[1]);
    QSettings().clear();
    QApplication::setApplicationVersion(AST_VERSION);
    QApplication::setWindowIcon(Icons::appIcon());
    g_out = QDir(args[2]);
    g_out.mkpath("raw");
    Theme::apply(app, true);
    // The pictures show an ST-LINK; behind it is the simulator. In this mode real USB probes and
    // ports are never enumerated or opened, so no connected hardware is touched.
    Probes::useStandIn("ST-LINK/V2", "V2J48S7");
    stm32::Connections::useStandIn("ST-LINK/V3", "V3J16");
    SimulatedLink::setTargetPresent(true);
    args[1] == "stm8" ? stm8Shots(QDir(args[3])) : stm32Shots(QDir(args[3]));

    QFile f(g_out.filePath("shots.json"));
    if (!f.open(QIODevice::WriteOnly)) fail("shots.json");
    f.write(QJsonDocument(QJsonObject{{"shots", g_shots}}).toJson());
    f.close();
    std::printf("%d shots, %d problems\n", int(g_shots.size()), g_failures);
    return g_failures ? 1 : 0;
}
