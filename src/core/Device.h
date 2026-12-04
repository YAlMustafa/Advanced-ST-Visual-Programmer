#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <cstdint>

namespace ast {

enum class Family { STM8S, STM8AF, STM8L };
enum class AreaKind { Program = 0, Data = 1, Option = 2 };
constexpr int AreaCount = 3;

struct FlashRegs {
    uint32_t cr2 = 0, ncr2 = 0, iapsr = 0, pukr = 0, dukr = 0;
};

enum class OptionLayout {
    Stm8sLow,     // STM8S003/103/903/001: OPT0..OPT5
    Stm8sMedium,  // STM8S005/105, STM8AF62xx: + bootloader option
    Stm8sHigh,    // STM8S007/207/208, STM8AF52/62 HD: + OPT7 wait state, bootloader
    Stm8l         // STM8L05x/15x
};

struct MemRange {
    uint32_t start = 0;
    uint32_t size = 0;
    uint32_t end() const { return start + size; }
    bool contains(uint32_t a) const { return a >= start && a < end(); }
};

struct Device {
    QString name;          // e.g. STM8S103F3
    Family family = Family::STM8S;
    QString line;          // human readable product line ("Access line, low density")
    MemRange flash;        // program memory
    MemRange eeprom;       // data EEPROM
    MemRange option;       // option bytes area
    uint32_t ramSize = 0;
    int blockSize = 64;    // flash/EEPROM programming block
    FlashRegs regs;
    OptionLayout optionLayout = OptionLayout::Stm8sLow;
    int pins = 0;
    QString package;

    MemRange range(AreaKind k) const {
        return k == AreaKind::Program ? flash : k == AreaKind::Data ? eeprom : option;
    }
    QString familyName() const;
};

namespace Devices {
const QVector<Device> &all();
const Device *find(const QString &name);
QString areaName(AreaKind k);
QString areaShortName(AreaKind k);
}

} // namespace ast
