// Developer tool: renders the usage-guide screenshots in docs/guide.
//
// It drives the real MainWindow in-process on Qt's off-screen platform (no real mouse or
// keyboard input, nothing appears on screen). The probe is shown as an ST-LINK/V2 but is served
// by the built-in simulator; real USB probes are not touched. It writes
//   <out>/raw/NN_name.png  - window contents (popups and dialogs composited in place)
//   <out>/shots.json       - window title and the rectangles to highlight on each shot
// tools/annotate_guide.py then adds the title bar and numbered callouts.
//
//   astguide.exe -platform offscreen:configfile=tools/guide_screen.json <out> <example-dir>
#include "hw/Probe.h"
#include "hw/Simulator.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include <QAbstractButton>
#include <QAbstractItemView>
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
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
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

} // namespace

int main(int argc, char *argv[]) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); // Qt dialogs can be answered in-process
    QApplication app(argc, argv);
    // Separate settings so the guide never touches (or depends on) the user's own settings.
    QApplication::setOrganizationName("AST-GuideShots");
    QApplication::setApplicationName("AST Programmer");
    QApplication::setApplicationVersion("1.0.0");
    QApplication::setWindowIcon(Icons::appIcon());
    if (app.arguments().size() < 3) {
        std::fprintf(stderr, "usage: astguide <out-dir> <example-dir>\n");
        return 2;
    }
    g_out = QDir(app.arguments().at(1));
    g_out.mkpath("raw");
    const QDir ex(app.arguments().at(2));
    const QString fw = ex.absoluteFilePath("MyProduct_firmware.hex");
    const QString ee = ex.absoluteFilePath("MyProduct_eeprom.hex");
    const QString proj = ex.absoluteFilePath("MyProduct.astp");
    QFile::remove(proj);
    Theme::apply(app, true);
    // The pictures show an ST-LINK/V2; behind it is the simulator. In this mode real USB probes
    // are never enumerated or opened, so no connected hardware is touched.
    Probes::useStandIn("ST-LINK/V2", "V2J48S7");
    SimulatedLink::setTargetPresent(true);

    const QSize winSize(1560, 1000);
    auto *w = new MainWindow;
    w->setPersistSettings(false);
    w->selectProbe("stlink:guide");
    w->selectDevice("STM8S103F3");
    w->resize(winSize);
    w->move(0, 0);
    w->show();
    QApplication::setActiveWindow(w);
    wait(600);

    // ------------------------------------------------------------------ 1. device
    QComboBox *devCombo = findCombo(w, [](QComboBox *c) { return c->isEditable(); });
    if (!devCombo) { fail("device combo"); return 1; }
    QComboBox *probeCombo = findCombo(w, [](QComboBox *c) { return c->currentText().contains("ST-LINK"); });
    shot(w, "01_start", "Start the app",
         {{rectIn(w, probeCombo), "Probe: your ST-LINK"}, {rectIn(w, devCombo), "Target device"}});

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
                popup->setCurrentIndex(i);
                popup->scrollTo(i);
                const QRect vr = popup->visualRect(i);
                itemRect = globalIn(w, QRect(popup->viewport()->mapToGlobal(vr.topLeft()), vr.size()));
            }
        }
    } else {
        fail("completer popup did not open");
    }
    shot(w, "02_device_search", "Type part of the name and pick the device",
         {{rectIn(w, devCombo), "Type L151"}, {itemRect, "Pick STM8L151G6"}});
    if (popup) popup->hide();
    w->selectDevice("STM8L151G6");
    devCombo->clearFocus();
    wait(400);
    QWidget *devCard = nullptr;
    if (auto *fam = findByText<QLabel>(w, "STM8L")) devCard = parentCard(fam);
    shot(w, "03_device_selected", "Device selected",
         {{rectIn(w, devCombo), "STM8L151G6"}, {rectIn(w, devCard), "Memory map of the device"}});

    // ------------------------------------------------------------------ 2. program file
    QToolButton *openBtn = nullptr;
    for (QToolButton *b : w->findChildren<QToolButton *>())
        if (plain(b->text()) == "Open") openBtn = b;
    auto *tabs = w->findChild<QTabWidget *>();
    answerNextFileDialog(fw);
    if (openBtn) openBtn->click(); else fail("Open button");
    wait(500);
    QLabel *loadedFlash = nullptr;
    for (QLabel *l : tabs->widget(0)->findChildren<QLabel *>())
        if (l->text().startsWith("Loaded")) loadedFlash = l;
    shot(w, "04_program_file", "Load the program (firmware) file",
         {{rectIn(w, openBtn), "Open"}, {rectIn(w, loadedFlash), "Program file loaded"}});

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
    const QRect eeTab = globalIn(w, QRect(tabs->tabBar()->mapToGlobal(tabs->tabBar()->tabRect(1).topLeft()), tabs->tabBar()->tabRect(1).size()));
    shot(w, "05_data_file", "Load the data (EEPROM) file",
         {{rectIn(w, openBtn), "Open again"}, {eeTab, "Data EEPROM tab"}, {rectIn(w, loadedEe), "Data file loaded"}});

    // ------------------------------------------------------------------ 4. security (ROP)
    w->showTab(2);
    wait(300);
    QComboBox *rop = findCombo(w, [](QComboBox *c) { return c->findText("Disabled (level 0)") >= 0; });
    const QRect optTab = globalIn(w, QRect(tabs->tabBar()->mapToGlobal(tabs->tabBar()->tabRect(2).topLeft()), tabs->tabBar()->tabRect(2).size()));
    if (!rop) { fail("ROP combo"); return 1; }
    const int protIdx = rop->findData(0x00);
    rop->showPopup();
    wait(300);
    QRect protItem;
    if (QAbstractItemView *v = rop->view()) {
        v->setCurrentIndex(v->model()->index(protIdx, 0));
        const QRect vr = v->visualRect(v->model()->index(protIdx, 0));
        protItem = globalIn(w, QRect(v->viewport()->mapToGlobal(vr.topLeft()), vr.size()));
    }
    shot(w, "06_rop_choose", "Turn on read-out protection",
         {{optTab, "Option Bytes tab"}, {protItem, "Enabled — read-out blocked"}});
    rop->hidePopup();
    rop->setCurrentIndex(protIdx);
    emit rop->activated(protIdx);
    wait(300);
    QCheckBox *seqOpt = findByText<QCheckBox>(w, "Option Bytes");
    if (seqOpt && !seqOpt->isChecked()) seqOpt->click();
    wait(300);
    QLabel *banner = findByText<QLabel>(w, "Read-out protection is enabled", true);
    shot(w, "07_rop_set", "Protection is set; include Option Bytes in the sequence",
         {{rectIn(w, rop), "ROP enabled"}, {rectIn(w, parentCard(banner)), "Warning shown"},
          {rectIn(w, seqOpt), "Tick Option Bytes"}});

    // ------------------------------------------------------------------ 5. test connection
    w->showTab(0);
    QPushButton *testBtn = findByText<QPushButton>(w, "Test");
    if (testBtn) testBtn->click(); else fail("Test button");
    QLabel *conn = nullptr;
    waitUntil([&] {
        for (QLabel *l : w->findChildren<QLabel *>())
            if (l->text().contains("ST-LINK") && l->text().contains("protected")) { conn = l; return true; }
        return false;
    });
    wait(300);
    shot(w, "08_test", "Test the connection to the chip", {{rectIn(w, testBtn), "Test (F9)"}, {rectIn(w, conn), "Probe, voltage, protection"}});

    // ------------------------------------------------------------------ 6. auto mode
    QPushButton *autoBtn = findByText<QPushButton>(w, "Auto mode: OFF", true);
    if (!autoBtn) { fail("Auto mode button"); return 1; }
    // The first chip asks once to confirm read-out protection. That question runs its own
    // modal event loop, so it is captured and answered from a timer.
    bool confirmed = false;
    auto *watch = new QTimer;
    watch->setInterval(40);
    QObject::connect(watch, &QTimer::timeout, [&, watch] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box) return;
        watch->stop();
        watch->deleteLater();
        QTimer::singleShot(300, box, [&, box] {
            QAbstractButton *yes = nullptr;
            for (QAbstractButton *b : box->buttons())
                if (plain(b->text()) == "Protect device") yes = b;
            const QPoint o = dialogOrigin(w, box);
            shot(w, "09_auto_confirm", "Auto mode: confirm protection once",
                 {{rectIn(w, autoBtn), "Auto mode ON"},
                  {yes ? QRect(o + yes->mapTo(box, QPoint(0, 0)), yes->size()) : QRect(), "Protect device"}});
            confirmed = true;
            if (yes) yes->click(); else box->reject();
        });
    });
    watch->start();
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
    QRect counters;
    for (const char *t : {"PASS", "FAIL", "YIELD"})
        if (QLabel *l = findByText<QLabel>(w, t)) counters |= rectIn(w, l->parentWidget());
    if (auto *log = w->findChild<QPlainTextEdit *>()) std::printf("--- log ---\n%s\n", qPrintable(log->toPlainText()));
    shot(w, "10_auto_pass", "Each chip that is connected is programmed and verified",
         {{rectIn(w, autoBtn), "Auto mode ON"}, {rectIn(w, autoStatus), "Result of the last chip"},
          {counters, "Pass / fail counters"}});
    autoBtn->click(); // auto mode off
    wait(500);

    // ------------------------------------------------------------------ 7. save project
    QAction *saveAct = findAction(w, "Save project");
    QMenu *fileMenu = openMenu(w, "File", saveAct);
    shot(w, "11_save_menu", "Save everything as a project", {{fileMenu ? menuItemRect(w, fileMenu, saveAct) : QRect(), "Save project (Ctrl+Shift+S)"}});
    if (fileMenu) fileMenu->hide();
    w->menuBar()->setActiveAction(nullptr);
    answerNextFileDialog(proj);
    if (saveAct) saveAct->trigger(); else fail("Save project action");
    wait(600);
    if (!QFile::exists(proj)) fail("project file was not written");
    shot(w, "12_saved", "Project saved", {{QRect(0, 0, 1, 1), "TITLE|Project name"}});

    // ------------------------------------------------------------------ 8. reopen (a fresh start)
    delete w;
    wait(300);
    w = new MainWindow;
    w->setPersistSettings(false);
    w->selectProbe("stlink:guide");
    w->selectDevice("STM8S103F3"); // whatever was used last
    w->resize(winSize);
    w->move(0, 0);
    w->show();
    QApplication::setActiveWindow(w);
    wait(600);
    QAction *openProj = findAction(w, "Open project…");
    fileMenu = openMenu(w, "File", openProj);
    shot(w, "13_open_menu", "Next time: open the project", {{fileMenu ? menuItemRect(w, fileMenu, openProj) : QRect(), "Open project… (Ctrl+Shift+O)"}});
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
    QWidget *seqCard = parentCard(findByText<QCheckBox>(w, "Option Bytes"));
    autoBtn = findByText<QPushButton>(w, "Auto mode: OFF", true);
    shot(w, "14_ready", "Project opened: everything is ready",
         {{QRect(0, 0, 1, 1), "TITLE|Project loaded"}, {rectIn(w, devCombo), "Device"}, {rectIn(w, loadedFlash), "Files reloaded"},
          {rectIn(w, seqCard), "Sequence incl. option bytes"}, {rectIn(w, autoBtn), "Start auto mode"}});

    QFile f(g_out.filePath("shots.json"));
    f.open(QIODevice::WriteOnly);
    f.write(QJsonDocument(QJsonObject{{"width", winSize.width()}, {"shots", g_shots}}).toJson());
    f.close();
    delete w;
    QFile::remove(proj); // holds absolute paths of this machine; only needed for the screenshots
    std::printf("%d shots, %d problems\n", int(g_shots.size()), g_failures);
    return g_failures ? 1 : 0;
}
