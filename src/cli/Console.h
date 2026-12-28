#pragma once
// Console output shared by the STM8 and the STM32 command line.
#include "hw/SwimLink.h" // OpContext, LinkError
#include <csignal>
#include <cstdio>

namespace ast {

/// Set by Ctrl+C when the program handles it: operations then stop at the next safe point.
inline volatile std::sig_atomic_t g_interrupted = 0;

class ConsoleContext : public OpContext {
public:
    explicit ConsoleContext(bool verbose) : m_verbose(verbose) {}
    void log(LogLevel level, const QString &msg) override {
        if (level == LogLevel::Debug && !m_verbose) return;
        static const char *tag[] = {"DBG ", "INFO", " OK ", "WARN", "ERR "};
        endProgress();
        std::printf("[%s] %s\n", tag[int(level)], msg.toLocal8Bit().constData());
        std::fflush(stdout);
    }
    void progress(qint64 done, qint64 total, const QString &stage) override {
        if (total <= 0) return;
        int pct = int(100 * done / total);
        if (pct == m_lastPct && stage == m_stage) return;
        m_lastPct = pct;
        m_stage = stage;
        std::printf("\r       %-28s %3d%%", stage.toLocal8Bit().constData(), pct);
        std::fflush(stdout);
        m_open = true;
        if (done >= total) endProgress();
    }
    bool cancelled() const override { return g_interrupted != 0; }

private:
    void endProgress() {
        if (m_open) { std::printf("\n"); m_open = false; }
    }
    bool m_verbose;
    bool m_open = false;
    int m_lastPct = -1;
    QString m_stage;
};

inline int fail(const QString &m) {
    std::fprintf(stderr, "[ERR ] %s\n", m.toLocal8Bit().constData());
    return 1;
}

} // namespace ast
