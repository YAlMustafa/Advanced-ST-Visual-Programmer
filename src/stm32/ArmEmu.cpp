#include "ArmEmu.h"

namespace ast::stm32 {

namespace {
inline int32_t sx(uint32_t v, int bits) { return int32_t(v << (32 - bits)) >> (32 - bits); }
inline uint32_t bits(uint32_t v, int hi, int lo) { return (v >> lo) & ((2u << (hi - lo)) - 1u); }
inline uint32_t ror32(uint32_t v, int n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }
inline uint32_t bswap(uint32_t v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }
} // namespace

void ArmEmu::reset(uint32_t sp, uint32_t pc) {
    for (uint32_t &x : r) x = 0;
    r[13] = sp;
    r[14] = 0xFFFFFFFF;
    r[15] = pc & ~1u;
    m_n = m_z = m_c = m_v = false;
    m_it = 0;
    primask = control = psp = 0;
    m_stop = true; // a reset requested by the running code ends the current run()
}

uint32_t ArmEmu::xpsr() const {
    return uint32_t(m_n) << 31 | uint32_t(m_z) << 30 | uint32_t(m_c) << 29 | uint32_t(m_v) << 28 | 1u << 24 |
           uint32_t(m_it & 3) << 25 | uint32_t(m_it >> 2) << 10;
}

void ArmEmu::setXpsr(uint32_t v) {
    m_n = v >> 31 & 1; m_z = v >> 30 & 1; m_c = v >> 29 & 1; m_v = v >> 28 & 1;
    m_it = uint8_t((v >> 25 & 3) | (v >> 10 & 0x3F) << 2);
}

bool ArmEmu::cond(int c) const {
    bool t;
    switch (c >> 1) {
    case 0: t = m_z; break;
    case 1: t = m_c; break;
    case 2: t = m_n; break;
    case 3: t = m_v; break;
    case 4: t = m_c && !m_z; break;
    case 5: t = m_n == m_v; break;
    case 6: t = !m_z && m_n == m_v; break;
    default: return true;
    }
    return (c & 1) ? !t : t;
}

uint32_t ArmEmu::add(uint32_t a, uint32_t b, bool carry, bool flags) {
    const uint64_t u = uint64_t(a) + b + (carry ? 1 : 0);
    const uint32_t v = uint32_t(u);
    if (flags) {
        setNZ(v);
        m_c = u >> 32;
        m_v = (~(a ^ b) & (a ^ v)) >> 31;
    }
    return v;
}

uint32_t ArmEmu::shift(int type, uint32_t v, int n, bool &c) const {
    if (n == 0) return v;
    switch (type) {
    case 0:
        if (n > 32) { c = false; return 0; }
        c = v >> (32 - n) & 1;
        return n == 32 ? 0 : v << n;
    case 1:
        if (n > 32) { c = false; return 0; }
        c = v >> (n - 1) & 1;
        return n == 32 ? 0 : v >> n;
    case 2:
        if (n >= 32) { c = v >> 31; return c ? 0xFFFFFFFF : 0; }
        c = v >> (n - 1) & 1;
        return uint32_t(int32_t(v) >> n);
    default: {
        const uint32_t x = ror32(v, n);
        c = x >> 31;
        return x;
    }
    }
}

uint32_t ArmEmu::expandImm(uint32_t i, bool &c) const {
    const uint32_t b = i & 0xFF;
    if ((i >> 10) == 0) {
        switch (i >> 8 & 3) {
        case 0: return b;
        case 1: return b << 16 | b;
        case 2: return b << 24 | b << 8;
        default: return b * 0x01010101u;
        }
    }
    const uint32_t v = ror32(0x80 | (i & 0x7F), int(i >> 7));
    c = v >> 31;
    return v;
}

void ArmEmu::branch(uint32_t t) { r[15] = t & ~1u; }

void ArmEmu::bx(uint32_t t) {
    if (!(t & 1)) {
        m_error = QStringLiteral("branch to non-Thumb address 0x%1").arg(t, 8, 16, QChar('0'));
        m_reason = Stop::Fault;
        m_stop = true;
        return;
    }
    branch(t);
}

void ArmEmu::undefined(uint32_t op) {
    m_error = QStringLiteral("undefined instruction 0x%1 at 0x%2").arg(op, 0, 16).arg(m_pc, 8, 16, QChar('0'));
    m_reason = Stop::Undefined;
    m_stop = true;
}

uint32_t ArmEmu::readSpecial(int s) const {
    switch (s) {
    case 0: case 1: case 2: case 3: return xpsr() & 0xF8000000;
    case 8: return r[13];
    case 9: return psp;
    case 16: return primask;
    case 20: return control;
    default: return 0;
    }
}

void ArmEmu::writeSpecial(int s, uint32_t v) {
    switch (s) {
    case 0: case 1: case 2: case 3: m_n = v >> 31 & 1; m_z = v >> 30 & 1; m_c = v >> 29 & 1; m_v = v >> 28 & 1; break;
    case 8: r[13] = v & ~3u; break;
    case 9: psp = v & ~3u; break;
    case 16: primask = v & 1; break;
    case 20: control = v; break;
    default: break; // stack limits, BASEPRI, FAULTMASK: no effect here
    }
}

ArmEmu::Stop ArmEmu::run(int maxInstr) {
    m_stop = false;
    m_reason = Stop::Budget;
    m_error.clear();
    try {
        while (maxInstr-- > 0) {
            m_pc = r[15];
            const uint32_t h = m_bus.read16(m_pc);
            const bool wide = (h >> 11) >= 0x1D;
            const bool isIt = !wide && (h & 0xFF00) == 0xBF00 && (h & 15);
            bool execute = true;
            const bool wasIt = inIt();
            if (wasIt) execute = cond(m_it >> 4);
            r[15] = m_pc + (wide ? 4 : 2);
            if (execute) {
                if (wide) exec32(h << 16 | m_bus.read16(m_pc + 2));
                else exec16(h);
            }
            ++m_count;
            if (wasIt && !isIt) m_it = (m_it & 7) ? uint8_t((m_it & 0xE0) | ((m_it << 1) & 0x1F)) : 0;
            if (m_stop) {
                if (m_reason != Stop::Budget) r[15] = m_pc;
                return m_reason;
            }
        }
    } catch (const BusFault &f) {
        m_error = QStringLiteral("bus fault at address 0x%1 (instruction at 0x%2)")
                      .arg(f.addr, 8, 16, QChar('0')).arg(m_pc, 8, 16, QChar('0'));
        r[15] = m_pc;
        return Stop::Fault;
    }
    return Stop::Budget;
}

void ArmEmu::exec16(uint32_t op) {
    const bool S = !inIt();
    const int rd = op & 7, rn = op >> 3 & 7, rm = op >> 6 & 7;
    const uint32_t pc4 = m_pc + 4;
    switch (op >> 11) {
    case 0: case 1: case 2: { // LSL/LSR/ASR imm
        int n = op >> 6 & 31;
        const int type = op >> 11;
        if (type && !n) n = 32;
        bool c = m_c;
        r[rd] = shift(type, r[rn], n, c);
        if (S) { setNZ(r[rd]); m_c = c; }
        return;
    }
    case 3: {
        const uint32_t b = (op & 0x400) ? uint32_t(rm) : r[rm];
        r[rd] = (op & 0x200) ? add(r[rn], ~b, true, S) : add(r[rn], b, false, S);
        return;
    }
    case 4: r[op >> 8 & 7] = op & 0xFF; if (S) setNZ(op & 0xFF); return;
    case 5: add(r[op >> 8 & 7], ~(op & 0xFF), true, true); return;
    case 6: { uint32_t &x = r[op >> 8 & 7]; x = add(x, op & 0xFF, false, S); return; }
    case 7: { uint32_t &x = r[op >> 8 & 7]; x = add(x, ~(op & 0xFF), true, S); return; }
    case 8: {
        if (!(op & 0x400)) { // data processing register
            const uint32_t b = r[rn];
            uint32_t &d = r[rd];
            bool c = m_c;
            switch (op >> 6 & 15) {
            case 0: d &= b; break;
            case 1: d ^= b; break;
            case 2: d = shift(0, d, int(b & 0xFF), c); break;
            case 3: d = shift(1, d, int(b & 0xFF), c); break;
            case 4: d = shift(2, d, int(b & 0xFF), c); break;
            case 5: d = add(d, b, m_c, S); return;
            case 6: d = add(d, ~b, m_c, S); return;
            case 7: { const int n = b & 0xFF; if (n) { d = ror32(d, n & 31); c = d >> 31; } break; }
            case 8: setNZ(d & b); return;
            case 9: d = add(~b, 0, true, S); return;
            case 10: add(d, ~b, true, true); return;
            case 11: add(d, b, false, true); return;
            case 12: d |= b; break;
            case 13: d *= b; if (S) setNZ(d); return;
            case 14: d &= ~b; break;
            default: d = ~b; break;
            }
            if (S) { setNZ(d); m_c = c; }
            return;
        }
        const int dn = int((op >> 4 & 8) | (op & 7)), m = op >> 3 & 15;
        const uint32_t mv = m == 15 ? pc4 : r[m];
        switch (op >> 8 & 3) {
        case 0: { const uint32_t v = (dn == 15 ? pc4 : r[dn]) + mv; if (dn == 15) branch(v); else r[dn] = v; return; }
        case 1: add(dn == 15 ? pc4 : r[dn], ~mv, true, true); return;
        case 2: if (dn == 15) branch(mv); else r[dn] = mv; return;
        default: if (op & 0x80) r[14] = r[15] | 1; bx(mv); return;
        }
    }
    case 9: r[op >> 8 & 7] = m_bus.read32((pc4 & ~3u) + (op & 0xFF) * 4); return;
    case 10: case 11: {
        const uint32_t a = r[rn] + r[rm];
        switch (op >> 9 & 7) {
        case 0: m_bus.write32(a, r[rd]); return;
        case 1: m_bus.write16(a, uint16_t(r[rd])); return;
        case 2: m_bus.write8(a, uint8_t(r[rd])); return;
        case 3: r[rd] = uint32_t(int32_t(int8_t(m_bus.read8(a)))); return;
        case 4: r[rd] = m_bus.read32(a); return;
        case 5: r[rd] = m_bus.read16(a); return;
        case 6: r[rd] = m_bus.read8(a); return;
        default: r[rd] = uint32_t(int32_t(int16_t(m_bus.read16(a)))); return;
        }
    }
    case 12: m_bus.write32(r[rn] + (op >> 6 & 31) * 4, r[rd]); return;
    case 13: r[rd] = m_bus.read32(r[rn] + (op >> 6 & 31) * 4); return;
    case 14: m_bus.write8(r[rn] + (op >> 6 & 31), uint8_t(r[rd])); return;
    case 15: r[rd] = m_bus.read8(r[rn] + (op >> 6 & 31)); return;
    case 16: m_bus.write16(r[rn] + (op >> 6 & 31) * 2, uint16_t(r[rd])); return;
    case 17: r[rd] = m_bus.read16(r[rn] + (op >> 6 & 31) * 2); return;
    case 18: m_bus.write32(r[13] + (op & 0xFF) * 4, r[op >> 8 & 7]); return;
    case 19: r[op >> 8 & 7] = m_bus.read32(r[13] + (op & 0xFF) * 4); return;
    case 20: r[op >> 8 & 7] = (pc4 & ~3u) + (op & 0xFF) * 4; return;
    case 21: r[op >> 8 & 7] = r[13] + (op & 0xFF) * 4; return;
    case 22: case 23: {
        const int sub = op >> 8 & 15;
        if (sub == 0) { r[13] += (op & 0x80) ? uint32_t(-int(op & 0x7F) * 4) : (op & 0x7F) * 4; return; }
        if ((sub & 5) == 1) { // CBZ / CBNZ
            if ((r[rd] == 0) != bool(op & 0x800)) branch(pc4 + ((op >> 3 & 31) | (op >> 4 & 32)) * 2);
            return;
        }
        if (sub == 2) {
            const uint32_t v = r[rn];
            switch (op >> 6 & 3) {
            case 0: r[rd] = uint32_t(int32_t(int16_t(v))); return;
            case 1: r[rd] = uint32_t(int32_t(int8_t(v))); return;
            case 2: r[rd] = v & 0xFFFF; return;
            default: r[rd] = v & 0xFF; return;
            }
        }
        if (sub == 4 || sub == 5) { // PUSH
            uint32_t list = (op & 0xFF) | (op & 0x100) << 6;
            uint32_t a = r[13] - 4 * uint32_t(__builtin_popcount(list));
            r[13] = a;
            for (int i = 0; i < 15; ++i) if (list >> i & 1) { m_bus.write32(a, r[i]); a += 4; }
            return;
        }
        if (sub == 12 || sub == 13) { // POP
            uint32_t a = r[13], target = 0;
            for (int i = 0; i < 8; ++i) if (op >> i & 1) { r[i] = m_bus.read32(a); a += 4; }
            if (op & 0x100) { target = m_bus.read32(a); a += 4; }
            r[13] = a;
            if (op & 0x100) bx(target);
            return;
        }
        if (sub == 6) { if ((op & 0xE0) == 0x60 && (op & 2)) primask = op >> 4 & 1; return; }
        if (sub == 10) {
            const uint32_t v = r[rn];
            switch (op >> 6 & 3) {
            case 0: r[rd] = bswap(v); return;
            case 1: r[rd] = (v >> 8 & 0x00FF00FF) | (v << 8 & 0xFF00FF00); return;
            case 3: r[rd] = uint32_t(int32_t(int16_t((v >> 8 & 0xFF) | (v << 8 & 0xFF00)))); return;
            default: break;
            }
        }
        if (sub == 14) { m_reason = Stop::Breakpoint; m_stop = true; return; }
        if (sub == 15) { if (op & 15) m_it = uint8_t(op & 0xFF); return; }
        break;
    }
    case 24: case 25: {
        uint32_t &base = r[op >> 8 & 7];
        uint32_t a = base;
        const bool load = op & 0x800;
        for (int i = 0; i < 8; ++i)
            if (op >> i & 1) { if (load) r[i] = m_bus.read32(a); else m_bus.write32(a, r[i]); a += 4; }
        if (!load || !(op >> (op >> 8 & 7) & 1)) base = a;
        return;
    }
    case 26: case 27: {
        const int c = op >> 8 & 15;
        if (c >= 14) break;
        if (cond(c)) branch(pc4 + uint32_t(sx(op & 0xFF, 8) * 2));
        return;
    }
    case 28: branch(pc4 + uint32_t(sx(op & 0x7FF, 11) * 2)); return;
    default: break;
    }
    undefined(op);
}

uint32_t ArmEmu::alu(int op, int rn, uint32_t b, bool carry, bool s, bool &write) {
    const uint32_t a = rn == 15 ? 0 : r[rn];
    write = true;
    uint32_t v;
    switch (op) {
    case 0: v = a & b; break;
    case 1: v = a & ~b; break;
    case 2: v = a | b; break;   // rn 15 -> MOV
    case 3: v = a | ~b; break;  // rn 15 -> MVN
    case 4: v = a ^ b; break;
    case 8: return add(a, b, false, s);
    case 10: return add(a, b, m_c, s);
    case 11: return add(a, ~b, m_c, s);
    case 13: return add(a, ~b, true, s);
    case 14: return add(~a, b, true, s);
    default: write = false; undefined(uint32_t(op)); return 0;
    }
    if (s) { setNZ(v); m_c = carry; }
    return v;
}

void ArmEmu::exec32(uint32_t op) {
    const int rn = op >> 16 & 15, rd = op >> 8 & 15, rt = op >> 12 & 15, rm = op & 15;
    const uint32_t pc4 = m_pc + 4;
    const int op1 = op >> 27 & 3, op2 = op >> 20 & 0x7F;
    if (op1 == 1) {
        if ((op2 & 0x64) == 0) { // LDM / STM
            const bool load = op & (1u << 20), wback = op & (1u << 21), db = (op >> 23 & 3) == 2;
            const uint32_t list = op & 0xFFFF, n = uint32_t(__builtin_popcount(list));
            uint32_t a = db ? r[rn] - 4 * n : r[rn];
            const uint32_t end = db ? a : r[rn] + 4 * n;
            uint32_t target = 0;
            for (int i = 0; i < 16; ++i) {
                if (!(list >> i & 1)) continue;
                if (!load) m_bus.write32(a, r[i]);
                else if (i == 15) target = m_bus.read32(a);
                else if (i != rn || !wback) r[i] = m_bus.read32(a);
                a += 4;
            }
            if (wback) r[rn] = end;
            if (load && (list >> 15)) bx(target);
            return;
        }
        if ((op2 & 0x64) == 4) {
            const bool p = op & (1u << 24), u = op & (1u << 23), w = op & (1u << 21), load = op & (1u << 20);
            if (!p && !w) { // exclusive and table branch
                if ((op & 0x0FF000E0) == 0x08D00000) { // TBB / TBH
                    const uint32_t base = rn == 15 ? pc4 : r[rn];
                    const uint32_t off = (op & 0x10) ? m_bus.read16(base + r[rm] * 2) : m_bus.read8(base + r[rm]);
                    branch(pc4 + off * 2);
                    return;
                }
                if ((op2 & 0x7F) == 0x45) { r[rt] = m_bus.read32(r[rn] + (op & 0xFF) * 4); return; } // LDREX
                if ((op2 & 0x7F) == 0x44) { m_bus.write32(r[rn] + (op & 0xFF) * 4, r[rt]); r[rd] = 0; return; } // STREX
                undefined(op);
                return;
            }
            const uint32_t off = (op & 0xFF) * 4;
            const uint32_t base = rn == 15 ? (pc4 & ~3u) : r[rn];
            const uint32_t moved = u ? base + off : base - off;
            const uint32_t a = p ? moved : base;
            if (load) { const uint32_t x = m_bus.read32(a), y = m_bus.read32(a + 4); r[rt] = x; r[rd] = y; }
            else { m_bus.write32(a, r[rt]); m_bus.write32(a + 4, r[rd]); }
            if (w) r[rn] = moved;
            return;
        }
        if ((op2 & 0x60) == 0x20) { // data processing (shifted register)
            const int f = op >> 21 & 15;
            const bool s = op & (1u << 20);
            const int type = op >> 4 & 3;
            int n = int((op >> 10 & 0x1C) | (op >> 6 & 3));
            bool c = m_c;
            uint32_t b;
            if (type == 3 && n == 0) { b = uint32_t(m_c) << 31 | r[rm] >> 1; c = r[rm] & 1; }
            else { if ((type == 1 || type == 2) && n == 0) n = 32; b = shift(type, r[rm], n, c); }
            bool wr;
            const uint32_t v = alu(f, rn, b, c, s, wr);
            if (wr && !(rd == 15 && s)) r[rd] = v;
            return;
        }
        undefined(op); // coprocessor / FPU
        return;
    }
    if (op1 == 2) {
        if (op & 0x8000) { // branches and miscellaneous control
            const uint32_t s = op >> 26 & 1, j1 = op >> 13 & 1, j2 = op >> 11 & 1;
            if ((op & 0x5000) == 0) {
                if ((op2 & 0x38) != 0x38) { // B<c>.W
                    const uint32_t imm = s << 20 | j2 << 19 | j1 << 18 | bits(op, 21, 16) << 12 | bits(op, 10, 0) << 1;
                    if (cond(op >> 22 & 15)) branch(pc4 + uint32_t(sx(imm, 21)));
                    return;
                }
                if ((op2 & 0x7E) == 0x38) { writeSpecial(op & 0xFF, r[rn]); return; }  // MSR
                if ((op2 & 0x7E) == 0x3E) { r[rd] = readSpecial(op & 0xFF); return; }  // MRS
                if (op2 == 0x3A || op2 == 0x3B) return;                                // hints, barriers
                undefined(op);
                return;
            }
            const uint32_t i1 = !(j1 ^ s), i2 = !(j2 ^ s);
            const uint32_t imm = s << 24 | i1 << 23 | i2 << 22 | bits(op, 25, 16) << 12 | bits(op, 10, 0) << 1;
            if ((op & 0x5000) == 0x1000) { branch(pc4 + uint32_t(sx(imm, 25))); return; }
            if ((op & 0x5000) == 0x5000) { r[14] = r[15] | 1; branch(pc4 + uint32_t(sx(imm, 25))); return; }
            undefined(op);
            return;
        }
        const uint32_t imm12 = (op >> 15 & 0x800) | (op >> 4 & 0x700) | (op & 0xFF);
        if (!(op & (1u << 25))) { // modified immediate
            const bool s = op & (1u << 20);
            bool c = m_c;
            const uint32_t b = expandImm(imm12, c);
            bool wr;
            const uint32_t v = alu(op >> 21 & 15, rn, b, c, s, wr);
            if (wr && !(rd == 15 && s)) r[rd] = v;
            return;
        }
        const int lsb = int((op >> 10 & 0x1C) | (op >> 6 & 3)), w5 = op & 31;
        switch (op >> 20 & 0x1F) {
        case 0: r[rd] = (rn == 15 ? (pc4 & ~3u) : r[rn]) + imm12; return;
        case 10: r[rd] = (rn == 15 ? (pc4 & ~3u) : r[rn]) - imm12; return;
        case 4: r[rd] = uint32_t(rn) << 12 | imm12; return;
        case 12: r[rd] = (r[rd] & 0xFFFF) | (uint32_t(rn) << 12 | imm12) << 16; return;
        case 20: r[rd] = uint32_t(sx(r[rn] >> lsb, w5 + 1)); return;
        case 28: r[rd] = w5 == 31 ? r[rn] >> lsb : (r[rn] >> lsb) & ((2u << w5) - 1); return;
        case 22: { // BFI / BFC
            const int width = w5 - lsb + 1;
            const uint32_t mask = (width >= 32 ? 0xFFFFFFFFu : (1u << width) - 1) << lsb;
            r[rd] = (r[rd] & ~mask) | ((rn == 15 ? 0 : r[rn] << lsb) & mask);
            return;
        }
        default: break;
        }
        undefined(op);
        return;
    }
    // op1 == 3
    if ((op2 & 0x60) == 0) { // load / store single
        const int size = op >> 21 & 3;
        const bool load = op & (1u << 20), sign = op & (1u << 24);
        uint32_t a, wb = 0;
        bool doWb = false;
        if (rn == 15) a = (op & (1u << 23)) ? (pc4 & ~3u) + (op & 0xFFF) : (pc4 & ~3u) - (op & 0xFFF);
        else if (op & (1u << 23)) a = r[rn] + (op & 0xFFF);
        else if (op & 0x800) {
            const uint32_t off = op & 0xFF;
            wb = (op & 0x200) ? r[rn] + off : r[rn] - off;
            a = (op & 0x400) ? wb : r[rn];
            doWb = op & 0x100;
        } else a = r[rn] + (r[rm] << (op >> 4 & 3));
        if (load) {
            uint32_t v = 0;
            if (size == 0) { v = m_bus.read8(a); if (sign) v = uint32_t(int32_t(int8_t(v))); }
            else if (size == 1) { v = m_bus.read16(a); if (sign) v = uint32_t(int32_t(int16_t(v))); }
            else if (size == 2) v = m_bus.read32(a);
            else { undefined(op); return; }
            if (doWb) r[rn] = wb;
            if (rt == 15) { if (size == 2) bx(v); } // otherwise PLD hint
            else r[rt] = v;
        } else {
            if (size == 0) m_bus.write8(a, uint8_t(r[rt]));
            else if (size == 1) m_bus.write16(a, uint16_t(r[rt]));
            else if (size == 2) m_bus.write32(a, r[rt]);
            else { undefined(op); return; }
            if (doWb) r[rn] = wb;
        }
        return;
    }
    if ((op2 & 0x70) == 0x20) { // data processing (register)
        if (!(op & 0x80)) {
            if (!(op & (1u << 23))) { // shifts by register
                bool c = m_c;
                const uint32_t v = shift(op >> 21 & 3, r[rn], int(r[rm] & 0xFF), c);
                if (op & (1u << 20)) { setNZ(v); m_c = c; }
                r[rd] = v;
                return;
            }
        } else if (!(op & (1u << 23))) { // extend (and add)
            const uint32_t v = ror32(r[rm], int(op >> 4 & 3) * 8), a = rn == 15 ? 0 : r[rn];
            switch (op >> 20 & 7) {
            case 0: r[rd] = a + uint32_t(int32_t(int16_t(v))); return;
            case 1: r[rd] = a + (v & 0xFFFF); return;
            case 4: r[rd] = a + uint32_t(int32_t(int8_t(v))); return;
            case 5: r[rd] = a + (v & 0xFF); return;
            default: break;
            }
        } else if ((op2 & 0x7C) == 0x28) {
            const uint32_t v = r[rm];
            switch ((op >> 18 & 12) | (op >> 4 & 3)) {
            case 4: r[rd] = bswap(v); return;
            case 5: r[rd] = (v >> 8 & 0x00FF00FF) | (v << 8 & 0xFF00FF00); return;
            case 6: { uint32_t x = 0; for (int i = 0; i < 32; ++i) x |= (v >> i & 1) << (31 - i); r[rd] = x; return; }
            case 7: r[rd] = uint32_t(int32_t(int16_t((v >> 8 & 0xFF) | (v << 8 & 0xFF00)))); return;
            case 12: r[rd] = v ? uint32_t(__builtin_clz(v)) : 32; return;
            default: break;
            }
        }
        undefined(op);
        return;
    }
    if ((op2 & 0x78) == 0x30) { // multiply
        if ((op >> 20 & 7) == 0) {
            const uint32_t p = r[rn] * r[rm];
            if ((op >> 4 & 15) == 0) { r[rd] = rt == 15 ? p : p + r[rt]; return; }
            if ((op >> 4 & 15) == 1) { r[rd] = r[rt] - p; return; }
        }
        undefined(op);
        return;
    }
    if ((op2 & 0x78) == 0x38) { // long multiply, divide
        const uint32_t a = r[rn], b = r[rm];
        auto set64 = [&](uint64_t v) { r[rt] = uint32_t(v); r[rd] = uint32_t(v >> 32); };
        const uint64_t acc = uint64_t(r[rd]) << 32 | r[rt];
        switch (op >> 20 & 7) {
        case 0: set64(uint64_t(int64_t(int32_t(a)) * int32_t(b))); return;
        case 1: r[rd] = b ? (a == 0x80000000 && b == 0xFFFFFFFF ? a : uint32_t(int32_t(a) / int32_t(b))) : 0; return;
        case 2: set64(uint64_t(a) * b); return;
        case 3: r[rd] = b ? a / b : 0; return;
        case 4: set64(acc + uint64_t(int64_t(int32_t(a)) * int32_t(b))); return;
        case 6: set64(acc + uint64_t(a) * b); return;
        default: break;
        }
    }
    undefined(op);
}

} // namespace ast::stm32
