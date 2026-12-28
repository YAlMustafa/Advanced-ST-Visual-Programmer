#pragma once
// Debug probe abstraction for Arm Cortex-M targets (SWD or JTAG). Everything above it (halt, core
// registers, flash loaders, option bytes) works on plain memory accesses, so a probe driver stays small.
#include "hw/SwimLink.h" // LinkError, OpContext, ProbeStatus
#include <QByteArray>

namespace ast::stm32 {

enum class DebugPort { Swd, Jtag };

class DebugLink {
public:
    virtual ~DebugLink() = default;

    /// Open the probe (no target access yet).
    virtual void openProbe(OpContext &ctx) = 0;
    /// Enter SWD/JTAG at (up to) freqKHz without resetting or halting the target. Returns the real clock.
    virtual int enter(DebugPort port, int freqKHz) = 0;
    virtual void leave() = 0;
    virtual ProbeStatus status() = 0;

    virtual void setNrst(bool asserted) = 0;
    virtual void selectAp(int ap) = 0;
    virtual uint32_t idcode() = 0;

    /// Any address and length. Accesses that are 32-bit aligned must be done as 32-bit words.
    virtual void readMem(uint32_t addr, uint8_t *buf, int len) = 0;
    virtual void writeMem(uint32_t addr, const uint8_t *buf, int len) = 0;
    virtual uint16_t read16(uint32_t addr) = 0;
    virtual void write16(uint32_t addr, uint16_t v) = 0;

    /// Core must be halted. Register numbers are DCRSR selectors (0-15 R0..PC, 16 xPSR, 17 MSP, 18 PSP, 20 CONTROL..).
    virtual uint32_t readCoreReg(int reg);
    virtual void writeCoreReg(int reg, uint32_t v);

    virtual uint32_t read32(uint32_t addr) {
        uint8_t b[4];
        readMem(addr, b, 4);
        return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
    }
    virtual void write32(uint32_t addr, uint32_t v) {
        const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
        writeMem(addr, b, 4);
    }

    QByteArray read(uint32_t addr, int len) {
        QByteArray b(len, 0);
        readMem(addr, reinterpret_cast<uint8_t *>(b.data()), len);
        return b;
    }
    void write(uint32_t addr, const QByteArray &b) {
        writeMem(addr, reinterpret_cast<const uint8_t *>(b.constData()), int(b.size()));
    }

    // SWO trace (optional). Returns raw ITM bytes received since the last call.
    virtual bool supportsSwo() const { return false; }
    virtual void startSwo(int /*baud*/) { throw LinkError(QStringLiteral("This probe has no SWO trace input")); }
    virtual void stopSwo() {}
    virtual QByteArray readSwo() { return {}; }
};

} // namespace ast::stm32
