// Drives the STM32 workspace like a user would, against the simulated devices, and watches that the
// window keeps responding all the time. With an argument, screenshots are saved into that folder.
#include "stm32/SimChip.h"
#include "ui/HexView.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include "ui32/ShellWindow.h"
#include "ui32/Stm32Window.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <cstdio>

using namespace ast;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %d: %s\n", __LINE__, #c); std::fflush(stdout); } } while (0)

static bool waitFor(const std::function<bool()> &f, int ms = 30000) {
    QElapsedTimer t;
    t.start();
    while (!f()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents | QEventLoop::AllEvents, 5);
    }
    return true;
}

/// Longest time between two turns of the event loop.
struct Watch : QObject {
    QTimer t;
    QElapsedTimer e;
    qint64 worst = 0;
    Watch() {
        t.setInterval(0);
        t.setTimerType(Qt::PreciseTimer);
        QObject::connect(&t, &QTimer::timeout, this, [this] { worst = std::max(worst, e.restart()); });
    }
    void start() { worst = 0; e.start(); t.start(); }
    qint64 stop() { t.stop(); return worst; }
};

template <class T> static T *child(QWidget *root, const std::function<bool(T *)> &f) {
    for (T *w : root->findChildren<T *>()) if (f(w)) return w;
    return nullptr;
}
static QPushButton *button(QWidget *root, const QString &text) {
    return child<QPushButton>(root, [&](QPushButton *b) { return b->isVisibleTo(root) && b->text().trimmed().remove('&').startsWith(text); });
}
/// Presses a button of the next modal dialog.
static void answer(const QString &text, bool tickFirst = false) {
    auto *t = new QTimer(qApp);
    t->setInterval(20);
    QObject::connect(t, &QTimer::timeout, qApp, [t, text, tickFirst] {
        QWidget *w = QApplication::activeModalWidget();
        if (!w) return;
        for (auto *b : w->findChildren<QPushButton *>()) {
            if (!b->text().remove('&').startsWith(text)) continue;
            if (tickFirst) for (auto *c : w->findChildren<QCheckBox *>()) c->setChecked(true);
            t->stop();
            t->deleteLater();
            b->click();
            return;
        }
    });
    t->start();
}

