#pragma once
#include "Device.h"
#include <QByteArray>
#include <QVector>

namespace ast {

/// How the companion byte of an option byte is derived.
enum class CompMode { None, Inverse, BootPair /* STM8L: 0x55 -> 0xAA, else 0x00 */ };

struct OptionByteDef {
    uint32_t addr = 0;
    QString name;           // OPT3
    QString title;          // "Watchdog & clock options"
    CompMode comp = CompMode::None;
    uint32_t compAddr = 0;  // address of complement / pair byte
    uint8_t defValue = 0;
};

struct OptionChoice { int value; QString label; };

struct OptionField {
    enum Type { Bool, Choice, Number };
    uint32_t addr = 0;
    uint8_t mask = 0xff;    // bits within the byte
    int shift = 0;
    Type type = Bool;
    QString name;           // IWDG_HW
    QString label;          // "Independent watchdog activated by hardware"
    QString help;
    QVector<OptionChoice> choices;  // for Choice
    bool danger = false;    // e.g. read-out protection
    int get(const QByteArray &area, uint32_t base) const;
    void set(QByteArray &area, uint32_t base, int value) const;
};

struct OptionSpec {
    QVector<OptionByteDef> bytes;
    QVector<OptionField> fields;
    /// Default content for the whole option area.
    QByteArray defaults(const MemRange &area) const;
    /// Recompute complement / pair bytes from their primary byte.
    void fixComplements(QByteArray &area, uint32_t base) const;
    /// Returns names of option bytes whose complement doesn't match.
    QStringList invalidComplements(const QByteArray &area, uint32_t base) const;
    /// Addresses that are actually programmed (primary + companion bytes).
    QVector<uint32_t> programAddresses() const;
    const OptionByteDef *byteAt(uint32_t addr) const;
    bool isCompanion(uint32_t addr) const;
};

namespace OptionBytes {
const OptionSpec &spec(OptionLayout layout);
/// True if the given option area content means read-out protection is active.
bool readoutProtected(const Device &dev, const QByteArray &area);
uint8_t ropUnprotectedValue(const Device &dev);
uint8_t ropProtectedValue(const Device &dev);
}

} // namespace ast
