#pragma once
// Abstraction of a SWIM debug link to an STM8 target: anything that can read and
// write the STM8 address space while the core is stalled (real ST-LINK or simulator).
#include <QString>
#include <cstdint>
#include <stdexcept>

namespace ast {

class LinkError : public std::runtime_error {
public:
    explicit LinkError(const QString &m) : std::runtime_error(m.toStdString()) {}
    QString message() const { return QString::fromStdString(what()); }
};

/// The operation needs an unprotected device but read-out protection is active.
class ProtectedError : public LinkError {
public:
    using LinkError::LinkError;
};

class Cancelled : public std::runtime_error {
public:
    Cancelled() : std::runtime_error("Operation cancelled") {}
};

enum class LogLevel { Debug, Info, Success, Warning, Error };

/// Callback sink for long running operations (implemented by the job runner).
class OpContext {
public:
    virtual ~OpContext() = default;
    virtual void log(LogLevel level, const QString &msg) = 0;
    virtual void progress(qint64 done, qint64 total, const QString &stage) = 0;
    virtual bool cancelled() const = 0;
    void checkCancel() const { if (cancelled()) throw Cancelled(); }
};

/// Null context, handy for tests.
class SilentContext : public OpContext {
public:
    void log(LogLevel, const QString &) override {}
    void progress(qint64, qint64, const QString &) override {}
    bool cancelled() const override { return false; }
};

struct ProbeStatus {
    QString name;        // "ST-LINK/V2"
    QString firmware;    // "V2J37S7"
    double targetVolts = -1;
};

class SwimLink {
public:
    virtual ~SwimLink() = default;
    /// Activate SWIM on the target (connect under reset) and stall the CPU.
    virtual void connect(bool highSpeed, OpContext &ctx) = 0;
    /// Leave SWIM; optionally pulse NRST so the new firmware starts.
    virtual void disconnect(bool runTarget) = 0;
    virtual void readMem(uint32_t addr, uint8_t *buf, int len) = 0;
    virtual void writeMem(uint32_t addr, const uint8_t *buf, int len) = 0;
    virtual ProbeStatus status() = 0;
    /// Quick, non-disruptive check whether a target answers on SWIM (used by auto mode to
    /// notice a chip being connected or removed). Must not reset or halt the target and
    /// must leave the link closed. The default falls back to a full connect.
    virtual bool detectTarget() {
        SilentContext ctx;
        try {
            connect(false, ctx);
            disconnect(false);
            return true;
        } catch (...) {
            try { disconnect(false); } catch (...) {}
            return false;
        }
    }
    /// Why the last detectTarget() said "no chip" (diagnostics).
    QString lastDetectError() const { return m_detectError; }
    /// Largest transfer the link handles in one go.
    virtual int maxChunk() const { return 1024; }

protected:
    QString m_detectError;
};

} // namespace ast
