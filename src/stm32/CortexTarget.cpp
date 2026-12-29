#include "CortexTarget.h"
#include <QElapsedTimer>
#include <QThread>
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace ast::stm32 {

namespace {
constexpr uint32_t DHCSR = 0xE000EDF0, DEMCR = 0xE000EDFC, AIRCR = 0xE000ED0C, DFSR = 0xE000ED30, CPUID = 0xE000ED00;
constexpr uint32_t DBGKEY = 0xA05F0000, C_DEBUGEN = 1, C_HALT = 2, C_STEP = 4, C_MASKINTS = 8;
constexpr uint32_t S_HALT = 1u << 17, S_SLEEP = 1u << 18, S_LOCKUP = 1u << 19;
constexpr uint32_t STACK = 1024;

QString hex(uint32_t v, int w = 8) { return "0x" + QStringLiteral("%1").arg(v, w, 16, QChar('0')).toUpper(); }

// tools/stm32/hash_stub.s
const uint16_t kHashStub[] = {
    0xB5F0, 0x2900, 0xD016, 0x6802, 0x6843, 0x18D3, 0x468C, 0x210D, 0x2400, 0x2500, 0x2600, 0xE004, 0xCA80, 0x19E4,
    0x192D, 0x407E, 0x41CE, 0x429A, 0xD1F8, 0x6084, 0x60C5, 0x6106, 0x3014, 0x4661, 0x3901, 0xE7E6, 0x2001, 0xBDF0};

bool validCpuid(uint32_t v) { return v != 0 && v != 0xFFFFFFFF && (v >> 24) == 0x41; }

struct RegName { const char *name; int sel; };
const RegName kRegs[] = {{"R0", 0}, {"R1", 1}, {"R2", 2}, {"R3", 3}, {"R4", 4}, {"R5", 5}, {"R6", 6}, {"R7", 7}, {"R8", 8},
                         {"R9", 9}, {"R10", 10}, {"R11", 11}, {"R12", 12}, {"SP", 13}, {"LR", 14}, {"PC", 15}, {"xPSR", 16},
                         {"MSP", 17}, {"PSP", 18}, {"CONTROL", 20}};
} // namespace

CortexTarget::CortexTarget(std::unique_ptr<DebugLink> link, DebugOptions opt) : m_link(std::move(link)), m_opt(opt) {}
CortexTarget::~CortexTarget() { if (m_connected) { try { disconnect(true); } catch (...) {} } }

// ------------------------------------------------------------------------------------------ connection

void CortexTarget::findAp() {
    const QVector<int> list = m_opt.ap >= 0 ? QVector<int>{m_opt.ap} : QVector<int>{0, 1};
    QString err;
    for (int ap : list) {
        try {
            m_link->selectAp(ap);
            if (validCpuid(m_link->read32(CPUID))) { m_ap = ap; return; }
            err = QStringLiteral("no Cortex-M core answers");
        } catch (const LinkError &e) { err = e.message(); }
    }
    throw LinkError(err);
}

bool CortexTarget::waitHalt(int ms) {
    QElapsedTimer t;
    t.start();
    do {
        try { if (m_link->read32(DHCSR) & S_HALT) return true; } catch (const LinkError &) {} // not reachable during the reset itself
        QThread::msleep(1);
    } while (t.elapsed() < ms);
    return false;
}

void CortexTarget::resetHalt() {
    dropLoader();
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT);
    const uint32_t demcr = m_link->read32(DEMCR);
    m_link->write32(DEMCR, demcr | 1); // stop at the reset vector
    if (m_opt.reset == ResetMode::Hardware) {
        m_link->setNrst(true);
        QThread::msleep(5);
        m_link->setNrst(false);
    } else {
        try { m_link->write32(AIRCR, 0x05FA0004); } catch (const LinkError &) {} // the reset can swallow the answer
    }
    if (!waitHalt(600)) {
        // Boot ROMs and secure firmware can run first: halt as soon as the core is reachable again.
        bool ok = false;
        for (int i = 0; i < 40 && !ok; ++i) {
            try { m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT); ok = waitHalt(20); } catch (const LinkError &) { QThread::msleep(10); }
        }
        if (!ok) throw LinkError(QStringLiteral("The core does not stop after a reset"));
    }
    m_link->write32(DEMCR, demcr & ~1u);
    m_wasReset = true;
}

