#include "JobRunner.h"
#include <QThread>
#include <QTimer>

namespace ast {

class JobContext : public OpContext {
public:
    explicit JobContext(JobRunner *r) : m_runner(r) { m_throttle.start(); }
    void log(LogLevel level, const QString &msg) override { emit m_runner->logMessage(int(level), msg); }
    void progress(qint64 done, qint64 total, const QString &stage) override {
        // throttle to ~40 updates per second, but always deliver completion and stage changes
        if (done < total && stage == m_lastStage && m_throttle.elapsed() < 25) return;
        m_throttle.restart();
        m_lastStage = stage;
        emit m_runner->progress(done, total, stage);
    }
    bool cancelled() const override { return m_runner->m_cancel; }

private:
    JobRunner *m_runner;
    QElapsedTimer m_throttle;
    QString m_lastStage;
};

JobRunner::JobRunner(QObject *parent) : QObject(parent) {}

void JobRunner::start(const QString &title, Work work, Done done) {
    if (m_busy) return;
    m_busy = true;
    m_cancel = false;
    emit started(title);
    auto ok = std::make_shared<bool>(false);
    auto err = std::make_shared<QString>();
    auto prot = std::make_shared<bool>(false);
    auto timer = std::make_shared<QElapsedTimer>();
    timer->start();
    QThread *t = QThread::create([this, work, ok, err, prot] {
        JobContext ctx(this);
        try {
            work(ctx);
            *ok = true;
        } catch (const Cancelled &) {
            *err = QStringLiteral("Cancelled by user");
        } catch (const ProtectedError &e) {
            *err = e.message();
            *prot = true;
        } catch (const LinkError &e) {
            *err = e.message();
        } catch (const std::exception &e) {
            *err = QString::fromUtf8(e.what());
        }
    });
    connect(t, &QThread::finished, this, [=] {
        m_busy = false;
        m_stoppedByProtection = *prot;
        if (done) done(*ok);
        emit finished(*ok, title, *err, timer->elapsed());
        t->deleteLater();
    });
    t->start();
}

} // namespace ast