int main(int argc, char **argv) {
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("AST-tests"); // never touches the settings of the real program
    QApplication::setApplicationName("ui32");
    QSettings().clear();
    if (!stm32::Database::instance().isAvailable()) { std::printf("skipped: no STM32 device files\n"); return 0; }
    Theme::apply(app, true);
    const QString shots = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();

    ShellWindow shell;
    shell.setPersistSettings(false);
    shell.resize(1500, 920);
    shell.setFamily(ShellWindow::Stm32);
    shell.show();
    Stm32Window &w = *shell.stm32();
    Engine *e = w.engine();
    auto shot = [&](const char *name) {
        if (shots.isEmpty()) return;
        waitFor([] { return false; }, 120);
        shell.grab().save(shots + '/' + name + ".png");
    };
    auto idle = [&](int ms = 30000) { return waitFor([&] { return !e->busy(); }, ms); };
    CHECK(waitFor([&] { return w.selectConnection("sim"); }, 8000));
    CHECK(button(&w, "Connect") && button(&w, "Connect")->isEnabled()); // usable as soon as something is chosen
    shot("start");

    QTemporaryDir dir;
    auto file = [&](const QString &name, const Image &img) {
        QFile f(dir.filePath(name));
        if (f.open(QIODevice::WriteOnly)) f.write(HexFile::writeIntelHex(img));
        return dir.filePath(name);
    };
    QByteArray fw(300000, 0);
    for (int i = 0; i < fw.size(); ++i) fw[i] = char(i * 13 + (i >> 8) * 7);

    // ---------------------------------------------------------------- program without connecting first
    Watch watch;
    watch.start();
    w.openPath(file("motor-control.hex", {{0x08000000, fw}}));
    bool started = false;
    w.programNow(false, &started);
    CHECK(started && e->busy());
    waitFor([] { return false; }, 400);
    shot("programming");
    CHECK(idle());
    CHECK(e->isConnected() && e->lastError().isEmpty() && e->info().deviceId == 0x413);
    shot("program");
    const qint64 first = watch.stop();
    std::printf("longest pause of the window while programming: %lld ms\n", first);
    CHECK(first < 150);

    // unchanged file: nothing is written; small change: one sector
    QString last;
    QObject::connect(e, &Engine::logMessage, &shell, [&](int, const QString &m) { last += m + '\n'; });
    w.programNow();
    CHECK(idle());
    CHECK(last.contains("0 of 7 sectors changed"));
    last.clear();

    // ---------------------------------------------------------------- memory: read, edit, write
    w.showTab(1);
    w.findChild<QAction *>();
    HexView *hex = w.findChild<HexView *>();
    QLineEdit *addr = child<QLineEdit>(&w, [](QLineEdit *l) { return l->text() == "0x08000000"; });
    CHECK(hex && addr && button(&w, "Read"));
    button(&w, "Read")->click();
    CHECK(idle());
    CHECK(hex->area() && hex->area()->size() == 0x400 && hex->area()->data == fw.left(0x400));
    hex->writeBytes(0x10, "Hello", "Type");
    CHECK(button(&w, "Write changes")->isEnabled());
    shot("memory");
    button(&w, "Write changes")->click();
    CHECK(idle());
    CHECK(e->lastError().isEmpty());
    CHECK(hex->area()->data.mid(0x10, 5) == "Hello" && hex->area()->data.mid(0x15, 100) == fw.mid(0x15, 100));
    CHECK(!button(&w, "Write changes")->isEnabled());
    // the whole flash: window stays alive with a large area
    watch.start();
    for (QAction *a : w.actions()) if (a->text().contains("whole flash")) a->trigger();
    CHECK(idle(60000));
    CHECK(hex->area()->size() == 1024 * 1024 && hex->area()->data.mid(0x15, 100000) == fw.mid(0x15, 100000));
    const qint64 readPause = watch.stop();
    std::printf("longest pause while reading 1 MB: %lld ms\n", readPause);
    CHECK(readPause < 200);
    // RAM: write is immediate; live view
    addr->setText("0x20000000");
    emit addr->returnPressed();
    CHECK(idle() && e->lastError().isEmpty());
    CHECK(hex->area()->range.start == 0x20000000 && hex->area()->size() == 128 * 1024); // not 1 MB as before
    hex->writeBytes(0, QByteArray::fromHex("01020304"), "Type");
    button(&w, "Write changes")->click();
    CHECK(idle() && hex->area()->data.startsWith(QByteArray::fromHex("01020304")));
    auto flash = std::make_shared<QByteArray>();
    e->run("check", [flash](stm32::Target &x, OpContext &c) { *flash = x.read(0x08000000, 64, c); });
    CHECK(idle() && flash->left(16) == fw.left(16) && flash->mid(16, 5) == "Hello");
    child<QCheckBox>(&w, [](QCheckBox *c) { return c->text() == "Live"; })->setChecked(true);
    waitFor([] { return false; }, 700);
    CHECK(e->isConnected() && !e->busy());
    child<QCheckBox>(&w, [](QCheckBox *c) { return c->text() == "Live"; })->setChecked(false);

    // ---------------------------------------------------------------- option bytes
    w.showTab(2);
    CHECK(waitFor([&] { return !e->busy() && w.findChild<QTreeWidget *>()->topLevelItemCount() > 0; }));
    auto combo = [&](const QString &part) { return child<QComboBox>(w.findChild<QTreeWidget *>(), [&](QComboBox *c) { return c->itemText(c->currentIndex()).contains(part) || c->itemText(0).contains(part); }); };
    QComboBox *bor = combo("BOR");
    CHECK(bor);
    if (bor) {
        const int to = bor->findData(1);
        bor->setCurrentIndex(to);
        emit bor->activated(to);
        shot("options");
        answer("Write option bytes");
        CHECK(button(&w, "Apply 1 change"));
        if (auto *b = button(&w, "Apply 1 change")) b->click();
        CHECK(idle() && e->lastError().isEmpty());
        CHECK(combo("BOR") && combo("BOR")->currentData().toUInt() == 1);
    }

    // ---------------------------------------------------------------- core
    w.showTab(3);
    waitFor([] { return false; }, 700);
    CHECK(button(&w, "Halt")->isEnabled()); // option bytes were written: the firmware runs again
    button(&w, "Reset and halt")->click();
    CHECK(idle());
    QTableWidget *regs = child<QTableWidget>(&w, [](QTableWidget *t) { return t->columnCount() == 4; });
    CHECK(waitFor([&] { return regs->rowCount() > 8; }, 3000));
    regs->item(0, 1)->setText("0x12345678");
    CHECK(idle() && e->lastError().isEmpty());
    CHECK(waitFor([&] { return regs->rowCount() && regs->item(0, 1)->text() == "0x12345678"; }, 3000));
    shot("core");
    button(&w, "Run")->click();
    CHECK(idle() && waitFor([&] { return regs->rowCount() == 0; }, 3000));

    // ---------------------------------------------------------------- SWO: a clear message, no crash
    w.showTab(4);
    button(&w, "Start")->click();
    CHECK(idle() && e->lastError().contains("SWO"));
    shot("swo");

    // ---------------------------------------------------------------- cancel in the middle, then again
    for (int i = 0; i < fw.size(); ++i) fw[i] = char(fw[i] ^ 0x5A);
    w.showTab(0);
    w.openPath(file("motor-control.hex", {{0x08000000, fw}}));
    w.programNow();
    waitFor([] { return false; }, 900);
    QElapsedTimer t;
    t.start();
    e->cancel();
    CHECK(idle(5000));
    std::printf("cancelled after %lld ms: %s\n", t.elapsed(), qPrintable(e->lastError()));
    CHECK(t.elapsed() < 1500 && e->lastError() == "Cancelled" && e->isConnected());
    w.programNow();
    CHECK(idle() && e->lastError().isEmpty());

    // a file that does not fit
    w.openPath(file("wrong.hex", {{0x90000000, "data"}}));
    w.programNow();
    CHECK(idle() && e->lastError().contains("not a memory"));
    shot("error");
    QTableWidget *files = child<QTableWidget>(&w, [](QTableWidget *x) { return x->columnCount() == 5; });
    files->selectRow(1);
    button(&w, "Remove")->click();
    CHECK(files->rowCount() == 1);

    // ---------------------------------------------------------------- production with serial numbers
    w.showTab(5);
    child<QCheckBox>(&w, [](QCheckBox *c) { return c->text().contains("serial number"); })->setChecked(true);
    QLineEdit *serial = child<QLineEdit>(&w, [](QLineEdit *l) { return l->text() == "0x0800FFF0"; });
    serial->setText("0x0807FFF0");
    for (QAction *a : w.actions()) if (a->shortcut() == QKeySequence(Qt::Key_F5)) a->trigger();
    CHECK(idle() && e->lastError().isEmpty());
    QLineEdit *next = child<QLineEdit>(&w, [](QLineEdit *l) { return l->text() == "2"; });
    CHECK(next);
    button(&w, "Automatic mode")->click();
    CHECK(waitFor([&] { return e->busy(); }, 5000) && idle());
    waitFor([] { return false; }, 1500); // the same board must not be programmed twice
    CHECK(next && next->text() == "3");
    shot("production");
    button(&w, "Automatic mode")->click();

    // ---------------------------------------------------------------- protection: refuse, ask, unlock
    e->run("protect", [](stm32::Target &x, OpContext &c) { x.writeOptions({{"RDP", 0x55}}, c); });
    CHECK(idle() && e->info().rdpLevel == 1);
    w.showTab(0);
    answer("Yes");
    w.programNow();
    CHECK(waitFor([&] { return !e->busy() && e->info().rdpLevel == 0; }));
    w.programNow();
    CHECK(idle() && e->lastError().isEmpty());

    // ---------------------------------------------------------------- other devices, theme, switching, disconnect
    e->disconnectTarget();
    CHECK(idle() && !e->isConnected());
    w.setSimulatedDevice(0x468);
    w.programNow();
    CHECK(idle());
    CHECK(e->lastError().contains("not a memory") && e->info().deviceId == 0x468); // 300 KB do not fit into 128 KB
    shell.stm8()->toggleTheme();
    shot("light");
    shell.stm8()->toggleTheme();
    shell.setFamily(ShellWindow::Stm8);
    shot("stm8");
    CHECK(shell.windowTitle().contains("STM8"));
    shell.setFamily(ShellWindow::Stm32);
    CHECK(shell.windowTitle().contains("STM32"));

    // ---------------------------------------------------------------- the file is built again: program by itself
    w.setSimulatedDevice(0x413);
    e->disconnectTarget();
    CHECK(idle());
    w.programNow();
    CHECK(idle() && e->lastError().isEmpty());
    auto *again = child<QCheckBox>(&w, [](QCheckBox *c) { return c->text().startsWith("Program again"); });
    again->setChecked(true);
    fw[20000] = char(~fw[20000]);
    file("motor-control.hex", {{0x08000000, fw}});
    CHECK(waitFor([&] { return e->busy(); }, 5000) && idle() && e->lastError().isEmpty());
    e->run("check", [flash](stm32::Target &x, OpContext &c) { *flash = x.read(0x08000000 + 20000, 1, c); });
    CHECK(idle() && flash->at(0) == fw[20000]);
    again->setChecked(false);

    // ---------------------------------------------------------------- a probe that does not answer for a while
    watch.start();
    e->run("stuck", [](stm32::Target &, OpContext &) { QThread::msleep(1500); });
    CHECK(idle(5000));
    const qint64 stuck = watch.stop();
    std::printf("longest pause while the probe is stuck: %lld ms\n", stuck);
    CHECK(stuck < 150);

    // ---------------------------------------------------------------- unplugged: noticed without any action, then usable again
    bool lost = false;
    QObject::connect(e, &Engine::connectionLost, &shell, [&] { lost = true; });
    auto *link = new stm32::SimLink *;
    e->run("find link", [link](stm32::Target &x, OpContext &) { *link = &dynamic_cast<stm32::SimLink &>(dynamic_cast<stm32::CortexTarget &>(x).link()); });
    CHECK(idle() && e->isConnected() && !lost);
    (*link)->unplugged = true;
    CHECK(waitFor([&] { return lost; }, 8000) && !e->isConnected());
    delete link;
    lost = false;
    shot("lost");
    w.programNow();
    CHECK(idle() && e->lastError().isEmpty() && e->isConnected());
    // in the middle of programming
    for (int i = 0; i < fw.size(); ++i) fw[i] = char(fw[i] + 1);
    w.openPath(file("motor-control.hex", {{0x08000000, fw}}));
    e->run("pull", [&](stm32::Target &x, OpContext &c) {
        auto &l = dynamic_cast<stm32::SimLink &>(dynamic_cast<stm32::CortexTarget &>(x).link());
        x.onSector = [&l](uint32_t, uint32_t, stm32::SectorState s) { if (s == stm32::SectorState::Written) l.unplugged = true; };
        x.program({{0x08000000, fw}}, {}, c);
    });
    CHECK(idle() && !e->lastError().isEmpty());
    std::printf("unplugged while programming: %s\n", qPrintable(e->lastError()));
    CHECK(waitFor([&] { return !e->isConnected() && lost; }, 8000));
    w.programNow();
    CHECK(idle() && e->lastError().isEmpty());

    // closing during a job: asks, cancels, ends quickly
    fw[0] = char(~fw[0]);
    for (int i = 0; i < fw.size(); i += 512) fw[i] = char(fw[i] ^ 1);
    w.openPath(file("motor-control.hex", {{0x08000000, fw}}));
    w.programNow();
    waitFor([] { return false; }, 300);
    CHECK(e->busy());
    answer("Yes");
    t.start();
    CHECK(shell.close());
    std::printf("closed during a job after %lld ms\n", t.elapsed());
    CHECK(t.elapsed() < 4000);
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
