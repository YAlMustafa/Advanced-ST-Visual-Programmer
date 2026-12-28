#pragma once
// A flash loader (.stldr): small program that runs in the RAM of the target and programs its flash.
#include "core/ElfFile.h"
#include "hw/SwimLink.h"

namespace ast::stm32 {

class FlashLoader {
public:
    static FlashLoader parse(const QByteArray &elf); // throws LinkError

    bool isValid() const { return !m_blob.isEmpty(); }
    bool has(const char *fn) const { return m_functions.contains(QLatin1String(fn)); }
    /// Address of a function (Thumb bit cleared) after loading at `base`.
    uint32_t address(const char *fn) const { return (m_functions.value(QLatin1String(fn)) & ~1u) - m_link + m_base; }

    /// Loaders linked at address 0 run anywhere: give them a place in RAM.
    bool isRelocatable() const { return m_link < 0x1000; }
    void place(uint32_t ramBase) { m_base = isRelocatable() ? ((ramBase + 4 + 7) & ~7u) : m_link; }
    uint32_t base() const { return m_base; }
    uint32_t end() const { return m_base + uint32_t(m_blob.size()); }
    /// Word in front of the loader that receives the BKPT instruction calls return to.
    uint32_t returnAddress() const { return m_base - 4; }
    const QByteArray &blob() const { return m_blob; } // zero-initialised data included
    uint32_t linkAddress() const { return m_link; }

    // StorageInfo of loaders for external memories
    struct Storage {
        QString name;
        uint32_t addr = 0, size = 0, page = 0;
        uint8_t erased = 0xFF;
        QVector<QPair<int, uint32_t>> sectors; // count, size
    };
    bool hasStorage() const { return m_storage.size > 0; }
    const Storage &storage() const { return m_storage; }

private:
    QByteArray m_blob;
    uint32_t m_link = 0, m_base = 0;
    QHash<QString, uint32_t> m_functions;
    Storage m_storage;
};

} // namespace ast::stm32