void CortexTarget::attach(OpContext &ctx, ConnectMode mode, int freq) {
    Q_UNUSED(ctx);
    m_wasReset = false;
    dropLoader();
    if (mode == ConnectMode::UnderReset) {
        m_link->setNrst(true);
        QThread::msleep(5);
        try {
            m_opt.freqKHz = m_link->enter(m_opt.port, freq);
            findAp();
            m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT);
            m_link->write32(DEMCR, m_link->read32(DEMCR) | 1);
        } catch (...) {
            m_link->setNrst(false);
            throw;
        }
        m_link->setNrst(false);
        if (!waitHalt(600)) {
            m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT);
            if (!waitHalt(200)) throw LinkError(QStringLiteral("The core does not stop after releasing NRST"));
        }
        m_link->write32(DEMCR, m_link->read32(DEMCR) & ~1u);
        m_wasReset = true;
        return;
    }
    m_opt.freqKHz = m_link->enter(m_opt.port, freq);
    findAp();
    if (mode == ConnectMode::Normal) resetHalt();
}

void CortexTarget::connect(OpContext &ctx) {
    m_link->openProbe(ctx);
    const ProbeStatus probe = m_link->status();
    m_info.probe = probe;
    ctx.log(LogLevel::Info, QStringLiteral("%1 %2%3").arg(probe.name, probe.firmware,
            probe.targetVolts >= 0 ? QStringLiteral(", target voltage %1 V").arg(probe.targetVolts, 0, 'f', 2) : QString()));
    const int freq = m_opt.freqKHz;
    // The requested way first, then the ones that also work with sleeping firmware or long wires.
    struct Try { ConnectMode mode; int freq; };
    QVector<Try> tries{{m_opt.mode, freq}};
    if (m_opt.mode == ConnectMode::Normal) tries += {{ConnectMode::UnderReset, freq}, {ConnectMode::Normal, std::min(freq, 950)}, {ConnectMode::UnderReset, std::min(freq, 480)}};
    else if (freq > 950) tries.push_back({m_opt.mode, 950});
    QString first;
    bool ok = false;
    for (const Try &t : std::as_const(tries)) {
        ctx.checkCancel();
        try {
            attach(ctx, t.mode, t.freq);
            if (!first.isEmpty())
                ctx.log(LogLevel::Info, QStringLiteral("Connected %1at %2 kHz").arg(t.mode == ConnectMode::UnderReset ? QStringLiteral("under reset ") : QString()).arg(m_opt.freqKHz));
            ok = true;
            break;
        } catch (const LinkError &e) {
            if (first.isEmpty()) first = e.message();
            ctx.log(LogLevel::Debug, QStringLiteral("Connection attempt failed: %1").arg(e.message()));
            try { m_link->leave(); } catch (const LinkError &) {}
        }
    }
    if (!ok) {
        QString hint = QStringLiteral("Check the wiring (%1, GND, NRST) and the power of the board").arg(m_opt.port == DebugPort::Swd ? "SWDIO, SWCLK" : "TMS, TCK, TDI, TDO");
        if (probe.targetVolts >= 0 && probe.targetVolts < 1.0) hint = QStringLiteral("The target has no power (%1 V measured)").arg(probe.targetVolts, 0, 'f', 2);
        throw LinkError(QStringLiteral("No STM32 found: %1. %2.").arg(first, hint));
    }
    m_connected = true;
    m_info.connection = QStringLiteral("%1, %2").arg(m_opt.port == DebugPort::Swd ? "SWD" : "JTAG",
                                                      m_opt.freqKHz >= 1000 ? QStringLiteral("%1 MHz").arg(m_opt.freqKHz / 1000.0) : QStringLiteral("%1 kHz").arg(m_opt.freqKHz));
    int rev = 0;
    const int id = detectId(&rev, ctx);
    m_internal = {};
    m_external = {};
    m_parallel = -1;
    m_noHash = false;
    identify(id, rev, ctx);
    ctx.log(LogLevel::Success, QStringLiteral("%1 (ID %2, revision %3), %4, %5 KB flash").arg(m_info.name, hex(uint32_t(id), 3), hex(uint32_t(rev), 4), m_info.cpu).arg(m_info.flashKb));
    if (m_info.rdpLevel) ctx.log(LogLevel::Warning, QStringLiteral("Read-out protection level %1 is active").arg(m_info.rdpLevel));
}

