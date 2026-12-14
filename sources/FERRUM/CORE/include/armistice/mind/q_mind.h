/*
 * Q_MIND -- Qt bridge over BicameralPair.
 *
 * Owns a BicameralPair and marshals its worker-thread token callbacks
 * onto the Qt GUI thread as signals. Loading is async -- emit modelReady()
 * (or modelFailed) when the GGUF is loaded, so the UI stays responsive.
 *
 * Keep this file GUI-framework-agnostic in spirit -- it only uses QObject,
 * signals, and QString. No widgets.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#pragma once

#include "armistice/mind/bicameral.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QThread>
#include <memory>

namespace armistice::mind {

class QMind : public QObject {
    Q_OBJECT
public:
    explicit QMind(QObject* parent = nullptr);
    ~QMind() override;

    /** Kick off async model load. modelReady or modelFailed fires when done. */
    void loadAsync(const BicameralConfig& cfg);

    bool ready() const;

    /** Issue a turn. Does nothing if not ready or already busy. */
    void turn(TurnMode mode, const GameContext& ctx, const QString& playerInput);

    /** Cooperative cancel of any in-flight turn. */
    void cancelTurn();

    /** Start a fresh run -- drops both KV caches. */
    void resetRun();

    /** Override system prompts. Empty string restores defaults. */
    void setNarratorSystem(const QString& prompt);
    void setDaemonSystem(const QString& prompt);

signals:
    /** Load lifecycle */
    void modelReady(const QString& description);
    void modelFailed(const QString& reason);

    /** Streaming token events. Voice indicates which hemisphere. */
    void narratorToken(const QString& piece);
    void daemonToken(const QString& piece);

    /** Turn lifecycle */
    void turnStarted(int voiceMask); // bit 0=narrator, bit 1=daemon
    void turnFinished(int promptTokens, int generatedTokens, double millis);

private:
    struct LoadState;

    std::unique_ptr<BicameralPair> m_pair;
    std::shared_ptr<LoadState>     m_loadState;
    QPointer<QThread>              m_loader;
    bool                           m_ready = false;
};

} // namespace armistice::mind
