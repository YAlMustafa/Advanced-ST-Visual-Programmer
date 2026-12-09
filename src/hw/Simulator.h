#pragma once
#include "SwimLink.h"
#include "core/Device.h"
#include <QByteArray>

namespace ast {

/// A virtual STM8 behind a virtual SWIM link. Emulates the flash controller
/// (unlock keys, PRG/OPT modes, EOP, write protection and ROP mass erase) so the
/// real programming algorithms can be exercised without hardware.
/// Memory persists for the lifetime of the process (per device name).
class SimulatedLink : public SwimLink {
public:
    explicit SimulatedLink(const Device &dev, int speedDelayUs = 40);
    void connect(bool highSpeed, OpContext &ctx) override;
    void disconnect(bool runTarget) override;
    void readMem(uint32_t addr, uint8_t *buf, int len) override;
    void writeMem(uint32_t addr, const uint8_t *buf, int len) override;
    ProbeStatus status() override;
    bool detectTarget() override;

    /// Whether a (virtual) chip is attached; connect() fails while it is not.
    static void setTargetPresent(bool present);
    /// Direct access for tests.
    QByteArray &memory();
    static void resetAll();
    /// Fault injection: writes to these flash/EEPROM addresses are silently ignored
    /// (like a defective cell), so verify will report a difference there.
    static void setStuckAddresses(const QVector<uint32_t> &addrs);
    /// What status() reports (guide screenshots show the simulator as an ST-LINK).
    static void setStatusOverride(const ProbeStatus &s);

private:
    void writeByte(uint32_t addr, uint8_t v);
    uint8_t readByte(uint32_t addr);
    void delay(int bytes) const;

    Device m_dev;
    int m_delayUs;
    bool m_connected = false;
    bool m_highSpeed = false;
};

} // namespace ast
