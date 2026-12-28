#pragma once
// What the "program" button and the command-line tool do: files, options, option bytes, serial number.
#include "Target.h"
#include <QDateTime>

namespace ast::stm32 {

struct FirmwareFile {
    QString path;
    uint32_t address = 0x08000000;     // for binary files
    bool enabled = true;
    ImageFormat format = ImageFormat::Binary;
    Image image;
    QDateTime modified;
    QString error;                     // why it could not be read
    void load();                       // never throws; sets error
    bool changedOnDisk() const;
    qint64 bytes() const;
};

struct SerialNumber {
    enum Format { LittleEndian, BigEndian, Text };
    bool enabled = false;
    uint32_t address = 0x0800FFF0;
    int bytes = 4;
    Format format = LittleEndian;
    quint64 next = 1, step = 1;
    QByteArray encode() const;         // throws LinkError when the number does not fit
};

struct ProgramJob {
    Image image;
    ProgramOptions options;
    OptionChanges optionBytes;         // written after programming, if they differ
    bool removeProtection = false;     // read-out protection level 1 is removed first (erases the flash)
    bool run = true;

    /// Later files win where files overlap; a warning is logged by execute().
    void addFiles(const QVector<FirmwareFile> &files);   // throws LinkError for unreadable files
    ProgramResult execute(Target &t, OpContext &ctx) const;
    /// Reasons why the option bytes cannot be undone; empty when they can.
    QStringList irreversible() const;
    static OptionChanges parseOptions(const QString &text); // "RDP=0xBB, BOR_LEV=2"; throws LinkError

private:
    QString m_overlap;
};

} // namespace ast::stm32
