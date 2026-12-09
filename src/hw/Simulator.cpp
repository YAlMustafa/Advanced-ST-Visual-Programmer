#include "Simulator.h"
#include "core/OptionBytes.h"
#include <QHash>
#include <QMutex>
#include <QThread>
#include <atomic>
#include <optional>

namespace ast {

namespace {
struct SimState {
    QByteArray mem;           // whole 0x00000..0x27FFF address space
    uint8_t iapsr = 0;
    uint8_t cr2 = 0;
    int pukrStep = 0, dukrStep = 0;
};
QHash<QString, SimState> g_states;
QVector<uint32_t> g_stuck;
QMutex g_mutex;
std::atomic_bool g_present{true};
constexpr uint32_t kSpace = 0x28000;

SimState &state(const Device &d) {
    auto it = g_states.find(d.name);
    if (it == g_states.end()) {
        SimState s;
        s.mem = QByteArray(int(kSpace), 0x00);
        // factory option bytes
        const OptionSpec &spec = OptionBytes::spec(d.optionLayout);
        QByteArray opt = spec.defaults(d.option);
        s.mem.replace(int(d.option.start), opt.size(), opt);
        // A tiny "factory test" firmware so a first read shows something
        const char demo[] = "\x82\x00\x80\x80\x82\x00\x80\x80AST demo firmware";
        s.mem.replace(int(d.flash.start), int(sizeof(demo) - 1), QByteArray(demo, int(sizeof(demo) - 1)));
        it = g_states.insert(d.name, s);
    }
    return it.value();
}
} // namespace

SimulatedLink::SimulatedLink(const Device &dev, int speedDelayUs) : m_dev(dev), m_delayUs(speedDelayUs) {}

QByteArray &SimulatedLink::memory() { return state(m_dev).mem; }

void SimulatedLink::resetAll() {
    QMutexLocker l(&g_mutex);
    g_states.clear();
}

void SimulatedLink::setTargetPresent(bool present) {
    QMutexLocker l(&g_mutex);
    // Attaching a chip after one was removed means a different (factory-fresh) chip.
    if (present && !g_present) g_states.clear();
    g_present = present;
}

bool SimulatedLink::detectTarget() {
    QThread::msleep(m_delayUs ? 15 : 0);
    return g_present;
}

void SimulatedLink::setStuckAddresses(const QVector<uint32_t> &addrs) {
    QMutexLocker l(&g_mutex);
    g_stuck = addrs;
}

void SimulatedLink::delay(int bytes) const {
    if (m_delayUs > 0) QThread::usleep(uint64_t(m_delayUs) * uint64_t(std::max(1, bytes)) / (m_highSpeed ? 4u : 1u));
}

void SimulatedLink::connect(bool highSpeed, OpContext &ctx) {
    m_highSpeed = highSpeed;
    if (!g_present) throw LinkError(QStringLiteral("SWIM error — no target answering (simulator: chip removed)"));
    ctx.log(LogLevel::Debug, QStringLiteral("SIM: SWIM entry sequence, connect under reset"));
    QThread::msleep(m_delayUs ? 120 : 0);
    QMutexLocker l(&g_mutex);
    auto &s = state(m_dev);
    s.iapsr = 0; s.cr2 = 0; s.pukrStep = s.dukrStep = 0;
    m_connected = true;
}

void SimulatedLink::disconnect(bool) { m_connected = false; }

static std::optional<ProbeStatus> g_statusOverride;

void SimulatedLink::setStatusOverride(const ProbeStatus &s) { g_statusOverride = s; }

ProbeStatus SimulatedLink::status() {
    if (g_statusOverride) return *g_statusOverride;
    return {QStringLiteral("Simulator"), QStringLiteral("virtual SWIM"), 3.30};
}

uint8_t SimulatedLink::readByte(uint32_t addr) {
    auto &s = state(m_dev);
    if (addr == m_dev.regs.iapsr) {
        uint8_t v = s.iapsr;
        s.iapsr &= uint8_t(~0x05); // EOP and WR_PG_DIS clear on read
        return v;
    }
    if (addr == m_dev.regs.cr2) return s.cr2;
    if (addr >= kSpace) return 0;
    // read-out protection: flash/EEPROM read back as 0x71 pattern
    QByteArray rop = s.mem.mid(int(m_dev.option.start), 1);
    if (OptionBytes::readoutProtected(m_dev, rop) && (m_dev.flash.contains(addr) || m_dev.eeprom.contains(addr)))
        return 0x71;
    return uint8_t(s.mem[int(addr)]);
}

void SimulatedLink::writeByte(uint32_t addr, uint8_t v) {
    auto &s = state(m_dev);
    const auto &r = m_dev.regs;
    if (addr == r.pukr) {
        if (s.pukrStep == 1 && v == 0xAE) { s.iapsr |= 0x02; s.pukrStep = 0; }
        else s.pukrStep = v == 0x56 ? 1 : 0;
        return;
    }
    if (addr == r.dukr) {
        if (s.dukrStep == 1 && v == 0x56) { s.iapsr |= 0x08; s.dukrStep = 0; }
        else s.dukrStep = v == 0xAE ? 1 : 0;
        return;
    }
    if (addr == r.iapsr) { s.iapsr = uint8_t((s.iapsr & ~0x0A) | (v & s.iapsr & 0x0A)); return; }
    if (addr == r.cr2) { s.cr2 = v; return; }
    if (r.ncr2 && addr == r.ncr2) return;
    if (addr >= kSpace) return;

    const bool inFlash = m_dev.flash.contains(addr);
    const bool inEe = m_dev.eeprom.contains(addr);
    const bool inOpt = m_dev.option.contains(addr);
    if (inFlash || inEe) {
        bool unlocked = inFlash ? (s.iapsr & 0x02) : (s.iapsr & 0x08);
        // UBC write protection (pages of block size counted from flash start, page 0 = none)
        uint8_t ubc = uint8_t(s.mem[int(m_dev.option.start + (m_dev.family == Family::STM8L ? 2 : 1))]);
        const uint32_t page = m_dev.blockSize == 64 ? 64u : 512u;
        bool ubcProt = inFlash && ubc && addr < m_dev.flash.start + uint32_t(ubc) * page;
        if (!unlocked || ubcProt) { s.iapsr |= 0x01; return; }
        if (!g_stuck.contains(addr)) s.mem[int(addr)] = char(v);
        s.iapsr |= 0x04;
        return;
    }
    if (inOpt) {
        if (!(s.iapsr & 0x08) || !(s.cr2 & 0x80)) { s.iapsr |= 0x01; return; }
        if (addr == m_dev.option.start) {
            QByteArray before = s.mem.mid(int(addr), 1);
            QByteArray after(1, char(v));
            if (OptionBytes::readoutProtected(m_dev, before) && !OptionBytes::readoutProtected(m_dev, after)) {
                // ROP removal triggers mass erase of program and data memory
                s.mem.replace(int(m_dev.flash.start), int(m_dev.flash.size), QByteArray(int(m_dev.flash.size), 0));
                s.mem.replace(int(m_dev.eeprom.start), int(m_dev.eeprom.size), QByteArray(int(m_dev.eeprom.size), 0));
            }
        }
        s.mem[int(addr)] = char(v);
        s.iapsr |= 0x04;
        return;
    }
    s.mem[int(addr)] = char(v); // RAM / registers
}

void SimulatedLink::readMem(uint32_t addr, uint8_t *buf, int len) {
    if (!m_connected) throw LinkError(QStringLiteral("Simulator: not connected"));
    delay(len);
    QMutexLocker l(&g_mutex);
    for (int i = 0; i < len; ++i) buf[i] = readByte(addr + uint32_t(i));
}

void SimulatedLink::writeMem(uint32_t addr, const uint8_t *buf, int len) {
    if (!m_connected) throw LinkError(QStringLiteral("Simulator: not connected"));
    delay(len);
    QMutexLocker l(&g_mutex);
    for (int i = 0; i < len; ++i) writeByte(addr + uint32_t(i), buf[i]);
}

} // namespace ast
