/*
 * BICAMERAL -- Two-voice orchestrator for ARMISTICE Mind.
 *
 * Julian Jaynes never imagined this. A single GGUF, two contexts,
 * two system prompts, two sampler profiles. The Narrator (left/Scribe)
 * describes the world in measured ebony tone. The Daemon (right/Oracle)
 * speaks AS the entities you face -- alien, reactive, fragmentary.
 *
 * Same weights, different souls. KV caches are separate so each
 * hemisphere maintains its own memory of the run.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#pragma once

#include "armistice/mind/mind.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace armistice::mind {

enum class Voice {
    Narrator,   // left hemisphere -- the Scribe
    Daemon,     // right hemisphere -- the Oracle
};

enum class TurnMode {
    NarratorOnly,   // ambient rooms, travel, inventory
    DaemonOnly,     // entity speaks unprompted (rare)
    Bicameral,      // combat, revelation, key moments
};

/**
 * Live game state stuffed into each turn's header.
 * All fields optional; empty strings / zeros are skipped.
 */
struct GameContext {
    // Tria Prima coordinates -- describe the attractor of the current room/entity
    double alpha      = 0.0;
    double mu         = 0.0;
    double eps        = 0.0;

    // Player state (0.0 = broken, 1.0 = pristine)
    double sanity     = 1.0;
    double structure  = 1.0;
    double tension    = 0.0;

    std::string biome;           // "THE GREAT CRYSTAL", "FERRITE BLOOD", ...
    std::string room;            // "SERAPH ANTECHAMBER"
    std::string encounter;       // "Ophanim (HP 84%)" or empty
    std::string encounterTradition; // "CELESTIAL_HOST", ...
    std::string lastAction;      // "STRIKE -> 34 dmg" or empty
    std::vector<std::string> absorbedLedger; // creatures consumed this run
    std::string resonance;       // "MYTHIC (3x CELESTIAL_HOST)" or empty
};

struct BicameralConfig {
    std::string ggufPath   = "unslop_nemo"; // short name or absolute path
    int32_t     ctxSize    = 8192;
    int32_t     gpuLayers  = 0;
    int32_t     threads    = -1;
    bool        verbose    = false;

    // Optional cooperative cancellation shared by both model loads.
    std::shared_ptr<std::atomic<bool>> loadCancel;

    // Per-voice sampling overrides -- defaults baked into prompts.cpp
    SamplingParams narratorSampling;
    SamplingParams daemonSampling;

    // Per-voice token cap; short replies keep game tempo
    int32_t narratorMaxTokens = 160;
    int32_t daemonMaxTokens   = 80;
};

struct TurnStats {
    GenerationStats narrator;
    GenerationStats daemon;
    double totalMillis = 0.0;
};

using VoiceTokenCallback = std::function<void(Voice, std::string_view piece)>;
using TurnDoneCallback   = std::function<void(const TurnStats&)>;

class BicameralPair {
public:
    explicit BicameralPair(const BicameralConfig& cfg);
    ~BicameralPair();

    BicameralPair(const BicameralPair&) = delete;
    BicameralPair& operator=(const BicameralPair&) = delete;

    bool ready() const;
    const std::string& lastError() const;

    /** Human-friendly summary of both minds. */
    std::string describe() const;

    /**
     * Override either hemisphere's system prompt. A non-empty Daemon prompt
     * is explicit and remains pinned across encounter-tradition changes.
     * Passing an empty Daemon prompt restores automatic tradition-aware
     * defaults (same weights, new default character per encounter).
     */
    void setNarratorSystem(std::string_view prompt);
    void setDaemonSystem(std::string_view prompt);

    /** Restore default system prompts (for new runs). */
    void resetToDefaults();

    /**
     * Run one turn. The GameContext header is auto-prepended to the
     * player input for both voices. onToken fires from a worker thread --
     * marshal to UI as needed. onDone fires once after both voices finish
     * (or the caller cancels).
     */
    void turn(TurnMode mode,
              const GameContext& ctx,
              std::string_view playerInput,
              VoiceTokenCallback onToken,
              TurnDoneCallback onDone);

    /** Cancel any in-flight turn. Safe from any thread. */
    void cancel();

    /** Block until any in-flight turn finishes. */
    void wait();

    /** True while turn() is running. */
    bool busy() const;

    /** Drop both KV caches. Starts the run fresh. */
    void resetContexts();

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

/* --- Prompt builders (exposed so callers can inspect / override) --- */

/** Default ebony-toned system prompt for the Narrator. */
std::string defaultNarratorSystem();

/**
 * Daemon system prompt. If encounterTradition is non-empty, the prompt
 * is tailored to that tradition (CELESTIAL_HOST, CHTHONIC_BROOD, etc.).
 */
std::string defaultDaemonSystem(std::string_view encounterTradition = "");

/**
 * Build the [PHASE_STATE] header that precedes the player input in every
 * turn. Pure function; no hidden state.
 */
std::string buildStateHeader(const GameContext& ctx);

} // namespace armistice::mind