int CortexTarget::detectId(int *revision, OpContext &ctx) {
    const uint32_t cpuid = m_link->read32(CPUID);
    const int part = cpuid >> 4 & 0xFFF;
    QVector<uint32_t> regs;
    switch (part) {
    case 0xC20: case 0xC60: regs = {0x40015800, 0x40000004}; break;                       // M0, M0+
    case 0xC23: regs = {0xE0042000}; break;                                               // M3
    case 0xC24: regs = {0xE0042000, 0x5C001000}; break;                                   // M4
    case 0xC27: regs = {0xE0042000, 0x5C001000}; break;                                   // M7
    case 0xD21: regs = {0xE0044000, 0x44024000}; break;                                   // M33
    default: regs = {0x44001000, 0x5C001000, 0xE0044000, 0x44024000}; break;              // M55, M85
    }
    Database &db = Database::instance();
    if (!db.isAvailable()) throw LinkError(QStringLiteral("The STM32 device files are missing (folder stm32pack next to the program, or STM32CubeProgrammer)"));
    QStringList seen;
    // First the registers this core normally has, then every other known place.
    for (uint32_t a : regs + QVector<uint32_t>{0xE0042000, 0x40015800, 0x5C001000, 0xE0044000, 0x44024000, 0x44001000, 0x40000004}) {
        uint32_t v = 0;
        try { v = m_link->read32(a); } catch (const LinkError &) { continue; }
        if (v == 0 || v == 0xFFFFFFFF) continue;
        int id = v & 0xFFF;
        int rev = int(v >> 16);
        if (a == 0x40000004) { id = v >> 12 & 0xFFF; rev = int(v & 0xFFF); }
        if (id == 0x411 && part == 0xC24) id = 0x413; // F40x revision A reports the F2 ID
        if (db.find(id)) {
            if (revision) *revision = rev;
            ctx.log(LogLevel::Debug, QStringLiteral("CPUID %1, IDCODE %2 at %3").arg(hex(cpuid), hex(v), hex(a)));
            return id;
        }
        seen << hex(v);
    }
    // CoreSight ROM table: the peripheral ID holds the same number.
    try {
        const uint32_t p0 = m_link->read32(0xE00FFFE0), p1 = m_link->read32(0xE00FFFE4);
        const int id = int((p1 & 0xF) << 8 | (p0 & 0xFF));
        if (db.find(id)) { if (revision) *revision = 0; return id; }
        seen << hex(uint32_t(id), 3);
    } catch (const LinkError &) {}
    throw LinkError(QStringLiteral("A Cortex-M core answers (CPUID %1) but the device ID is unknown%2").arg(hex(cpuid),
                    seen.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(seen.join(", "))));
}

void CortexTarget::disconnect(bool run) {
    if (!m_connected) { m_link->leave(); return; }
    m_connected = false;
    try {
        if (run) {
            m_link->write32(DEMCR, m_link->read32(DEMCR) & ~1u);
            if (m_loaded || m_wasReset) {
                if (m_opt.reset == ResetMode::Hardware) { m_link->setNrst(true); QThread::msleep(5); m_link->setNrst(false); }
                else { try { m_link->write32(AIRCR, 0x05FA0004); } catch (const LinkError &) {} }
                QThread::msleep(2);
            }
            m_link->write32(DHCSR, DBGKEY | C_DEBUGEN);
            m_link->write32(DHCSR, DBGKEY);
        }
    } catch (const LinkError &) {}
    m_link->leave();
    dropLoader();
}

bool CortexTarget::alive() {
    if (!m_connected) return false;
    try { return validCpuid(m_link->read32(CPUID)); } catch (const LinkError &) { return false; }
}

// ------------------------------------------------------------------------------------------------ core

bool CortexTarget::isHalted() { return m_link->read32(DHCSR) & S_HALT; }

void CortexTarget::halt() {
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT);
    if (!waitHalt(200)) throw LinkError(QStringLiteral("The core does not stop"));
}

void CortexTarget::resume() {
    if (m_loaded) reset(false); // RAM and registers hold the flash loader: start the firmware properly
    else {
        m_link->write32(DFSR, 0x1F);
        m_link->write32(DHCSR, DBGKEY | C_DEBUGEN);
        m_wasReset = false;
    }
}

void CortexTarget::step() {
    if (!isHalted()) halt();
    m_wasReset = false;
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT | C_MASKINTS);
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_STEP | C_MASKINTS);
    if (!waitHalt(200)) throw LinkError(QStringLiteral("The step did not finish"));
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT);
}

void CortexTarget::reset(bool haltAfter) {
    resetHalt();
    if (!haltAfter) resume();
}

void CortexTarget::run(OpContext &ctx) {
    reset(false);
    ctx.log(LogLevel::Info, QStringLiteral("Firmware started"));
}

QStringList CortexTarget::registerNames() {
    QStringList l;
    for (const RegName &r : kRegs) l << QString::fromLatin1(r.name);
    return l;
}

