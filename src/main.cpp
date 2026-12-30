#include "Version.h"
#include "ui/MainWindow.h"
#include "ui32/ShellWindow.h"
#include "ui32/Stm32Window.h"
#include "ui/Theme.h"
#include "ui/Icons.h"
#include "hw/Simulator.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDockWidget>
#include <QScreen>
#include <QSettings>
#include <QTimer>

int main(int argc, char *argv[]) {
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("AST");
    QApplication::setApplicationName("AST Programmer");
    QApplication::setApplicationVersion(AST_VERSION);
    QApplication::setWindowIcon(ast::Icons::appIcon());

    QCommandLineParser cli;
    cli.setApplicationDescription("STM8 and STM32 programmer with native ST-LINK support");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption shot("screenshot", "Save a screenshot of the main window to <file> and exit.", "file");
    QCommandLineOption demo("demo", "Load demo data and run a simulated program & verify.");
    QCommandLineOption tab("tab", "Initial tab (STM8: 0 flash, 1 eeprom, 2 options; STM32: 0 program … 5 production).", "index", "0");
    QCommandLineOption light("light", "Start with the light theme.");
    QCommandLineOption size("size", "Window size WxH (screenshot mode).", "size", "1500x920");
    QCommandLineOption palette("palette", "Open the command palette (screenshot mode).");
    QCommandLineOption prod("production", "Show the production panel.");
    QCommandLineOption fault("sim-fault", "Simulator fault injection: comma-separated hex addresses that ignore writes.", "addrs");
    QCommandLineOption stopDiff("stop-on-diff", "Stop the sequence at the first verify difference (default: continue).");
    QCommandLineOption device({"d", "device"}, "Target device, e.g. STM8L151G6.", "name");
    QCommandLineOption simAuto("sim-auto-test", "Test auto mode on the simulator: attach and remove <n> virtual chips "
                                                "(plus one contact bounce), then exit.", "n");
    QCommandLineOption autoMode("auto", "Start in auto mode: program every chip as soon as it is connected.");
    QCommandLineOption fam32("stm32", "Open the STM32 workspace.");
    QCommandLineOption fam8("stm8", "Open the STM8 workspace.");
    QCommandLineOption conn("connection", "STM32 connection: stlink, jlink, dfu, sim, a COM port or part of a serial number.", "name");
    cli.addOptions({fam32, fam8, conn, shot, demo, tab, light, size, palette, prod, fault, stopDiff, device, simAuto, autoMode});
    cli.addPositionalArgument("file", "Firmware or project file to open.");
    cli.process(app);

    const bool dark = cli.isSet(light) ? false : QSettings().value("theme", "dark").toString() != "light";
    ast::Theme::apply(app, dark);

    if (cli.isSet(fault)) {
        QVector<uint32_t> addrs;
        for (const QString &a : cli.value(fault).split(',', Qt::SkipEmptyParts))
            addrs << a.trimmed().remove("0x").toUInt(nullptr, 16);
        ast::SimulatedLink::setStuckAddresses(addrs);
    }

    ast::ShellWindow shell;
    ast::MainWindow &w = *shell.stm8();
    ast::Stm32Window &w32 = *shell.stm32();
    if (cli.isSet(fam32) || cli.isSet(conn)) shell.setFamily(ast::ShellWindow::Stm32);
    if (cli.isSet(fam8) || cli.isSet(device) || cli.isSet(autoMode) || cli.isSet(simAuto)) shell.setFamily(ast::ShellWindow::Stm8);
    const bool stm32 = shell.family() == ast::ShellWindow::Stm32;
    if (cli.isSet(conn)) QTimer::singleShot(1500, &shell, [&] { w32.selectConnection(cli.value(conn)); });
    if (cli.isSet(stopDiff)) w.setStopOnVerifyFail(true);
    if (cli.isSet(device)) w.selectDevice(cli.value(device));
    if (cli.isSet(shot)) {
        shell.setPersistSettings(false);
        const QStringList wh = cli.value(size).split('x');
        if (wh.size() == 2) shell.resize(wh[0].toInt(), wh[1].toInt());
        shell.move(40, 40);
    }
    shell.show();
    for (const QString &f : cli.positionalArguments()) stm32 ? w32.openPath(f) : w.openPath(f);
    if (cli.isSet(autoMode) && !cli.isSet(simAuto)) QTimer::singleShot(300, &w, [&w] { w.startAutoMode(); });
    if (cli.isSet(simAuto)) {
        // Scripted chip changes for the simulator: absent → bounce → (present, absent) × n → quit.
        shell.setPersistSettings(false);
        w.selectProbe("sim");
        ast::SimulatedLink::setTargetPresent(false);
        const int n = std::max(1, cli.value(simAuto).toInt());
        auto *steps = new QList<QPair<int, bool>>; // (delay ms before step, present)
        steps->append({800, true});   // contact bounce: 120 ms only — must NOT program
        steps->append({120, false});
        for (int i = 0; i < n; ++i) {
            steps->append({1500, true});  // chip attached
            steps->append({9000, false}); // removed after programming finished
        }
        auto *step = new std::function<void()>;
        *step = [steps, step, &app] {
            if (steps->isEmpty()) return; // stays open so the result can be inspected
            const auto s = steps->takeFirst();
            QTimer::singleShot(s.first, &app, [s, step] {
                ast::SimulatedLink::setTargetPresent(s.second);
                (*step)();
            });
        };
        QTimer::singleShot(500, &w, [&w, step] { w.startAutoMode(); (*step)(); });
    }
    if (cli.isSet(prod)) {
        for (auto *d : w.findChildren<QDockWidget *>())
            if (d->objectName() == "prodDock") d->show();
    }

    auto finish = [&] {
        if (stm32) w32.showTab(cli.value(tab).toInt());
        else w.showTab(cli.value(tab).toInt());
        if (!cli.isSet(shot)) return;
        QTimer::singleShot(stm32 ? 1500 : 600, &w, [&] {
            if (cli.isSet(palette)) {
                for (QAction *a : stm32 ? w32.actions() : w.actions())
                    if (a->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_K)) a->trigger();
            }
            QTimer::singleShot(400, &w, [&] {
                QPixmap pm = shell.screen()->grabWindow(0, shell.frameGeometry().x(), shell.frameGeometry().y(),
                                                         shell.frameGeometry().width(), shell.frameGeometry().height());
                if (pm.isNull() || !cli.isSet(palette)) pm = shell.grab();
                pm.save(cli.value(shot));
                app.quit();
            });
        });
    };
    if (cli.isSet(demo) && stm32) QTimer::singleShot(1200, &w, [&] { w32.runDemo(finish); });
    else if (cli.isSet(demo)) QTimer::singleShot(200, &w, [&] { w.runDemo(finish); });
    else QTimer::singleShot(200, &w, finish);
    return app.exec();
}
