#include "StLinkDebug.h"
#include <QThread>
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace ast::stm32 {

namespace {
constexpr int DEBUG = 0xF2;
QByteArray le32(uint32_t v) { QByteArray b(4, 0); qToLittleEndian<quint32>(v, b.data()); return b; }
QByteArray le16(int v) { QByteArray b(2, 0); qToLittleEndian<quint16>(quint16(v), b.data()); return b; }
uint32_t rd32(const QByteArray &b, int o) { return qFromLittleEndian<quint32>(b.constData() + o); }

QString statusText(uint8_t s) {
    switch (s) {
    case 0x04: return QStringLiteral("no target answers");
    case 0x05: return QStringLiteral("no debug interface found");
    case 0x09: case 0x0A: return QStringLiteral("no device connected");
    case 0x0C: case 0x0D: return QStringLiteral("memory access failed");
    case 0x10: return QStringLiteral("the access port is busy");
    case 0x11: return QStringLiteral("access to this address is not possible");
    case 0x12: return QStringLiteral("access port error");
    case 0x13: return QStringLiteral("access port parity error");
    case 0x14: return QStringLiteral("the debug port is busy");
    case 0x15: return QStringLiteral("debug port fault");
    case 0x16: return QStringLiteral("debug port error");
    case 0x17: return QStringLiteral("debug port parity error");
    case 0x18: case 0x19: return QStringLiteral("access port write error");
    case 0x1D: return QStringLiteral("access port not found");
    case 0x81: return QStringLiteral("the core did not stop");
    default: return QStringLiteral("error 0x%1").arg(s, 2, 16, QChar('0'));
    }
}
} // namespace

StLinkDebug::~StLinkDebug() {
    try { leave(); } catch (...) {}
    m_usb.close();
}

void StLinkDebug::send(const uint8_t *data, int len) {
    if (m_usb.bulkWrite(m_usb.outEndpoint(), data, len) != len) {
        const QString e = m_usb.lastError();
        m_usb.resetPipe(m_usb.outEndpoint());
        throw LinkError(QStringLiteral("USB write failed: %1").arg(e));
    }
}

QByteArray StLinkDebug::command(std::initializer_list<int> head, const QByteArray &args, int rxLen, int timeoutMs) {
    if (!m_usb.isOpen()) throw LinkError(QStringLiteral("The ST-LINK is not open"));
    uint8_t pkt[16] = {};
    int n = 0;
    for (int b : head) pkt[n++] = uint8_t(b);
    memcpy(pkt + n, args.constData(), size_t(std::min<qsizetype>(args.size(), 16 - n)));
    send(pkt, 16);
    QByteArray rx(rxLen, 0);
    if (rxLen) {
        const int got = m_usb.bulkRead(m_usb.inEndpoint(), reinterpret_cast<uint8_t *>(rx.data()), rxLen, timeoutMs);
        if (got < 0) throw LinkError(QStringLiteral("USB read failed: %1").arg(m_usb.lastError()));
        rx.resize(got);
    }
    return rx;
}

QByteArray StLinkDebug::checked(std::initializer_list<int> head, const QByteArray &args, int rxLen) {
    for (int attempt = 0;; ++attempt) {
        const QByteArray r = command(head, args, rxLen);
        const uint8_t s = r.isEmpty() ? 0xFF : uint8_t(r[0]);
        if (s == 0x80) return r;
        if ((s == 0x10 || s == 0x14) && attempt < 8) { QThread::usleep(1000u << attempt); continue; }
        throw LinkError(statusText(s));
    }
}

void StLinkDebug::openProbe(OpContext &ctx) {
    if (!m_usb.isOpen()) {
        QString err;
        if (!m_usb.open(m_info.path, &err)) throw LinkError(err);
        // Same recovery as in the SWIM driver: collect a reply another session left behind, reset only
        // the OUT pipe (clones do not reset their IN toggle) and repeat the version request.
        uint8_t junk[512];
        for (int i = 0; i < 4 && m_usb.bulkRead(m_usb.inEndpoint(), junk, sizeof junk, 100) > 0; ++i) {}
        m_usb.resetPipe(m_usb.outEndpoint());
        QByteArray v;
        for (int attempt = 1; v.size() != 6; ++attempt) {
            try { v = command({0xF1, 0x80}, {}, 6, 400); } catch (const LinkError &) { v.clear(); }
            if (v.size() != 6 && attempt >= 5) {
                m_usb.close();
                throw LinkError(QStringLiteral("The ST-LINK does not answer. Unplug it, plug it in again and retry."));
            }
        }
        const uint8_t b0 = uint8_t(v[0]), b1 = uint8_t(v[1]);
        m_ver.stlink = b0 >> 4;
        m_ver.jtag = (b0 & 0x0F) << 2 | b1 >> 6;
        m_ver.swim = b1 & 0x3F;
        if (m_ver.stlink >= 3) {
            const QByteArray x = command({0xFB, 0x80}, {}, 12);
            if (x.size() >= 3) { m_ver.stlink = uint8_t(x[0]); m_ver.swim = uint8_t(x[1]); m_ver.jtag = uint8_t(x[2]); }
        }
        if (m_ver.stlink < 2) throw LinkError(QStringLiteral("ST-LINK/V1 is not supported"));
        if (m_ver.stlink == 2 && m_ver.jtag < 26)
            ctx.log(LogLevel::Warning, QStringLiteral("The ST-LINK firmware (%1) is old. Updating it with ST's upgrade tool is recommended.").arg(m_ver.text()));
    }
    // V2 clones (PID 3748) hang on the voltage request, see StLinkSwim.
    m_volts = -1;
    if (!m_noVoltage && m_info.pid != 0x3748) {
        try {
            const QByteArray r = command({0xF7}, {}, 8);
            if (r.size() == 8 && rd32(r, 0)) m_volts = 2.4 * double(rd32(r, 4)) / double(rd32(r, 0));
        } catch (const LinkError &) {
            m_usb.resetPipe(m_usb.inEndpoint());
            m_usb.resetPipe(m_usb.outEndpoint());
            m_noVoltage = true;
        }
    }
}

ProbeStatus StLinkDebug::status() { return {StLinkSwim::modelName(m_info.pid), m_ver.text(), m_volts}; }

void StLinkDebug::leaveCurrentMode() {
    const QByteArray m = command({0xF5}, {}, 2);
    const int mode = m.isEmpty() ? 0xFF : uint8_t(m[0]);
    if (mode == 0) command({0xF3, 0x07}, {}, 0);          // mass storage / DFU
    else if (mode == 2) command({DEBUG, 0x21}, {}, 0);
    else if (mode == 3) command({0xF4, 0x01}, {}, 0);     // SWIM
    else return;
    QThread::msleep(5);
}

int StLinkDebug::setFrequency(DebugPort port, int kHz) {
    const bool jtag = port == DebugPort::Jtag;
    if (m_ver.stlink >= 3) {
        const QByteArray r = checked({DEBUG, 0x62, jtag ? 1 : 0}, {}, 52);
        const int n = r.size() >= 12 ? std::min<int>(int(rd32(r, 8)), int(r.size() - 12) / 4) : 0;
        int best = 0, lowest = 0;
        for (int i = 0; i < n; ++i) {
            const int f = int(rd32(r, 12 + 4 * i));
            if (f <= 0) continue;
            if (f <= kHz) best = std::max(best, f);
            lowest = lowest ? std::min(lowest, f) : f;
        }
        if (!best) best = lowest;
        if (best) checked({DEBUG, 0x61, jtag ? 1 : 0, 0}, le32(uint32_t(best)), 8);
        return best ? best : kHz;
    }
    struct Step { int kHz, div; };
    static const Step swd[] = {{4000, 0}, {1800, 1}, {1200, 2}, {950, 3}, {480, 7}, {240, 15}, {125, 31}, {100, 40}};
    static const Step jt[] = {{9000, 4}, {4500, 8}, {2250, 16}, {1125, 32}, {562, 64}, {281, 128}, {140, 256}};
    const Step *t = jtag ? jt : swd;
    const int n = jtag ? int(std::size(jt)) : int(std::size(swd));
    if (m_ver.jtag < (jtag ? 24 : 22)) return jtag ? 1125 : 1800; // fixed speed in old firmware
    const Step *s = &t[n - 1];
    for (int i = 0; i < n; ++i) if (t[i].kHz <= kHz) { s = &t[i]; break; }
    checked({DEBUG, jtag ? 0x44 : 0x43}, le16(s->div), 2);
    return s->kHz;
}

int StLinkDebug::enter(DebugPort port, int freqKHz) {
    m_active = false;
    m_openAps.clear();
    m_block = 0;
    leaveCurrentMode();
    const int f = setFrequency(port, freqKHz);
    if (m_nrst) { try { checked({DEBUG, 0x3C, 0}, {}, 2); } catch (const LinkError &) {} }
    checked({DEBUG, 0x30, port == DebugPort::Jtag ? 0xA4 : 0xA3}, {}, 2);
    m_active = true;
    if (m_nrst) checked({DEBUG, 0x3C, 0}, {}, 2); // entering the mode can release the line
    m_ap = 0;
    return f;
}

void StLinkDebug::leave() {
    if (!m_usb.isOpen()) return;
    if (m_swo) stopSwo();
    if (m_active) {
        for (int ap : std::as_const(m_openAps)) { try { command({DEBUG, 0x4C, ap}, {}, 2); } catch (const LinkError &) {} }
        m_active = false;
        command({DEBUG, 0x21}, {}, 0);
    }
    m_openAps.clear();
}

void StLinkDebug::setNrst(bool asserted) {
    m_nrst = asserted;
    // Before the first enter() the line is driven there: some firmwares only accept it in debug mode.
    if (m_active || !asserted) checked({DEBUG, 0x3C, asserted ? 0 : 1}, {}, 2);
}

void StLinkDebug::selectAp(int ap) {
    if ((m_ver.stlink >= 3 || m_ver.jtag >= 28) && !m_openAps.contains(ap)) {
        try { checked({DEBUG, 0x4B, ap}, {}, 2); m_openAps.insert(ap); }
        catch (const LinkError &) { if (ap != 0) throw; }
    } else if (ap != 0 && !m_openAps.contains(ap)) {
        throw LinkError(QStringLiteral("this device needs a newer ST-LINK firmware (V2J28 or later)"));
    }
    if (ap != m_ap) m_block = 0;
    m_ap = ap;
}

uint32_t StLinkDebug::idcode() {
    const QByteArray r = checked({DEBUG, 0x31}, {}, 12);
    return r.size() >= 8 ? rd32(r, 4) : 0;
}

bool StLinkDebug::block(bool write, int width, uint32_t addr, uint8_t *rd, const uint8_t *wr, int len) {
    const int cmd = width == 4 ? (write ? 0x08 : 0x07) : width == 2 ? (write ? 0x48 : 0x47) : (write ? 0x0D : 0x0C);
    const QByteArray args = le32(addr) + le16(len) + char(m_ap);
    if (write) {
        command({DEBUG, cmd}, args, 0);
        send(wr, len);
    } else {
        // One byte cannot be transferred alone: the probe always sends two.
        const int rx = std::max(len, 2);
        const QByteArray r = command({DEBUG, cmd}, args, rx);
        if (r.size() < len) throw LinkError(QStringLiteral("The ST-LINK sent an incomplete answer"));
        memcpy(rd, r.constData(), size_t(len));
    }
    const bool ext = m_ver.stlink >= 3 || m_ver.jtag >= 15;
    const QByteArray st = ext ? command({DEBUG, 0x3E}, {}, 12) : command({DEBUG, 0x3B}, {}, 2);
    const uint8_t s = st.isEmpty() ? 0xFF : uint8_t(st[0]);
    if (s == 0x80) return true;
    if (s == 0x10 || s == 0x14) return false;
    throw LinkError(QStringLiteral("%1 (0x%2)").arg(statusText(s)).arg(ext && st.size() >= 8 ? rd32(st, 4) : addr, 8, 16, QChar('0')));
}

void StLinkDebug::transfer(bool write, int width, uint32_t addr, uint8_t *rd, const uint8_t *wr, int len) {
    for (int attempt = 0; !block(write, width, addr, rd, wr, len); ++attempt) {
        if (attempt >= 8) throw LinkError(QStringLiteral("The target is busy (0x%1)").arg(addr, 8, 16, QChar('0')));
        QThread::usleep(1000u << attempt);
    }
}

int StLinkDebug::maxBlock() {
    if (!m_block) {
        // The address of the memory port only counts up inside one block: 1 KB, 4 KB on Cortex-M3/M4.
        m_block = 1024;
        uint8_t b[4];
        transfer(false, 4, 0xE000ED00, b, nullptr, 4);
        const int part = qFromLittleEndian<quint32>(b) >> 4 & 0xFFF;
        if (part == 0xC23 || part == 0xC24) m_block = 4096;
    }
    return m_block;
}

void StLinkDebug::readMem(uint32_t addr, uint8_t *buf, int len) {
    while (len > 0) {
        int n;
        if ((addr & 3) || len < 4) {
            n = std::min(len, int(4 - (addr & 3)));
            transfer(false, 1, addr, buf, nullptr, n);
        } else {
            const int block = maxBlock();
            n = std::min(len & ~3, block - int(addr % uint32_t(block)));
            transfer(false, 4, addr, buf, nullptr, n);
        }
        addr += uint32_t(n); buf += n; len -= n;
    }
}

void StLinkDebug::writeMem(uint32_t addr, const uint8_t *buf, int len) {
    while (len > 0) {
        int n;
        if ((addr & 3) || len < 4) {
            n = std::min(len, int(4 - (addr & 3)));
            transfer(true, 1, addr, nullptr, buf, n);
        } else {
            const int block = maxBlock();
            n = std::min(len & ~3, block - int(addr % uint32_t(block)));
            transfer(true, 4, addr, nullptr, buf, n);
        }
        addr += uint32_t(n); buf += n; len -= n;
    }
}

uint16_t StLinkDebug::read16(uint32_t addr) {
    uint8_t b[2];
    if (m_ver.stlink < 3 && m_ver.jtag < 26) readMem(addr, b, 2);
    else transfer(false, 2, addr, b, nullptr, 2);
    return qFromLittleEndian<quint16>(b);
}

void StLinkDebug::write16(uint32_t addr, uint16_t v) {
    if (m_ver.stlink < 3 && m_ver.jtag < 26) throw LinkError(QStringLiteral("16-bit access needs a newer ST-LINK firmware (V2J26 or later)"));
    uint8_t b[2];
    qToLittleEndian<quint16>(v, b);
    transfer(true, 2, addr, nullptr, b, 2);
}

uint32_t StLinkDebug::read32(uint32_t addr) {
    if (m_ap != 0 || addr < 0xE0000000) return DebugLink::read32(addr);
    const QByteArray r = checked({DEBUG, 0x36}, le32(addr), 8); // one round trip instead of three
    if (r.size() < 8) throw LinkError(QStringLiteral("The ST-LINK sent an incomplete answer"));
    return rd32(r, 4);
}

void StLinkDebug::write32(uint32_t addr, uint32_t v) {
    if (m_ap != 0 || addr < 0xE0000000) { DebugLink::write32(addr, v); return; }
    checked({DEBUG, 0x35}, le32(addr) + le32(v), 2);
}

uint32_t StLinkDebug::readCoreReg(int reg) {
    if (m_ap != 0 || reg > 18) return DebugLink::readCoreReg(reg);
    const QByteArray r = checked({DEBUG, 0x33, reg}, {}, 8);
    if (r.size() < 8) throw LinkError(QStringLiteral("The ST-LINK sent an incomplete answer"));
    return rd32(r, 4);
}

void StLinkDebug::writeCoreReg(int reg, uint32_t v) {
    if (m_ap != 0 || reg > 18) { DebugLink::writeCoreReg(reg, v); return; }
    checked({DEBUG, 0x34, reg}, le32(v), 2);
}

void StLinkDebug::startSwo(int baud) {
    if (!supportsSwo()) throw LinkError(QStringLiteral("This ST-LINK firmware has no SWO trace"));
    checked({DEBUG, 0x40}, le16(4096) + le32(uint32_t(baud)), 2);
    m_swo = true;
}

void StLinkDebug::stopSwo() {
    if (!m_swo) return;
    m_swo = false;
    try { checked({DEBUG, 0x41}, {}, 2); } catch (const LinkError &) {}
}

QByteArray StLinkDebug::readSwo() {
    if (!m_swo) return {};
    const QByteArray r = command({DEBUG, 0x42}, {}, 2);
    const int n = r.size() == 2 ? qFromLittleEndian<quint16>(r.constData()) : 0;
    if (!n) return {};
    QByteArray d(n, 0);
    const int got = m_usb.bulkRead(m_info.pid == 0x3748 ? 0x83 : 0x82, reinterpret_cast<uint8_t *>(d.data()), n, 500);
    d.resize(std::max(0, got));
    return d;
}

} // namespace ast::stm32
