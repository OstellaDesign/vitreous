/*
 * BICAMERAL -- Implementation.
 *
 * Two Minds, same weights, different voices. Runs hemispheres
 * sequentially on CPU (parallel would thrash cache). The caller's
 * token callback fires from a worker thread tagged with Voice.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#include "armistice/mind/bicameral.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace armistice::mind {

namespace {

SamplingParams narratorDefault() {
    SamplingParams p;
    p.temp      = 0.7f;
    p.topP      = 0.9f;
    p.topK      = 40;
    p.minP      = 0.05f;
    p.repeatPen = 1.1f;
    p.repeatLast= 64;
    p.stopStrings = { "[PHASE_STATE]", "\n[PLAYER]" };
    return p;
}

SamplingParams daemonDefault() {
    SamplingParams p;
    p.temp      = 1.1f;
    p.topP      = 0.95f;
    p.topK      = 80;
    p.minP      = 0.02f;
    p.repeatPen = 1.05f;
    p.repeatLast= 32;
    p.stopStrings = { "[PHASE_STATE]", "\n[PLAYER]" };
    return p;
}

double millis_since(std::chrono::steady_clock::time_point t0) {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now() - t0).count();
}

} // namespace

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------

struct BicameralPair::Impl {
    BicameralConfig cfg;
    std::unique_ptr<Mind> narrator;
    std::unique_ptr<Mind> daemon;
    std::string error;

    std::string narratorSystem;
    std::string daemonSystem;
    bool daemonSystemExplicit = false;

    std::atomic<bool> running{false};
    std::atomic<bool> cancel{false};
    std::thread worker;

    static MindConfig mindConfigFor(const BicameralConfig& c, uint32_t seedShift) {
        MindConfig m;
        m.ggufPath  = c.ggufPath;
        m.ctxSize   = c.ctxSize;
        m.gpuLayers = c.gpuLayers;
        m.threads   = c.threads;
        m.verbose   = c.verbose;
        m.seed      = 0xA5000000u ^ seedShift;
        m.loadCancel = c.loadCancel;
        return m;
    }

    ~Impl() {
        if (worker.joinable()) {
            cancel.store(true);
            worker.join();
        }
    }
};

// ---------------------------------------------------------------------------
// Ctor / dtor
// ---------------------------------------------------------------------------

BicameralPair::BicameralPair(const BicameralConfig& cfg)
    : p(std::make_unique<Impl>())
{
    p->cfg = cfg;
    if (p->cfg.narratorSampling.maxTokens <= 0)
        p->cfg.narratorSampling = narratorDefault();
    if (p->cfg.daemonSampling.maxTokens <= 0)
        p->cfg.daemonSampling = daemonDefault();
    p->cfg.narratorSampling.maxTokens = cfg.narratorMaxTokens;
    p->cfg.daemonSampling.maxTokens   = cfg.daemonMaxTokens;

    p->narrator = std::make_unique<Mind>(Impl::mindConfigFor(p->cfg, 0x5C0DE1E5));
    if (!p->narrator->loaded()) {
        p->error = "narrator load failed: " + p->narrator->lastError();
        return;
    }
    if (p->cfg.loadCancel
        && p->cfg.loadCancel->load(std::memory_order_relaxed)) {
        p->error = "model load cancelled";
        return;
    }
    p->daemon = std::make_unique<Mind>(Impl::mindConfigFor(p->cfg, 0xDAEDE171));
    if (!p->daemon->loaded()) {
        p->error = "daemon load failed: " + p->daemon->lastError();
        return;
    }

    resetToDefaults();
}

BicameralPair::~BicameralPair() = default;

bool BicameralPair::ready() const {
    return p && p->narrator && p->daemon
        && p->narrator->loaded() && p->daemon->loaded();
}

const std::string& BicameralPair::lastError() const { return p->error; }

std::string BicameralPair::describe() const {
    if (!ready()) return "<not loaded>";
    std::string out = "NARRATOR: ";
    out += p->narrator->describe();
    out += "\nDAEMON:   ";
    out += p->daemon->describe();
    return out;
}

// ---------------------------------------------------------------------------
// System prompts
// ---------------------------------------------------------------------------

void BicameralPair::setNarratorSystem(std::string_view prompt) {
    wait();
    p->narratorSystem.assign(prompt);
    if (p->narrator) p->narrator->setSystem(p->narratorSystem);
}

void BicameralPair::setDaemonSystem(std::string_view prompt) {
    wait();
    /* Empty means "return ownership to the orchestrator". Non-empty means
       the caller supplied doctrine that encounter flavor must not replace. */
    p->daemonSystemExplicit = !prompt.empty();
    p->daemonSystem = p->daemonSystemExplicit
                    ? std::string(prompt)
                    : defaultDaemonSystem("");
    if (p->daemon) p->daemon->setSystem(p->daemonSystem);
}

