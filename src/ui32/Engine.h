#pragma once
// Runs all STM32 hardware access on its own thread. The user interface only posts jobs and gets
// results; progress, log and sector states are collected and delivered about 30 times per second, so
// a fast or a stuck connection can never block or flood the window.
#include "stm32/Connections.h"
#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <atomic>

class QThread;

namespace ast {

class Engine : public QObject {
    Q_OBJECT
public:
    enum class State { Disconnected, Connecting, Connected };
    using Work = std::function<void(stm32::Target &, OpContext &)>;
    using Done = std::function<void(bool ok)>;

    explicit Engine(QObject *parent = nullptr);
    ~Engine() override;

    void setConnection(const stm32::ConnectionInfo &c, const stm32::ConnectSettings &s) { m_conn = c; m_settings = s; }
    const stm32::ConnectionInfo &connection() const { return m_conn; }
    void setExternalLoader(const QString &path) { m_externalLoader = path; }

    State state() const { return m_state; }
    bool isConnected() const { return m_state == State::Connected; }
    bool busy() const { return m_busy; }
    bool canDebug() const { return isConnected() && m_canDebug; }
    const stm32::TargetInfo &info() const { return m_info; }
    const QVector<stm32::Region> &regions() const { return m_regions; }
    const stm32::Region *regionAt(uint32_t a) const;

    void connectTarget(Done done = {});
    void disconnectTarget(bool run = true, Done done = {});
    /// Connects first when necessary. Returns false when another job is running.
    bool run(const QString &title, Work work, Done done = {});
    /// For work that needs the core for a moment: firmware that was running before is started again,
    /// also when the work fails. A core that the user halted stays halted.
    static Work keepRunning(Work work);
    /// Short background access while connected: no progress, no log. Skipped when busy or one is pending.
    bool peek(Work work, Done done = {});
    /// Tries to connect without any message (production mode waits for the next board like this).
    bool tryConnect(Done done);
    void cancel() { m_cancel = true; }
    QString lastError() const { return m_lastError; }
    bool stoppedByProtection() const { return m_protected; }
    /// Ends everything; waits at most `ms`.
    bool shutdown(int ms);

signals:
    void started(const QString &title);
    void logMessage(int level, const QString &msg);
    /// bytesPerSec and secondsLeft are negative when unknown.
    void progress(qint64 done, qint64 total, const QString &stage, double bytesPerSec, double secondsLeft);
    void finished(bool ok, const QString &title, const QString &error, qint64 ms);
    void stateChanged();
    void infoChanged();
    void connectionLost();
    void sectorState(quint32 addr, quint32 size, int state);

private:
    friend class EngineContext;
    struct Job { QString title; Work work; Done done; bool quiet = false, connect = true, disconnect = false; };
    struct SectorEvent { uint32_t addr, size; stm32::SectorState state; };
    void post(Job job);
    void pump();
    void setState(State s);
    // worker thread
    void execute(const Job &job);
    void openTarget(OpContext &ctx);
    void idleCheck();
    void publishTarget();
    void dropTarget();

    QThread *m_thread;
    QObject *m_worker;                 // lives in the worker thread
    std::unique_ptr<stm32::Target> m_target; // only used in the worker thread
    QTimer *m_idle = nullptr;
    int m_misses = 0;

    stm32::ConnectionInfo m_conn;
    stm32::ConnectSettings m_settings;
    QString m_externalLoader;
    State m_state = State::Disconnected;
    stm32::TargetInfo m_info;
    QVector<stm32::Region> m_regions;
    bool m_canDebug = false, m_busy = false, m_peeking = false, m_protected = false;
    QString m_lastError;
    std::atomic_bool m_cancel{false};

    QTimer m_pump;
    QMutex m_mutex;                    // protects the following
    QVector<QPair<int, QString>> m_logs;
    QVector<SectorEvent> m_sectors;
    qint64 m_done = 0, m_total = 0;
    QString m_stage;
    bool m_progressNew = false;
    // speed
    QElapsedTimer m_stageTimer;
    QString m_shownStage;
    qint64 m_stageStart = 0;
};

} // namespace ast
