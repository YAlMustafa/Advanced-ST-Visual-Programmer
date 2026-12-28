#pragma once
// Simulated STM32: memory map, flash controller, option bytes and a Cortex-M core that executes the
// real flash loaders (see ArmEmu). SimLink exposes it as a debug probe.
#include "ArmEmu.h"
#include "DebugLink.h"
#include "Stm32Db.h"
#include <QHash>
#include <memory>

namespace ast::stm32 {

class SimChip : public ArmBus {
public:
    /// Flash controller models. Generic accepts any programming sequence and is used to check that a
    /// loader runs and writes the right bytes; the others enforce unlock keys, erase state and protection.
    enum class Model { F1, F4, L4, Generic };

    SimChip(const DeviceDef &def, int flashKb, Model model);
    static Model modelFor(int deviceId);
    static QVector<int> simulatedDevices() { return {0x413, 0x410, 0x468}; }

    // target bus (core side)
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    uint32_t read32(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override { writeN(a, v, 1); }
    void write16(uint32_t a, uint16_t v) override { writeN(a, v, 2); }
    void write32(uint32_t a, uint32_t v) override { writeN(a, v, 4); }

    // debugger bus: same map, but read-out protection blocks the flash
    uint32_t debugRead(uint32_t a, int size);
    void debugWrite(uint32_t a, uint32_t v, int size);

    void systemReset();
    /// Lets the core run for a while (only code in RAM is executed; user firmware just "runs").
    void advance(int instructions);
    bool halted() const { return m_halted; }
    int readProtection() const { return m_rdp; } // 0, 1 or 2

    QByteArray flash;
    uint32_t flashBase = 0x08000000;
    int id = 0;
    QString lastError;              // why the emulated core stopped
    quint64 eraseCount = 0;         // sectors erased
    quint64 busyNs = 0;             // simulated erase/program time not yet waited for
    QSet<uint32_t> stuck;           // flash bytes that ignore programming (fault injection)
    QHash<uint32_t, uint32_t> regs; // peripheral registers (Generic: every write is stored)
    QVector<QPair<uint32_t, uint32_t>> writes; // Generic: log of peripheral writes
    ArmEmu cpu;

private:
    uint32_t load(uint32_t a, int size);
    void writeN(uint32_t a, uint32_t v, int size);
    uint32_t regRead(uint32_t a);
    void regWrite(uint32_t a, uint32_t v);
    void programFlash(uint32_t a, uint32_t v, int size);
    void eraseRange(uint32_t a, uint32_t len);
    void massErase();
    void reloadOptions();
    void radioFlashCommand(uint32_t cmd);
    bool writeProtected(uint32_t a) const;
    uint8_t *ramPtr(uint32_t a, int size);
    const Sector *sectorAt(uint32_t a) const;

    Model m_model;
    QString m_cpuName;
    QVector<Sector> m_sectors;
    uint32_t m_ramBase = 0x20000000;
    QByteArray m_ram;
    QByteArray m_ob;                // option byte storage
    uint32_t m_obBase = 0;
    QHash<uint32_t, uint8_t> m_system; // system memory bytes (size, UID)
    uint32_t m_sr = 0, m_cr = 0, m_ar = 0, m_optcr = 0, m_optcr1 = 0;
    int m_key = 0, m_optKey = 0;
    bool m_optWre = false;
    int m_rdp = 0;
    uint32_t m_dword = 0;           // first half of a 64-bit program operation
    QHash<uint32_t, uint32_t> m_status;
    uint32_t m_polled = 0;
    int m_polls = 0;
    // debug registers
    uint32_t m_demcr = 0, m_dcrdr = 0;
    bool m_debugEn = false, m_halted = false, m_resetSeen = false;
};

class SimLink : public DebugLink {
public:
    SimLink(std::shared_ptr<SimChip> chip, bool realTime) : m_chip(std::move(chip)), m_real(realTime) {}
    void openProbe(OpContext &) override {}
    int enter(DebugPort, int freqKHz) override { m_khz = freqKHz; return freqKHz; }
    void leave() override {}
    ProbeStatus status() override { return {QStringLiteral("Simulator"), QStringLiteral("virtual"), 3.30}; }
    void setNrst(bool asserted) override;
    void selectAp(int ap) override { m_ap = ap; }
    uint32_t idcode() override { return 0x2BA01477; }
    void readMem(uint32_t addr, uint8_t *buf, int len) override;
    void writeMem(uint32_t addr, const uint8_t *buf, int len) override;
    uint16_t read16(uint32_t a) override;
    void write16(uint32_t a, uint16_t v) override;
    SimChip &chip() { return *m_chip; }
    bool unplugged = false;         // tests: the probe or target disappears

private:
    void pace(int bytes);
    std::shared_ptr<SimChip> m_chip;
    bool m_real, m_nrst = false;
    int m_khz = 4000, m_ap = 0;
    double m_debt = 0;
};

} // namespace ast::stm32