void BicameralPair::resetToDefaults() {
    setNarratorSystem(defaultNarratorSystem());
    setDaemonSystem({});  // also restores automatic tradition swapping
}

bool BicameralPair::busy() const { return p && p->running.load(); }

void BicameralPair::cancel() {
    if (!p) return;
    p->cancel.store(true);
    if (p->narrator) p->narrator->cancel();
    if (p->daemon)   p->daemon->cancel();
}

void BicameralPair::wait() {
    if (!p) return;
    if (p->worker.joinable()) p->worker.join();
}

void BicameralPair::resetContexts() {
    if (!p) return;
    wait();
    if (p->narrator) p->narrator->resetContext();
    if (p->daemon)   p->daemon->resetContext();
}

// ---------------------------------------------------------------------------
// Turn
// ---------------------------------------------------------------------------

void BicameralPair::turn(TurnMode mode,
                         const GameContext& ctx,
                         std::string_view playerInput,
                         VoiceTokenCallback onToken,
                         TurnDoneCallback onDone)
{
    if (!ready()) {
        if (onDone) onDone({});
        return;
    }
    wait();

    std::string header = buildStateHeader(ctx);
    std::string userTurn = header;
    userTurn += "[PLAYER] ";
    userTurn.append(playerInput);

    p->cancel.store(false);
    p->running.store(true);

    /* Default Daemons follow encounter tradition. An explicitly supplied
       system prompt is app doctrine (for example PRIMAL's tether contract)
       and remains pinned until setDaemonSystem("") or resetToDefaults(). */
    if (!p->daemonSystemExplicit) {
        std::string want = defaultDaemonSystem(ctx.encounterTradition);
        if (want != p->daemonSystem) {
            p->daemonSystem = want;
            p->daemon->setSystem(p->daemonSystem);
        }
    }

    p->worker = std::thread([this,
                             mode,
                             userTurn = std::move(userTurn),
                             onToken  = std::move(onToken),
                             onDone   = std::move(onDone)]() {
        auto t0 = std::chrono::steady_clock::now();
        TurnStats stats;

        auto runNarrator = [&](std::function<void()> onFinish) {
            auto nSp = p->cfg.narratorSampling;
            nSp.maxTokens = p->cfg.narratorMaxTokens;
            p->narrator->generate(userTurn,
                [onToken](std::string_view piece) {
                    if (onToken) onToken(Voice::Narrator, piece);
                },
                [&stats, onFinish = std::move(onFinish)](const GenerationStats& s) {
                    stats.narrator = s;
                    if (onFinish) onFinish();
                },
                nSp);
            p->narrator->wait();
        };

        auto runDaemon = [&](std::function<void()> onFinish) {
            auto dSp = p->cfg.daemonSampling;
            dSp.maxTokens = p->cfg.daemonMaxTokens;
            p->daemon->generate(userTurn,
                [onToken](std::string_view piece) {
                    if (onToken) onToken(Voice::Daemon, piece);
                },
                [&stats, onFinish = std::move(onFinish)](const GenerationStats& s) {
                    stats.daemon = s;
                    if (onFinish) onFinish();
                },
                dSp);
            p->daemon->wait();
        };

        switch (mode) {
        case TurnMode::NarratorOnly:
            runNarrator(nullptr);
            break;
        case TurnMode::DaemonOnly:
            runDaemon(nullptr);
            break;
        case TurnMode::Bicameral:
            runNarrator(nullptr);
            if (!p->cancel.load()) runDaemon(nullptr);
            break;
        }

        stats.totalMillis = millis_since(t0);
        p->running.store(false);
        if (onDone) onDone(stats);
    });
}

} // namespace armistice::mind
