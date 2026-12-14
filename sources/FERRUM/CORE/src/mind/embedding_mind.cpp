/*
 * EMBEDDING MIND -- Implementation.
 *
 * Loads a GGUF in embedding mode (cparams.embeddings = true), runs a single
 * llama_decode per query, returns the pooled per-sequence embedding.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#include "armistice/mind/embedding_mind.h"
#include "armistice/mind/gguf_paths.h"

#include "llama.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

namespace armistice::mind {

namespace {

// llama.h has `enum llama_pooling_type` AND a free function named
// `llama_pooling_type(ctx)` that returns it. In C++ the function name wins
// in unqualified lookup, so the enum type must be referenced with the
// `enum` tag to disambiguate. Same applies inside the switch below.
enum llama_pooling_type mapPoolingOverride(PoolingOverride o) {
    switch (o) {
        case PoolingOverride::Mean: return LLAMA_POOLING_TYPE_MEAN;
        case PoolingOverride::Cls:  return LLAMA_POOLING_TYPE_CLS;
        case PoolingOverride::Last: return LLAMA_POOLING_TYPE_LAST;
        default:                    return LLAMA_POOLING_TYPE_UNSPECIFIED;
    }
}

} // namespace

struct EmbeddingMind::Impl {
    EmbeddingConfig cfg;

    llama_model*       model = nullptr;
    llama_context*     ctx   = nullptr;
    const llama_vocab* vocab = nullptr;   // cached: llama_model_get_vocab(model)

    std::string error;
    int32_t     n_embd = 0;

    ~Impl() {
        if (ctx)   llama_free(ctx);
        if (model) llama_model_free(model);
    }

    std::vector<llama_token> tokenize(std::string_view text) {
        // post-b4500: tokenize takes vocab.
        int32_t need = -llama_tokenize(vocab, text.data(), (int32_t)text.size(),
                                       nullptr, 0,
                                       /*addSpecial=*/true,
                                       /*parseSpecial=*/true);
        if (need <= 0) return {};
        std::vector<llama_token> toks((size_t)need);
        int32_t actual = llama_tokenize(vocab, text.data(), (int32_t)text.size(),
                                        toks.data(), (int32_t)toks.size(),
                                        true, true);
        if (actual < 0) return {};
        toks.resize((size_t)actual);
        return toks;
    }
};

EmbeddingMind::EmbeddingMind(const EmbeddingConfig& cfg) : p(std::make_unique<Impl>()) {
    p->cfg = cfg;
    if (cfg.injectedLoadFault == ModelLoadFault::AllocationFailure) {
        p->error = "injected GPU allocation failure";
        return;
    }
    initBackend(cfg.verbose);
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

    p->vocab  = llama_model_get_vocab(p->model);
    p->n_embd = llama_model_n_embd(p->model);

    auto cparams = llama_context_default_params();
    cparams.n_ctx     = (uint32_t)cfg.ctxSize;
    cparams.n_batch   = (uint32_t)cfg.ctxSize;   // single-shot: batch == ctx
    cparams.n_ubatch  = (uint32_t)cfg.ctxSize;
    cparams.embeddings = true;                    // CRITICAL: enables embedding output

    // Pooling: respect override, else let llama infer from GGUF metadata.
    enum llama_pooling_type pool = mapPoolingOverride(cfg.pooling);
    cparams.pooling_type = pool;  // UNSPECIFIED == llama auto-detects from metadata

    int autoThreads = (int)std::thread::hardware_concurrency();
    if (autoThreads <= 0) autoThreads = 4;
    autoThreads = std::max(1, autoThreads / 2);
    cparams.n_threads = cfg.threads > 0 ? cfg.threads : autoThreads;
    cparams.n_threads_batch = cparams.n_threads;
    cparams.no_perf = true;

    p->ctx = llama_init_from_model(p->model, cparams);
    if (!p->ctx) {
        p->error = "llama_init_from_model failed (embedding)";
        return;
    }

    // Belt-and-suspenders: explicitly force embeddings on at runtime too.
    llama_set_embeddings(p->ctx, true);
}

