#include "Stm8Target.h"
#include "core/OptionBytes.h"
#include <QThread>
#include <QElapsedTimer>

namespace ast {

namespace {
// FLASH_IAPSR bits (identical on STM8S and STM8L)
constexpr uint8_t IAPSR_WR_PG_DIS = 0x01;
constexpr uint8_t IAPSR_PUL = 0x02;
constexpr uint8_t IAPSR_EOP = 0x04;
constexpr uint8_t IAPSR_DUL = 0x08;
// FLASH_CR2 modes
constexpr uint8_t CR2_PRG = 0x01;   // standard block programming
constexpr uint8_t CR2_OPT = 0x80;   // option byte write enable
// Unlock keys
constexpr uint8_t KEY1 = 0x56, KEY2 = 0xAE;

QString hex(uint32_t v, int w = 4) { return QStringLiteral("0x%1").arg(v, w, 16, QChar('0')).toUpper().replace("0X", "0x"); }
}

Stm8Target::Stm8Target(SwimLink &link, const Device &dev, OpContext &ctx) : m_link(link), m_dev(dev), m_ctx(ctx) {}

void Stm8Target::writeReg(uint32_t addr, uint8_t v) { m_link.writeMem(addr, &v, 1); }

uint8_t Stm8Target::readReg(uint32_t addr) {
    uint8_t v = 0;
    m_link.readMem(addr, &v, 1);
    return v;
}

void Stm8Target::setMode(uint8_t cr2) {
    writeReg(m_dev.regs.cr2, cr2);
    if (m_dev.regs.ncr2) writeReg(m_dev.regs.ncr2, uint8_t(~cr2));
}

void Stm8Target::waitEop(uint32_t addr) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 500) {
        uint8_t s = readReg(m_dev.regs.iapsr);
        if (s & IAPSR_WR_PG_DIS)
            throw LinkError(QStringLiteral("Write to protected page at %1 refused (UBC or read-out protection)").arg(hex(addr)));
        if (s & IAPSR_EOP) return;
        QThread::usleep(300);
    }
    throw LinkError(QStringLiteral("Timeout waiting for end of programming at %1").arg(hex(addr)));
}

void Stm8Target::unlockFor(AreaKind kind) {
    const auto &r = m_dev.regs;
    if (kind == AreaKind::Program) {
        writeReg(r.pukr, KEY1);
        writeReg(r.pukr, KEY2);
        if (!(readReg(r.iapsr) & IAPSR_PUL))
            throw LinkError(QStringLiteral("Program memory unlock failed — device may be read-out protected"));
    } else {
        writeReg(r.dukr, KEY2);
        writeReg(r.dukr, KEY1);
        if (!(readReg(r.iapsr) & IAPSR_DUL))
            throw LinkError(QStringLiteral("Data EEPROM / option unlock failed"));
    }
}

void Stm8Target::lockAll() {
    try {
        uint8_t s = readReg(m_dev.regs.iapsr);
        writeReg(m_dev.regs.iapsr, uint8_t(s & ~(IAPSR_PUL | IAPSR_DUL)));
    } catch (...) {
        // best effort
    }
}

QByteArray Stm8Target::readRange(uint32_t start, uint32_t size, const QString &stage) {
    QByteArray out(int(size), 0);
    const int chunk = std::max(64, m_link.maxChunk());
    for (uint32_t off = 0; off < size;) {
        m_ctx.checkCancel();
        int n = int(std::min<uint32_t>(uint32_t(chunk), size - off));
        m_link.readMem(start + off, reinterpret_cast<uint8_t *>(out.data()) + off, n);
        off += uint32_t(n);
        m_ctx.progress(off, size, stage);
    }
    return out;
}

QByteArray Stm8Target::read(AreaKind kind) {
    MemRange r = m_dev.range(kind);
    m_ctx.log(LogLevel::Info, QStringLiteral("Reading %1 (%2 bytes @ %3)").arg(Devices::areaName(kind)).arg(r.size).arg(hex(r.start)));
    return readRange(r.start, r.size, QStringLiteral("Reading %1").arg(Devices::areaShortName(kind)));
}

