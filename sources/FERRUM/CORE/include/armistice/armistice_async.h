/*
 * ARMISTICE ASYNC -- Worker utilities + thread pool
 * RAII thread lifecycle management for background tasks.
 *
 * Usage:
 *   auto worker = Armistice::Worker::create([](){ heavyComputation(); });
 *   connect(worker, &Worker::finished, this, &MyApp::onDone);
 *   worker->start();
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_ASYNC_H
#define ARMISTICE_ASYNC_H

#include <QObject>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <functional>

namespace Armistice {

// ── Worker (single background task with RAII thread lifecycle) ──────────

class Worker : public QObject {
    Q_OBJECT
public:
    using Task = std::function<void()>;

    // Factory: creates worker + thread, ready to start()
    static Worker* create(Task task, QObject* parent = nullptr);

    void start();
    /* Cross-thread by design: cancel() fires from the UI thread while
       execute() polls from the worker thread -- hence atomic, not bool. */
    void cancel() { m_canceled.store(true, std::memory_order_relaxed); }
    bool isCanceled() const { return m_canceled.load(std::memory_order_relaxed); }

signals:
    void finished();
    void error(const QString& msg);

private slots:
    void execute();

private:
    explicit Worker(Task task, QObject* parent = nullptr);

    Task     m_task;
    QThread* m_thread = nullptr;
    std::atomic<bool> m_canceled{false};
};

// ── Debouncer (coalesce rapid signals into one delayed call) ───────────

class Debouncer : public QObject {
    Q_OBJECT
public:
    explicit Debouncer(int intervalMs, QObject* parent = nullptr);
    void trigger();

signals:
    void triggered();

private:
    QTimer m_timer;
};

}  // namespace Armistice

#endif
