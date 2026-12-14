/*
 * RERANKER MIND -- Cross-encoder reranker wrapper over llama.cpp.
 *
 * Companion to EmbeddingMind. Bi-encoder embedders (BGE, MiniLM, etc.)
 * project query and document into the same vector space and compare via
 * cosine -- fast but loses fine-grained query-doc interaction. Cross-
 * encoders take (query, passage) as a SINGLE input and emit one
 * relevance float -- slower per pair (full forward pass per pair) but
 * dramatically more accurate at ranking. Standard pattern: hybrid
 * cosine+BM25 returns top-K candidates, reranker re-scores those K,
 * top-N (N < K) actually goes to the LLM.
 *
 * Targets bge-reranker-v2-m3 (GGUF): LLAMA_POOLING_TYPE_RANK is the
 * recommended setup for these models. The model emits a logit at the
 * pooled output position; we normalize to [0, 1] via sigmoid for the
 * caller's convenience (cosine/BM25 hybrids live in the same range).
 *
 * Usage:
 *     RerankerMind r({"bge-reranker-v2-m3"});
 *     if (!r.loaded()) { ...lastError()... }
 *     float s = r.score(query, passage);   // 0..1
 *
 * Thread-safety: NOT thread-safe across score() calls. Oracle's worker
 * owns one RerankerMind on its QThread; that's the contract.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 */

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace armistice::mind {

struct RerankerConfig {
    std::string ggufPath;          // absolute or short-name (resolveGguf called)
    int32_t     ctxSize   = 1024;  // query+passage joined; 1K covers most chunks
    int32_t     threads   = -1;    // -1 = auto (physical cores)
    int32_t     gpuLayers = 0;     // 0 = CPU; rerankers are small (~250M), CPU is fine
    bool        verbose   = false;
};

struct RerankBatchResult {
    std::vector<float> scores;
    // Cancelled batches deliberately contain no scores: never blend a prefix
    // of the candidate list as if it were a complete relevance ranking.
    bool cancelled = false;
};

class RerankerMind {
public:
    explicit RerankerMind(const RerankerConfig& cfg);
    ~RerankerMind();

    RerankerMind(const RerankerMind&) = delete;
    RerankerMind& operator=(const RerankerMind&) = delete;

    bool loaded() const;
    const std::string& lastError() const;
    std::string describe() const;

    /**
     * Score a single (query, passage) pair. Returns a relevance score
     * in [0, 1] (sigmoid of the model's raw logit). Higher = more
     * relevant. Returns -1.0 on any failure (check lastError()).
     */
    float score(std::string_view query, std::string_view passage);

    /**
     * Convenience: score a query against many passages in sequence.
     * Output vector has the same size + order as `passages`. Failed
     * scores are set to -1.0 individually so a partial corpus still
     * returns useful results.
     */
    std::vector<float> scoreMany(std::string_view query,
                                  const std::vector<std::string>& passages);

    /** Cooperative boundaries before/after query tokenization and each pair.
     * Does not interrupt an in-flight backend decode or free its context. */
    RerankBatchResult scoreManyCancellable(
        std::string_view query, const std::vector<std::string>& passages,
        const std::function<bool()>& isCancelled);

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

} // namespace armistice::mind
