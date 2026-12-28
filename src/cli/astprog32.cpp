// astprog stm32 — command line for STM32 devices. Uses the same engine as the desktop app.
// Exit codes: 0 done, 1 error, 2 the device differs from the file (verify) or is not blank (blank), 3 cancelled.
#include "Console.h"
#include "stm32/Connections.h"
#include "stm32/ProgramJob.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>

using namespace ast;
using namespace ast::stm32;

namespace {

const char *kHelp =
    "AST Programmer command line for STM32\n\n"
    "Commands:\n"
    "  connections                 list probes, serial ports and USB bootloaders\n"
    "  devices [text]              list the supported device types\n"
    "  info                        identify the device and show its memories\n"
    "  program FILE[@ADDRESS]...   write firmware (hex, s19, bin, elf); only changed sectors are written\n"
    "  verify FILE[@ADDRESS]...    compare the device with files\n"
    "  read -o FILE                save memory (.hex, .s19 or .bin); the whole flash without --address/--size\n"
    "  erase                       erase the whole flash (needs --yes), or the sectors in --address/--size\n"
    "  blank                       check that the flash is erased\n"
    "  options [NAME=VALUE...]     show option bytes, or change them\n"
    "  unprotect                   remove read-out protection level 1 (erases the flash, needs --yes)\n"
    "  reset                       restart the firmware\n\n"
    "Examples:\n"
    "  astprog stm32 program app.hex\n"
    "  astprog stm32 program boot.bin@0x08000000 app.bin@0x08010000 --set RDP=0xBB\n"
    "  astprog stm32 read -o backup.bin --address 0x08000000 --size 64K\n"
    "  astprog stm32 info -c COM5 --baud 230400";

struct UsageError : LinkError { using LinkError::LinkError; };

QString hex(uint32_t v, int w = 8) { return "0x" + QStringLiteral("%1").arg(v, w, 16, QChar('0')).toUpper(); }
void out(const QString &s) { std::printf("%s\n", s.toLocal8Bit().constData()); }

uint32_t number(QString t, const QString &what) {
    const QString given = t;
    quint64 mul = 1;
    if (t.endsWith('K', Qt::CaseInsensitive)) { mul = 1024; t.chop(1); }
    else if (t.endsWith('M', Qt::CaseInsensitive)) { mul = 1048576; t.chop(1); }
    bool ok = false;
    const quint64 v = t.toULongLong(&ok, 0) * mul;
    if (!ok || v > 0xFFFFFFFFull) throw UsageError(QStringLiteral("%1: \"%2\" is not a number").arg(what, given));
    return uint32_t(v);
}

QVector<FirmwareFile> files(const QStringList &args) {
    if (args.isEmpty()) throw UsageError(QStringLiteral("Give at least one firmware file"));
    QVector<FirmwareFile> l;
    for (const QString &a : args) {
        FirmwareFile f;
        f.path = a;
        const int at = int(a.lastIndexOf('@'));
        if (at > 0 && !QFileInfo::exists(a)) { f.path = a.left(at); f.address = number(a.mid(at + 1), a); }
        f.load();
        if (!f.error.isEmpty()) throw LinkError(QStringLiteral("%1: %2").arg(f.path, f.error));
        l << f;
    }
    return l;
}

/// Never guesses between several boards, never talks to a serial port or the simulator unasked.
const ConnectionInfo &choose(const QVector<ConnectionInfo> &all, const QString &wanted) {
    if (!wanted.isEmpty()) {
        int same = 0;
        for (const auto &c : all) same += c.id.startsWith(wanted + ':', Qt::CaseInsensitive);
        if (same > 1) throw UsageError(QStringLiteral("There are %1 connections of the kind \"%2\". Choose one by its serial number (astprog stm32 connections).").arg(same).arg(wanted));
        if (const ConnectionInfo *c = Connections::find(all, wanted)) return *c;
        throw UsageError(QStringLiteral("There is no connection \"%1\" (astprog stm32 connections)").arg(wanted));
    }
    const ConnectionInfo *found = nullptr;
    for (const auto &c : all) {
        if (c.kind != ConnectionInfo::StLink && c.kind != ConnectionInfo::JLink && c.kind != ConnectionInfo::Dfu) continue;
        if (found) throw UsageError(QStringLiteral("Several probes are connected. Choose one with -c (astprog stm32 connections)."));
        found = &c;
    }
    if (!found) throw UsageError(QStringLiteral("No ST-LINK, J-Link or USB bootloader found. For a serial port use -c COMx."));
    return *found;
}

} // namespace