CoreState CortexTarget::coreState() {
    CoreState s;
    const uint32_t d = m_link->read32(DHCSR);
    s.halted = d & S_HALT;
    s.lockup = d & S_LOCKUP;
    s.sleeping = d & S_SLEEP;
    if (s.halted) for (const RegName &r : kRegs) s.regs.push_back({QString::fromLatin1(r.name), m_link->readCoreReg(r.sel)});
    const uint32_t part = m_link->read32(CPUID) >> 4 & 0xFFF;
    if (part == 0xC20 || part == 0xC60) return s; // Armv6-M has no fault status registers
    s.cfsr = m_link->read32(0xE000ED28);
    s.hfsr = m_link->read32(0xE000ED2C);
    s.mmfar = m_link->read32(0xE000ED34);
    s.bfar = m_link->read32(0xE000ED38);
    QStringList f;
    static const struct { int bit; const char *text; } causes[] = {
        {0, "instruction fetch from a forbidden address"}, {1, "access to a forbidden address"}, {3, "memory fault while leaving an interrupt"},
        {4, "memory fault while entering an interrupt (stack overflow?)"}, {8, "instruction bus error"}, {9, "bus error"}, {10, "delayed bus error (write)"},
        {11, "bus error while leaving an interrupt"}, {12, "bus error while entering an interrupt (stack pointer?)"}, {16, "undefined instruction"},
        {17, "jump to an address without the Thumb bit"}, {18, "invalid return from an interrupt"}, {19, "FPU used while it is switched off"},
        {20, "stack limit exceeded"}, {24, "unaligned access"}, {25, "division by zero"}};
    for (const auto &c : causes) if (s.cfsr >> c.bit & 1) f << QString::fromLatin1(c.text);
    if (s.cfsr & 0x80) f << QStringLiteral("address %1").arg(hex(s.mmfar));
    if (s.cfsr & 0x8000) f << QStringLiteral("address %1").arg(hex(s.bfar));
    if (s.hfsr & 2) f << QStringLiteral("vector table could not be read");
    if ((s.hfsr >> 30 & 1) && !f.isEmpty()) f.prepend(QStringLiteral("HardFault"));
    s.fault = f.join(QStringLiteral(", "));
    return s;
}

void CortexTarget::setRegister(const QString &name, uint32_t value) {
    for (const RegName &r : kRegs)
        if (name == QLatin1String(r.name)) {
            if (!isHalted()) throw LinkError(QStringLiteral("Halt the core before changing registers"));
            m_link->writeCoreReg(r.sel, value);
            return;
        }
    throw LinkError(QStringLiteral("Unknown register %1").arg(name));
}

// ---------------------------------------------------------------------------------------------- memory

void CortexTarget::readRaw(uint32_t addr, uint8_t *buf, int len) {
    if (m_external.isValid() && m_loaded != 2) {
        // External memories are only visible while their loader has the interface configured.
        const Region *r = regionAt(addr);
        if (r && r->kind == RegionKind::External) { SilentContext quiet; loadLoader(true, quiet); }
    }
    m_link->readMem(addr, buf, len);
}

void CortexTarget::writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) {
    if (m_loaded) dropLoader(); // may overwrite the loader
    for (qsizetype o = 0; o < data.size(); o += 4096) {
        ctx.checkCancel();
        m_link->write(addr + uint32_t(o), data.mid(o, 4096));
        if (data.size() > 4096) ctx.progress(std::min(o + 4096, data.size()), data.size(), QStringLiteral("Writing RAM"));
    }
}

// --------------------------------------------------------------------------------------------- loaders

uint32_t CortexTarget::ramEnd(uint32_t base, uint32_t need) {
    uint32_t size = 0;
    if (m_def) if (const MemoryDef *m = m_def->memory("Embedded SRAM")) {
        for (const MemoryLayout &l : m->layouts)
            // Some entries leave out the part that ST's own loader occupies at the start of the RAM.
            if (base >= (l.addr & ~0xFFFFFu) && base < l.addr + l.size && (l.matches(m_info.configuration) || !size)) size = l.addr + l.size - (base & ~0xFFu);
    }
    if (!size) size = 32 * 1024;
    const uint32_t start = base & ~0xFFu;
    size = std::min(size, need);
    // The definitions list the largest member of a family; make sure the memory really exists.
    while (size > 2048) {
        bool ok = false;
        try {
            const uint32_t top = start + size - 4, low = start + size / 2;
            m_link->write32(top, 0x5AA5C33C);
            m_link->write32(low, 0xA55A3CC3); // detects mirrored memory
            ok = m_link->read32(top) == 0x5AA5C33C && m_link->read32(low) == 0xA55A3CC3;
        } catch (const LinkError &) {}
        if (ok) break;
        size /= 2;
    }
    return start + size;
}

