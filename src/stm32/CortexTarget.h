#pragma once
// STM32 connected through a debug probe (SWD/JTAG). Programs the flash with ST's RAM loaders and
// gives access to the core (halt, step, registers).
#include "DebugLink.h"
#include "FlashLoader.h"
#include "Target.h"
#include <memory>

namespace ast::stm32 {

enum class ConnectMode { Normal, UnderReset, HotPlug };
enum class ResetMode { Software, Hardware };

struct DebugOptions {
    DebugPort port = DebugPort::Swd;
    int freqKHz = 4000;
    ConnectMode mode = ConnectMode::Normal;
    ResetMode reset = ResetMode::Software;
    int ap = -1;                       // -1 = find the access port of the core
};

struct CoreState {
    bool halted = false, lockup = false, sleeping = false;
    QVector<QPair<QString, uint32_t>> regs; // only when halted
    uint32_t cfsr = 0, hfsr = 0, mmfar = 0, bfar = 0;
    QString fault;                     // explanation of an active fault, empty = none
};

class CortexTarget : public Target {
public:
    CortexTarget(std::unique_ptr<DebugLink> link, DebugOptions opt);
    ~CortexTarget() override;

    void connect(OpContext &ctx) override;
    void disconnect(bool run) override;
    bool alive() override;
    void writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) override;
    void run(OpContext &ctx) override;
    bool canDebug() const override { return true; }

    // core control
    bool isHalted();
    void halt();
    void resume();
    void step();
    void reset(bool haltAfter);
    CoreState coreState();
    void setRegister(const QString &name, uint32_t value);
    static QStringList registerNames();

    /// Adds an external memory with its loader (.stldr); replaces the previous one.
    void setExternalLoader(const QByteArray &elf, OpContext &ctx);
    void clearExternalLoader();

    DebugLink &link() { return *m_link; }

    /// Loader calls for tests: returns R0.
    uint32_t callLoader(const char *fn, const QVector<uint32_t> &args, int timeoutMs, OpContext &ctx);
    void useLoader(bool external, OpContext &ctx);

protected:
    void readRaw(uint32_t addr, uint8_t *buf, int len) override;
    int readChunk() const override { return 4096; }
    void doErase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) override;
    void doEraseChip(OpContext &ctx) override;
    bool canEraseChip() const override;
    void doWrite(const Region &r, uint32_t addr, const QByteArray &data, OpContext &ctx, const std::function<void(qint64)> &done) override;
    std::optional<QVector<Hash>> hashes(const QVector<QPair<uint32_t, uint32_t>> &ranges, OpContext &ctx) override;
    void beforeVerify(OpContext &ctx) override;
    void doWriteOption(uint32_t bank, const QByteArray &data, OpContext &ctx) override;
    void afterOptions(OpContext &ctx) override;
    QString dbInterface() const override { return QStringLiteral("JTAG_SWD"); }

private:
    void attach(OpContext &ctx, ConnectMode mode, int freq);
    void findAp();
    void resetHalt();
    bool waitHalt(int ms);
    int detectId(int *revision, OpContext &ctx);
    void loadLoader(bool external, OpContext &ctx);
    void dropLoader() { m_loaded = 0; }
    void startCall(uint32_t pc, const QVector<uint32_t> &args);
    /// Waits for the end of a call; returns R0. Throws when the code crashed or took too long.
    uint32_t finishCall(int timeoutMs, const char *what, OpContext *ctx);
    uint32_t ramEnd(uint32_t base, uint32_t need);
    int parallelism() const;

    std::unique_ptr<DebugLink> m_link;
    DebugOptions m_opt;
    int m_ap = 0;
    bool m_connected = false;
    bool m_wasReset = false;           // the core is halted right after a reset: loaders can run
    FlashLoader m_internal, m_external;
    int m_loaded = 0;                  // 0 none, 1 internal, 2 external
    uint32_t m_buf[2] = {0, 0};
    uint32_t m_bufSize = 0, m_stack = 0;
    int m_parallel = -1;               // reduced programming width that worked (F2/F4/F7)
    uint32_t m_hashRam = 0;
    bool m_noHash = false;
};

} // namespace ast::stm32
