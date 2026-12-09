#include "ui/MainWindow.h"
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
    QApplication::setApplicationVersion("1.0.0");
    QApplication::setWindowIcon(ast::Icons::appIcon());

    QCommandLineParser cli;
    cli.setApplicationDescription("Modern STM8 programmer with native ST-LINK (SWIM) support");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption shot("screenshot", "Save a screenshot of the main window to <file> and exit.", "file");
    QCommandLineOption demo("demo", "Load demo data and run a simulated program & verify.");
    QCommandLineOption tab("tab", "Initial tab (0 flash, 1 eeprom, 2 options).", "index", "0");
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
    cli.addOptions({shot, demo, tab, light, size, palette, prod, fault, stopDiff, device, simAuto, autoMode});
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

    ast::MainWindow w;
    if (cli.isSet(stopDiff)) w.setStopOnVerifyFail(true);
    if (cli.isSet(device)) w.selectDevice(cli.value(device));
    if (cli.isSet(shot)) {
        w.setPersistSettings(false);
        const QStringList wh = cli.value(size).split('x');
        if (wh.size() == 2) w.resize(wh[0].toInt(), wh[1].toInt());
        w.move(40, 40);
    }
    w.show();
    for (const QString &f : cli.positionalArguments()) w.openPath(f);
    if (cli.isSet(autoMode) && !cli.isSet(simAuto)) QTimer::singleShot(300, &w, [&w] { w.startAutoMode(); });
    if (cli.isSet(simAuto)) {
        // Scripted chip changes for the simulator: absent → bounce → (present, absent) × n → quit.
        w.setPersistSettings(false);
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
        w.showTab(cli.value(tab).toInt());
        if (!cli.isSet(shot)) return;
        QTimer::singleShot(600, &w, [&] {
            if (cli.isSet(palette)) {
                for (QAction *a : w.actions())
                    if (a->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_K)) a->trigger();
            }
            QTimer::singleShot(400, &w, [&] {
                QPixmap pm = w.screen()->grabWindow(0, w.frameGeometry().x(), w.frameGeometry().y(),
                                                     w.frameGeometry().width(), w.frameGeometry().height());
                if (pm.isNull() || !cli.isSet(palette)) pm = w.grab();
                pm.save(cli.value(shot));
                app.quit();
            });
        });
    };
    if (cli.isSet(demo)) QTimer::singleShot(200, &w, [&] { w.runDemo(finish); });
    else QTimer::singleShot(200, &w, finish);
    return app.exec();
}
