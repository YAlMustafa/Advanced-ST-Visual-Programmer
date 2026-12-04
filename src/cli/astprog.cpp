// astprog — command-line front end for the AST Programmer core (same driver & algorithms as the GUI).
//
//   astprog probes
//   astprog info    -d STM8L151G6
//   astprog read    -d STM8L151G6 -o backup        (writes backup-flash.hex / -eeprom.hex / -options.hex)
//   astprog program -d STM8L151G6 --flash f.hex --eeprom e.hex [--options o.hex]
//                   [--erase] [--blank] [--no-verify] [--stop-on-diff] [--no-run]
//   astprog verify  -d STM8L151G6 --flash f.hex --eeprom e.hex
// Common: --probe <index|sim>  --hs (high-speed SWIM)  -v (debug log)
#include "core/HexFile.h"
#include "core/MemoryArea.h"
#include "core/OptionBytes.h"
#include "hw/Probe.h"
#include "hw/Stm8Target.h"
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QTime>
#include <cstdio>

using namespace ast;

namespace {
class ConsoleContext : public OpContext {
public:
    explicit ConsoleContext(bool verbose) : m_verbose(verbose) {}
    void log(LogLevel level, const QString &msg) override {
        if (level == LogLevel::Debug && !m_verbose) return;
        static const char *tag[] = {"DBG ", "INFO", " OK ", "WARN", "ERR "};
        endProgress();
        std::printf("[%s] %s\n", tag[int(level)], msg.toLocal8Bit().constData());
        std::fflush(stdout);
    }
    void progress(qint64 done, qint64 total, const QString &stage) override {
        if (total <= 0) return;
        int pct = int(100 * done / total);
        if (pct == m_lastPct && stage == m_stage) return;
        m_lastPct = pct;
        m_stage = stage;
        std::printf("\r       %-28s %3d%%", stage.toLocal8Bit().constData(), pct);
        std::fflush(stdout);
        m_open = true;
        if (done >= total) endProgress();
    }
    bool cancelled() const override { return false; }

private:
    void endProgress() {
        if (m_open) { std::printf("\n"); m_open = false; }
    }
    bool m_verbose;
    bool m_open = false;
    int m_lastPct = -1;
    QString m_stage;
};

int fail(const QString &m) {
    std::fprintf(stderr, "[ERR ] %s\n", m.toLocal8Bit().constData());
    return 1;
}

bool loadInto(MemoryArea &a, const QString &path, QString *err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { *err = QStringLiteral("%1: %2").arg(path, f.errorString()); return false; }
    try {
        Image img = HexFile::parse(path, f.readAll(), a.range.start);
        int outside = 0;
        int placed = a.applyImage(img, &outside);
        std::printf("[INFO] %s -> %s: %d bytes%s\n", QFileInfo(path).fileName().toLocal8Bit().constData(),
                    Devices::areaName(a.kind).toLocal8Bit().constData(), placed,
                    outside ? QStringLiteral(" (%1 bytes outside the area ignored)").arg(outside).toLocal8Bit().constData() : "");
        if (!placed) { *err = QStringLiteral("%1 has no data inside %2").arg(path, Devices::areaName(a.kind)); return false; }
        a.filePath = path;
        return true;
    } catch (const std::exception &e) {
        *err = QStringLiteral("%1: %2").arg(path, QString::fromUtf8(e.what()));
        return false;
    }
}
} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("astprog");
    QCoreApplication::setApplicationVersion("1.0.0");
    QCommandLineParser cli;
    cli.setApplicationDescription("AST Programmer command line — native ST-LINK SWIM programmer for STM8");
    cli.addHelpOption();
    cli.addPositionalArgument("command", "probes | info | read | program | verify | unprotect | detect | watch");
    QCommandLineOption dev({"d", "device"}, "Device name, e.g. STM8L151G6.", "name");
    QCommandLineOption probe("probe", "Probe index from 'probes' (default 0) or 'sim'.", "probe", "0");
    QCommandLineOption flash("flash", "Program memory file.", "file");
    QCommandLineOption eeprom("eeprom", "Data EEPROM file.", "file");
    QCommandLineOption options("options", "Option bytes file.", "file");
    QCommandLineOption out({"o", "output"}, "Output file prefix for read.", "prefix");
    QCommandLineOption erase("erase", "Erase areas before programming.");
    QCommandLineOption blank("blank", "Blank check before programming.");
    QCommandLineOption noVerify("no-verify", "Skip verify after programming.");
    QCommandLineOption stopDiff("stop-on-diff", "Stop at the first verify difference (default: continue, report at end).");
    QCommandLineOption noRun("no-run", "Leave the target halted instead of resetting it.");
    QCommandLineOption hs("hs", "High-speed SWIM.");
    QCommandLineOption verbose({"v", "verbose"}, "Show debug messages.");
    QCommandLineOption unprotect("unprotect", "program: remove read-out protection first if set (mass-erases the device).");
    QCommandLineOption allowProtect("allow-protect", "program: allow option bytes that enable read-out protection.");
    QCommandLineOption leaveUnprotected("leave-unprotected", "program --unprotect: don't restore read-out protection afterwards.");
    cli.addOptions({dev, probe, flash, eeprom, options, out, erase, blank, noVerify, stopDiff, noRun, hs, verbose, unprotect, allowProtect,
                    leaveUnprotected});
    cli.process(app);

    const QString cmd = cli.positionalArguments().value(0);
    ConsoleContext ctx(cli.isSet(verbose));
    const auto probes = Probes::enumerate();

    if (cmd == "probes") {
        for (int i = 0; i < probes.size(); ++i)
            std::printf("%d  %-14s %s\n", i, probes[i].name.toLocal8Bit().constData(), probes[i].detail.toLocal8Bit().constData());
        return 0;
    }
    if (cmd == "usbdiag") {
        for (const auto &x : probes) {
            if (x.kind != ProbeInfo::StLink) continue;
            std::printf("%s\n  path %s\n", x.name.toLocal8Bit().constData(), x.usb.path.toLocal8Bit().constData());
            UsbDevice u;
            QString err;
            if (!u.open(x.usb.path, &err)) { std::printf("  open failed: %s\n", err.toLocal8Bit().constData()); continue; }
            std::printf("%s\n", u.describePipes().toLocal8Bit().constData());
            uint8_t junk[512];
            for (int i = 0; i < 4; ++i) {
                int n = u.bulkRead(u.inEndpoint(), junk, sizeof(junk), 150);
                std::printf("  drain IN -> %d\n", n);
                if (n <= 0) break;
            }
            const bool resetIn = qEnvironmentVariableIsSet("AST_RESET_IN");
            std::printf("  reset OUT %d%s\n", u.resetPipe(u.outEndpoint()), resetIn ? (u.resetPipe(u.inEndpoint()) ? ", reset IN 1" : ", reset IN 0") : "");
            for (int attempt = 1; attempt <= 3; ++attempt) {
                uint8_t cmdBuf[16] = {0xF1, 0x80};
                int w = u.bulkWrite(u.outEndpoint(), cmdBuf, 16, 1000);
                uint8_t rx[6] = {};
                int r = w == 16 ? u.bulkRead(u.inEndpoint(), rx, 6, 1000) : -2;
                std::printf("  attempt %d: write %d read %d  %02X %02X %02X %02X %02X %02X\n", attempt, w, r, rx[0], rx[1], rx[2], rx[3], rx[4], rx[5]);
                if (r == 6) break;
            }
        }
        return 0;
    }
    if (cmd.isEmpty()) cli.showHelp(1);

    const Device *d = Devices::find(cli.value(dev));
    if (!d) return fail(QStringLiteral("Unknown or missing device '%1' (use -d)").arg(cli.value(dev)));
    const ProbeInfo *p = nullptr;
    if (cli.value(probe) == "sim") {
        for (const auto &x : probes) if (x.kind == ProbeInfo::Simulator) p = &x;
    } else {
        int i = cli.value(probe).toInt();
        if (i >= 0 && i < probes.size()) p = &probes[i];
    }
    if (!p) return fail("Probe not found (run 'astprog probes')");

    if (cmd == "detect" || cmd == "watch") {
        // detect: is a chip answering right now?  watch: print every attach / removal (Ctrl+C stops).
        try {
            auto l = Probes::open(*p, *d);
            if (cmd == "detect") {
                QElapsedTimer tt;
                tt.start();
                const bool present = l->detectTarget();
                std::printf("%s (%lld ms)\n", present ? "PRESENT" : "ABSENT", tt.elapsed());
                return present ? 0 : 2;
            }
            // Like the desktop app: a fresh probe session for every check.
            int last = -1;
            const bool verboseWatch = cli.isSet(verbose);
            for (;;) {
                auto w = Probes::open(*p, *d);
                const int now = w->detectTarget() ? 1 : 0;
                if (now != last || (verboseWatch && !now)) {
                    std::printf("%s  %s %s\n", QTime::currentTime().toString("HH:mm:ss.zzz").toLocal8Bit().constData(),
                                now ? "chip PRESENT" : "chip ABSENT", now ? "" : w->lastDetectError().toLocal8Bit().constData());
                    std::fflush(stdout);
                    last = now;
                }
                w.reset();
                QThread::msleep(250);
            }
        } catch (const std::exception &e) {
            return fail(QString::fromUtf8(e.what()));
        }
    }

    QElapsedTimer timer;
    timer.start();
    std::unique_ptr<SwimLink> link;
    QString deferred;
    try {
        std::printf("[INFO] %s via %s\n", d->name.toLocal8Bit().constData(), p->name.toLocal8Bit().constData());
        link = Probes::open(*p, *d);
        link->connect(cli.isSet(hs), ctx);
        Stm8Target t(*link, *d, ctx);
        const ProbeStatus st = link->status();
        const QString volts = st.targetVolts >= 0 ? QStringLiteral("%1 V").arg(st.targetVolts, 0, 'f', 2)
                                                  : QStringLiteral("not measured");
        ctx.log(LogLevel::Info, QStringLiteral("Probe %1, firmware %2, target voltage %3").arg(st.name, st.firmware, volts));
        const bool prot = t.isReadoutProtected();
        ctx.log(prot ? LogLevel::Warning : LogLevel::Info, prot ? "Read-out protection: ENABLED" : "Read-out protection: off");

        if (cmd == "info") {
            QByteArray o = t.read(AreaKind::Option);
            QStringList hex;
            for (uint32_t a : OptionBytes::spec(d->optionLayout).programAddresses())
                hex << QStringLiteral("%1=%2").arg(a, 4, 16, QChar('0')).arg(uint8_t(o[int(a - d->option.start)]), 2, 16, QChar('0'));
            ctx.log(LogLevel::Info, "Option bytes: " + hex.join(' '));
            for (const auto &f : OptionBytes::spec(d->optionLayout).fields) {
                const int v = f.get(o, d->option.start);
                QString shown = QString::number(v);
                for (const auto &c : f.choices) if (c.value == v) shown = c.label;
                if (f.type == OptionField::Bool) shown = v ? "yes" : "no";
                ctx.log(LogLevel::Info, QStringLiteral("  %1 = %2").arg(f.name, -10).arg(shown));
            }
        } else if (cmd == "unprotect") {
            if (!prot) ctx.log(LogLevel::Info, "Device is not protected — nothing to do");
            else t.removeProtection(cli.isSet(hs));
        } else if (cmd == "read") {
            const QString prefix = cli.value(out).isEmpty() ? d->name : cli.value(out);
            for (AreaKind k : {AreaKind::Program, AreaKind::Data, AreaKind::Option}) {
                MemoryArea a;
                a.reset(k, d->range(k));
                a.setFromDevice(t.read(k));
                const QString path = QStringLiteral("%1-%2.hex").arg(prefix, Devices::areaShortName(k).toLower());
                QFile f(path);
                if (!f.open(QIODevice::WriteOnly)) throw LinkError(f.errorString());
                f.write(HexFile::writeIntelHex(a.toImage(false)));
                ctx.log(LogLevel::Success, QStringLiteral("%1 saved to %2 (SUM16 0x%3, CRC32 0x%4)")
                                               .arg(Devices::areaName(k), path)
                                               .arg(HexFile::sum16(a.data), 4, 16, QChar('0'))
                                               .arg(HexFile::crc32(a.data), 8, 16, QChar('0')));
            }
        } else if (cmd == "program" || cmd == "verify") {
            const bool programming = cmd == "program";
            MemoryArea areas[AreaCount];
            bool use[AreaCount] = {false, false, false};
            const QString files[AreaCount] = {cli.value(flash), cli.value(eeprom), cli.value(options)};
            for (int k = 0; k < AreaCount; ++k) {
                areas[k].reset(AreaKind(k), d->range(AreaKind(k)));
                if (files[k].isEmpty()) continue;
                if (k == int(AreaKind::Option)) areas[k].data = OptionBytes::spec(d->optionLayout).defaults(d->option);
                QString err;
                if (!loadInto(areas[k], files[k], &err)) throw LinkError(err);
                use[k] = true;
            }
            if (!use[0] && !use[1] && !use[2]) throw LinkError("Nothing to do: give --flash, --eeprom and/or --options");
            const uint8_t originalRop = t.readRopByte();
            bool restoreRop = false;
            if (programming && prot) {
                if (!cli.isSet(unprotect))
                    throw LinkError("Device is read-out protected. Add --unprotect to remove it (mass-erases the device), "
                                    "or run 'astprog unprotect' first");
                t.ensureUnprotected(true, cli.isSet(hs));
                restoreRop = !cli.isSet(leaveUnprotected);
            }
            // Protection ends as it started, even when a later step fails.
            struct RopGuard {
                Stm8Target &t; uint8_t v; bool &on;
                ~RopGuard() { if (on) { try { t.writeRopByte(v); } catch (...) {} } }
            } ropGuard{t, originalRop, restoreRop};
            if (programming) {
                for (AreaKind k : {AreaKind::Program, AreaKind::Data}) {
                    if (!use[int(k)]) continue;
                    if (cli.isSet(erase)) t.erase(k);
                    if (cli.isSet(blank)) {
                        uint32_t dirty = 0;
                        if (!t.blankCheck(k, &dirty, nullptr))
                            throw LinkError(QStringLiteral("%1 not blank at 0x%2").arg(Devices::areaName(k)).arg(dirty, 4, 16, QChar('0')));
                        ctx.log(LogLevel::Success, Devices::areaName(k) + " is blank");
                    }
                    t.program(areas[int(k)]);
                }
            }
            QStringList diffs;
            auto doVerify = [&](AreaKind k) {
                const int bad = t.verify(areas[int(k)], nullptr);
                if (!bad) { ctx.log(LogLevel::Success, Devices::areaName(k) + " verified OK"); return; }
                const QString w = QStringLiteral("%1: %2 byte(s) differ").arg(Devices::areaName(k)).arg(bad);
                if (cli.isSet(stopDiff)) throw LinkError("Verify failed — " + w + " (stopped)");
                ctx.log(LogLevel::Warning, w + " — continuing");
                diffs << w;
            };
            const bool verifyNow = !programming || !cli.isSet(noVerify);
            for (AreaKind k : {AreaKind::Program, AreaKind::Data})
                if (use[int(k)] && verifyNow) doVerify(k);
            if (use[int(AreaKind::Option)]) {
                if (programming) t.programOptions(areas[int(AreaKind::Option)].data, cli.isSet(allowProtect));
                if (verifyNow) doVerify(AreaKind::Option);
            }
            if (restoreRop) {
                t.writeRopByte(originalRop); // report errors on the normal path
                restoreRop = false;
            }
            if (!diffs.isEmpty()) deferred = "Verify found differences — " + diffs.join("; ");
        } else {
            throw LinkError("Unknown command " + cmd);
        }
        const bool run = cmd == "program" && !cli.isSet(noRun);
        link->disconnect(run);
        if (run) ctx.log(LogLevel::Info, "Target reset and running");
    } catch (const std::exception &e) {
        if (link) link->disconnect(false);
        return fail(QStringLiteral("%1 (after %2 s)").arg(QString::fromUtf8(e.what())).arg(timer.elapsed() / 1000.0, 0, 'f', 2));
    }
    if (!deferred.isEmpty()) return fail(deferred);
    ctx.log(LogLevel::Success, QStringLiteral("%1 completed in %2 s").arg(cmd).arg(timer.elapsed() / 1000.0, 0, 'f', 2));
    return 0;
}
