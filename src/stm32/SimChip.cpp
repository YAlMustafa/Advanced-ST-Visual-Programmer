#include "SimChip.h"
#include <QThread>
#include <cstring>

namespace ast::stm32 {

namespace {
constexpr uint32_t F1_BASE = 0x40022000, F4_BASE = 0x40023C00, L4_BASE = 0x40022000;
constexpr uint32_t KEY1 = 0x45670123, KEY2 = 0xCDEF89AB;
constexpr uint32_t DHCSR = 0xE000EDF0, DCRSR = 0xE000EDF4, DCRDR = 0xE000EDF8, DEMCR = 0xE000EDFC, AIRCR = 0xE000ED0C;
} // namespace

SimChip::Model SimChip::modelFor(int id) {
    switch (id) {
    case 0x410: case 0x412: case 0x414: case 0x418: case 0x420: case 0x428: case 0x430: return Model::F1;
    case 0x413: return Model::F4;
    case 0x468: return Model::L4;
    default: return Model::Generic;
    }
}

SimChip::SimChip(const DeviceDef &def, int flashKb, Model model) : id(def.id), cpu(*this), m_model(model), m_cpuName(def.cpu) {
    const MemoryDef *fl = def.memory("Embedded Flash");
    if (fl && !fl->layouts.isEmpty()) {
        const MemoryLayout &l = fl->layouts.front();
        flashBase = l.addr;
        int idx = 0;
        for (const SectorRun &r : l.runs)
            for (int i = 0; i < r.count && r.addr + uint32_t(i) * r.size < l.addr + uint32_t(flashKb) * 1024; ++i)
                m_sectors.push_back({r.addr + uint32_t(i) * r.size, r.size, r.bank, idx++});
        if (fl->sizeReg) { m_system[fl->sizeReg] = uint8_t(flashKb); m_system[fl->sizeReg + 1] = uint8_t(flashKb >> 8); }
    }
    flash = QByteArray(flashKb * 1024, char(fl ? fl->erased : 0xFF));
    if (const MemoryDef *ram = def.memory("Embedded SRAM"); ram && !ram->layouts.isEmpty()) {
        const MemoryLayout &l = ram->layouts.front();
        m_ramBase = l.addr & ~0xFFFFFu;
        // Some definitions only list the RAM next to ST's loader; those parts have at least 64 KB.
        m_ram = QByteArray(int(std::max(m_cpuName.contains("M33") ? 0x10000u : 0u, l.addr - m_ramBase + l.size)), 0);
    }
    switch (m_model) {
    case Model::F1:
        m_obBase = 0x1FFFF800;
        m_ob = QByteArray::fromHex("a55aff00ff00ff00ff00ff00ff00ff00");
        break;
    case Model::F4: m_optcr = 0x0FFFAAED; break;
    case Model::L4:
        m_obBase = L4_BASE + 0x20;
        m_ob = QByteArray(0x58, char(0));
        for (auto [o, v] : {std::pair<int, uint32_t>{0, 0xFFEFF8AA}, {4, 0xFFFFFFFF}, {8, 0xFFFF0000}, {0xC, 0x000000FF}, {0x10, 0x000000FF}, {0x50, 0xFF00FF00}})
            for (int i = 0; i < 4; ++i) m_ob[o + i] = char(v >> (8 * i));
        for (int i = 0; i < m_ob.size(); i += 4) {
            uint32_t v;
            memcpy(&v, m_ob.constData() + i, 4);
            regs[m_obBase + uint32_t(i)] = v;
        }
        break;
    case Model::Generic:
        {
            // Flash status registers: flags are cleared by writing 1, so they always read "finished, no error".
            const QString f = def.series.mid(5);
            if (f.startsWith("F0") || f.startsWith("F3")) m_status[0x4002200C] = 0x20;
            else if (f.startsWith("F2") || f.startsWith("F4") || f.startsWith("F7")) m_status[0x40023C0C] = 0; // EOP needs its interrupt enabled
            else if (f.startsWith("L1")) m_status[0x40023C18] = 0x0A;
            else if (f.startsWith("L0")) m_status[0x40022018] = 0x0A;
            else if (f.startsWith("L4") || f.startsWith("G0") || f.startsWith("G4") || f.startsWith("C0") || f.startsWith("U0")) m_status[0x40022010] = m_status[0x40022050] = 1;
            else if (f == "WB" || f == "WL") m_status[0x58004010] = m_status[0x58004060] = 1;
            else if (flashBase == 0x10040000) m_status[0x40001008] = 3;
            else if (!f.startsWith("H7")) for (uint32_t a : {0x40022020u, 0x40022024u, 0x50022020u, 0x50022024u}) m_status[a] = f.startsWith("H5") || f.startsWith("C5") || f.startsWith("G5") ? 0x10000 : 1;
        }
        // Option registers of an open device: everything 0 except the protection level.
        for (const ObBank &b : def.optionBanks) for (const ObField &f : b.fields) for (const ObBit &t : f.bits)
            if ((t.name == "RDP" || t.name == "PRODUCT_STATE" || t.name == "RDP_level") && !t.values.isEmpty() && t.width == 8) {
                const uint32_t v = t.values.front().value << t.offset;
                if (f.addr >= 0x40000000) regs[f.addr] |= v;
                else for (int i = 0; i < 4; ++i) m_system[f.addr + uint32_t(i)] = uint8_t(v >> (8 * i));
            }
        break;
    }
    static const uint32_t uid[] = {0x00360025, 0x3132510C, 0x33353834};
    const uint32_t uidAddr = m_model == Model::F1 ? 0x1FFFF7E8 : m_model == Model::F4 ? 0x1FFF7A10 : 0x1FFF7590;
    for (int i = 0; i < 12; ++i) m_system[uidAddr + uint32_t(i)] = uint8_t(uid[i / 4] >> (8 * (i % 4)));
    systemReset();
}

const Sector *SimChip::sectorAt(uint32_t a) const {
    for (const Sector &s : m_sectors) if (a >= s.addr && a < s.end()) return &s;
    return nullptr;
}

uint8_t *SimChip::ramPtr(uint32_t a, int size) {
    for (uint32_t base : {m_ramBase, m_ramBase + 0x10000000u}) // secure alias on TrustZone parts
        if (a >= base && a - base < uint32_t(m_ram.size()) && a - base + uint32_t(size) <= uint32_t(m_ram.size()))
            return reinterpret_cast<uint8_t *>(m_ram.data()) + (a - base);
    return nullptr;
}

uint32_t SimChip::load(uint32_t a, int size) {
    uint32_t v = 0;
    if (const uint8_t *p = ramPtr(a, size)) { memcpy(&v, p, size_t(size)); return v; }
    uint32_t f = a;
    if (f < uint32_t(flash.size())) f += flashBase;                                      // boot alias
    if (m_model == Model::Generic && f >= 0x0C000000 && f < 0x0C000000u + uint32_t(flash.size())) f = f - 0x0C000000 + flashBase;
    if (f >= flashBase && f - flashBase + uint32_t(size) <= uint32_t(flash.size())) {
        memcpy(&v, flash.constData() + (f - flashBase), size_t(size));
        return v;
    }
    if (m_model == Model::F1 && a >= m_obBase && a - m_obBase + uint32_t(size) <= uint32_t(m_ob.size())) {
        memcpy(&v, m_ob.constData() + (a - m_obBase), size_t(size));
        return v;
    }
    if (a >= 0x08000000 && a < 0x20000000) {
        for (int i = 0; i < size; ++i) v |= uint32_t(m_system.value(a + uint32_t(i), 0xFF)) << (8 * i);
        return v;
    }
    if (a >= 0x40000000 && a < 0x60000000) return regRead(a & ~3u) >> (8 * (a & 3)) & (size == 4 ? 0xFFFFFFFF : (1u << (8 * size)) - 1);
    if (a >= 0xE0000000) return regRead(a & ~3u) >> (8 * (a & 3));
    throw BusFault{a};
}

uint8_t SimChip::read8(uint32_t a) { return uint8_t(load(a, 1)); }
uint16_t SimChip::read16(uint32_t a) { return uint16_t(load(a, 2)); }
uint32_t SimChip::read32(uint32_t a) { return load(a, 4); }

void SimChip::writeN(uint32_t a, uint32_t v, int size) {
    if (uint8_t *p = ramPtr(a, size)) { memcpy(p, &v, size_t(size)); return; }
    uint32_t f = a;
    if (m_model == Model::Generic && f >= 0x0C000000 && f < 0x0C000000u + uint32_t(flash.size())) f = f - 0x0C000000 + flashBase;
    if (f >= flashBase && f - flashBase + uint32_t(size) <= uint32_t(flash.size())) { m_polls = 0; programFlash(f, v, size); return; }
    if (m_model == Model::F1 && a >= m_obBase && a < m_obBase + uint32_t(m_ob.size())) {
        if (!(m_cr & 0x10) || !m_optWre || size != 2) { m_sr |= 4; return; }
        // The controller writes the complement byte itself.
        m_ob[int(a - m_obBase)] = char(v);
        m_ob[int(a - m_obBase) + 1] = char(~v);
        busyNs += 50000;
        return;
    }
    if ((a >= 0x40000000 && a < 0x60000000) || a >= 0xE0000000) {
        if (size == 4) { regWrite(a, v); return; }
        const uint32_t w = a & ~3u;
        const uint32_t mask = (size == 1 ? 0xFFu : 0xFFFFu) << (8 * (a & 3));
        regWrite(w, (regRead(w) & ~mask) | (v << (8 * (a & 3)) & mask));
        return;
    }
    if (m_model == Model::Generic) { writes.push_back({a, v}); return; } // OTP, option area, EEPROM
    throw BusFault{a};
}

bool SimChip::writeProtected(uint32_t a) const {
    const Sector *s = sectorAt(a);
    if (!s) return true;
    if (m_model == Model::F1) {
        const int group = std::min(31, s->index / 4);
        const uint8_t b = uint8_t(m_ob[8 + 2 * (group / 8)]);
        return !(b >> (group % 8) & 1);
    }
    if (m_model == Model::F4) return !(m_optcr >> (16 + s->index) & 1);
    return false;
}

void SimChip::programFlash(uint32_t a, uint32_t v, int size) {
    const int off = int(a - flashBase);
    auto store = [&](uint32_t addr, uint32_t val, int n, bool andOld) {
        for (int i = 0; i < n; ++i) {
            if (stuck.contains(addr + uint32_t(i))) continue;
            char &c = flash[int(addr - flashBase) + i];
            c = char(andOld ? (uint8_t(c) & (val >> (8 * i) & 0xFF)) : (val >> (8 * i) & 0xFF));
        }
    };
    switch (m_model) {
    case Model::Generic: store(a, v, size, false); return;
    case Model::F1:
        if (!(m_cr & 1) || (m_cr & 0x80) || size != 2) { m_sr |= 4; return; }
        if (writeProtected(a)) { m_sr |= 0x10; return; }
        if (uint8_t(flash[off]) != 0xFF || uint8_t(flash[off + 1]) != 0xFF) { if (v & 0xFFFF) { m_sr |= 4; return; } }
        store(a, v, 2, true);
        m_sr |= 0x20;
        busyNs += 52500;
        return;
    case Model::F4: {
        if (!(m_cr & 1) || (m_cr >> 31)) { m_sr |= 0x80; return; }
        if (size != 1 << (m_cr >> 8 & 3)) { m_sr |= 0x40; return; }
        if (writeProtected(a)) { m_sr |= 0x10; return; }
        store(a, v, size, true);
        if (m_cr >> 24 & 1) m_sr |= 1; // EOP only with its interrupt enabled
        busyNs += 16000;
        return;
    }
    case Model::L4:
        if (!(m_cr & 1) || (m_cr >> 31)) { m_sr |= 0x80; return; }
        if (size != 4) { m_sr |= 0x40; return; }
        if (!(a & 4)) { m_dword = v; return; }
        for (int i = -4; i < 4; ++i) if (uint8_t(flash[off + i]) != 0xFF) { m_sr |= 8; return; }
        store(a - 4, m_dword, 4, true);
        store(a, v, 4, true);
        m_sr |= 1;
        busyNs += 81700;
        return;
    }
}

void SimChip::eraseRange(uint32_t a, uint32_t len) {
    ++eraseCount;
    const int off = int(a - flashBase);
    if (off < 0 || off >= flash.size()) return;
    memset(flash.data() + off, 0xFF, size_t(std::min<qint64>(len, flash.size() - off)));
}

void SimChip::massErase() {
    flash.fill(char(0xFF));
    busyNs += m_model == Model::F4 ? 4000000000ull : 40000000ull;
}

uint32_t SimChip::regRead(uint32_t a) {
    if (m_model == Model::Generic && a < 0xE0000000) {
        if (const auto it = m_status.constFind(a); it != m_status.constEnd()) return *it;
        // Unknown peripherals: a loader that keeps polling waits for some flag, so let the bits change.
        m_polls = a == m_polled ? m_polls + 1 : 0;
        m_polled = a;
        if (m_polls >= 200 && m_polls % 400 < 200) return 0;
        if (m_polls >= 200) return 0xFFFFFFFF;
    }
    if (a >= 0xE0000000) {
        switch (a) {
        case DHCSR:
            {
                const uint32_t v = (m_debugEn ? 1u : 0) | (m_halted ? (1u << 17) | 2u : 0) | (1u << 16) | (m_resetSeen ? 1u << 25 : 0);
                m_resetSeen = false;
                return v;
            }
        case DCRDR: return m_dcrdr;
        case DEMCR: return m_demcr;
        case 0xE000ED00: // CPUID
            if (m_cpuName.contains("M0+")) return 0x410CC601;
            if (m_cpuName.contains("M33")) return 0x410FD214;
            if (m_cpuName.contains("M0")) return 0x410CC200;
            if (m_cpuName.contains("M3")) return 0x412FC231;
            if (m_cpuName.contains("M7")) return 0x411FC271;
            if (m_cpuName.contains("M85")) return 0x410FD230;
            return 0x410FC241;
        case 0xE0042000: // DBGMCU_IDCODE
            if (m_cpuName.contains("M0") || m_cpuName.contains("M33") || m_cpuName.contains("M85")) return 0;
            return 0x10000000u | uint32_t(id);
        case 0xE0044000: return m_cpuName.contains("M33") ? 0x10000000u | uint32_t(id) : 0;
        default: return 0;
        }
    }
    if (a == 0x44001000 && m_cpuName.contains("M85")) return 0x10000000u | uint32_t(id);
    if (a == 0x40015800 && m_cpuName.contains("M0")) return 0x10000000u | uint32_t(id);
    if (m_model == Model::F1 && a >= F1_BASE && a < F1_BASE + 0x24) {
        switch (a - F1_BASE) {
        case 0x0C: return m_sr;
        case 0x10: return m_cr | (m_optWre ? 0x200 : 0);
        case 0x14: return m_ar;
        case 0x1C: return m_optcr;
        case 0x20: return m_optcr1;
        default: return regs.value(a);
        }
    }
    if (m_model == Model::F4 && a >= F4_BASE && a < F4_BASE + 0x20) {
        switch (a - F4_BASE) {
        case 0x0C: return m_sr;
        case 0x10: return m_cr;
        case 0x14: return (m_optcr & ~3u) | (m_optKey == 2 ? 0 : 1);
        default: return regs.value(a);
        }
    }
    if (m_model == Model::L4 && a >= L4_BASE && a < L4_BASE + 0x80) {
        switch (a - L4_BASE) {
        case 0x10: return m_sr;
        case 0x14: return m_cr;
        default: return regs.value(a);
        }
    }
    return regs.value(a);
}

void SimChip::regWrite(uint32_t a, uint32_t v) {
    auto keyStep = [](int &state, uint32_t key, uint32_t k1, uint32_t k2) { state = state == 0 && key == k1 ? 1 : state == 1 && key == k2 ? 2 : 0; return state == 2; };
    if (a >= 0xE0000000) {
        if (a == AIRCR && (v >> 16) == 0x05FA && (v & 4)) systemReset();
        else if (a == DEMCR) m_demcr = v;
        else if (a == DCRDR) m_dcrdr = v;
        return;
    }
    if (m_model == Model::F1 && a >= F1_BASE && a < F1_BASE + 0x24) {
        switch (a - F1_BASE) {
        case 0x04: if (keyStep(m_key, v, KEY1, KEY2)) m_cr &= ~0x80u; return;
        case 0x08: if (keyStep(m_optKey, v, KEY1, KEY2)) m_optWre = true; return;
        case 0x0C: m_sr &= ~(v & 0x34); return;
        case 0x14: m_ar = v; return;
        case 0x10:
            if (!(v & 0x200)) m_optWre = m_optWre && (v & 0x80) == 0 ? m_optWre : false;
            if (m_cr & 0x80) return; // locked
            m_cr = v & ~0x240u;
            if (v & 0x80) { m_key = 0; m_optKey = 0; }
            if (v & 0x40) {
                if (v & 2) {
                    if (const Sector *s = sectorAt(m_ar); s && !writeProtected(m_ar)) { eraseRange(s->addr, s->size); m_sr |= 0x20; }
                    else m_sr |= 0x10;
                    busyNs += 20000000;
                } else if (v & 4) { massErase(); m_sr |= 0x20; }
                else if ((v & 0x20) && m_optWre) {
                    if (m_rdp) massErase();
                    m_ob.fill(char(0xFF));
                    busyNs += 20000000;
                    m_sr |= 0x20;
                }
            }
            return;
        default: regs[a] = v; return;
        }
    }
    if (m_model == Model::F4 && a >= F4_BASE && a < F4_BASE + 0x20) {
        switch (a - F4_BASE) {
        case 0x04: if (keyStep(m_key, v, KEY1, KEY2)) m_cr &= ~(1u << 31); return;
        case 0x08: keyStep(m_optKey, v, 0x08192A3B, 0x4C5D6E7F); return;
        case 0x0C: m_sr &= ~(v & 0xF3); return;
        case 0x10:
            if (m_cr >> 31) return;
            m_cr = v & ~(1u << 16);
            if (v >> 31) m_key = 0;
            if (v & (1u << 16)) {
                if (v & 2) {
                    const int n = v >> 3 & 15;
                    if (n < m_sectors.size() && !writeProtected(m_sectors[n].addr)) {
                        eraseRange(m_sectors[n].addr, m_sectors[n].size);
                        busyNs += m_sectors[n].size >= 0x20000 ? 1000000000ull : m_sectors[n].size >= 0x10000 ? 550000000ull : 250000000ull;
                        if (m_cr >> 24 & 1) m_sr |= 1;
                    } else m_sr |= 0x10;
                } else if (v & 4) { massErase(); if (m_cr >> 24 & 1) m_sr |= 1; }
            }
            return;
        case 0x14:
            if (m_optKey != 2) return;
            {
                const int old = m_rdp;
                m_optcr = v & 0x0FFFFFFC;
                if (v & 2) {
                    const int lvl = (v >> 8 & 0xFF) == 0xAA ? 0 : (v >> 8 & 0xFF) == 0xCC ? 2 : 1;
                    if (old == 1 && lvl == 0) massErase();
                    m_rdp = old == 2 ? 2 : lvl;
                }
                if (v & 1) m_optKey = 0;
            }
            return;
        default: regs[a] = v; return;
        }
    }
    if (m_model == Model::L4 && a >= L4_BASE && a < L4_BASE + 0x80) {
        const uint32_t o = a - L4_BASE;
        if (o == 0x08) { if (keyStep(m_key, v, KEY1, KEY2)) m_cr &= ~(1u << 31); return; }
        if (o == 0x0C) { if (!(m_cr >> 31) && keyStep(m_optKey, v, 0x08192A3B, 0x4C5D6E7F)) m_cr &= ~(1u << 30); return; }
        if (o == 0x10) { m_sr &= ~(v & 0xC3FB); return; }
        if (o == 0x14) {
            if (m_cr >> 31) return;
            m_cr = (m_cr & (1u << 30)) | (v & ~((1u << 16) | (1u << 17) | (1u << 27) | (1u << 30)));
            if (v & (1u << 30)) { m_cr |= 1u << 30; m_optKey = 0; }
            if (v >> 31) { m_cr |= 1u << 31; m_key = 0; }
            if (v & (1u << 16)) {
                if (v & 2) {
                    const int page = v >> 3 & 0xFF;
                    if (page < m_sectors.size()) eraseRange(m_sectors[page].addr, m_sectors[page].size);
                    busyNs += 22000000;
                    m_sr |= 1;
                } else if (v & 4) { massErase(); m_sr |= 1; }
            }
            if ((v & (1u << 17)) && !(m_cr >> 30 & 1)) {
                const int old = m_rdp;
                const uint32_t optr = regs.value(m_obBase);
                for (int i = 0; i < m_ob.size(); i += 4) { const uint32_t w = regs.value(m_obBase + uint32_t(i)); memcpy(m_ob.data() + i, &w, 4); }
                if (old == 1 && (optr & 0xFF) == 0xAA) massErase();
                busyNs += 25000000;
            }
            if ((v & (1u << 27)) && !(m_cr >> 30 & 1)) systemReset();
            return;
        }
        if (o >= 0x20 && (m_cr >> 30)) return; // option registers locked
        regs[a] = v;
        return;
    }
    if (m_model == Model::Generic) {
        writes.push_back({a, v});
        m_polls = 0;
        if (flashBase == 0x10040000 && a == 0x40001000) radioFlashCommand(v);
    }
    regs[a] = v;
}

void SimChip::radioFlashCommand(uint32_t cmd) { // STM32WB0 and WL3: address and data registers, then a command
    const uint32_t r = 0x40001000, addr = flashBase + (regs.value(r + 0x18) & 0xFFFFF) * 4;
    if (cmd == 0x11) eraseRange(addr, 2048);
    else if (cmd == 0x22) massErase();
    else if (cmd == 0xCC || cmd == 0x33)
        for (uint32_t i = 0; i < (cmd == 0xCC ? 4u : 1u); ++i)
            if (addr + 4 * i - flashBase + 4 <= uint32_t(flash.size())) programFlash(addr + 4 * i, regs.value(r + 0x40 + 4 * i), 4);
}

void SimChip::reloadOptions() {
    switch (m_model) {
    case Model::F1: {
        const bool prot = uint8_t(m_ob[0]) != 0xA5;
        m_rdp = prot ? 1 : 0;
        m_optcr = (prot ? 2u : 0) | uint32_t(uint8_t(m_ob[2]) & 7) << 2 | 0x3E0 | uint32_t(uint8_t(m_ob[4])) << 10 | uint32_t(uint8_t(m_ob[6])) << 18;
        m_optcr1 = 0;
        for (int i = 0; i < 4; ++i) m_optcr1 |= uint32_t(uint8_t(m_ob[8 + 2 * i])) << (8 * i);
        break;
    }
    case Model::F4: break; // applied when OPTSTRT is set
    case Model::L4:
        for (int i = 0; i < m_ob.size(); i += 4) { uint32_t w; memcpy(&w, m_ob.constData() + i, 4); regs[m_obBase + uint32_t(i)] = w; }
        m_rdp = uint8_t(m_ob[0]) == 0xAA ? 0 : uint8_t(m_ob[0]) == 0xCC ? 2 : 1;
        break;
    case Model::Generic: break;
    }
}

void SimChip::systemReset() {
    m_sr = 0;
    m_cr = m_model == Model::L4 ? 3u << 30 : m_model == Model::F4 ? 1u << 31 : 0x80;
    m_key = m_optKey = 0;
    m_optWre = false;
    m_resetSeen = true;
    reloadOptions();
    uint32_t sp = 0xFFFFFFFF, pc = 0xFFFFFFFF;
    if (flash.size() >= 8) { memcpy(&sp, flash.constData(), 4); memcpy(&pc, flash.constData() + 4, 4); }
    cpu.reset(sp, pc);
    m_halted = m_debugEn && (m_demcr & 1);
}

void SimChip::advance(int n) {
    if (m_halted) return;
    if (!ramPtr(cpu.r[15], 2)) return; // user firmware (or an empty chip): nothing to emulate
    m_resetSeen = false;
    const ArmEmu::Stop why = cpu.run(n);
    if (m_resetSeen) return;           // the loader reset the chip
    if (why == ArmEmu::Stop::Budget) return;
    lastError = cpu.error();
    m_halted = true;
}

uint32_t SimChip::debugRead(uint32_t a, int size) {
    const bool flashArea = (a >= flashBase && a < flashBase + uint32_t(flash.size())) || a < uint32_t(flash.size());
    if (m_rdp && flashArea) throw BusFault{a};
    return load(a, size);
}

void SimChip::debugWrite(uint32_t a, uint32_t v, int size) {
    if (size == 4 && a == DHCSR) {
        if ((v >> 16) != 0xA05F) return;
        m_debugEn = v & 1;
        m_halted = m_debugEn && (v & 2);
        if ((v & 5) == 5 && !(v & 2)) { // single step
            if (ramPtr(cpu.r[15], 2)) cpu.run(1);
            else cpu.r[15] += 2;
            m_halted = true;
        }
        return;
    }
    if (size == 4 && a == DCRSR) {
        const int n = v & 0x7F;
        const bool w = v & (1u << 16);
        auto xfer = [&](uint32_t &x) { if (w) x = m_dcrdr; else m_dcrdr = x; };
        if (n < 15 || n == 17) xfer(cpu.r[n == 17 ? 13 : n]);
        else if (n == 15) { if (w) cpu.r[15] = m_dcrdr & ~1u; else m_dcrdr = cpu.r[15]; }
        else if (n == 16) { if (w) cpu.setXpsr(m_dcrdr); else m_dcrdr = cpu.xpsr(); }
        else if (n == 18) xfer(cpu.psp);
        else if (n == 20) { if (w) { cpu.primask = m_dcrdr & 1; cpu.control = m_dcrdr >> 24; } else m_dcrdr = cpu.primask | cpu.control << 24; }
        else if (!w) m_dcrdr = 0;
        return;
    }
    writeN(a, v, size);
}

// --------------------------------------------------------------------------------------------- link

void SimLink::pace(int bytes) {
    if (unplugged) throw LinkError(QStringLiteral("Lost the connection to the target"));
    // The core and the probe run at the same time: each transfer gives the core some instructions.
    m_chip->advance(2000 + bytes * 60);
    if (!m_real) { m_chip->busyNs = 0; return; }
    // USB + wire time, and a shortened version of the flash erase/program times
    m_debt += 30e3 + bytes * 8.0e6 / std::max(100, m_khz) * 1.4 + double(m_chip->busyNs) * 0.35;
    m_chip->busyNs = 0;
    if (m_debt > 2e6) { QThread::usleep(static_cast<unsigned long>(m_debt / 1000)); m_debt = 0; }
}

void SimLink::setNrst(bool asserted) {
    if (m_nrst && !asserted) m_chip->systemReset();
    m_nrst = asserted;
}

void SimLink::readMem(uint32_t addr, uint8_t *buf, int len) {
    pace(len);
    if (m_ap != 0) throw LinkError(QStringLiteral("Access port %1 does not answer").arg(m_ap));
    try {
        while (len > 0) {
            const int n = !(addr & 3) && len >= 4 ? 4 : 1;
            const uint32_t v = m_chip->debugRead(addr, n);
            memcpy(buf, &v, size_t(n));
            addr += uint32_t(n); buf += n; len -= n;
        }
    } catch (const BusFault &f) {
        throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(f.addr, 8, 16, QChar('0')));
    }
}

void SimLink::writeMem(uint32_t addr, const uint8_t *buf, int len) {
    pace(len);
    if (m_ap != 0) throw LinkError(QStringLiteral("Access port %1 does not answer").arg(m_ap));
    try {
        while (len > 0) {
            const int n = !(addr & 3) && len >= 4 ? 4 : 1;
            uint32_t v = 0;
            memcpy(&v, buf, size_t(n));
            m_chip->debugWrite(addr, v, n);
            addr += uint32_t(n); buf += n; len -= n;
        }
    } catch (const BusFault &f) {
        throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(f.addr, 8, 16, QChar('0')));
    }
}

uint16_t SimLink::read16(uint32_t a) {
    pace(2);
    try { return uint16_t(m_chip->debugRead(a, 2)); }
    catch (const BusFault &f) { throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(f.addr, 8, 16, QChar('0'))); }
}

void SimLink::write16(uint32_t a, uint16_t v) {
    pace(2);
    try { m_chip->debugWrite(a, v, 2); }
    catch (const BusFault &f) { throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(f.addr, 8, 16, QChar('0'))); }
}

} // namespace ast::stm32
