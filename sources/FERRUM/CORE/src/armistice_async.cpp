/*
 * ARMISTICE ASYNC -- Implementation
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_async.h"
#include <memory>

namespace Armistice {

// ── Worker ─────────────────────────────────────────────────────────────

Worker::Worker(Task task, QObject* parent)
    : QObject(parent), m_task(std::move(task))
{
}

Worker* Worker::create(Task task, QObject* parent)
{
    // Build both halves inside unique_ptrs so a throw anywhere between
    // allocation and signal-wiring cleanly unwinds both objects. Once
    // the finished -> deleteLater chain is connected, Qt's signal system
    // owns teardown and we release the raw pointers.
    auto worker = std::unique_ptr<Worker>(new Worker(std::move(task), nullptr));
    // Do NOT parent the QThread to `parent`. If a caller passed a parent (e.g.
    // `this` from a widget) and that parent were destroyed while the task is
    // still running, Qt would destroy this child QThread mid-run -> qFatal
    // "QThread: Destroyed while thread is still running" -> process ABORT
    // (QA-swarm: systemic teardown footgun inherited fleet-wide). The
    // finished -> deleteLater chain below owns teardown regardless; the thread
    // self-cleans when the task completes. `parent` is accepted for source
    // compatibility but intentionally not used as the thread's QObject parent.
    (void)parent;
    auto thread = std::unique_ptr<QThread>(new QThread(nullptr));

    worker->m_thread = thread.get();
    worker->moveToThread(thread.get());

    QObject::connect(thread.get(), &QThread::started,   worker.get(), &Worker::execute);
    QObject::connect(worker.get(), &Worker::finished,   thread.get(), &QThread::quit);
    QObject::connect(thread.get(), &QThread::finished,  worker.get(), &QObject::deleteLater);
    QObject::connect(thread.get(), &QThread::finished,  thread.get(), &QObject::deleteLater);

    // Signal chain is live -- hand ownership to Qt.
    Worker* raw = worker.release();
    thread.release();
    return raw;
}

void Worker::start()
{
    if (m_thread) m_thread->start();
}

void Worker::execute()
{
    try {
        if (m_task && !m_canceled)
            m_task();
    } catch (const std::exception& e) {
        emit error(QString::fromUtf8(e.what()));
    }
    emit finished();
}

// ── Debouncer ──────────────────────────────────────────────────────────

Debouncer::Debouncer(int intervalMs, QObject* parent) : QObject(parent)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(intervalMs);
    connect(&m_timer, &QTimer::timeout, this, &Debouncer::triggered);
}

void Debouncer::trigger()
{
    m_timer.start();
}

}  // namespace Armistice
