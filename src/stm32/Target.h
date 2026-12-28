#pragma once
// A connected STM32, independent of how it is connected (debug probe, UART/USB bootloader...).
// This class holds the parts that are common to every connection: working out the exact device
// configuration, the memory map, option bytes, and the smart programming sequence that only erases
// and writes the sectors that really changed.
#include "Stm32Db.h"
#include "core/HexFile.h"
#include "hw/SwimLink.h" // LinkError, OpContext, ProbeStatus
#include <QMap>
#include <functional>
#include <optional>

namespace ast::stm32 {

enum class RegionKind { Flash, Eeprom, Otp, Ram, OptionArea, External };

struct Region {
    RegionKind kind = RegionKind::Flash;
    QString name;
    uint32_t addr = 0, size = 0;
    uint8_t erased = 0xFF;
    int align = 8;                 // programming granularity in bytes
    QVector<Sector> sectors;       // empty when the memory is not erased by sector
    uint32_t end() const { return addr + size; }
    bool contains(uint32_t a) const { return a >= addr && a - addr < size; }
};

struct TargetInfo {
    int deviceId = 0;
    int revision = 0;
    QString name, series, cpu;
    int flashKb = 0;
    int configuration = -1;        // number of the matching configuration in the device database
    QByteArray uid;                // 12 bytes, empty when unknown
    int rdpLevel = 0;              // read-out protection: 0, 1 or 2
    ProbeStatus probe;
    QString connection;            // "SWD 4000 kHz", "UART 115200 baud"...
    int bootloaderVersion = 0;     // 0x31 = v3.1; 0 when connected with a debug probe
};

struct OptionItem {
    QString category, name, description;
    QString access;                // "R", "W" or "RW"
    uint32_t addr = 0;             // register the value was read from
    int offset = 0, width = 1;
    uint32_t value = 0;
    QVector<ObValue> values;
    bool byBit = false, writable = false;
    bool hasEquation = false;
    uint32_t eqMul = 0, eqOff = 0;
};

/// Value change by item name.
using OptionChanges = QMap<QString, uint32_t>;

/// Empty when the change can be undone, otherwise what makes it permanent (or very hard to undo).
QString irreversibleReason(const QString &name, uint32_t value);

enum class SectorState { Unknown, Same, Erased, Writing, Written, Verified, Failed };

struct ProgramOptions {
    bool eraseChip = false;        // full chip erase first
    bool skipSame = true;          // leave sectors alone that already hold the right data
    bool verify = true;
    bool fullReadback = false;     // verify by reading everything back instead of comparing hashes
    bool keepRest = false;         // keep the other data in sectors the file covers only partly
    bool allowOtp = false;         // one-time-programmable areas are never written without this
};

struct ProgramResult {
    int sectors = 0, skipped = 0, erased = 0;
    qint64 bytes = 0, written = 0;
    qint64 ms = 0;
};

struct Hash {
    uint32_t a = 0, b = 0, x = 0;
    bool operator==(const Hash &o) const { return a == o.a && b == o.b && x == o.x; }
};
Hash hashOf(const uint8_t *p, qint64 len); // len must be a multiple of 4

class Target {
public:
    Target();
    virtual ~Target();
    Target(const Target &) = delete;
    Target &operator=(const Target &) = delete;

    /// Connects and identifies the device. Throws LinkError.
    virtual void connect(OpContext &ctx) = 0;
    /// Ends the session; run = let the firmware start.
    virtual void disconnect(bool run) = 0;
    /// Cheap check that the target still answers.
    virtual bool alive() = 0;

    const TargetInfo &info() const { return m_info; }
    const QVector<Region> &regions() const { return m_regions; }
    const Region *regionAt(uint32_t addr) const;
    const DeviceDef *def() const { return m_def.get(); }

    QByteArray read(uint32_t addr, uint32_t len, OpContext &ctx);
    /// Plain memory write (RAM and registers).
    virtual void writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) = 0;

    ProgramResult program(const Image &image, const ProgramOptions &opt, OpContext &ctx);
    /// Compares the device with the image; returns the addresses of the first differences (at most `limit`).
    QVector<uint32_t> verify(const Image &image, OpContext &ctx, int limit = 1);
    void eraseChip(OpContext &ctx);
    void eraseSectors(const QVector<Sector> &sectors, OpContext &ctx);
    /// Sectors that are not completely erased.
    QVector<Sector> notBlank(const QVector<Sector> &sectors, OpContext &ctx);

    virtual QVector<OptionItem> readOptions(OpContext &ctx);
    /// Writes option bytes, reloads them and checks the result.
    virtual void writeOptions(const OptionChanges &changes, OpContext &ctx);
    /// Read-out protection level 1 -> 0. Erases the whole flash.
    virtual void removeProtection(OpContext &ctx);

    /// Starts the firmware (reset, or jump for a bootloader connection).
    virtual void run(OpContext &ctx) = 0;

    // Core debugging: only with a debug probe.
    virtual bool canDebug() const { return false; }

    std::function<void(uint32_t addr, uint32_t size, SectorState state)> onSector;
    std::function<void(const TargetInfo &)> onInfo; // the information changed (protection level...)

protected:
    // Primitives of a connection. Flash addresses and lengths are already aligned.
    virtual void readRaw(uint32_t addr, uint8_t *buf, int len) = 0;
    virtual int readChunk() const = 0;                       // sensible size of one read for progress
    virtual void doErase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) = 0;
    virtual void doEraseChip(OpContext &ctx) = 0;
    virtual bool canEraseChip() const { return true; }
    virtual void doWrite(const Region &r, uint32_t addr, const QByteArray &data, OpContext &ctx,
                         const std::function<void(qint64)> &done) = 0;
    /// Hashes on the target; nullopt when the connection cannot do that.
    virtual std::optional<QVector<Hash>> hashes(const QVector<QPair<uint32_t, uint32_t>> &, OpContext &) { return std::nullopt; }
    virtual void beforeVerify(OpContext &) {}
    virtual void doWriteOption(uint32_t bank, const QByteArray &data, OpContext &ctx) = 0;
    virtual void afterOptions(OpContext &ctx) = 0;           // reset / reconnect so that they are active
    virtual QString dbInterface() const = 0;                 // "JTAG_SWD" or "Bootloader"

    void requireUnprotected(const char *what) const;
    /// Loads the definitions and evaluates the configuration with the registers of the device.
    void identify(int deviceId, int revision, OpContext &ctx);
    void setState(uint32_t addr, uint32_t size, SectorState s) { if (onSector) onSector(addr, size, s); }
    bool conditionTrue(const QString &name);
    uint32_t readWord(uint32_t addr);
    void refreshProtection(const QVector<OptionItem> &items);
    QVector<uint32_t> compareRange(uint32_t addr, const QByteArray &expect, const QByteArray &mask, OpContext &ctx, int limit);

    TargetInfo m_info;
    QVector<Region> m_regions;
    std::shared_ptr<const DeviceDef> m_def;

private:
    struct Plan;
    void buildRegions();
    QVector<const ObBank *> banks() const;
};

} // namespace ast::stm32
