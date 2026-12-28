#pragma once
// STM32 connected through its built-in system bootloader (UART or USB DFU).
#include "Target.h"
#include <memory>

namespace ast::stm32 {

/// Bootloader protocol. Errors are LinkErrors.
class BootLink {
public:
    virtual ~BootLink() = default;
    virtual void open(OpContext &ctx) = 0;
    virtual void close() = 0;
    virtual QString description() const = 0;     // "UART 115200 baud"
    virtual ProbeStatus status() const = 0;
    virtual int version() const = 0;             // 0x31 = 3.1
    virtual int deviceId() = 0;                  // 0 when the protocol cannot tell
    /// Memory map reported by the device itself (USB DFU), empty = use the device database.
    virtual QVector<Region> reportedRegions() const { return {}; }
    virtual bool ping() = 0;

    virtual int maxTransfer() const = 0;
    virtual void read(uint32_t addr, uint8_t *buf, int len) = 0;   // len <= maxTransfer
    virtual void write(uint32_t addr, const uint8_t *buf, int len) = 0;
    /// done(n) after n sectors.
    virtual void erase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) = 0;
    virtual void eraseAll(OpContext &ctx) = 0;
    virtual void go(uint32_t addr) = 0;
    virtual void readUnprotect(OpContext &ctx) = 0;                // erases the flash and resets the device
};

class BootTarget : public Target {
public:
    /// deviceHint: device to assume when the bootloader does not report one.
    BootTarget(std::unique_ptr<BootLink> link, int deviceHint = 0) : m_link(std::move(link)), m_hint(deviceHint) {}
    ~BootTarget() override;

    void connect(OpContext &ctx) override;
    void disconnect(bool run) override;
    bool alive() override { return m_connected && m_link->ping(); }
    void writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) override;
    void removeProtection(OpContext &ctx) override;
    QVector<OptionItem> readOptions(OpContext &ctx) override;
    void run(OpContext &ctx) override;

protected:
    void readRaw(uint32_t addr, uint8_t *buf, int len) override;
    int readChunk() const override { return std::max(256, m_link->maxTransfer()); }
    void doErase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) override { m_link->erase(sectors, ctx, done); }
    void doEraseChip(OpContext &ctx) override { m_link->eraseAll(ctx); }
    bool canEraseChip() const override;
    void doWrite(const Region &r, uint32_t addr, const QByteArray &data, OpContext &ctx, const std::function<void(qint64)> &done) override;
    void doWriteOption(uint32_t bank, const QByteArray &data, OpContext &ctx) override;
    void afterOptions(OpContext &ctx) override;
    QString dbInterface() const override { return QStringLiteral("Bootloader"); }

private:
    void reconnect(OpContext &ctx);
    std::unique_ptr<BootLink> m_link;
    int m_hint = 0;
    bool m_connected = false;
};

} // namespace ast::stm32
