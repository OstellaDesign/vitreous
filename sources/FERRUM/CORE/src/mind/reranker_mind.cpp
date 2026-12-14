/*
 * RERANKER MIND -- Implementation.
 *
 * Loads a GGUF in embedding mode with pooling=RANK (the cross-encoder
 * setup). Each score() call tokenizes (query, passage) jointly, runs
 * one llama_decode, returns sigmoid(raw_logit).
 *
 * ARMISTICE Protocol // FERRUM / MIND
 */

#include "armistice/mind/reranker_mind.h"
#include "armistice/mind/mind.h"          // initBackend, log helpers
#include "armistice/mind/gguf_paths.h"
#include "generation_policy.h"

#include "llama.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace armistice::mind {

struct RerankerMind::Impl {
    RerankerConfig cfg;

    llama_model*       model = nullptr;
    llama_context*     ctx   = nullptr;
    const llama_vocab* vocab = nullptr;

    std::string error;
    int32_t     n_ctx = 0;

    /* Special-token IDs cached at load. bge-reranker uses BOS/EOS for
     * the [query, passage] joining. Both fields stay -1 if the model
     * doesn't define them; we fall back to whitespace concatenation. */
    llama_token bos_token = -1;
    llama_token eos_token = -1;
    llama_token sep_token = -1;

    ~Impl() {
        if (ctx)   llama_free(ctx);
        if (model) llama_model_free(model);
    }

    /* Tokenize a single string with optional special-token addition. */
    std::vector<llama_token> tokenizeOne(std::string_view text, bool addSpecial) {
        int32_t need = -llama_tokenize(vocab, text.data(), (int32_t)text.size(),
                                       nullptr, 0, addSpecial, true);
        if (need <= 0) return {};
        std::vector<llama_token> toks((size_t)need);
        int32_t actual = llama_tokenize(vocab, text.data(), (int32_t)text.size(),
                                        toks.data(), (int32_t)toks.size(),
                                        addSpecial, true);
        if (actual < 0) return {};
        toks.resize((size_t)actual);
        return toks;
    }

    /* Build the joined token sequence the reranker expects. The exact
     * format that bge-reranker-v2-m3 was trained on is:
     *   [BOS] query [EOS] [SEP] passage [EOS]
     * If SEP is absent in vocab (some converters drop it), we fall back
     * to a double-EOS separator which the model tolerates. */
    std::vector<llama_token> buildPair(const std::vector<llama_token>& query,
                                     std::string_view passage) {
        const auto passageTokens = tokenizeOne(passage, /*addSpecial=*/false);
        // Retain the established ctxSize-4 ceiling, but budget each side
        // before assembly so the query cannot erase passage or separators.
        const int32_t cap = std::min(n_ctx, std::max(8, cfg.ctxSize - 4));
        return detail::buildRerankerPair(query, passageTokens,
            cap > 0 ? static_cast<size_t>(cap) : 0U,
            bos_token, eos_token, sep_token);
    }

    float scoreTokens(const std::vector<llama_token>& query,
                      std::string_view passage);
};

RerankerMind::RerankerMind(const RerankerConfig& cfg) : p(std::make_unique<Impl>()) {
    initBackend(cfg.verbose);
    p->cfg = cfg;
    p->cfg.ggufPath = resolveGguf(cfg.ggufPath);

    auto mparams = llama_model_default_params();
    mparams.n_gpu_layers = cfg.gpuLayers;
    mparams.use_mmap     = true;
    mparams.use_mlock    = false;

    clearLlamaLogTail();
    p->model = llama_model_load_from_file(p->cfg.ggufPath.c_str(), mparams);
    if (!p->model) {
        std::string detail = lastLlamaLogLines(/*n=*/4);
        p->error = "llama_model_load_from_file failed for " + p->cfg.ggufPath;
        if (!detail.empty()) {
            p->error += "\n  llama: ";
            for (char& c : detail) if (c == '\n') c = '|';
            p->error += detail;
        }
        return;
    }

    p->vocab     = llama_model_get_vocab(p->model);
    p->bos_token = llama_vocab_bos(p->vocab);
    p->eos_token = llama_vocab_eos(p->vocab);
    p->sep_token = llama_vocab_sep(p->vocab);

    auto cparams = llama_context_default_params();
    cparams.n_ctx     = (uint32_t)cfg.ctxSize;
    cparams.n_batch   = (uint32_t)cfg.ctxSize;
    cparams.n_ubatch  = (uint32_t)cfg.ctxSize;
    cparams.embeddings = true;                         // RANK pooling needs this
    cparams.pooling_type = LLAMA_POOLING_TYPE_RANK;    // the actual reranker mode

    int autoThreads = (int)std::thread::hardware_concurrency();
    if (autoThreads <= 0) autoThreads = 4;
    autoThreads = std::max(1, autoThreads / 2);
    cparams.n_threads = cfg.threads > 0 ? cfg.threads : autoThreads;
    cparams.n_threads_batch = cparams.n_threads;
    cparams.no_perf = true;

    p->ctx = llama_init_from_model(p->model, cparams);
    if (!p->ctx) {
        p->error = "llama_init_from_model failed (reranker)";
        return;
    }
    p->n_ctx = (int32_t)cparams.n_ctx;

    llama_set_embeddings(p->ctx, true);
}

