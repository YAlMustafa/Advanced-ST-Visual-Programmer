#pragma once
#include "Device.h"
#include "HexFile.h"
#include <QByteArray>
#include <QString>

namespace ast {

/// Editor buffer for one memory area of the target.
///  - data:     what will be programmed
///  - defined:  1 where a byte comes from a file/read/edit (undefined bytes are not programmed)
///  - baseline: snapshot after the last load/read, used to highlight user edits
///  - device:   last content read from (or verified against) the target, for diff colouring
struct MemoryArea {
    AreaKind kind = AreaKind::Program;
    MemRange range;
    QByteArray data;
    QByteArray defined;
    QByteArray baseline;
    QByteArray device;
    bool hasDevice = false;
    QString filePath;
    QString fileFormat;

    static constexpr char kErased = 0x00; // STM8 flash/EEPROM erased state
    char erased = kErased;                // value shown for bytes that are not defined (0xFF on most STM32)

    void reset(AreaKind k, const MemRange &r);
    int size() const { return int(range.size); }
    bool isDefined(int i) const { return defined[i] != 0; }
    bool isModified(int i) const { return data[i] != baseline[i]; }
    bool differsFromDevice(int i) const { return hasDevice && defined[i] && data[i] != device[i]; }
    int definedCount() const;
    int modifiedCount() const;
    int mismatchCount() const;
    bool anyDefined() const { return definedCount() > 0; }

    void setByte(int i, uint8_t v);
    void clearAll();
    void markBaseline() { baseline = data; }
    /// Load segments; returns number of bytes placed. Bytes outside are counted in `outside`.
    int applyImage(const Image &img, int *outside = nullptr);
    /// Replace everything with content read from device.
    void setFromDevice(const QByteArray &bytes);
    Image toImage(bool onlyDefined = true) const;
    QByteArray definedBytes() const;
};

} // namespace ast
