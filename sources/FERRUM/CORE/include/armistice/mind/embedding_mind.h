/*
 * EMBEDDING MIND -- Synchronous embedding-mode wrapper over llama.cpp.
 *
 * Companion to armistice::mind::Mind (chat). Mind keeps its context locked
 * to chat for KV-cache stability; toggling llama_set_embeddings mid-flight
 * invalidates that cache. Embedding work goes here instead.
 *
 * Designed for pooled sentence embeddings (BGE / nomic-embed / e5 / MiniLM).
 * Pooling type is auto-derived from the loaded model's metadata, with an
 * override knob for cases where the GGUF metadata lies (rare but happens).
 *
 * Usage:
 *     EmbeddingMind em({"bge_small"});      // resolveGguf called on path
 *     if (!em.loaded()) { ...lastError()... }
 *     auto v = em.embed("the iron does not rust");   // returns L2-normalized
 *     auto u = em.embed("the iron does not rust");
 *     float cos = std::inner_product(v.begin(), v.end(), u.begin(), 0.0f);
 *     // cos == 1.0 (deterministic)
 *
 * Thread-safety: NOT thread-safe across embed() calls. Oracle's worker owns
 * one EmbeddingMind on its QThread; that's the contract.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#pragma once

#include "armistice/mind/mind.h"  // reuse MindConfig

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace armistice::mind {

enum class PoolingOverride {
    Auto = 0,    // honor llama_pooling_type(ctx) from GGUF metadata
    Mean,        // BGE, MiniLM, e5
    Cls,         // some bert-style
    Last,        // Qwen-embed and other decoder-style embedders
};

struct EmbeddingConfig {
    std::string ggufPath;                            // absolute or short-name (resolveGguf called)
    int32_t     ctxSize  = 512;                      // most embed models cap at 512 tokens
    int32_t     threads  = -1;                       // -1 = auto (physical cores)
    int32_t     gpuLayers = 0;                       // 0 = CPU-only
    bool        verbose  = false;
    bool        normalize = true;                    // L2-normalize before returning
    PoolingOverride pooling = PoolingOverride::Auto;
    ModelLoadFault injectedLoadFault = ModelLoadFault::None;
};

class EmbeddingMind {
public:
    explicit EmbeddingMind(const EmbeddingConfig& cfg);
    ~EmbeddingMind();

    EmbeddingMind(const EmbeddingMind&) = delete;
    EmbeddingMind& operator=(const EmbeddingMind&) = delete;

    bool loaded() const;
    const std::string& lastError() const;
    std::string describe() const;

    /** Embedding dimensionality (n_embd). 0 if not loaded. */
    int dim() const;

    /**
     * Synchronously embed a single text. Truncated to ctxSize - 2 tokens
     * (leaving room for special tokens) if longer. Returns empty vector
     * on failure (check lastError()).
     */
    std::vector<float> embed(std::string_view text);

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

} // namespace armistice::mind
