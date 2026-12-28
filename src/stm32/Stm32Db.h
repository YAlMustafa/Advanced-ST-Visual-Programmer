#pragma once
// STM32 device database. The definitions (memory maps, sector layouts, option bytes) and the RAM flash
// loaders are ST's own files (licence SLA0048). They are read from the "stm32pack" folder next to the
// application, or from an installed STM32CubeProgrammer.
#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <cstdint>
#include <functional>
#include <memory>

namespace ast::stm32 {

struct RegCheck { uint32_t addr = 0, mask = 0, value = 0; };

struct ConfigRule {
    int number = 0;
    QVector<QPair<uint32_t, uint32_t>> writes;  // clock enables needed before the checks can be read
    QVector<RegCheck> checks;
    int cores = 0;                              // 0 = any, otherwise the MultiCore code (4 = dual core)
};

struct SectorRun {
    uint32_t addr = 0, size = 0;
    int count = 0;
    int bank = 1;
    QString condition;
};

struct MemoryLayout {
    QSet<int> configs;                          // empty = every configuration
    uint32_t addr = 0, size = 0;
    int align = 8;
    QVector<SectorRun> runs;
    bool matches(int cfg) const { return configs.isEmpty() || configs.contains(cfg); }
};

struct MemoryDef {
    QString name;                               // "Embedded Flash", "Embedded SRAM", "OTP", "Data EEPROM"...
    uint8_t erased = 0xFF;
    uint32_t sizeReg = 0, defaultSize = 0;
    QVector<MemoryLayout> layouts;
};

struct ObValue { uint32_t value = 0; QString text; };

struct ObBit {
    QString name, description, access;          // access: "R", "W" or "RW"
    int offset = 0, width = 1;
    QSet<int> configs;
    QString condition;
    QVector<ObValue> values;
    bool byBit = false;                         // each bit is a separate flag (sector write protection)
    bool hasEquation = false;
    uint32_t eqMul = 0, eqOff = 0;              // address = value * mul + offset
    uint32_t mask() const { return width >= 32 ? 0xFFFFFFFFu : ((1u << width) - 1u) << offset; }
};

struct ObField { uint32_t addr = 0; int size = 4; QString name; QString category; QVector<ObBit> bits; };

struct ObBank {
    QString iface;                              // "JTAG_SWD", "Bootloader" or empty (both)
    QSet<int> configs;
    uint32_t addr = 0, size = 0;
    QVector<ObField> fields;
    bool matches(const QString &i, int cfg) const {
        return (iface.isEmpty() || iface == i) && (configs.isEmpty() || configs.contains(cfg));
    }
};

struct DeviceDef {
    int id = 0;
    QString name, series, cpu, type;
    QHash<QString, QVector<ConfigRule>> rules;  // interface -> rules
    QHash<QString, RegCheck> conditions;        // "NVM-1M" -> register check
    QVector<MemoryDef> memories;
    QVector<ObBank> optionBanks;
    const MemoryDef *memory(const QString &name) const {
        for (const auto &m : memories) if (m.name == name) return &m;
        return nullptr;
    }
    bool isMpu() const { return type == QLatin1String("MPU"); }
};

struct DeviceInfo { int id = 0; QString name, series, cpu, type, file; };

/// One erasable sector (page) of the flash.
struct Sector { uint32_t addr = 0, size = 0; int bank = 1; int index = 0; uint32_t end() const { return addr + size; } };

class Database {
public:
    /// Finds the definitions; false when neither the pack nor STM32CubeProgrammer is present.
    static Database &instance();
    bool isAvailable() const { return !m_index.isEmpty(); }
    QString root() const { return m_root; }
    bool isBundled() const { return m_bundled; }
    const QVector<DeviceInfo> &index() const { return m_index; }
    const DeviceInfo *find(int id) const;

    std::shared_ptr<const DeviceDef> load(int id);  // throws LinkError
    QByteArray flashLoader(int id) const;           // ELF bytes; throws LinkError if there is none
    bool hasFlashLoader(int id) const;
    QStringList externalLoaders() const;            // absolute paths of .stldr files

    bool open(const QString &root);                 // explicit location (tests, --stm32-pack)
    static DeviceDef parse(const QByteArray &xml);

private:
    Database();
    QString loaderPath(int id) const;
    QString m_root, m_dbDir, m_loaderDir, m_externalDir;
    bool m_bundled = false;
    QVector<DeviceInfo> m_index;
    QHash<int, std::shared_ptr<const DeviceDef>> m_cache;
};

/// Tolerant number parser for the XML files ("0x08000000", "0x20004000U", "3C000", "12").
uint32_t parseNumber(const QString &s, bool *ok = nullptr);

} // namespace ast::stm32
