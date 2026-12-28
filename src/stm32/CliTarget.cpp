#include "CliTarget.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>

namespace ast::stm32 {

namespace {
QString hex(uint32_t v) { return "0x" + QStringLiteral("%1").arg(v, 8, 16, QChar('0')).toUpper(); }
}

QString CliTarget::toolPath() {
    for (const char *v : {"ProgramFiles", "ProgramW6432"}) {
        const QString pf = qEnvironmentVariable(v);
        const QString p = pf + "/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe";
        if (!pf.isEmpty() && QFileInfo::exists(p)) return p;
    }
    return {};
}

QString CliTarget::call(const QStringList &args, OpContext *ctx, int timeoutMs) {
    const QString tool = toolPath();
    if (tool.isEmpty()) throw LinkError(QStringLiteral("%1 connections need an installed STM32CubeProgrammer").arg(m_port));
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(tool, QStringList{"-q", "-y", "-c", "port=" + m_port} + m_params + args);
    if (!p.waitForStarted(5000)) throw LinkError(QStringLiteral("Cannot start %1").arg(tool));
    QElapsedTimer t;
    t.start();
    while (!p.waitForFinished(100)) {
        const bool cancel = ctx && ctx->cancelled();
        if (!cancel && t.elapsed() < timeoutMs) continue;
        p.kill();
        p.waitForFinished(2000);
        if (cancel) throw Cancelled();
        throw LinkError(QStringLiteral("STM32_Programmer_CLI takes too long"));
    }
    QString out = QString::fromLocal8Bit(p.readAll());
    out.remove(QRegularExpression(QStringLiteral("\\x1b\\[[0-9;]*[A-Za-z]")));
    static const QRegularExpression err(QStringLiteral("^\\s*Error\\s*:\\s*(.+)$"), QRegularExpression::MultilineOption);
    const auto m = err.match(out);
    if (m.hasMatch()) {
        const QString e = m.captured(1).trimmed();
        throw LinkError(e.contains("BRG_NO_STLINK") ? QStringLiteral("%1 connections need an STLINK-V3 with a bridge connector; none was found").arg(m_port) : e);
    }
    return out;
}

void CliTarget::connect(OpContext &ctx) {
    const QString out = call({}, &ctx, 30000);
    static const QRegularExpression id(QStringLiteral("Device ID\\s*:\\s*0x([0-9A-Fa-f]+)"));
    const auto m = id.match(out);
    if (!m.hasMatch()) throw LinkError(QStringLiteral("No device answers over %1").arg(m_port));
    m_info.probe = {QStringLiteral("STLINK-V3 bridge"), QStringLiteral("STM32_Programmer_CLI"), -1};
    m_info.connection = m_port;
    m_connected = true;
    identify(m.captured(1).toInt(nullptr, 16), 0, ctx);
    ctx.log(LogLevel::Success, QStringLiteral("%1 connected over %2").arg(m_info.name, m_port));
}

void CliTarget::disconnect(bool run) {
    if (run && m_connected) { try { SilentContext c; this->run(c); } catch (const LinkError &) {} }
    m_connected = false;
}

void CliTarget::readRaw(uint32_t addr, uint8_t *buf, int len) {
    QTemporaryDir dir;
    const QString file = dir.filePath("read.bin");
    call({"-u", hex(addr), QStringLiteral("0x%1").arg(len, 0, 16), QDir::toNativeSeparators(file)}, nullptr);
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.read(reinterpret_cast<char *>(buf), len) != len)
        throw LinkError(QStringLiteral("Reading at %1 failed").arg(hex(addr)));
}

void CliTarget::doErase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) {
    for (int i = 0; i < sectors.size();) {
        QStringList l{"-e"};
        int n = 0;
        for (; i + n < sectors.size() && n < 64; ++n) l << QString::number(sectors[i + n].index);
        call(l, &ctx);
        i += n;
        done(i);
    }
}

void CliTarget::doEraseChip(OpContext &ctx) { call({"-e", "all"}, &ctx); }

void CliTarget::doWrite(const Region &, uint32_t addr, const QByteArray &data, OpContext &ctx, const std::function<void(qint64)> &done) {
    QTemporaryDir dir;
    for (qsizetype o = 0; o < data.size(); o += 65536) {
        const QString file = dir.filePath("write.bin");
        QFile f(file);
        const QByteArray part = data.mid(o, 65536);
        if (!f.open(QIODevice::WriteOnly) || f.write(part) != part.size()) throw LinkError(QStringLiteral("Cannot write a temporary file"));
        f.close();
        call({"--skipErase", "-w", QDir::toNativeSeparators(file), hex(addr + uint32_t(o))}, &ctx);
        done(o + part.size());
    }
}

void CliTarget::writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) { doWrite({}, addr, data, ctx, [](qint64) {}); }

void CliTarget::writeOptions(const OptionChanges &changes, OpContext &ctx) {
    QStringList l{"-ob"};
    for (auto it = changes.begin(); it != changes.end(); ++it) l << QStringLiteral("%1=0x%2").arg(it.key()).arg(it.value(), 0, 16);
    call(l, &ctx);
    refreshProtection(readOptions(ctx));
    ctx.log(LogLevel::Success, QStringLiteral("%1 option(s) written").arg(changes.size()));
}

void CliTarget::removeProtection(OpContext &ctx) {
    call({"-rdu"}, &ctx, 180000);
    m_info.rdpLevel = 0;
    if (onInfo) onInfo(m_info);
}

void CliTarget::run(OpContext &ctx) {
    call({"-g", "0x08000000"}, &ctx, 30000);
    ctx.log(LogLevel::Info, QStringLiteral("Firmware started"));
}

} // namespace ast::stm32