EmbeddingMind::~EmbeddingMind() = default;

bool EmbeddingMind::loaded() const {
    return p && p->model && p->ctx;
}

const std::string& EmbeddingMind::lastError() const {
    return p->error;
}

int EmbeddingMind::dim() const {
    return p ? p->n_embd : 0;
}

std::string EmbeddingMind::describe() const {
    if (!p || !p->model) return "<not loaded>";
    char buf[512] = {0};
    int n = llama_model_desc(p->model, buf, sizeof(buf));
    std::string desc(buf, n > 0 ? (size_t)n : 0);
    desc += "  |  n_embd=" + std::to_string(p->n_embd);
    desc += "  pooling=";
    enum llama_pooling_type pt = ::llama_pooling_type(p->ctx);
    switch (pt) {
        case LLAMA_POOLING_TYPE_NONE: desc += "none";  break;
        case LLAMA_POOLING_TYPE_MEAN: desc += "mean";  break;
        case LLAMA_POOLING_TYPE_CLS:  desc += "cls";   break;
        case LLAMA_POOLING_TYPE_LAST: desc += "last";  break;
        case LLAMA_POOLING_TYPE_RANK: desc += "rank";  break;
        default:                      desc += "?";     break;
    }
    return desc;
}

std::vector<float> EmbeddingMind::embed(std::string_view text) {
    if (!loaded() || text.empty()) return {};

    auto& I = *p;
    auto tokens = I.tokenize(text);
    if (tokens.empty()) {
        I.error = "tokenize produced 0 tokens";
        return {};
    }

    // Cap at ctxSize - 2 (leave room for any model-internal special tokens).
    // Keep both ends: attachment-backed queries place the document first and
    // the user's actual question at the tail. Head-only truncation made RAG
    // retrieve for the attachment preamble while silently losing the query.
    int32_t maxTok = std::max(1, I.cfg.ctxSize - 2);
    if ((int32_t)tokens.size() > maxTok) {
        const size_t bounded = static_cast<size_t>(maxTok);
        const size_t head = std::max<size_t>(
            1, (bounded * 45U) / 100U);
        const size_t tail = bounded - head;
        std::vector<llama_token> clipped;
        clipped.reserve(bounded);
        clipped.insert(clipped.end(), tokens.begin(), tokens.begin() + head);
        clipped.insert(clipped.end(), tokens.end() - tail, tokens.end());
        tokens = std::move(clipped);
    }

    // Each query starts with a clean KV cache. Use seq_rm to fully drop
    // sequence 0's state -- llama_memory_clear has been observed to
    // leave residual position counters in some embedding-mode builds.
    llama_memory_seq_rm(llama_get_memory(I.ctx), -1, -1, -1);

    // Caller-owned batch view (no per-call llama_batch_init/free churn).
    // For pooled embeddings (cparams.embeddings=true + pooling_type !=
    // NONE) llama internally marks every position for output, so the
    // logits[] array is unused.
    llama_batch batch = llama_batch_get_one(tokens.data(), (int32_t)tokens.size());

    int rc = llama_decode(I.ctx, batch);
    if (rc != 0) {
        I.error = "llama_decode failed in embed (rc=" + std::to_string(rc) + ")";
        return {};
    }

    // Pooled embedding for sequence 0.
    float* raw = llama_get_embeddings_seq(I.ctx, 0);
    if (!raw) {
        // Fallback: model is in NO-pooling mode. Manually pool last-token.
        raw = llama_get_embeddings_ith(I.ctx, -1);
        if (!raw) {
            I.error = "llama_get_embeddings_seq returned NULL";
            return {};
        }
    }

    std::vector<float> out(I.n_embd);
    std::memcpy(out.data(), raw, sizeof(float) * (size_t)I.n_embd);

    if (I.cfg.normalize) {
        double sumSq = 0.0;
        for (float x : out) sumSq += (double)x * (double)x;
        if (sumSq > 0.0) {
            float inv = 1.0f / (float)std::sqrt(sumSq);
            for (float& x : out) x *= inv;
        }
    }

    return out;
}

} // namespace armistice::mind