void CortexTarget::loadLoader(bool external, OpContext &ctx) {
    FlashLoader &l = external ? m_external : m_internal;
    if (!l.isValid()) {
        if (external) throw LinkError(QStringLiteral("No external loader selected"));
        l = FlashLoader::parse(Database::instance().flashLoader(m_info.deviceId));
    }
    resetHalt(); // peripherals, clocks and interrupts in a known state
    uint32_t ram = 0x20000000;
    for (const Region &r : m_regions) if (r.kind == RegionKind::Ram) { ram = r.addr; break; }
    l.place(ram);
    const uint32_t need = l.end() - (l.base() & ~0xFFu) + 2 * 8192 + STACK + 256;
    const uint32_t top = ramEnd(l.base(), need);
    m_stack = top & ~7u;
    const uint32_t first = (l.end() + 15) & ~15u;
    if (first + 320 + 2 * 256 > m_stack) throw LinkError(QStringLiteral("The RAM of the device is too small for the flash loader"));
    const uint32_t room = m_stack - first;
    const uint32_t stack = room >= 8192 ? STACK : room >= 1536 ? 512 : 320;
    m_bufSize = std::min<uint32_t>(8192, (room - stack) / 2) & ~255u;
    m_buf[0] = first;
    m_buf[1] = first + m_bufSize;
    m_link->write(l.returnAddress(), QByteArray::fromHex("00be00be") + l.blob());
    if (m_link->read(l.base(), 64) != l.blob().left(64)) throw LinkError(QStringLiteral("The RAM at %1 cannot be written").arg(hex(l.base())));
    m_loaded = external ? 2 : 1;
    try {
        m_link->writeCoreReg(9, 0); // static base of the position-independent loaders (WBA, WL4, U5)
        // The loaders for the G5, C5 and V8 series serve several tools; all zero selects ST's calling convention.
        startCall(l.address("Init"), {0, 0, 0, 0});
        if (finishCall(external ? 20000 : 3000, "Init", &ctx) != 1) throw LinkError(QStringLiteral("The flash loader could not start"));
    } catch (...) { dropLoader(); throw; }
    ctx.log(LogLevel::Debug, QStringLiteral("Flash loader at %1, 2 x %2 bytes buffer").arg(hex(l.base())).arg(m_bufSize));
}

void CortexTarget::useLoader(bool external, OpContext &ctx) {
    if (m_loaded != (external ? 2 : 1)) loadLoader(external, ctx);
}

void CortexTarget::startCall(uint32_t pc, const QVector<uint32_t> &args) {
    const FlashLoader &l = m_loaded == 2 ? m_external : m_internal;
    const uint32_t ret = m_loaded ? l.returnAddress() : m_hashRam;
    for (int i = 0; i < args.size(); ++i) m_link->writeCoreReg(i, args[i]);
    m_link->writeCoreReg(13, m_stack);
    m_link->writeCoreReg(14, ret | 1);
    m_link->writeCoreReg(16, 0x01000000);
    m_link->writeCoreReg(20, 1); // PRIMASK
    m_link->writeCoreReg(15, pc);
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT | C_MASKINTS);
    m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_MASKINTS);
}

uint32_t CortexTarget::finishCall(int timeoutMs, const char *what, OpContext *ctx) {
    const FlashLoader &l = m_loaded == 2 ? m_external : m_internal;
    const uint32_t ret = m_loaded ? l.returnAddress() : m_hashRam;
    QElapsedTimer t;
    t.start();
    int errors = 0;
    for (;;) {
        uint32_t s = 0;
        try { s = m_link->read32(DHCSR); errors = 0; } catch (const LinkError &) { if (++errors > 20) throw; QThread::msleep(5); }
        if (s & S_HALT) break;
        if (s & S_LOCKUP) { dropLoader(); throw LinkError(QStringLiteral("The flash loader crashed (%1)").arg(QLatin1String(what))); }
        if (t.elapsed() > timeoutMs || (ctx && ctx->cancelled())) {
            const bool cancelled = ctx && ctx->cancelled();
            try { m_link->write32(DHCSR, DBGKEY | C_DEBUGEN | C_HALT); } catch (const LinkError &) {}
            dropLoader();
            if (cancelled) throw Cancelled();
            throw LinkError(QStringLiteral("The flash loader does not answer (%1)").arg(QLatin1String(what)));
        }
        // Each poll is a USB round trip already. Only long operations (erase) leave the bus alone for a while.
        if (t.elapsed() > 60) QThread::usleep(1000);
    }
    const uint32_t pc = m_link->readCoreReg(15) & ~1u;
    if (pc != ret) {
        dropLoader();
        throw LinkError(QStringLiteral("The flash loader stopped at %1 (%2)").arg(hex(pc), QLatin1String(what)));
    }
    return m_link->readCoreReg(0);
}

