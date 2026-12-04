#include "Device.h"

namespace ast {

QString Device::familyName() const {
    switch (family) {
    case Family::STM8S: return QStringLiteral("STM8S");
    case Family::STM8AF: return QStringLiteral("STM8AF");
    case Family::STM8L: return QStringLiteral("STM8L");
    }
    return {};
}

namespace {

// Flash controller register addresses (RM0016 for STM8S/AF, RM0031 for STM8L)
const FlashRegs kRegsS{0x505B, 0x505C, 0x505F, 0x5062, 0x5064};
const FlashRegs kRegsL{0x5051, 0x0000, 0x5054, 0x5052, 0x5053};

// Package letter -> pin count
int pinsFor(QChar p) {
    switch (p.toUpper().unicode()) {
    case 'J': return 8;
    case 'F': return 20;
    case 'G': return 28;
    case 'K': return 32;
    case 'S': return 44;
    case 'C': return 48;
    case 'R': return 64;
    case 'M': return 80;
    default: return 0;
    }
}

Device makeS(const QString &name, const QString &line, uint32_t flashK, uint32_t eeBytes, uint32_t ramK,
             OptionLayout layout) {
    Device d;
    d.name = name;
    d.family = name.startsWith("STM8AF") ? Family::STM8AF : Family::STM8S;
    d.line = line;
    d.flash = {0x8000, flashK * 1024};
    d.eeprom = {0x4000, eeBytes};
    d.option = {0x4800, layout == OptionLayout::Stm8sLow ? 11u : 128u};
    d.ramSize = ramK * 1024;
    d.blockSize = layout == OptionLayout::Stm8sLow ? 64 : 128;
    d.regs = kRegsS;
    d.optionLayout = layout;
    QChar pkg = name.size() > 9 ? name[name.size() - 2] : QChar('?');
    d.pins = pinsFor(pkg);
    return d;
}

Device makeL(const QString &name, const QString &line, uint32_t flashK, uint32_t eeBytes, uint32_t ramK,
             int block) {
    Device d;
    d.name = name;
    d.family = Family::STM8L;
    d.line = line;
    d.flash = {0x8000, flashK * 1024};
    d.eeprom = {0x1000, eeBytes};
    d.option = {0x4800, 13};
    d.ramSize = ramK * 1024;
    d.blockSize = block;
    d.regs = kRegsL;
    d.optionLayout = OptionLayout::Stm8l;
    QChar pkg = name.size() > 9 ? name[name.size() - 2] : QChar('?');
    d.pins = pinsFor(pkg);
    return d;
}

QVector<Device> build() {
    using L = OptionLayout;
    QVector<Device> v;
    // ---- STM8S value line / access line, low density (64-byte blocks)
    v << makeS("STM8S001J3", "Value line, low density", 8, 128, 1, L::Stm8sLow);
    v << makeS("STM8S003F3", "Value line, low density", 8, 128, 1, L::Stm8sLow);
    v << makeS("STM8S003K3", "Value line, low density", 8, 128, 1, L::Stm8sLow);
    v << makeS("STM8S103F2", "Access line, low density", 4, 640, 1, L::Stm8sLow);
    v << makeS("STM8S103F3", "Access line, low density", 8, 640, 1, L::Stm8sLow);
    v << makeS("STM8S103K3", "Access line, low density", 8, 640, 1, L::Stm8sLow);
    v << makeS("STM8S903F3", "Application specific, low density", 8, 640, 1, L::Stm8sLow);
    v << makeS("STM8S903K3", "Application specific, low density", 8, 640, 1, L::Stm8sLow);
    // ---- medium density (128-byte blocks, bootloader option)
    v << makeS("STM8S005K6", "Value line, medium density", 32, 128, 2, L::Stm8sMedium);
    v << makeS("STM8S005C6", "Value line, medium density", 32, 128, 2, L::Stm8sMedium);
    for (const char *p : {"K4", "C4", "S4"})
        v << makeS(QStringLiteral("STM8S105") + p, "Access line, medium density", 16, 1024, 2, L::Stm8sMedium);
    for (const char *p : {"K6", "C6", "S6"})
        v << makeS(QStringLiteral("STM8S105") + p, "Access line, medium density", 32, 1024, 2, L::Stm8sMedium);
    // ---- high density (128-byte blocks, OPT7 wait state)
    v << makeS("STM8S007C8", "Value line, high density", 64, 128, 6, L::Stm8sHigh);
    for (const char *fam : {"STM8S207", "STM8S208"}) {
        const QString line = QString(fam).endsWith("8") ? "Performance line + CAN, high density"
                                                        : "Performance line, high density";
        for (const char *p : {"C6", "K6", "R6", "S6"})
            v << makeS(QString(fam) + p, line, 32, 1024, 6, L::Stm8sHigh);
        for (const char *p : {"C8", "K8", "R8", "S8", "M8"})
            v << makeS(QString(fam) + p, line, 64, 1536, 6, L::Stm8sHigh);
        for (const char *p : {"CB", "RB", "SB", "MB"})
            v << makeS(QString(fam) + p, line, 128, 2048, 6, L::Stm8sHigh);
    }
    // ---- automotive
    v << makeS("STM8AF6223", "Automotive, low density", 8, 640, 1, L::Stm8sLow);
    v << makeS("STM8AF6226", "Automotive, low density", 8, 640, 1, L::Stm8sLow);
    v << makeS("STM8AF6266", "Automotive, medium density", 32, 1024, 2, L::Stm8sMedium);
    v << makeS("STM8AF6268", "Automotive, medium density", 32, 1024, 2, L::Stm8sMedium);
    v << makeS("STM8AF5268", "Automotive + CAN, high density", 64, 2048, 6, L::Stm8sHigh);
    v << makeS("STM8AF526B", "Automotive + CAN, high density", 128, 2048, 6, L::Stm8sHigh);
    for (auto &d : v)
        if (d.name.startsWith("STM8AF")) d.family = Family::STM8AF;
    // ---- STM8L
    v << makeL("STM8L050J3", "Value line, low density", 8, 256, 1, 64);
    v << makeL("STM8L051F3", "Value line, low density", 8, 256, 1, 64);
    v << makeL("STM8L052C6", "Value line, medium density", 32, 256, 2, 128);
    for (const char *p : {"G4", "K4", "C4"})
        v << makeL(QStringLiteral("STM8L151") + p, "Ultra-low power, medium density", 16, 1024, 2, 128);
    for (const char *p : {"G6", "K6", "C6"}) {
        v << makeL(QStringLiteral("STM8L151") + p, "Ultra-low power, medium density", 32, 1024, 2, 128);
        v << makeL(QStringLiteral("STM8L152") + p, "Ultra-low power + LCD, medium density", 32, 1024, 2, 128);
    }
    for (const char *p : {"K8", "C8", "R8"}) {
        v << makeL(QStringLiteral("STM8L151") + p, "Ultra-low power, medium+ density", 64, 2048, 4, 128);
        v << makeL(QStringLiteral("STM8L152") + p, "Ultra-low power + LCD, medium+ density", 64, 2048, 4, 128);
    }
    return v;
}

} // namespace

namespace Devices {
const QVector<Device> &all() {
    static const QVector<Device> db = build();
    return db;
}
const Device *find(const QString &name) {
    for (const auto &d : all())
        if (d.name.compare(name, Qt::CaseInsensitive) == 0) return &d;
    return nullptr;
}
QString areaName(AreaKind k) {
    switch (k) {
    case AreaKind::Program: return QStringLiteral("Program Memory");
    case AreaKind::Data: return QStringLiteral("Data EEPROM");
    case AreaKind::Option: return QStringLiteral("Option Bytes");
    }
    return {};
}
QString areaShortName(AreaKind k) {
    switch (k) {
    case AreaKind::Program: return QStringLiteral("Flash");
    case AreaKind::Data: return QStringLiteral("EEPROM");
    case AreaKind::Option: return QStringLiteral("Options");
    }
    return {};
}
} // namespace Devices

} // namespace ast