int stm32Main(QCoreApplication &app) {
    QCommandLineParser cli;
    cli.setApplicationDescription(QString::fromLatin1(kHelp));
    cli.addHelpOption();
    cli.addPositionalArgument("stm32", "");
    cli.addPositionalArgument("command", "See above.");
    const QCommandLineOption conn({"c", "connection"}, "stlink, jlink, dfu, COMx, i2c, spi, can, sim, or a serial number.", "name");
    const QCommandLineOption port("port", "Debug port: swd (default) or jtag.", "port", "swd");
    const QCommandLineOption freq("freq", "Debug clock in kHz.", "kHz", "4000");
    const QCommandLineOption mode("mode", "normal (default), under-reset or hot-plug.", "mode", "normal");
    const QCommandLineOption hwReset("hardware-reset", "Reset with the NRST pin instead of by software.");
    const QCommandLineOption baud("baud", "Speed of the serial port.", "baud", "115200");
    const QCommandLineOption lines("lines", "Serial port wiring for automatic boot mode: dtr-reset (DTR=NRST, RTS=BOOT0) or rts-reset (RTS=NRST, DTR=BOOT0).", "wiring");
    const QCommandLineOption bridge("bridge", "Parameters for i2c, spi, can, as in STM32CubeProgrammer: \"add=0x56 br=400\".", "text");
    const QCommandLineOption device("device", "Device ID such as 0x413, for bootloaders that do not report it and for the simulator.", "id");
    const QCommandLineOption loader("loader", "External memory loader (.stldr).", "file");
    const QCommandLineOption address({"a", "address"}, "Start address.", "address");
    const QCommandLineOption size({"s", "size"}, "Size, for example 0x400 or 64K.", "size");
    const QCommandLineOption output({"o", "output"}, "File for read.", "file");
    const QCommandLineOption set("set", "program: option bytes to write afterwards, NAME=VALUE.", "option");
    const QCommandLineOption chip("erase-chip", "program: erase the whole chip first.");
    const QCommandLineOption all("all", "program: write all sectors, also unchanged ones.");
    const QCommandLineOption keep("keep", "program: keep the other data in sectors that the file covers partly.");
    const QCommandLineOption noVerify("no-verify", "program: do not verify.");
    const QCommandLineOption readback("readback", "program: verify by reading everything back.");
    const QCommandLineOption otp("allow-otp", "program: allow writing one-time-programmable memory. This cannot be undone.");
    const QCommandLineOption unprotect("unprotect", "program: remove read-out protection first if it is set (erases the flash).");
    const QCommandLineOption noRun("no-run", "Do not start the firmware afterwards.");
    const QCommandLineOption permanent("permanent", "Allow option bytes that can never be undone, such as RDP level 2.");
    const QCommandLineOption yes({"y", "yes"}, "Confirm erase and unprotect.");
    const QCommandLineOption verbose({"v", "verbose"}, "Show debug messages.");
    cli.addOptions({conn, port, freq, mode, hwReset, baud, lines, bridge, device, loader, address, size, output, set, chip, all, keep, noVerify, readback, otp, unprotect, noRun, permanent, yes, verbose});
    cli.process(app);
    const QStringList args = cli.positionalArguments();
    const QString cmd = args.value(1);
    const QStringList rest = args.mid(2);
    if (cmd.isEmpty()) cli.showHelp(1);

    ConsoleContext ctx(cli.isSet(verbose));
    std::signal(SIGINT, [](int) { g_interrupted = 1; });
    std::unique_ptr<Target> t;
    bool incomplete = false; // the flash is being changed
    QElapsedTimer timer;
    timer.start();
    try {
        if (cmd == "connections") {
            for (const auto &c : Connections::list()) out(QStringLiteral("%1  %2  %3").arg(c.id, -28).arg(c.name, -24).arg(c.detail));
            return 0;
        }
        Database &db = Database::instance();
        if (!db.isAvailable()) throw LinkError(QStringLiteral("The STM32 device files were not found. Install STM32CubeProgrammer or put the \"stm32pack\" folder next to the program."));
        if (cmd == "devices") {
            int n = 0;
            for (const DeviceInfo &d : db.index()) {
                if (!rest.isEmpty() && !d.name.contains(rest[0], Qt::CaseInsensitive)) continue;
                out(QStringLiteral("%1  %2  %3").arg(hex(uint32_t(d.id), 3), d.name, db.hasFlashLoader(d.id) ? QString() : QStringLiteral("(no internal flash)")));
                ++n;
            }
            return n ? 0 : fail("No such device");
        }
        static const QStringList known{"info", "program", "verify", "read", "erase", "blank", "options", "unprotect", "reset"};
        if (!known.contains(cmd)) throw UsageError(QStringLiteral("Unknown command \"%1\" (astprog stm32 --help)").arg(cmd));

        // Everything that can be wrong with the request is reported before the device is touched.
        ProgramJob job;
        if (cmd == "program" || cmd == "verify") {
            const auto l = files(rest);
            for (const auto &f : l) ctx.log(LogLevel::Info, QStringLiteral("%1: %2 bytes from %3").arg(QFileInfo(f.path).fileName()).arg(f.bytes()).arg(f.image.isEmpty() ? QString() : hex(f.image.first().addr)));
            job.addFiles(l);
            job.optionBytes = ProgramJob::parseOptions(cli.values(set).join(' '));
            job.options.eraseChip = cli.isSet(chip);
            job.options.skipSame = !cli.isSet(all);
            job.options.keepRest = cli.isSet(keep);
            job.options.verify = !cli.isSet(noVerify);
            job.options.fullReadback = cli.isSet(readback);
            job.options.allowOtp = cli.isSet(otp);
            job.removeProtection = cli.isSet(unprotect);
            job.run = !cli.isSet(noRun);
        }
        if (cmd == "options") job.optionBytes = ProgramJob::parseOptions(rest.join(' '));
        if (const QStringList p = job.irreversible(); !p.isEmpty() && !cli.isSet(permanent))
            throw UsageError(QStringLiteral("This can never be undone. %1 Add --permanent if you really want it.").arg(p.join("; ")));
        const bool range = cli.isSet(address);
        if (cli.isSet(size) && !range) throw UsageError(QStringLiteral("--size needs --address"));
        const uint32_t from = range ? number(cli.value(address), "--address") : 0;
        const uint32_t count = cli.isSet(size) ? number(cli.value(size), "--size") : 0;
        if (range && (!count || quint64(from) + count > 0x100000000ull)) throw UsageError(QStringLiteral("Give a valid range with --address and --size"));
        if (cmd == "read" && cli.value(output).isEmpty()) throw UsageError(QStringLiteral("Give the output file with -o"));
        if (((cmd == "erase" && !range) || cmd == "unprotect") && !cli.isSet(yes)) throw UsageError(QStringLiteral("This erases the whole flash. Add --yes to confirm."));

        ConnectSettings s;
        const QString pt = cli.value(port).toLower(), md = cli.value(mode).toLower(), ln = cli.value(lines).toLower();
        if (pt != "swd" && pt != "jtag") throw UsageError(QStringLiteral("--port is swd or jtag"));
        s.debug.port = pt == "jtag" ? DebugPort::Jtag : DebugPort::Swd;
        if (md != "normal" && md != "under-reset" && md != "hot-plug") throw UsageError(QStringLiteral("--mode is normal, under-reset or hot-plug"));
        s.debug.mode = md == "normal" ? ConnectMode::Normal : md == "hot-plug" ? ConnectMode::HotPlug : ConnectMode::UnderReset;
        if (!ln.isEmpty() && ln != "dtr-reset" && ln != "rts-reset") throw UsageError(QStringLiteral("--lines is dtr-reset or rts-reset"));
        s.lines = ln.isEmpty() ? BootLines::None : ln == "dtr-reset" ? BootLines::DtrResetRtsBoot : BootLines::RtsResetDtrBoot;
        s.debug.reset = cli.isSet(hwReset) ? ResetMode::Hardware : ResetMode::Software;
        s.debug.freqKHz = int(number(cli.value(freq), "--freq"));
        s.baud = int(number(cli.value(baud), "--baud"));
        s.bridgeParams = cli.value(bridge);
        if (cli.isSet(device)) s.deviceHint = s.simDevice = int(number(cli.value(device), "--device"));
        s.simRealTime = false;

        const auto list = Connections::list();
        const ConnectionInfo &c = choose(list, cli.value(conn));
        t = Connections::open(c, s);
        t->connect(ctx);
        if (cli.isSet(loader)) {
            auto *x = dynamic_cast<CortexTarget *>(t.get());
            if (!x) throw LinkError(QStringLiteral("External memories need a debug probe connection"));
            QFile f(cli.value(loader));
            if (!f.open(QIODevice::ReadOnly)) throw LinkError(QStringLiteral("%1: %2").arg(f.fileName(), f.errorString()));
            x->setExternalLoader(f.readAll(), ctx);
        }

        int code = 0;
        if (cmd == "info") {
            const TargetInfo &i = t->info();
            out(QStringLiteral("Device      %1").arg(i.name));
            out(QStringLiteral("ID          %1, revision %2").arg(hex(uint32_t(i.deviceId), 3), hex(uint32_t(i.revision), 4)));
            out(QStringLiteral("Core        %1").arg(i.cpu));
            out(QStringLiteral("Connection  %1").arg(i.connection));
            if (!i.uid.isEmpty()) out(QStringLiteral("Unique ID   %1").arg(QString::fromLatin1(i.uid.toHex()).toUpper()));
            out(QStringLiteral("Protection  %1").arg(i.rdpLevel ? QStringLiteral("level %1").arg(i.rdpLevel) : QStringLiteral("none")));
            for (const Region &r : t->regions())
                out(QStringLiteral("  %1  %2 KB  %3%4").arg(hex(r.addr)).arg(r.size / 1024.0, 7, 'f', r.size % 1024 ? 1 : 0).arg(r.name, r.sectors.isEmpty() ? QString() : QStringLiteral(", %1 sectors").arg(r.sectors.size())));
        } else if (cmd == "program") {
            if (t->info().rdpLevel == 1 && !job.removeProtection) throw LinkError(QStringLiteral("The device is read-out protected. Add --unprotect to remove the protection (erases the flash)."));
            incomplete = true;
            job.execute(*t, ctx);
        } else if (cmd == "verify") {
            const auto d = t->verify(job.image, ctx, 10);
            for (uint32_t a : d) ctx.log(LogLevel::Error, QStringLiteral("Different at %1").arg(hex(a)));
            if (!d.isEmpty()) code = 2;
            else ctx.log(LogLevel::Success, QStringLiteral("The device holds exactly this firmware"));
        } else if (cmd == "read") {
            uint32_t a = from, n = count;
            if (!range) for (const Region &r : t->regions()) if (r.kind == RegionKind::Flash) { a = r.addr; n = r.size; break; }
            if (!n) throw LinkError(QStringLiteral("This device has no internal flash. Give a range with --address and --size."));
            const QByteArray data = t->read(a, n, ctx);
            const QString ext = QFileInfo(cli.value(output)).suffix().toLower();
            const Image img{{a, data}};
            const QByteArray content = ext == "hex" || ext == "ihx" ? HexFile::writeIntelHex(img) : ext == "s19" || ext == "srec" || ext == "mot" ? HexFile::writeSRecord(img) : data;
            QFile f(cli.value(output));
            if (!f.open(QIODevice::WriteOnly) || f.write(content) != content.size() || !f.flush()) throw LinkError(QStringLiteral("%1: %2").arg(f.fileName(), f.errorString()));
            ctx.log(LogLevel::Success, QStringLiteral("%1 bytes from %2 saved to %3").arg(n).arg(hex(a), f.fileName()));
        } else if (cmd == "erase" && !range) {
            incomplete = true;
            t->eraseChip(ctx);
        } else if (cmd == "erase") {
            QVector<Sector> l;
            for (const Region &r : t->regions())
                for (const Sector &x : r.sectors) if (x.addr < quint64(from) + count && x.addr + quint64(x.size) > from) l << x;
            if (l.isEmpty()) throw LinkError(QStringLiteral("There are no erasable sectors in this range"));
            incomplete = true;
            t->eraseSectors(l, ctx);
            ctx.log(LogLevel::Success, QStringLiteral("%1 sectors erased, from %2").arg(l.size()).arg(hex(l.first().addr)));
        } else if (cmd == "blank") {
            for (const Region &r : t->regions()) {
                if (r.kind != RegionKind::Flash || r.sectors.isEmpty()) continue;
                const auto used = t->notBlank(r.sectors, ctx);
                if (used.isEmpty()) ctx.log(LogLevel::Success, QStringLiteral("%1 is blank").arg(r.name));
                else { code = 2; ctx.log(LogLevel::Error, QStringLiteral("%1: %2 of %3 sectors are not blank, the first one at %4").arg(r.name).arg(used.size()).arg(r.sectors.size()).arg(hex(used.first().addr))); }
            }
        } else if (cmd == "options") {
            if (!job.optionBytes.isEmpty()) { job.run = false; job.execute(*t, ctx); }
            QString cat;
            for (const OptionItem &i : t->readOptions(ctx)) {
                if (i.category != cat) out(cat = i.category);
                QString meaning;
                for (const ObValue &v : i.values) if (v.value == i.value) meaning = v.text;
                out(QStringLiteral("  %1 %2  %3").arg(i.name + (i.writable ? "" : " (read-only)"), -22).arg(hex(i.value, std::max(1, (i.width + 3) / 4)), -10).arg(meaning.simplified()));
            }
        } else if (cmd == "unprotect") {
            if (t->info().rdpLevel) t->removeProtection(ctx);
            else ctx.log(LogLevel::Info, QStringLiteral("The device is not protected"));
        } else if (cmd == "reset") {
            t->run(ctx);
        }
        t->disconnect(!cli.isSet(noRun));
        if (code == 0) ctx.log(LogLevel::Success, QStringLiteral("%1 completed in %2 s").arg(cmd).arg(timer.elapsed() / 1000.0, 0, 'f', 2));
        return code;
    } catch (const std::exception &e) {
        // Never start firmware that is only partly written.
        if (t) try { t->disconnect(!incomplete); } catch (const std::exception &) {}
        const int code = fail(g_interrupted ? QStringLiteral("Cancelled") : QString::fromUtf8(e.what()));
        return g_interrupted ? 3 : code;
    }
}