void Stm8Target::programBlock(uint32_t addr, const QByteArray &block) {
    setMode(CR2_PRG);
    m_link.writeMem(addr, reinterpret_cast<const uint8_t *>(block.constData()), int(block.size()));
    waitEop(addr);
}

void Stm8Target::program(const MemoryArea &area) {
    if (area.kind == AreaKind::Option) throw LinkError(QStringLiteral("Use programOptions for option bytes"));
    const int bs = m_dev.blockSize;
    const int nBlocks = (area.size() + bs - 1) / bs;
    QVector<int> blocks;
    for (int b = 0; b < nBlocks; ++b) {
        int s = b * bs, e = std::min(area.size(), s + bs);
        for (int i = s; i < e; ++i)
            if (area.defined[i]) { blocks << b; break; }
    }
    if (blocks.isEmpty()) {
        m_ctx.log(LogLevel::Warning, QStringLiteral("%1: nothing to program").arg(Devices::areaName(area.kind)));
        return;
    }
    m_ctx.log(LogLevel::Info, QStringLiteral("Programming %1: %2 block(s) of %3 bytes")
                                  .arg(Devices::areaName(area.kind)).arg(blocks.size()).arg(bs));
    unlockFor(area.kind);
    try {
        int done = 0;
        for (int b : blocks) {
            m_ctx.checkCancel();
            QByteArray block = area.data.mid(b * bs, bs);
            if (block.size() < bs) block.append(QByteArray(bs - int(block.size()), MemoryArea::kErased));
            programBlock(area.range.start + uint32_t(b * bs), block);
            m_ctx.progress(++done, blocks.size(), QStringLiteral("Programming %1").arg(Devices::areaShortName(area.kind)));
        }
    } catch (...) {
        lockAll();
        throw;
    }
    lockAll();
}

void Stm8Target::programOptions(const QByteArray &optionArea, bool allowProtect) {
    const OptionSpec &spec = OptionBytes::spec(m_dev.optionLayout);
    const MemRange r = m_dev.option;
    QByteArray want = optionArea;
    spec.fixComplements(want, r.start);
    const bool protect = OptionBytes::readoutProtected(m_dev, want);
    if (protect && !allowProtect)
        throw LinkError(QStringLiteral("Refusing to enable read-out protection without confirmation"));

    QByteArray current = readRange(r.start, r.size, QStringLiteral("Reading options"));
    QVector<uint32_t> addrs;
    for (uint32_t a : spec.programAddresses()) {
        int i = int(a - r.start);
        if (i >= 0 && i < want.size() && want[i] != current[i]) addrs << a;
    }
    // Program ROP last so the rest is written before protection kicks in.
    std::stable_sort(addrs.begin(), addrs.end(), [&](uint32_t a, uint32_t b) {
        return (a == r.start ? 1 : 0) < (b == r.start ? 1 : 0);
    });
    if (addrs.isEmpty()) {
        m_ctx.log(LogLevel::Info, QStringLiteral("Option bytes already match — nothing to write"));
        return;
    }
    m_ctx.log(LogLevel::Info, QStringLiteral("Writing %1 option byte(s)").arg(addrs.size()));
    unlockFor(AreaKind::Option);
    try {
        int done = 0;
        for (uint32_t a : addrs) {
            m_ctx.checkCancel();
            uint8_t v = uint8_t(want[int(a - r.start)]);
            setMode(CR2_OPT);
            m_link.writeMem(a, &v, 1);
            waitEop(a);
            m_ctx.log(LogLevel::Debug, QStringLiteral("  %1 ← %2").arg(hex(a)).arg(hex(v, 2)));
            m_ctx.progress(++done, addrs.size(), QStringLiteral("Programming options"));
        }
        setMode(0x00);
    } catch (...) {
        lockAll();
        throw;
    }
    lockAll();
}

