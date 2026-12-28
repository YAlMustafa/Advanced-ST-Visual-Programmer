#pragma once
// Small Thumb-2 (Armv6-M / Armv7-M integer) interpreter. The STM32 simulator uses it to run the same
// flash loader binaries a real chip runs, so the programming algorithms can be tested without hardware.
#include <QString>
#include <cstdint>

namespace ast::stm32 {

class ArmBus {
public:
    virtual ~ArmBus() = default;
    virtual uint8_t read8(uint32_t a) = 0;
    virtual uint16_t read16(uint32_t a) = 0;
    virtual uint32_t read32(uint32_t a) = 0;
    virtual void write8(uint32_t a, uint8_t v) = 0;
    virtual void write16(uint32_t a, uint16_t v) = 0;
    virtual void write32(uint32_t a, uint32_t v) = 0;
};

/// Thrown by a bus for accesses to unmapped or protected addresses.
struct BusFault { uint32_t addr = 0; };

class ArmEmu {
public:
    enum class Stop { Budget, Breakpoint, Fault, Undefined };
    explicit ArmEmu(ArmBus &bus) : m_bus(bus) { reset(0, 0); }

    void reset(uint32_t sp, uint32_t pc);
    /// Executes up to maxInstr instructions.
    Stop run(int maxInstr);

    uint32_t r[16] = {};      // r15 = address of the next instruction
    uint32_t primask = 0, control = 0, psp = 0;
    uint32_t xpsr() const;
    void setXpsr(uint32_t v);
    QString error() const { return m_error; }
    quint64 executed() const { return m_count; }

private:
    void exec16(uint32_t op);
    void exec32(uint32_t op);
    bool cond(int c) const;
    void setNZ(uint32_t v) { m_n = v >> 31; m_z = v == 0; }
    uint32_t add(uint32_t a, uint32_t b, bool carry, bool flags);
    uint32_t shift(int type, uint32_t v, int amount, bool &carry) const;
    uint32_t expandImm(uint32_t imm12, bool &carry) const;
    void branch(uint32_t target);
    void bx(uint32_t target);
    void undefined(uint32_t op);
    uint32_t alu(int op, int rn, uint32_t b, bool carry, bool s, bool &write);
    uint32_t readSpecial(int sysm) const;
    void writeSpecial(int sysm, uint32_t v);
    bool inIt() const { return m_it & 15; }

    ArmBus &m_bus;
    bool m_n = false, m_z = false, m_c = false, m_v = false;
    uint8_t m_it = 0;
    uint32_t m_pc = 0;        // address of the instruction being executed
    bool m_stop = false;
    Stop m_reason = Stop::Budget;
    QString m_error;
    quint64 m_count = 0;
};

} // namespace ast::stm32
