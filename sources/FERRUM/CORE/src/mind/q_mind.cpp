/*
 * Q_MIND -- Implementation.
 *
 * Marshals BicameralPair's worker-thread callbacks onto the Qt event
 * loop via queued Qt connections. The UI widget only ever sees signals
 * on the GUI thread.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#include "armistice/mind/q_mind.h"

#include <QMetaObject>

#include <atomic>
#include <exception>
#include <mutex>
#include <utility>

namespace armistice::mind {

struct QMind::LoadState {
    std::shared_ptr<std::atomic<bool>> cancelled =
        std::make_shared<std::atomic<bool>>(false);
    std::mutex mu;
    std::unique_ptr<BicameralPair> pair;
    QString description;
    QString error;
};

QMind::QMind(QObject* parent) : QObject(parent) {}

QMind::~QMind() {
    // Model loading is owned by an unparented, self-cleaning QThread. Do not
    // join it on the GUI thread: the llama progress callback observes this
    // flag and aborts the synchronous load cooperatively.
    if (m_loadState) {
        m_loadState->cancelled->store(true, std::memory_order_relaxed);
    }

    // A live turn has its own worker. Wake both Minds before their normal
    // destructor join so close does not wait for the full generation cap.
    if (m_pair) m_pair->cancel();
}

void QMind::loadAsync(const BicameralConfig& cfg) {
    // Two concurrent bicameral loads would multiply model/KV memory. Keep
    // the existing one alive and reject the duplicate without blocking UI.
    if (m_loadState) {
        emit modelFailed(QStringLiteral("model load already in progress"));
        return;
    }

    m_ready = false;

    auto state = std::make_shared<LoadState>();
    m_loadState = state;

    BicameralConfig loadCfg = cfg;
    loadCfg.loadCancel = state->cancelled;

    // The worker never captures QMind. LoadState retains ownership of a
    // completed pair until the GUI adopts it; if QMind dies first, normal
    // shared_ptr destruction frees the pair instead of leaking a raw handoff.
    QThread* loader = QThread::create(
        [state, loadCfg = std::move(loadCfg)]() mutable {
            try {
                auto pair = std::make_unique<BicameralPair>(loadCfg);
                if (state->cancelled->load(std::memory_order_relaxed)) return;

                QString error;
                QString description;
                if (!pair->ready()) {
                    error = QString::fromStdString(pair->lastError());
                } else {
                    description = QString::fromStdString(pair->describe());
                }

                std::lock_guard<std::mutex> lock(state->mu);
                if (state->cancelled->load(std::memory_order_relaxed)) return;
                if (error.isEmpty()) {
                    state->pair = std::move(pair);
                    state->description = std::move(description);
                } else {
                    state->error = std::move(error);
                }
            } catch (const std::exception& ex) {
                std::lock_guard<std::mutex> lock(state->mu);
                if (!state->cancelled->load(std::memory_order_relaxed)) {
                    state->error = QStringLiteral("model load exception: %1")
                        .arg(QString::fromUtf8(ex.what()));
                }
            } catch (...) {
                std::lock_guard<std::mutex> lock(state->mu);
                if (!state->cancelled->load(std::memory_order_relaxed)) {
                    state->error = QStringLiteral("unknown model load exception");
                }
            }
        });

    m_loader = loader;

    connect(loader, &QThread::finished, this, [this, state]() {
        if (m_loadState != state) return;

        m_loader.clear();
        m_loadState.reset();
        if (state->cancelled->load(std::memory_order_relaxed)) return;

        std::unique_ptr<BicameralPair> pair;
        QString description;
        QString error;
        {
            std::lock_guard<std::mutex> lock(state->mu);
            pair = std::move(state->pair);
            description = std::move(state->description);
            error = std::move(state->error);
        }

        if (!pair) {
            if (error.isEmpty()) error = QStringLiteral("model load failed");
            emit modelFailed(error);
            return;
        }

        if (m_pair) m_pair->cancel();
        m_pair = std::move(pair);
        m_ready = true;
        emit modelReady(description);
    }, Qt::QueuedConnection);

    // QMind is intentionally not the thread's parent: deleting a running
    // QThread can block. The thread owns its eventual cleanup independently.
    connect(loader, &QThread::finished, loader, &QObject::deleteLater);
    loader->start();
}

bool QMind::ready() const { return m_ready && m_pair && m_pair->ready(); }

void QMind::turn(TurnMode mode, const GameContext& ctx, const QString& playerInput) {
    if (!ready()) return;
    if (m_pair->busy()) return; // silent drop; caller should guard the UI

    int voiceMask = (mode == TurnMode::DaemonOnly) ? 0b10
                  : (mode == TurnMode::NarratorOnly) ? 0b01
                  : 0b11;
    emit turnStarted(voiceMask);

    std::string inp = playerInput.toStdString();

    auto onToken = [this](Voice v, std::string_view piece) {
        QString s = QString::fromUtf8(piece.data(), (int)piece.size());
        QMetaObject::invokeMethod(this, [this, v, s]() {
            if (v == Voice::Narrator) emit narratorToken(s);
            else                      emit daemonToken(s);
        }, Qt::QueuedConnection);
    };

    auto onDone = [this](const TurnStats& s) {
        int promptTok    = s.narrator.promptTokens + s.daemon.promptTokens;
        int generatedTok = s.narrator.generatedTokens + s.daemon.generatedTokens;
        double ms        = s.totalMillis;
        QMetaObject::invokeMethod(this, [this, promptTok, generatedTok, ms]() {
            emit turnFinished(promptTok, generatedTok, ms);
        }, Qt::QueuedConnection);
    };

    m_pair->turn(mode, ctx, inp, onToken, onDone);
}

void QMind::cancelTurn() { if (m_pair) m_pair->cancel(); }
void QMind::resetRun()   { if (m_pair) m_pair->resetContexts(); }

void QMind::setNarratorSystem(const QString& prompt) {
    if (!m_pair) return;
    if (prompt.isEmpty()) {
        m_pair->setNarratorSystem(defaultNarratorSystem());
    } else {
        m_pair->setNarratorSystem(prompt.toStdString());
    }
}

void QMind::setDaemonSystem(const QString& prompt) {
    if (!m_pair) return;
    /* BicameralPair owns the distinction: empty restores auto-tradition
       defaults; non-empty pins the caller's doctrine across encounters. */
    m_pair->setDaemonSystem(prompt.toStdString());
}

} // namespace armistice::mind