uint32_t CortexTarget::callLoader(const char *fn, const QVector<uint32_t> &args, int timeoutMs, OpContext &ctx) {
    const FlashLoader &l = m_loaded == 2 ? m_external : m_internal;
    if (!m_loaded || !l.has(fn)) throw LinkError(QStringLiteral("The flash loader has no function %1").arg(QLatin1String(fn)));
    startCall(l.address(fn), args);
    return finishCall(timeoutMs, fn, &ctx);
}

int CortexTarget::parallelism() const {
    if (m_parallel >= 0) return m_parallel;
    const double v = m_info.probe.targetVolts;
    if (v < 1.0 || v >= 2.7) return 2; // word: 2.7 V or more (also assumed when the probe cannot measure)
    return v >= 2.1 ? 1 : 0;
}

// ---------------------------------------------------------------------------------------- flash actions

bool CortexTarget::canEraseChip() const {
    try {
        if (!m_internal.isValid()) const_cast<CortexTarget *>(this)->m_internal = FlashLoader::parse(Database::instance().flashLoader(m_info.deviceId));
    } catch (const LinkError &) { return false; }
    return m_internal.has("MassErase") || m_internal.has("EraseChip");
}

void CortexTarget::doEraseChip(OpContext &ctx) {
    useLoader(false, ctx);
    const char *fn = m_internal.has("MassErase") ? "MassErase" : "EraseChip";
    // Old 2 MB parts need more than 30 seconds.
    if (callLoader(fn, {uint32_t(parallelism())}, 90000, ctx) != 1)
        throw LinkError(QStringLiteral("The flash could not be erased. Is a sector write protected (option bytes)?"));
}

void CortexTarget::doErase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) {
    for (int i = 0; i < sectors.size();) {
        ctx.checkCancel();
        const Region *r = regionAt(sectors[i].addr);
        const bool ext = r && r->kind == RegionKind::External;
        useLoader(ext, ctx);
        // Small consecutive pages together: a call costs more time than erasing a page. Only for families
        // whose loaders step by the real page size; the U5 and U3 ones skip pages in some configurations.
        int n = 1;
        uint32_t bytes = sectors[i].size;
        static const QStringList simple{"STM32F0", "STM32F1", "STM32F3", "STM32L0", "STM32L1", "STM32G0", "STM32C0", "STM32U0"};
        if (!ext && simple.contains(m_info.series))
            while (i + n < sectors.size() && n < 64 && sectors[i + n].addr == sectors[i + n - 1].end() && bytes + sectors[i + n].size <= 32768) bytes += sectors[i + n++].size;
        // Start of the first and start of the last sector: with the last byte the WB0 loader erases one sector too many.
        const uint32_t from = sectors[i].addr, to = sectors[i + n - 1].addr;
        const uint32_t ok = callLoader("SectorErase", {from, to, uint32_t(parallelism())}, 4000 * n + (ext ? 60000 : 8000), ctx);
        if (ok != 1) throw LinkError(QStringLiteral("The flash at %1 could not be erased. Is it write protected (option bytes)?").arg(hex(from)));
        i += n;
        done(i);
    }
}

