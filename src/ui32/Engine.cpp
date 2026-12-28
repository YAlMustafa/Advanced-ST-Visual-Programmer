#include "Engine.h"
#include <QFile>
#include <QThread>

namespace ast {

using namespace stm32;

class EngineContext : public OpContext {
public:
    EngineContext(Engine *e, bool quiet) : m_e(e), m_quiet(quiet) {}
    void log(LogLevel level, const QString &msg) override {
        if (m_quiet) return;
        QMutexLocker l(&m_e->m_mutex);
        m_e->m_logs.push_back({int(level), msg});
    }
    void progress(qint64 done, qint64 total, const QString &stage) override {
        if (m_quiet) return;
        QMutexLocker l(&m_e->m_mutex);
        m_e->m_done = done;
        m_e->m_total = total;
        m_e->m_stage = stage;
        m_e->m_progressNew = true;
    }
    bool cancelled() const override { return m_e->m_cancel; }

private:
    Engine *m_e;
    bool m_quiet;
};

Engine::Engine(QObject *parent) : QObject(parent), m_thread(new QThread), m_worker(new QObject) {
    m_worker->moveToThread(m_thread);
    m_thread->setObjectName("stm32-engine");
    m_thread->start();
    QMetaObject::invokeMethod(m_worker, [this] {
        m_idle = new QTimer(m_worker);
        m_idle->setInterval(1000);
        QObject::connect(m_idle, &QTimer::timeout, m_worker, [this] { idleCheck(); });
        m_idle->start();
    });
    m_pump.setInterval(33);
    connect(&m_pump, &QTimer::timeout, this, &Engine::pump);
}

Engine::~Engine() {
    if (shutdown(3000)) { delete m_worker; delete m_thread; }
    // Otherwise the thread hangs inside a driver call: leave it to the end of the process.
    else (void)m_target.release();
}

bool Engine::shutdown(int ms) {
    if (!m_thread->isRunning()) return true;
    m_cancel = true;
    QMetaObject::invokeMethod(m_worker, [this] {
        if (m_idle) m_idle->stop();
        if (m_target) { try { m_target->disconnect(true); } catch (...) {} }
        m_target.reset();
        QThread::currentThread()->quit();
    });
    return m_thread->wait(ms);
}

const Region *Engine::regionAt(uint32_t a) const {
    for (const Region &r : m_regions) if (r.contains(a)) return &r;
    return nullptr;
}

void Engine::setState(State s) {
    if (m_state == s) return;
    m_state = s;
    emit stateChanged();
}

// -------------------------------------------------------------------------------------- user interface side

void Engine::post(Job job) {
    m_cancel = false;
    if (!job.quiet) {
        m_busy = true;
        m_lastError.clear();
        m_protected = false;
        m_shownStage.clear();
        {
            QMutexLocker l(&m_mutex);
            m_logs.clear();
            m_sectors.clear();
            m_progressNew = false;
        }
        emit started(job.title);
        if (job.connect && m_state == State::Disconnected) setState(State::Connecting);
        m_pump.start();
    }
    QMetaObject::invokeMethod(m_worker, [this, job] { execute(job); });
}

void Engine::connectTarget(Done done) {
    if (m_busy) return;
    post({tr("Connect"), {}, std::move(done)});
}

void Engine::disconnectTarget(bool run, Done done) {
    if (m_busy) return;
    Job j{tr("Disconnect"), [run](Target &t, OpContext &) { t.disconnect(run); }, std::move(done)};
    j.connect = false;
    j.disconnect = true;
    post(std::move(j));
}

Engine::Work Engine::keepRunning(Work work) {
    return [work = std::move(work)](stm32::Target &t, OpContext &ctx) {
        auto *c = dynamic_cast<stm32::CortexTarget *>(&t);
        const bool running = c && !c->isHalted();
        const auto restore = [&] { if (running && c->isHalted()) c->reset(false); };
        try {
            work(t, ctx);
        } catch (...) {
            try { restore(); } catch (const LinkError &) {} // the first error is the one to report
            throw;
        }
        restore();
    };
}

bool Engine::run(const QString &title, Work work, Done done) {
    if (m_busy) return false;
    post({title, std::move(work), std::move(done)});
    return true;
}

bool Engine::peek(Work work, Done done) {
    if (m_busy || m_peeking || !isConnected()) return false;
    m_peeking = true;
    Job j{{}, std::move(work), std::move(done), true};
    j.connect = false;
    post(std::move(j));
    return true;
}

bool Engine::tryConnect(Done done) {
    if (m_busy || m_peeking) return false;
    m_peeking = true;
    post({{}, {}, std::move(done), true});
    return true;
}

void Engine::pump() {
    QVector<QPair<int, QString>> logs;
    QVector<SectorEvent> sectors;
    qint64 done, total;
    QString stage;
    bool fresh;
    {
        QMutexLocker l(&m_mutex);
        logs.swap(m_logs);
        sectors.swap(m_sectors);
        done = m_done;
        total = m_total;
        stage = m_stage;
        fresh = m_progressNew;
        m_progressNew = false;
    }
    for (const auto &e : std::as_const(logs)) emit logMessage(e.first, e.second);
    for (const auto &s : std::as_const(sectors)) emit sectorState(s.addr, s.size, int(s.state));
    if (!fresh) return;
    if (stage != m_shownStage || done < m_stageStart) {
        m_shownStage = stage;
        m_stageStart = done;
        m_stageTimer.restart();
    }
    double speed = -1, left = -1;
    const double sec = m_stageTimer.elapsed() / 1000.0;
    if (sec > 0.3 && done > m_stageStart) {
        const double rate = double(done - m_stageStart) / sec;
        left = double(total - done) / rate;
        // Only these stages count bytes one to one.
        if (stage.startsWith("Programming") || stage.startsWith("Reading") || stage.startsWith("Verifying") || stage.startsWith("Writing RAM")) speed = rate;
    }
    emit progress(done, total, stage, speed, left);
}

// ---------------------------------------------------------------------------------------------- worker thread

void Engine::publishTarget() {
    const TargetInfo info = m_target->info();
    const QVector<Region> regions = m_target->regions();
    const bool debug = m_target->canDebug();
    QMetaObject::invokeMethod(this, [this, info, regions, debug] {
        m_info = info;
        m_regions = regions;
        m_canDebug = debug;
        setState(State::Connected);
        emit infoChanged();
    });
}

void Engine::openTarget(OpContext &ctx) {
    if (m_target) return;
    auto t = Connections::open(m_conn, m_settings);
    t->onSector = [this](uint32_t a, uint32_t s, SectorState st) {
        QMutexLocker l(&m_mutex);
        m_sectors.push_back({a, s, st});
    };
    t->connect(ctx);
    if (!m_externalLoader.isEmpty()) {
        if (auto *c = dynamic_cast<CortexTarget *>(t.get())) {
            QFile f(m_externalLoader);
            if (!f.open(QIODevice::ReadOnly)) throw LinkError(tr("Cannot open the external loader: %1").arg(f.errorString()));
            try { c->setExternalLoader(f.readAll(), ctx); }
            catch (const std::exception &e) { ctx.log(LogLevel::Warning, tr("External loader: %1").arg(QString::fromUtf8(e.what()))); }
        } else ctx.log(LogLevel::Warning, tr("External memories need a debug probe connection"));
    }
    m_target = std::move(t);
    m_target->onInfo = [this](const TargetInfo &i) {
        QMetaObject::invokeMethod(this, [this, i] { m_info = i; emit infoChanged(); });
    };
    m_misses = 0;
    publishTarget();
}

void Engine::dropTarget() {
    m_target.reset();
    QMetaObject::invokeMethod(this, [this] { setState(State::Disconnected); });
}

void Engine::execute(const Job &job) {
    QElapsedTimer timer;
    timer.start();
    EngineContext ctx(this, job.quiet);
    bool ok = false, prot = false, lost = false;
    QString err;
    const bool had = m_target != nullptr;
    try {
        if (job.connect) openTarget(ctx);
        if (job.work && m_target) job.work(*m_target, ctx);
        ok = job.work ? m_target != nullptr || job.disconnect : true;
    } catch (const Cancelled &) {
        err = tr("Cancelled");
    } catch (const ProtectedError &e) {
        err = e.message();
        prot = true;
    } catch (const std::exception &e) {
        err = QString::fromUtf8(e.what());
    }
    if (job.disconnect) dropTarget();
    else if (m_target && (!job.quiet || !ok)) {
        // A short glitch is not a lost connection: ask twice.
        bool alive = false;
        for (int i = 0; i < 2 && !alive; ++i) {
            if (i) QThread::msleep(30);
            try { alive = m_target->alive(); } catch (...) {}
        }
        if (!alive) { lost = true; dropTarget(); }
    } else if (!m_target) QMetaObject::invokeMethod(this, [this] { setState(State::Disconnected); });
    m_misses = 0;
    if (m_idle) m_idle->start();
    const qint64 ms = timer.elapsed();
    QMetaObject::invokeMethod(this, [this, job, ok, err, prot, lost, had, ms] {
        if (job.quiet) {
            m_peeking = false;
            if (job.done) job.done(ok);
            if (lost && had) emit connectionLost();
            return;
        }
        pump();
        if (!m_peeking) m_pump.stop();
        m_busy = false;
        m_lastError = err;
        m_protected = prot;
        if (job.done) job.done(ok);
        emit finished(ok, job.title, err, ms);
        if (lost && had) emit connectionLost();
    });
}

void Engine::idleCheck() {
    if (!m_target) return;
    bool ok = false;
    try { ok = m_target->alive(); } catch (...) {}
    if (ok) { m_misses = 0; return; }
    if (++m_misses < 2) return;
    dropTarget();
    QMetaObject::invokeMethod(this, [this] { emit connectionLost(); });
}

} // namespace ast
