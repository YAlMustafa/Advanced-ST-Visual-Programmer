#include "StLink.h"
#include <QElapsedTimer>
#include <QThread>
#include <cstdio>

namespace ast {

namespace {
// Top level commands
constexpr uint8_t CMD_GET_VERSION = 0xF1;
constexpr uint8_t CMD_DEBUG = 0xF2;
constexpr uint8_t CMD_DFU = 0xF3;
constexpr uint8_t CMD_SWIM = 0xF4;
constexpr uint8_t CMD_GET_CURRENT_MODE = 0xF5;
constexpr uint8_t CMD_GET_TARGET_VOLTAGE = 0xF7;
// Sub commands
constexpr uint8_t DFU_EXIT = 0x07;
constexpr uint8_t DEBUG_EXIT = 0x21;
constexpr uint8_t SWIM_ENTER = 0x00;
constexpr uint8_t SWIM_EXIT = 0x01;
constexpr uint8_t SWIM_SPEED = 0x03;
constexpr uint8_t SWIM_ENTER_SEQ = 0x04;
constexpr uint8_t SWIM_GEN_RST = 0x05;
constexpr uint8_t SWIM_ASSERT_RESET = 0x07;
constexpr uint8_t SWIM_DEASSERT_RESET = 0x08;
constexpr uint8_t SWIM_READSTATUS = 0x09;
constexpr uint8_t SWIM_WRITEMEM = 0x0A;
constexpr uint8_t SWIM_READMEM = 0x0B;
constexpr uint8_t SWIM_READBUF = 0x0C;
// Modes returned by GET_CURRENT_MODE
constexpr uint8_t MODE_DFU = 0x00;
constexpr uint8_t MODE_DEBUG = 0x02;
constexpr uint8_t MODE_SWIM = 0x03;
// STM8 debug registers
constexpr uint32_t SWIM_CSR = 0x7F80;
constexpr uint32_t DM_CSR2 = 0x7F99;
constexpr uint8_t CSR_SAFE_MASK = 0x80, CSR_SWIM_DM = 0x20, CSR_HS = 0x10;
constexpr uint8_t DM_STALL = 0x08;

constexpr int kCmdSize = 16;
constexpr int kInlineData = 8;
} // namespace

QString StLinkVersion::text() const {
    if (!stlink) return QStringLiteral("unknown");
    return QStringLiteral("V%1J%2S%3").arg(stlink).arg(jtag).arg(swim);
}

QList<uint16_t> StLinkSwim::supportedPids() {
    return {0x3748, 0x374B, 0x3752, 0x374D, 0x374E, 0x374F, 0x3753, 0x3754, 0x3757};
}

QString StLinkSwim::modelName(uint16_t pid) {
    switch (pid) {
    case 0x3748: return QStringLiteral("ST-LINK/V2");
    case 0x374B: case 0x3752: return QStringLiteral("ST-LINK/V2-1");
    case 0x374D: return QStringLiteral("STLINK-V3 (loader)");
    case 0x374E: case 0x374F: case 0x3753: case 0x3754: return QStringLiteral("STLINK-V3");
    case 0x3757: return QStringLiteral("STLINK-V3PWR");
    default: return QStringLiteral("ST-LINK (%1)").arg(pid, 4, 16, QChar('0'));
    }
}

StLinkSwim::StLinkSwim(const UsbDeviceInfo &info) : m_info(info) {}

StLinkSwim::~StLinkSwim() {
    try {
        if (m_inSwim) disconnect(false);
    } catch (...) {
    }
    m_usb.close();
}

void StLinkSwim::send(const uint8_t *data, int len) {
    int n = m_usb.bulkWrite(m_usb.outEndpoint(), data, len);
    if (n != len) throw LinkError(QStringLiteral("USB write failed: %1").arg(m_usb.lastError()));
}

QByteArray StLinkSwim::command(const QByteArray &cmd, int rxLen, int timeoutMs) {
    static const bool trace = qEnvironmentVariableIsSet("AST_USB_TRACE");
    QByteArray pkt = cmd.left(kCmdSize);
    pkt.append(QByteArray(kCmdSize - int(pkt.size()), 0));
    if (trace) std::fprintf(stderr, "  >> %s\n", cmd.toHex(' ').constData());
    try {
        send(reinterpret_cast<const uint8_t *>(pkt.constData()), kCmdSize);
    } catch (...) {
        if (trace) std::fprintf(stderr, "     write failed: %s\n", m_usb.lastError().toLocal8Bit().constData());
        m_usb.resetPipe(m_usb.outEndpoint()); // clear a STALL so the session can continue
        throw;
    }
    QByteArray rx;
    if (rxLen > 0) {
        rx.resize(rxLen);
        int n = m_usb.bulkRead(m_usb.inEndpoint(), reinterpret_cast<uint8_t *>(rx.data()), rxLen, timeoutMs);
        if (n < 0) {
            if (trace) std::fprintf(stderr, "     read failed: %s\n", m_usb.lastError().toLocal8Bit().constData());
            throw LinkError(QStringLiteral("USB read failed: %1").arg(m_usb.lastError()));
        }
        rx.resize(n);
        if (trace) std::fprintf(stderr, "  << %s\n", rx.toHex(' ').constData());
    }
    return rx;
}

void StLinkSwim::waitSwimStatus(int timeoutMs) {
    QElapsedTimer t;
    t.start();
    for (;;) {
        QByteArray st = command(QByteArray::fromRawData("\xF4\x09", 2), 4);
        uint8_t s = st.isEmpty() ? 0xFF : uint8_t(st[0]);
        if (s == 0x00) return;
        if (s != 0x01) throw LinkError(QStringLiteral("SWIM error (status 0x%1) — check wiring, target power and NRST").arg(s, 2, 16, QChar('0')));
        if (t.elapsed() > timeoutMs) throw LinkError(QStringLiteral("SWIM busy timeout"));
        QThread::usleep(200);
    }
}

void StLinkSwim::swim(uint8_t sub, const QByteArray &args, bool waitStatus) {
    QByteArray c;
    c.append(char(CMD_SWIM));
    c.append(char(sub));
    c.append(args);
    command(c, 0);
    if (waitStatus) waitSwimStatus();
}

void StLinkSwim::openProbe() {
    if (m_usb.isOpen()) return;
    QString err;
    if (!m_usb.open(m_info.path, &err)) throw LinkError(err);
    // A previous session (another tool, or an aborted run) can leave a reply unread in the probe.
    // The ST-LINK then NAKs every new command until that reply is collected: drain it and reset
    // both pipes so we always start from a clean state.
    // Only the OUT pipe is reset: many ST-LINK firmwares (clones especially) do not reset their
    // IN data toggle on CLEAR_FEATURE, so resetting IN makes the host drop the next reply.
    // A dropped reply also re-aligns the toggle, so the version handshake is simply retried.
    uint8_t junk[512];
    for (int i = 0; i < 4 && m_usb.bulkRead(m_usb.inEndpoint(), junk, sizeof(junk), 100) > 0; ++i) {}
    m_usb.resetPipe(m_usb.outEndpoint());
    QByteArray v;
    for (int attempt = 1;; ++attempt) {
        try {
            v = command(QByteArray(1, char(CMD_GET_VERSION)) + char(0x80), 6, 400);
            if (v.size() == 6) break;
        } catch (const LinkError &) {
            if (attempt >= 5)
                throw LinkError(QStringLiteral("ST-LINK does not answer. Unplug and replug the probe, then try again."));
        }
    }
    if (v.size() >= 6) {
        uint8_t b0 = uint8_t(v[0]), b1 = uint8_t(v[1]);
        m_ver.stlink = (b0 >> 4) & 0x0F;
        m_ver.jtag = ((b0 & 0x0F) << 2) | ((b1 >> 6) & 0x03);
        m_ver.swim = b1 & 0x3F;
        m_ver.vid = uint16_t(uint8_t(v[2]) | (uint8_t(v[3]) << 8));
        m_ver.pid = uint16_t(uint8_t(v[4]) | (uint8_t(v[5]) << 8));
    }
    if (m_ver.stlink == 2 && m_ver.swim == 0)
        throw LinkError(QStringLiteral("This ST-LINK firmware has no SWIM support (STM32-only variant). "
                                       "An ST-LINK with a SWIM connector is required for STM8."));
}

double StLinkSwim::readTargetVoltage() {
    // ST-LINK/V2 (PID 3748) clones STALL this command and then hang until replugged,
    // so only ask V2-1 / V3 probes, where it is reliable.
    if (m_noVoltage || m_info.pid == 0x3748) return -1;
    try {
        QByteArray r = command(QByteArray(1, char(CMD_GET_TARGET_VOLTAGE)), 8);
        if (r.size() < 8) return -1;
        auto u32 = [&](int o) {
            return uint32_t(uint8_t(r[o])) | uint32_t(uint8_t(r[o + 1])) << 8 | uint32_t(uint8_t(r[o + 2])) << 16 |
                   uint32_t(uint8_t(r[o + 3])) << 24;
        };
        uint32_t ref = u32(0), meas = u32(4);
        if (!ref) return -1;
        return 2.0 * double(meas) * 1.2 / double(ref);
    } catch (...) {
        // Some ST-LINK/V2 clones STALL this command. Clear the halt on both pipes so the
        // session can go on, and don't ask again on this connection.
        m_usb.resetPipe(m_usb.inEndpoint());
        m_usb.resetPipe(m_usb.outEndpoint());
        m_noVoltage = true;
        return -1;
    }
}

void StLinkSwim::leaveCurrentMode() {
    QByteArray m = command(QByteArray(1, char(CMD_GET_CURRENT_MODE)), 2);
    uint8_t mode = m.isEmpty() ? 0xFF : uint8_t(m[0]);
    if (mode == MODE_DFU) command(QByteArray(1, char(CMD_DFU)) + char(DFU_EXIT), 0);
    else if (mode == MODE_DEBUG) command(QByteArray(1, char(CMD_DEBUG)) + char(DEBUG_EXIT), 0);
    else if (mode == MODE_SWIM) command(QByteArray(1, char(CMD_SWIM)) + char(SWIM_EXIT), 0);
    QThread::msleep(5);
}

void StLinkSwim::writeByte(uint32_t addr, uint8_t v) { writeMem(addr, &v, 1); }

void StLinkSwim::connect(bool highSpeed, OpContext &ctx) {
    openProbe();
    ctx.log(LogLevel::Debug, QStringLiteral("%1 firmware %2").arg(modelName(m_info.pid), m_ver.text()));
    double v = readTargetVoltage();
    if (v >= 0) {
        ctx.log(LogLevel::Info, QStringLiteral("Target voltage %1 V").arg(v, 0, 'f', 2));
        if (v < 1.5) throw LinkError(QStringLiteral("Target voltage is %1 V — is the board powered and VDD connected to the probe?").arg(v, 0, 'f', 2));
    }
    leaveCurrentMode();
    // The first SWIM activation after the probe was idle sometimes fails with status 0x04 and
    // works straight away on a second try: retry once before reporting an error.
    try {
        enterSwim(highSpeed);
    } catch (const LinkError &e) {
        ctx.log(LogLevel::Debug, QStringLiteral("SWIM activation failed (%1), retrying").arg(e.message()));
        try { command(QByteArray(1, char(CMD_SWIM)) + char(SWIM_EXIT), 0); } catch (...) {}
        m_inSwim = false;
        QThread::msleep(50);
        enterSwim(highSpeed);
    }
    ctx.log(LogLevel::Debug, QStringLiteral("SWIM active, %1 speed, CPU stalled").arg(highSpeed ? "high" : "low"));
}

void StLinkSwim::enterSwim(bool highSpeed) {
    // Enter SWIM mode on the probe (no status reply for this one)
    command(QByteArray(1, char(CMD_SWIM)) + char(SWIM_ENTER), 0);
    QThread::msleep(10);
    m_inSwim = true;
    // Connect under reset: hold NRST, send the SWIM activation sequence, configure SWIM_CSR.
    swim(SWIM_ASSERT_RESET);
    QThread::msleep(2);
    swim(SWIM_DEASSERT_RESET);
    QThread::msleep(2);
    swim(SWIM_ASSERT_RESET);
    QThread::msleep(2);
    swim(SWIM_ENTER_SEQ);
    swim(SWIM_SPEED, QByteArray(1, 0x00)); // low speed for the handshake
    swim(SWIM_GEN_RST);
    writeByte(SWIM_CSR, CSR_SAFE_MASK | CSR_SWIM_DM);
    swim(SWIM_DEASSERT_RESET);
    QThread::msleep(10); // option bytes load, core held by SWIM_DM
    writeByte(DM_CSR2, DM_STALL);
    if (highSpeed) {
        writeByte(SWIM_CSR, CSR_SAFE_MASK | CSR_SWIM_DM | CSR_HS);
        QThread::msleep(1);
        swim(SWIM_SPEED, QByteArray(1, 0x01));
    }
    // Sanity check: SWIM_CSR must read back with SWIM_DM set
    uint8_t csr = 0;
    readMem(SWIM_CSR, &csr, 1);
    if (!(csr & CSR_SWIM_DM))
        throw LinkError(QStringLiteral("Target did not enter SWIM debug mode (SWIM_CSR=0x%1)").arg(csr, 2, 16, QChar('0')));
}

bool StLinkSwim::detectTarget() {
    // Connect under reset, exactly like programming does. A "hot" SWIM entry (no NRST) is
    // not reliable: low-power firmware (STM8L halt / active-halt) stops answering a few
    // seconds after boot, which looked like the chip being removed. After this check the
    // CPU stays stalled, so an attached chip keeps answering until it is taken away.
    openProbe(); // probe problems are real errors, not "no chip"
    bool present = false;
    try {
        SilentContext quiet;
        connect(false, quiet);
        present = true;
        m_detectError.clear();
    } catch (const LinkError &e) {
        present = false;
        m_detectError = e.message();
    }
    try {
        command(QByteArray(1, char(CMD_SWIM)) + char(SWIM_EXIT), 0);
    } catch (...) {
    }
    m_inSwim = false;
    return present;
}

void StLinkSwim::disconnect(bool runTarget) {
    if (!m_inSwim) return;
    try {
        if (runTarget) {
            writeByte(DM_CSR2, 0x00);
            writeByte(SWIM_CSR, 0x00);
            swim(SWIM_ASSERT_RESET);
            QThread::msleep(20);
            swim(SWIM_DEASSERT_RESET);
            QThread::msleep(5);
        }
    } catch (...) {
    }
    try {
        command(QByteArray(1, char(CMD_SWIM)) + char(SWIM_EXIT), 0);
    } catch (...) {
    }
    m_inSwim = false;
}

void StLinkSwim::readMem(uint32_t addr, uint8_t *buf, int len) {
    while (len > 0) {
        int n = std::min(len, maxChunk());
        QByteArray c;
        c.append(char(CMD_SWIM));
        c.append(char(SWIM_READMEM));
        c.append(char((n >> 8) & 0xff));
        c.append(char(n & 0xff));
        for (int s = 24; s >= 0; s -= 8) c.append(char((addr >> s) & 0xff));
        command(c, 0);
        waitSwimStatus();
        QByteArray rx = command(QByteArray(1, char(CMD_SWIM)) + char(SWIM_READBUF), n);
        if (rx.size() != n) throw LinkError(QStringLiteral("Short SWIM read (%1 of %2 bytes)").arg(rx.size()).arg(n));
        memcpy(buf, rx.constData(), size_t(n));
        buf += n;
        addr += uint32_t(n);
        len -= n;
    }
}

void StLinkSwim::writeMem(uint32_t addr, const uint8_t *buf, int len) {
    while (len > 0) {
        int n = std::min(len, maxChunk());
        QByteArray c;
        c.append(char(CMD_SWIM));
        c.append(char(SWIM_WRITEMEM));
        c.append(char((n >> 8) & 0xff));
        c.append(char(n & 0xff));
        for (int s = 24; s >= 0; s -= 8) c.append(char((addr >> s) & 0xff));
        const int inl = std::min(n, kInlineData);
        c.append(reinterpret_cast<const char *>(buf), inl);
        command(c, 0);
        if (n > inl) send(buf + inl, n - inl);
        waitSwimStatus();
        buf += n;
        addr += uint32_t(n);
        len -= n;
    }
}

ProbeStatus StLinkSwim::status() {
    ProbeStatus s;
    s.name = modelName(m_info.pid);
    s.firmware = m_ver.text();
    s.targetVolts = readTargetVoltage();
    return s;
}

} // namespace ast
