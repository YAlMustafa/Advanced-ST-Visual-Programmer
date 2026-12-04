#pragma once
#include "SwimLink.h"
#include "core/Device.h"
#include "core/MemoryArea.h"
#include <QByteArray>

namespace ast {

/// STM8 non-volatile memory programming over a SWIM link (RM0016 / RM0031 algorithms).
class Stm8Target {
public:
    Stm8Target(SwimLink &link, const Device &dev, OpContext &ctx);

    QByteArray read(AreaKind kind);
    /// Program the blocks that contain defined bytes (flash or EEPROM).
    void program(const MemoryArea &area);
    /// Program the option bytes defined by the device layout; only changed bytes are written.
    void programOptions(const QByteArray &optionArea, bool allowProtect);
    /// Compare defined bytes against the device. Returns number of mismatching bytes.
    int verify(const MemoryArea &area, QByteArray *deviceContent);
    /// Contiguous address ranges where defined bytes differ from `dev` (optionally only `onlyAddrs`).
    static QVector<MemRange> diffRanges(const MemoryArea &area, const QByteArray &dev,
                                        const QVector<uint32_t> *onlyAddrs = nullptr);
    /// Erase an area by programming every block to the erased value.
    void erase(AreaKind kind);
    /// Returns true if the whole area reads as erased. `firstDirty` receives the offending address.
    bool blankCheck(AreaKind kind, uint32_t *firstDirty, QByteArray *content);
    /// Clear read-out protection (the device mass-erases flash and EEPROM), then reconnect
    /// under reset so the change takes effect. Throws if the device is still protected.
    void removeProtection(bool highSpeed = false);
    bool isReadoutProtected();
    /// If the device is protected: unlock it when `autoUnlock` is set (returns true), otherwise
    /// throw ProtectedError. Returns false when the device was not protected.
    bool ensureUnprotected(bool autoUnlock, bool highSpeed = false);
    /// Raw ROP option byte as stored in the device.
    uint8_t readRopByte();
    /// Write the ROP option byte back (used to restore protection after an automatic unlock).
    /// Takes effect at the next reset. No-op when the byte already has that value.
    void writeRopByte(uint8_t value);

private:
    void unlockFor(AreaKind kind);
    void lockAll();
    void writeReg(uint32_t addr, uint8_t v);
    uint8_t readReg(uint32_t addr);
    void waitEop(uint32_t addr);
    void setMode(uint8_t cr2);
    void programBlock(uint32_t addr, const QByteArray &block);
    QByteArray readRange(uint32_t start, uint32_t size, const QString &stage);

    SwimLink &m_link;
    const Device &m_dev;
    OpContext &m_ctx;
};

} // namespace ast
