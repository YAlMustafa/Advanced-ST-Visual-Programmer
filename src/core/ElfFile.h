#pragma once
// Minimal ELF32 (little endian) reader: loadable segments and symbols. Used for firmware files
// (.elf/.axf/.out) and for STM32 flash loaders (.stldr/.FLM-style ELF images).
#include "HexFile.h"
#include <QHash>

namespace ast {

struct ElfSegment {
    uint32_t vaddr = 0, paddr = 0, memSize = 0;
    bool executable = false;
    QByteArray bytes;           // file contents (memSize may be larger: zero-initialised data)
};

class ElfFile {
public:
    static bool looksLikeElf(const QByteArray &content) { return content.startsWith("\x7f" "ELF"); }
    static ElfFile parse(const QByteArray &content); // throws FormatError

    QVector<ElfSegment> segments;                    // PT_LOAD with a non-zero size
    QHash<QString, uint32_t> functions;              // global function name -> address (Thumb bit kept)
    QHash<QString, uint32_t> objects;                // global data symbol -> address
    QVector<QPair<uint32_t, uint32_t>> allocated;    // address, size of every section that occupies memory
    uint32_t entry = 0;

    /// Firmware image at the physical (load) addresses.
    Image toImage() const;
};

} // namespace ast