void CortexTarget::doWrite(const Region &r, uint32_t addr, const QByteArray &data, OpContext &ctx, const std::function<void(qint64)> &done) {
    useLoader(r.kind == RegionKind::External, ctx);
    const FlashLoader &l = m_loaded == 2 ? m_external : m_internal;
    const uint32_t entry = l.address("Write");
    const uint32_t al = uint32_t(std::max(4, r.align));
    const uint32_t block = std::max(al, m_bufSize / al * al);
    if (block > m_bufSize) throw LinkError(QStringLiteral("The RAM of the device is too small to program this memory"));
    struct Part { uint32_t addr = 0, len = 0; qint64 off = 0; };
    auto fill = [&](int buf, qint64 off) {
        // Blocks end on a multiple of the buffer size, so pages are never split needlessly.
        const uint32_t a = addr + uint32_t(off);
        const uint32_t n = std::min<uint32_t>(uint32_t(data.size() - off), (block & (block - 1)) ? block : block - a % block);
        QByteArray b = data.mid(off, n);
        while (b.size() % al) b.append(char(r.erased));
        m_link->write(m_buf[buf], b);
        return Part{a, uint32_t(b.size()), off};
    };
    int cur = 0;
    qint64 pos = 0;
    Part next = fill(cur, 0);
    pos = std::min<qint64>(data.size(), next.off + next.len);
    while (true) {
        ctx.checkCancel();
        const Part p = next;
        const int buf = cur;
        startCall(entry, {p.addr, p.len, m_buf[buf], uint32_t(parallelism())});
        // While the device programs this block the next one is already on its way.
        const bool more = pos < data.size();
        if (more) {
            cur ^= 1;
            next = fill(cur, pos);
            pos = std::min<qint64>(data.size(), next.off + next.len);
        }
        uint32_t ok = finishCall(15000, "Write", &ctx);
        if (ok != 1 && parallelism() > 0 && m_loaded == 1) {
            // F2/F4/F7: the supply voltage decides how many bits can be programmed at once.
            const QString s = m_info.series;
            if (s.contains("F2") || s.contains("F4") || s.contains("F7")) {
                while (ok != 1 && parallelism() > 0) {
                    m_parallel = parallelism() - 1;
                    startCall(entry, {p.addr, p.len, m_buf[buf], uint32_t(m_parallel)});
                    ok = finishCall(30000, "Write", &ctx);
                }
                if (ok == 1) ctx.log(LogLevel::Warning, QStringLiteral("Programming with %1-bit accesses because of the supply voltage; this is slower").arg(8 << m_parallel));
            }
        }
        if (ok != 1) throw LinkError(QStringLiteral("Programming failed at %1. Is the sector write protected (option bytes)?").arg(hex(p.addr)));
        done(std::min<qint64>(data.size(), p.off + p.len));
        if (!more) break;
    }
}

std::optional<QVector<Hash>> CortexTarget::hashes(const QVector<QPair<uint32_t, uint32_t>> &ranges, OpContext &ctx) {
    if (m_noHash) return std::nullopt;
    for (const auto &r : ranges) if (const Region *g = regionAt(r.first); g && g->kind == RegionKind::External) return std::nullopt;
    // Runs right after a reset: caches are off and memory protection is not set up yet.
    if (!m_wasReset || !isHalted()) resetHalt();
    uint32_t ram = 0x20000000;
    for (const Region &r : m_regions) if (r.kind == RegionKind::Ram) { ram = r.addr; break; }
    dropLoader();
    const uint32_t code = ram + 8, table = code + sizeof kHashStub + 8;
    const uint32_t oldStack = m_stack;
    const uint32_t top = ramEnd(ram, 12 * 1024);
    m_hashRam = ram;
    m_stack = top & ~7u;
    const int perCall = std::max(1, int((m_stack - 256 - table) / 20));
    QVector<Hash> out;
    try {
        QByteArray stub = QByteArray::fromHex("00be00be00be00be");
        stub.append(reinterpret_cast<const char *>(kHashStub), sizeof kHashStub);
        m_link->write(ram, stub);
        for (int i = 0; i < ranges.size();) {
            QByteArray t;
            int n = 0;
            qint64 bytes = 0;
            // At most 2 MB per call, so that progress and cancel stay responsive.
            while (i + n < ranges.size() && n < perCall && (n == 0 || bytes + ranges[i + n].second <= 2 * 1024 * 1024)) {
                char e[20] = {};
                qToLittleEndian<quint32>(ranges[i + n].first, e);
                qToLittleEndian<quint32>(ranges[i + n].second, e + 4);
                t.append(e, 20);
                bytes += ranges[i + n].second;
                ++n;
            }
            m_link->write(table, t);
            startCall(code, {table, uint32_t(n)});
            if (finishCall(20000, "compare", &ctx) != 1) throw LinkError(QStringLiteral("no result"));
            const QByteArray back = m_link->read(table, int(t.size()));
            for (int k = 0; k < n; ++k) {
                const char *e = back.constData() + k * 20;
                out.push_back({qFromLittleEndian<quint32>(e + 8), qFromLittleEndian<quint32>(e + 12), qFromLittleEndian<quint32>(e + 16)});
            }
            i += n;
        }
    } catch (const LinkError &e) {
        // Protected or secure areas cannot be read by code in RAM: fall back to reading over the probe.
        ctx.log(LogLevel::Debug, QStringLiteral("Comparing on the device is not possible: %1").arg(e.message()));
        m_noHash = true;
        m_stack = oldStack;
        resetHalt();
        return std::nullopt;
    }
    m_stack = oldStack;
    return out;
}

