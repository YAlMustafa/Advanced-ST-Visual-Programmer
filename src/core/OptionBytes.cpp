#include "OptionBytes.h"
#include <algorithm>

namespace ast {

int OptionField::get(const QByteArray &area, uint32_t base) const {
    int i = int(addr - base);
    if (i < 0 || i >= area.size()) return 0;
    return (uint8_t(area[i]) & mask) >> shift;
}

void OptionField::set(QByteArray &area, uint32_t base, int value) const {
    int i = int(addr - base);
    if (i < 0 || i >= area.size()) return;
    uint8_t b = uint8_t(area[i]);
    b = uint8_t((b & ~mask) | ((value << shift) & mask));
    area[i] = char(b);
}

QByteArray OptionSpec::defaults(const MemRange &area) const {
    QByteArray out(int(area.size), char(0x00));
    for (const auto &b : bytes) {
        int i = int(b.addr - area.start);
        if (i >= 0 && i < out.size()) out[i] = char(b.defValue);
    }
    fixComplements(out, area.start);
    return out;
}

void OptionSpec::fixComplements(QByteArray &area, uint32_t base) const {
    for (const auto &b : bytes) {
        if (b.comp == CompMode::None) continue;
        int i = int(b.addr - base), c = int(b.compAddr - base);
        if (i < 0 || c < 0 || i >= area.size() || c >= area.size()) continue;
        uint8_t v = uint8_t(area[i]);
        area[c] = char(b.comp == CompMode::Inverse ? uint8_t(~v) : (v == 0x55 ? 0xAA : 0x00));
    }
}

QStringList OptionSpec::invalidComplements(const QByteArray &area, uint32_t base) const {
    QStringList bad;
    for (const auto &b : bytes) {
        if (b.comp != CompMode::Inverse) continue;
        int i = int(b.addr - base), c = int(b.compAddr - base);
        if (i < 0 || c < 0 || i >= area.size() || c >= area.size()) continue;
        if (uint8_t(area[c]) != uint8_t(~uint8_t(area[i]))) bad << b.name;
    }
    return bad;
}

QVector<uint32_t> OptionSpec::programAddresses() const {
    QVector<uint32_t> v;
    for (const auto &b : bytes) {
        v << b.addr;
        if (b.comp != CompMode::None) v << b.compAddr;
    }
    std::sort(v.begin(), v.end());
    return v;
}

const OptionByteDef *OptionSpec::byteAt(uint32_t addr) const {
    for (const auto &b : bytes)
        if (b.addr == addr || (b.comp != CompMode::None && b.compAddr == addr)) return &b;
    return nullptr;
}

bool OptionSpec::isCompanion(uint32_t addr) const {
    for (const auto &b : bytes)
        if (b.comp != CompMode::None && b.compAddr == addr) return true;
    return false;
}

namespace {

OptionField boolField(uint32_t a, int bit, const QString &name, const QString &label, const QString &help = {}) {
    OptionField f;
    f.addr = a; f.mask = uint8_t(1u << bit); f.shift = bit; f.type = OptionField::Bool;
    f.name = name; f.label = label; f.help = help;
    return f;
}

OptionField choiceField(uint32_t a, uint8_t mask, int shift, const QString &name, const QString &label,
                        QVector<OptionChoice> choices, const QString &help = {}) {
    OptionField f;
    f.addr = a; f.mask = mask; f.shift = shift; f.type = OptionField::Choice;
    f.name = name; f.label = label; f.choices = std::move(choices); f.help = help;
    return f;
}

OptionField numberField(uint32_t a, const QString &name, const QString &label, const QString &help = {}) {
    OptionField f;
    f.addr = a; f.mask = 0xff; f.shift = 0; f.type = OptionField::Number;
    f.name = name; f.label = label; f.help = help;
    return f;
}

OptionSpec buildStm8s(OptionLayout layout) {
    OptionSpec s;
    auto inv = [&](uint32_t a, const QString &n, const QString &t) {
        s.bytes.push_back({a, n, t, CompMode::Inverse, a + 1, 0x00});
    };
    s.bytes.push_back({0x4800, "OPT0", "Read-out protection", CompMode::None, 0, 0x00});
    inv(0x4801, "OPT1", "User boot code");
    inv(0x4803, "OPT2", "Alternate function remapping");
    inv(0x4805, "OPT3", "Watchdog & HSI options");
    inv(0x4807, "OPT4", "Clock options");
    inv(0x4809, "OPT5", "HSE crystal stabilization");
    if (layout == OptionLayout::Stm8sHigh) inv(0x480D, "OPT7", "Flash wait states");
    if (layout != OptionLayout::Stm8sLow) inv(0x487E, "OPTBL", "Bootloader");

    OptionField rop = choiceField(0x4800, 0xff, 0, "ROP", "Read-out protection",
                                  {{0x00, "Disabled"}, {0xAA, "Enabled — memory read-out blocked"}},
                                  "When enabled, flash and EEPROM cannot be read through SWIM. "
                                  "Removing protection later mass-erases the device.");
    rop.danger = true;
    s.fields << rop;
    s.fields << numberField(0x4801, "UBC", "User boot code area (pages)",
                            "Number of write-protected pages at the start of flash (0 = no UBC).");
    for (int b = 7; b >= 0; --b)
        s.fields << boolField(0x4803, b, QStringLiteral("AFR%1").arg(b), QStringLiteral("Alternate function remap AFR%1").arg(b),
                              "Pin remapping bit; meaning is device-specific — see the datasheet's AFR table.");
    s.fields << choiceField(0x4805, 0x10, 4, "HSITRIM", "HSI trimming",
                            {{0, "3-bit trimming (HSITRIMR[2:0])"}, {1, "4-bit trimming (HSITRIMR[3:0])"}});
    s.fields << boolField(0x4805, 3, "LSI_EN", "Low speed internal clock (LSI) enabled as CPU clock source");
    s.fields << boolField(0x4805, 2, "IWDG_HW", "Independent watchdog activated by hardware");
    s.fields << boolField(0x4805, 1, "WWDG_HW", "Window watchdog activated by hardware");
    s.fields << boolField(0x4805, 0, "WWDG_HALT", "Window watchdog generates reset on HALT");
    s.fields << choiceField(0x4807, 0x08, 3, "EXTCLK", "HSE source",
                            {{0, "External crystal oscillator"}, {1, "External clock signal on OSCIN"}});
    s.fields << choiceField(0x4807, 0x04, 2, "CKAWUSEL", "Auto-wakeup clock",
                            {{0, "LSI clock source"}, {1, "HSE clock with prescaler"}});
    s.fields << choiceField(0x4807, 0x03, 0, "PRSC", "AWU HSE prescaler",
                            {{0, "24 MHz → 128 kHz"}, {1, "16 MHz → 128 kHz"}, {2, "8 MHz → 128 kHz"}, {3, "4 MHz → 128 kHz"}});
    s.fields << choiceField(0x4809, 0xff, 0, "HSECNT", "HSE stabilization time",
                            {{0x00, "2048 HSE cycles"}, {0xB4, "128 HSE cycles"}, {0xD2, "8 HSE cycles"}, {0xE1, "0.5 HSE cycles"}});
    if (layout == OptionLayout::Stm8sHigh)
        s.fields << choiceField(0x480D, 0x01, 0, "WAITSTATE", "Flash wait states",
                                {{0, "0 wait states (fCPU ≤ 16 MHz)"}, {1, "1 wait state (fCPU > 16 MHz)"}});
    if (layout != OptionLayout::Stm8sLow)
        s.fields << choiceField(0x487E, 0xff, 0, "BL", "ROM bootloader",
                                {{0x00, "Disabled"}, {0x55, "Enabled (if flash is empty)"}});
    return s;
}

OptionSpec buildStm8l() {
    OptionSpec s;
    s.bytes.push_back({0x4800, "OPT0", "Read-out protection", CompMode::None, 0, 0xAA});
    s.bytes.push_back({0x4802, "OPT1", "User boot code", CompMode::None, 0, 0x00});
    s.bytes.push_back({0x4808, "OPT3", "Watchdog options", CompMode::None, 0, 0x00});
    s.bytes.push_back({0x4809, "OPT4", "Oscillator stabilization", CompMode::None, 0, 0x00});
    s.bytes.push_back({0x480A, "OPT5", "Brown-out reset", CompMode::None, 0, 0x00});
    s.bytes.push_back({0x480B, "OPTBL", "Bootloader", CompMode::BootPair, 0x480C, 0x00});

    OptionField rop = choiceField(0x4800, 0xff, 0, "ROP", "Read-out protection",
                                  {{0xAA, "Disabled (level 0)"}, {0x00, "Enabled — memory read-out blocked"}},
                                  "On STM8L any value other than 0xAA enables protection.");
    rop.danger = true;
    s.fields << rop;
    s.fields << numberField(0x4802, "UBC", "User boot code area (pages)");
    s.fields << boolField(0x4808, 0, "IWDG_HW", "Independent watchdog activated by hardware");
    s.fields << boolField(0x4808, 1, "IWDG_HALT", "Independent watchdog stopped in Halt/Active-halt");
    s.fields << boolField(0x4808, 2, "WWDG_HW", "Window watchdog activated by hardware");
    s.fields << boolField(0x4808, 3, "WWDG_HALT", "Window watchdog generates reset on HALT");
    s.fields << choiceField(0x4809, 0x03, 0, "HSECNT", "HSE stabilization time",
                            {{0, "1 cycle"}, {1, "16 cycles"}, {2, "512 cycles"}, {3, "4096 cycles"}});
    s.fields << choiceField(0x4809, 0x0C, 2, "LSECNT", "LSE stabilization time",
                            {{0, "1 cycle"}, {1, "16 cycles"}, {2, "512 cycles"}, {3, "4096 cycles"}});
    s.fields << boolField(0x480A, 0, "BOR_ON", "Brown-out reset enabled");
    s.fields << choiceField(0x480A, 0x0E, 1, "BOR_TH", "Brown-out threshold",
                            {{0, "Level 0 (≈1.8 V)"}, {1, "Level 1 (≈2.0 V)"}, {2, "Level 2 (≈2.4 V)"},
                             {3, "Level 3 (≈2.65 V)"}, {4, "Level 4 (≈2.9 V)"}});
    s.fields << choiceField(0x480B, 0xff, 0, "BL", "ROM bootloader",
                            {{0x00, "Disabled"}, {0x55, "Enabled"}});
    return s;
}

} // namespace

namespace OptionBytes {

const OptionSpec &spec(OptionLayout layout) {
    static const OptionSpec low = buildStm8s(OptionLayout::Stm8sLow);
    static const OptionSpec med = buildStm8s(OptionLayout::Stm8sMedium);
    static const OptionSpec high = buildStm8s(OptionLayout::Stm8sHigh);
    static const OptionSpec l = buildStm8l();
    switch (layout) {
    case OptionLayout::Stm8sLow: return low;
    case OptionLayout::Stm8sMedium: return med;
    case OptionLayout::Stm8sHigh: return high;
    case OptionLayout::Stm8l: return l;
    }
    return low;
}

uint8_t ropUnprotectedValue(const Device &dev) { return dev.family == Family::STM8L ? 0xAA : 0x00; }
uint8_t ropProtectedValue(const Device &dev) { return dev.family == Family::STM8L ? 0x00 : 0xAA; }

bool readoutProtected(const Device &dev, const QByteArray &area) {
    if (area.isEmpty()) return false;
    uint8_t rop = uint8_t(area[0]);
    return dev.family == Family::STM8L ? rop != 0xAA : rop == 0xAA;
}

} // namespace OptionBytes
} // namespace ast