int Stm8Target::verify(const MemoryArea &area, QByteArray *deviceContent) {
    QByteArray dev;
    if (area.kind == AreaKind::Option) {
        dev = readRange(area.range.start, area.range.size, QStringLiteral("Verifying options"));
    } else {
        // read only the spans that contain defined bytes (faster on big parts)
        dev = QByteArray(area.size(), MemoryArea::kErased);
        int i = 0, total = area.definedCount(), done = 0;
        while (i < area.size()) {
            if (!area.defined[i]) { ++i; continue; }
            int j = i;
            while (j < area.size() && area.defined[j]) ++j;
            for (int k = i; k < j;) {
                m_ctx.checkCancel();
                int n = std::min(m_link.maxChunk(), j - k);
                m_link.readMem(area.range.start + uint32_t(k), reinterpret_cast<uint8_t *>(dev.data()) + k, n);
                k += n;
                done += n;
                m_ctx.progress(done, total, QStringLiteral("Verifying %1").arg(Devices::areaShortName(area.kind)));
            }
            i = j;
        }
    }
    // Every byte is compared (no early exit) so all differences can be highlighted.
    QVector<uint32_t> onlyAddrs;
    if (area.kind == AreaKind::Option) onlyAddrs = OptionBytes::spec(m_dev.optionLayout).programAddresses();
    const QVector<MemRange> ranges = diffRanges(area, dev, area.kind == AreaKind::Option ? &onlyAddrs : nullptr);
    int bad = 0;
    for (const auto &r : ranges) bad += int(r.size);
    if (bad) {
        m_ctx.log(LogLevel::Error, QStringLiteral("%1: %2 byte(s) differ in %3 range(s)")
                                       .arg(Devices::areaName(area.kind)).arg(bad).arg(ranges.size()));
        const int shown = std::min<int>(int(ranges.size()), 10);
        for (int k = 0; k < shown; ++k) {
            const MemRange &r = ranges[k];
            const int i = int(r.start - area.range.start);
            const QString where = r.size == 1 ? hex(r.start) : QStringLiteral("%1–%2").arg(hex(r.start), hex(r.end() - 1));
            m_ctx.log(LogLevel::Warning, QStringLiteral("  %1  %2 byte(s)  expected %3, read %4")
                                             .arg(where).arg(r.size)
                                             .arg(hex(uint8_t(area.data[i]), 2), hex(uint8_t(dev[i]), 2)));
        }
        if (ranges.size() > shown)
            m_ctx.log(LogLevel::Warning, QStringLiteral("  … and %1 more range(s) — see the red bytes in the editor")
                                             .arg(ranges.size() - shown));
    }
    if (deviceContent) *deviceContent = dev;
    return bad;
}

QVector<MemRange> Stm8Target::diffRanges(const MemoryArea &area, const QByteArray &dev, const QVector<uint32_t> *onlyAddrs) {
    QVector<MemRange> out;
    const int n = std::min<int>(area.size(), int(dev.size()));
    for (int i = 0; i < n; ++i) {
        const uint32_t a = area.range.start + uint32_t(i);
        const bool differs = area.defined[i] && dev[i] != area.data[i] && (!onlyAddrs || onlyAddrs->contains(a));
        if (!differs) continue;
        if (!out.isEmpty() && out.back().end() == a) ++out.back().size;
        else out.push_back({a, 1});
    }
    return out;
}

void Stm8Target::erase(AreaKind kind) {
    if (kind == AreaKind::Option) throw LinkError(QStringLiteral("Option bytes cannot be erased; restore defaults instead"));
    MemoryArea blank;
    blank.reset(kind, m_dev.range(kind));
    blank.defined.fill(1);
    m_ctx.log(LogLevel::Info, QStringLiteral("Erasing %1").arg(Devices::areaName(kind)));
    program(blank);
}