void CortexTarget::beforeVerify(OpContext &) {
    if (m_loaded != 2) resetHalt(); // drops stale cache contents
}

void CortexTarget::doWriteOption(uint32_t bank, const QByteArray &data, OpContext &ctx) {
    useLoader(false, ctx);
    if (!m_internal.has("WriteOB")) throw LinkError(QStringLiteral("The flash loader of this device cannot write option bytes"));
    if (uint32_t(data.size()) > m_bufSize * 2) throw LinkError(QStringLiteral("Option byte area too large"));
    m_link->write(m_buf[0], data);
    startCall(m_internal.address("WriteOB"), {bank, uint32_t(data.size()), m_buf[0]});
    // Many devices reset themselves to reload the option bytes, so the call may never return.
    QElapsedTimer t;
    t.start();
    // Leaving protection level 1 includes a full erase.
    const int timeout = m_info.rdpLevel ? 90000 : 5000;
    int errors = 0, lost = 0;
    while (t.elapsed() < timeout) {
        if (ctx.cancelled() && !m_info.rdpLevel) break;
        uint32_t s = 0;
        try { s = m_link->read32(DHCSR); errors = 0; }
        catch (const LinkError &) { if (++errors > 60) break; QThread::msleep(10); continue; }
        if (s & (1u << 25)) { ++lost; break; }     // S_RESET_ST: the device was reset
        if (!(s & C_DEBUGEN)) { ++lost; break; }   // power-on style reset
        if (s & S_HALT) {
            const uint32_t pc = m_link->readCoreReg(15) & ~1u;
            if (pc == m_internal.returnAddress() && m_link->readCoreReg(0) == 0) { dropLoader(); throw LinkError(QStringLiteral("The device refused to write the option bytes")); }
            break;
        }
        QThread::msleep(2);
    }
    dropLoader();
    Q_UNUSED(lost);
}

void CortexTarget::afterOptions(OpContext &ctx) {
    dropLoader();
    QString err;
    for (int i = 0; i < 20; ++i) {
        ctx.checkCancel();
        try {
            if (i > 0) { m_link->leave(); QThread::msleep(100); attach(ctx, i % 3 == 2 ? ConnectMode::UnderReset : ConnectMode::Normal, m_opt.freqKHz); }
            else resetHalt();
            m_link->read32(CPUID);
            return;
        } catch (const LinkError &e) { err = e.message(); }
    }
    throw LinkError(QStringLiteral("The device does not answer after writing the option bytes (%1). Disconnect its power for a moment and connect again.").arg(err));
}

// ------------------------------------------------------------------------------------- external memory

void CortexTarget::clearExternalLoader() {
    if (m_loaded == 2) dropLoader();
    m_external = {};
    m_regions.erase(std::remove_if(m_regions.begin(), m_regions.end(), [](const Region &r) { return r.kind == RegionKind::External; }), m_regions.end());
}

void CortexTarget::setExternalLoader(const QByteArray &elf, OpContext &ctx) {
    clearExternalLoader();
    FlashLoader l = FlashLoader::parse(elf);
    if (!l.hasStorage()) throw LinkError(QStringLiteral("This loader does not describe an external memory"));
    m_external = l;
    try {
        loadLoader(true, ctx);
    } catch (...) { m_external = {}; throw; }
    const auto &st = l.storage();
    Region r;
    r.kind = RegionKind::External;
    r.name = st.name.isEmpty() ? QStringLiteral("External memory") : st.name;
    r.addr = st.addr;
    r.size = st.size;
    r.erased = st.erased;
    // Loaders program whole pages; buffers here hold at least one.
    r.align = int(std::clamp<uint32_t>(st.page, 4, std::max<uint32_t>(4, m_bufSize & ~3u)));
    if (r.align & (r.align - 1)) r.align = 256;
    uint32_t a = st.addr;
    int idx = 0;
    for (const auto &run : st.sectors)
        for (int i = 0; i < run.first && a - st.addr < st.size && idx < 70000; ++i) { r.sectors.push_back({a, run.second, 1, idx++}); a += run.second; }
    m_regions.push_back(r);
    ctx.log(LogLevel::Success, QStringLiteral("External memory %1: %2 KB at %3").arg(r.name).arg(r.size / 1024).arg(hex(r.addr)));
}

} // namespace ast::stm32
