#pragma once
#include "hw/SwimLink.h"
#include <QElapsedTimer>
#include <QObject>
#include <atomic>
#include <functional>

namespace ast {

/// Runs one hardware operation at a time on a worker thread, forwarding log and
/// progress to the UI thread. `done` is invoked on the UI thread.
class JobRunner : public QObject {
    Q_OBJECT
public:
    using Work = std::function<void(OpContext &)>;
    using Done = std::function<void(bool ok)>;

    explicit JobRunner(QObject *parent = nullptr);
    bool busy() const { return m_busy; }
    void start(const QString &title, Work work, Done done = {});
    void cancel() { m_cancel = true; }
    /// The last job stopped because the device is read-out protected (the UI asks the user
    /// whether to unlock, so this is reported as a warning rather than an error).
    bool stoppedByProtection() const { return m_stoppedByProtection; }

signals:
    void started(const QString &title);
    void logMessage(int level, const QString &msg);
    void progress(qint64 done, qint64 total, const QString &stage);
    void finished(bool ok, const QString &title, const QString &error, qint64 elapsedMs);

private:
    friend class JobContext;
    bool m_busy = false;
    bool m_stoppedByProtection = false;
    std::atomic_bool m_cancel{false};
};

} // namespace ast