bool Stm8Target::blankCheck(AreaKind kind, uint32_t *firstDirty, QByteArray *content) {
    QByteArray d = read(kind);
    if (content) *content = d;
    for (int i = 0; i < d.size(); ++i) {
        if (d[i] != MemoryArea::kErased) {
            if (firstDirty) *firstDirty = m_dev.range(kind).start + uint32_t(i);
            return false;
        }
    }
    return true;
}

bool Stm8Target::isReadoutProtected() {
    QByteArray rop(1, 0);
    m_link.readMem(m_dev.option.start, reinterpret_cast<uint8_t *>(rop.data()), 1);
    return OptionBytes::readoutProtected(m_dev, rop);
}

void Stm8Target::removeProtection(bool highSpeed) {
    m_ctx.log(LogLevel::Warning, QStringLiteral("Removing read-out protection — flash and EEPROM will be mass-erased"));
    const uint8_t v = OptionBytes::ropUnprotectedValue(m_dev);
    // A protected STM8L refuses the first ROP write (WR_PG_DIS); the second one, with the
    // unlock repeated, removes protection and triggers the mass erase (same as stm8flash).
    // STM8S takes it the first time; writing twice is harmless there.
    for (int pass = 1; pass <= 2; ++pass) {
        unlockFor(AreaKind::Option);
        setMode(CR2_OPT);
        m_link.writeMem(m_dev.option.start, &v, 1);
        QThread::msleep(7); // t_prog 6.6 ms max
        QElapsedTimer t;
        t.start();
        uint8_t s = 0;
        while (t.elapsed() < 300) {
            s = readReg(m_dev.regs.iapsr);
            if (s & (IAPSR_EOP | IAPSR_WR_PG_DIS)) break;
            QThread::usleep(500);
        }
        m_ctx.log(LogLevel::Debug, QStringLiteral("ROP write %1: IAPSR=0x%2").arg(pass).arg(s, 2, 16, QChar('0')));
    }
    QThread::msleep(100); // mass erase of flash + EEPROM
    setMode(0x00);
    lockAll();
    // The new ROP value is only loaded at reset: reconnect under reset so the rest of the
    // session sees the erased, unprotected device.
    QThread::msleep(50);
    m_link.disconnect(false);
    m_link.connect(highSpeed, m_ctx);
    if (isReadoutProtected())
        throw LinkError(QStringLiteral("Read-out protection is still active after the unlock. Power-cycle the board and try again."));
    m_ctx.log(LogLevel::Success, QStringLiteral("Read-out protection removed — device erased and unlocked"));
}

uint8_t Stm8Target::readRopByte() { return readReg(m_dev.option.start); }

void Stm8Target::writeRopByte(uint8_t value) {
    if (readRopByte() == value) return;
    const bool protect = OptionBytes::readoutProtected(m_dev, QByteArray(1, char(value)));
    m_ctx.log(LogLevel::Info, protect ? QStringLiteral("Restoring read-out protection (active after reset)")
                                      : QStringLiteral("Restoring read-out protection byte"));
    unlockFor(AreaKind::Option);
    setMode(CR2_OPT);
    m_link.writeMem(m_dev.option.start, &value, 1);
    waitEop(m_dev.option.start);
    setMode(0x00);
    lockAll();
    if (readRopByte() != value)
        throw LinkError(QStringLiteral("Could not restore the read-out protection byte (wrote 0x%1)").arg(value, 2, 16, QChar('0')));
}

bool Stm8Target::ensureUnprotected(bool autoUnlock, bool highSpeed) {
    if (!isReadoutProtected()) return false;
    if (!autoUnlock)
        throw ProtectedError(QStringLiteral("Device is read-out protected. Unlock it (mass erase) first, "
                                            "or turn on \"Unlock read-out protection automatically\"."));
    m_ctx.log(LogLevel::Warning, QStringLiteral("Device is read-out protected — unlocking automatically"));
    removeProtection(highSpeed);
    return true;
}

} // namespace ast
