/*
 * MIND -- llama.cpp wrapper for ARMISTICE.
 *
 * Loads a GGUF, streams tokens via callback on a worker thread.
 * Pure C++17. No Qt, no llama.h leakage. pimpl keeps the public
 * header clean so any fleet app can link it.
 *
 * Design:
 *   - Mind owns one llama_model + one llama_context + one sampler chain.
 *   - generate() returns immediately; tokens arrive via onToken callback.
 *   - Cancellation is cooperative via cancel() -> atomic flag.
 *   - Role history persists across generate() calls; each complete templated
 *     prompt is decoded into a clean KV arena to avoid duplicate prefixes.
 *
 * For bicameral usage, create two Mind instances pointing at the same GGUF.
 * llama.cpp will mmap the weights once; only KV caches duplicate.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace armistice::mind {

struct RemoteChat;

/* Deterministic model-load fault used by trusted callers to exercise their
 * allocation-failure policy without pressuring a real device.  The default
 * remains completely inert; deciding when a fault may be armed belongs to
 * the caller's own test/isolation boundary. */
enum class ModelLoadFault : uint8_t {
    None = 0,
    AllocationFailure,
};

struct MindConfig {
    std::string ggufPath;          // absolute path or short name; resolveGguf() called
    int32_t     ctxSize    = 8192; // context window in tokens
    int32_t     gpuLayers  = 0;    // 0 = CPU-only, 999 = all on GPU
    int32_t     threads    = -1;   // -1 = auto (physical cores)
    uint32_t    seed       = 0xFFFFFFFFu; // LLAMA_DEFAULT_SEED
    bool        mlock      = false; // pin weights in RAM (requires privilege)
    bool        verbose    = false; // llama.cpp stderr logging
    ModelLoadFault injectedLoadFault = ModelLoadFault::None;

    // Optional cooperative cancellation for model loading. llama.cpp polls
    // this through its progress callback; shared ownership keeps the flag
    // alive for the full synchronous load even when the caller goes away.
    std::shared_ptr<std::atomic<bool>> loadCancel;
    std::shared_ptr<const RemoteChat> remoteChat;
};

struct SamplingParams {
    float   temp      = 0.7f;
    float   topP      = 0.9f;
    int32_t topK      = 40;
    float   minP      = 0.05f;
    float   repeatPen = 1.1f;
    int32_t repeatLast= 64;
    /* Presence + frequency penalties (OpenAI-style). presence applies a
     * flat penalty to any token already in the window; frequency scales
     * by the count of prior occurrences. Together they suppress topic
     * drift into already-said material -- distinct from repeatPen which
     * fires per-token. The Python Simulacra used 0.6/0.6 for soul
     * personas to keep the voice from collapsing into repetitive cadence
     * across long conversations. */
    float   presencePenalty   = 0.0f;
    float   frequencyPenalty  = 0.0f;
    int32_t maxTokens = 512;       // hard cap per generate() call
    // DRY (Don't Repeat Yourself) -- penalizes verbatim continuation of
    // any sequence the model has already produced. Far less destructive
    // than repetition_penalty, which fires on individual token reuse.
    // dryMultiplier=0 disables. Recommended: 0.8-1.2 for general chat,
    // 1.5+ for hard anti-loop. base=1.75 controls penalty curve.
    float   dryMultiplier = 0.0f;
    float   dryBase       = 1.75f;
    int32_t dryAllowedLen = 2;     // ngrams up to this length are free
    int32_t dryPenaltyLast= -1;    // -1 = use repeatLast; else custom window
    std::string grammar;           // GBNF source; empty = unconstrained
    std::vector<std::string> stopStrings; // early-stop on any substring match
};

struct GenerationStats {
    int32_t promptTokens     = 0;
    int32_t generatedTokens  = 0;
    double  promptMillis     = 0.0;
    double  generateMillis   = 0.0;
    bool    stoppedByUser    = false;
    bool    stoppedByStop    = false;
    bool    stoppedByLimit   = false;
    bool    failed           = false;  // hard decode failure mid-generation (QA-swarm)
};

using TokenCallback = std::function<void(std::string_view piece)>;
using DoneCallback  = std::function<void(const GenerationStats&)>;

struct ChatMessage {
    std::string role;
    std::string content;
};

struct RemoteChat {
    std::string label;
    std::function<GenerationStats(const std::vector<ChatMessage>&, const SamplingParams&,
                                  const TokenCallback&, const std::function<bool()>&,
                                  std::string&)> complete;
};

class Mind {
public:
    explicit Mind(const MindConfig& cfg);
    ~Mind();

    Mind(const Mind&) = delete;
    Mind& operator=(const Mind&) = delete;

    /** Returns true if model loaded successfully. */
    bool loaded() const;
    bool isRemote() const;
    const std::string& lastError() const;

    /** Human-friendly metadata (architecture, n_params, etc). */
    std::string describe() const;

    /**
     * Set the system prompt and clear any prior conversation.
     */
    void setSystem(std::string_view prompt);

    /**
     * Exact token count for the chat-templated prompt that generate() would
     * decode for this user turn, including system/history/template overhead.
     * Remote models use an internal estimate. Local models return -1 when the
     * prompt cannot be tokenized. The call is
     * synchronous and does not commit the hypothetical turn to history.
     */
    int32_t promptTokenCount(std::string_view userTurn);

    /**
     * Append user/assistant turn into the KV cache, then stream a reply.
     * The turn is wrapped with the model's chat template (ChatML-compatible
     * fallback used if no template is in the GGUF metadata).
     *
     * onToken fires from the worker thread. Marshal to UI as needed.
     * onDone fires once, after the final token or stop condition.
     */
    void generate(std::string_view userTurn,
                  TokenCallback onToken,
                  DoneCallback onDone,
                  SamplingParams params = {});

    /** Cooperative cancel. Safe to call from any thread. */
    void cancel();

    /** Block until any in-flight generate() finishes. */
    void wait();

    /** True if a generate() call is currently running. */
    bool busy() const;

    /** Drop the KV cache. Next generate() re-ingests the system prompt. */
    void resetContext();

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

/**
 * One-time global init: installs llama.cpp logging hook, loads backend.
 * Safe to call multiple times. Idempotent.
 */
void initBackend(bool verbose = false);

/**
 * Graceful shutdown. Called automatically at exit; explicit call is optional.
 */
void shutdownBackend();

/**
 * Snapshot of the last few llama log lines captured by initBackend's sink.
 * Useful for surfacing the actual reason a model load failed (windowed
 * apps lose stderr to the void otherwise). Pass n = number of trailing
 * lines to return; non-empty lines only.
 */
std::string lastLlamaLogLines(size_t n = 4);

/** Reset the rolling log capture. Called automatically by the Mind ctor
 *  before each load attempt so the capture window is fresh. */
void clearLlamaLogTail();

} // namespace armistice::mind