RerankerMind::~RerankerMind() = default;

bool RerankerMind::loaded() const {
    return p && p->model && p->ctx;
}

const std::string& RerankerMind::lastError() const {
    return p->error;
}

std::string RerankerMind::describe() const {
    if (!p || !p->model) return "<not loaded>";
    char buf[512] = {0};
    int n = llama_model_desc(p->model, buf, sizeof(buf));
    std::string desc(buf, n > 0 ? (size_t)n : 0);
    desc += "  |  pooling=rank";
    desc += "  ctx=" + std::to_string(p->n_ctx);
    return desc;
}

float RerankerMind::score(std::string_view query, std::string_view passage) {
    if (!loaded() || query.empty() || passage.empty()) return -1.0f;
    return p->scoreTokens(p->tokenizeOne(query, /*addSpecial=*/false), passage);
}

float RerankerMind::Impl::scoreTokens(const std::vector<llama_token>& query,
                                     std::string_view passage) {
    if (query.empty() || passage.empty()) return -1.0f;
    auto& I = *this;

    auto tokens = I.buildPair(query, passage);
    if (tokens.empty()) {
        I.error = "buildPair produced 0 tokens";
        return -1.0f;
    }

    /* Fresh KV state per call -- ranking is single-shot. */
    llama_memory_seq_rm(llama_get_memory(I.ctx), -1, -1, -1);

    llama_batch batch = llama_batch_get_one(tokens.data(), (int32_t)tokens.size());
    int rc = llama_decode(I.ctx, batch);
    if (rc != 0) {
        I.error = "llama_decode failed in score (rc=" + std::to_string(rc) + ")";
        return -1.0f;
    }

    /* RANK pooling stores a single float at offset 0 of seq 0's
     * embedding output (the model's pooled relevance logit). */
    float* raw = llama_get_embeddings_seq(I.ctx, 0);
    if (!raw) {
        I.error = "llama_get_embeddings_seq returned NULL";
        return -1.0f;
    }
    float logit = raw[0];
    /* Sigmoid normalize so the score is in [0, 1] -- matches the
     * cosine/BM25 hybrid range that callers will mix with. */
    float sig = 1.0f / (1.0f + std::exp(-logit));
    return sig;
}

std::vector<float> RerankerMind::scoreMany(std::string_view query,
                                            const std::vector<std::string>& passages) {
    return scoreManyCancellable(query, passages, {}).scores;
}

RerankBatchResult RerankerMind::scoreManyCancellable(
    std::string_view query, const std::vector<std::string>& passages,
    const std::function<bool()>& isCancelled) {
    const auto cancelled = [&]() { return isCancelled && isCancelled(); };
    if (cancelled()) return {{}, true};
    if (!loaded() || query.empty())
        return {std::vector<float>(passages.size(), -1.0f), false};
    return detail::scoreRerankerPairs(query, passages, cancelled,
        [&](std::string_view text) { return p->tokenizeOne(text, false); },
        [&](const std::vector<llama_token>& tokens, std::string_view passage) {
            return p->scoreTokens(tokens, passage);
        });
}

} // namespace armistice::mind
