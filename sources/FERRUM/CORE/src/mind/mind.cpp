/*
 * MIND -- Implementation.
 *
 * Wraps llama.cpp's C API. Threaded generation, token streaming,
 * cancellation via atomic flag. No Qt dependencies here -- a separate
 * thin Qt wrapper can be layered on top.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#include "armistice/mind/mind.h"
#include "armistice/mind/gguf_paths.h"
#include "generation_policy.h"

#include "llama.h"
#include "ggml-backend.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0602  // Win8: AddDllDirectoryW, SetDefaultDllDirectories
  #elif _WIN32_WINNT < 0x0602
    #undef  _WIN32_WINNT
    #define _WIN32_WINNT 0x0602
  #endif
  #include <windows.h>
#endif

namespace armistice::mind {

namespace {

std::atomic<bool> g_backend_ready{false};
std::atomic<bool> g_verbose{false};
std::mutex        g_backendMu;
std::string       g_backendInitError;

#if defined(_WIN32) && defined(ARMISTICE_MIND_BIN_DIR)
DLL_DIRECTORY_COOKIE g_mindDllCookie = nullptr;
#if defined(ARMISTICE_CUDA_BIN_DIR)
DLL_DIRECTORY_COOKIE g_mindCudaDllCookie = nullptr;
#endif

bool isDllDirectory(const wchar_t* path) {
    const DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES
        && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

void removeDllDirectoryCookie(DLL_DIRECTORY_COOKIE& cookie, const char* label) {
    if (!cookie) return;
    if (!RemoveDllDirectory(cookie)) {
        std::fprintf(stderr,
                     "[llama] RemoveDllDirectory for %s failed (Win32 %lu)\n",
                     label, static_cast<unsigned long>(GetLastError()));
    }
    cookie = nullptr;
}

void removeMindDllDirectories() {
#if defined(ARMISTICE_CUDA_BIN_DIR)
    removeDllDirectoryCookie(g_mindCudaDllCookie, "CUDA runtime");
#endif
    removeDllDirectoryCookie(g_mindDllCookie, "Mind runtime");
}

bool installMindDllDirectory() {
    if (!isDllDirectory(ARMISTICE_MIND_BIN_DIR)) {
        g_backendInitError = "Mind runtime directory is missing or not a directory";
        return false;
    }
#if defined(ARMISTICE_CUDA_BIN_DIR)
    if (!isDllDirectory(ARMISTICE_CUDA_BIN_DIR)) {
        g_backendInitError = "CUDA runtime directory is missing or not a directory";
        return false;
    }
#endif
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
        g_backendInitError = "SetDefaultDllDirectories failed (Win32 "
            + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!g_mindDllCookie) {
        g_mindDllCookie = AddDllDirectory(ARMISTICE_MIND_BIN_DIR);
        if (!g_mindDllCookie) {
            g_backendInitError = "AddDllDirectory for Mind failed (Win32 "
                + std::to_string(GetLastError()) + ")";
            return false;
        }
    }
#if defined(ARMISTICE_CUDA_BIN_DIR)
    if (!g_mindCudaDllCookie) {
        g_mindCudaDllCookie = AddDllDirectory(ARMISTICE_CUDA_BIN_DIR);
        if (!g_mindCudaDllCookie) {
            g_backendInitError = "AddDllDirectory for CUDA runtime failed (Win32 "
                + std::to_string(GetLastError()) + ")";
            removeMindDllDirectories();
            return false;
        }
    }
#endif
    return true;
}
#endif

// Rolling capture of the last few llama log lines. Windowed apps lose
// stderr to the void, so when llama_model_load_from_file fails the user
// sees only "model failed to load" without the actual reason ("out of
// memory", "invalid magic", "tensor X missing", etc). Mind::lastError()
// snapshots this buffer into its error string so the UI can surface it.
constexpr size_t kLogTailMax = 4096;
std::mutex      g_logTailMu;
std::string     g_logTail;          // rolling, capped at kLogTailMax bytes

void llama_log_sink(ggml_log_level level, const char* text, void* /*user*/) {
    if (text) {
        std::lock_guard<std::mutex> lk(g_logTailMu);
        g_logTail.append(text);
        if (g_logTail.size() > kLogTailMax) {
            g_logTail.erase(0, g_logTail.size() - kLogTailMax);
        }
    }
    if (!g_verbose.load(std::memory_order_relaxed)) {
        if (level < GGML_LOG_LEVEL_WARN) return;
    }
    std::fprintf(stderr, "[llama] %s", text);
}

std::string snapshotLogTail() {
    std::lock_guard<std::mutex> lk(g_logTailMu);
    return g_logTail;
}

void clearLogTail() {
    std::lock_guard<std::mutex> lk(g_logTailMu);
    g_logTail.clear();
}

// Pull the last `n` non-empty lines out of the captured tail. Used to
// trim the error message to something a toast can show.
std::string lastLogLines(const std::string& tail, size_t n) {
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t i = 0; i <= tail.size(); ++i) {
        if (i == tail.size() || tail[i] == '\n') {
            if (i > start) {
                std::string ln = tail.substr(start, i - start);
                // Strip trailing CR if present.
                while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' '))
                    ln.pop_back();
                if (!ln.empty()) lines.push_back(std::move(ln));
            }
            start = i + 1;
        }
    }
    if (lines.empty()) return {};
    size_t take = std::min(n, lines.size());
    std::string out;
    for (size_t i = lines.size() - take; i < lines.size(); ++i) {
        out += lines[i];
        out += "\n";
    }
    return out;
}

double millis_since(std::chrono::steady_clock::time_point t0) {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now() - t0).count();
}

bool hasGpuBackend() {
    const size_t count = ggml_backend_dev_count();
    for (size_t i = 0; i < count; ++i) {
        const auto type = ggml_backend_dev_type(ggml_backend_dev_get(i));
        if (type == GGML_BACKEND_DEVICE_TYPE_GPU
            || type == GGML_BACKEND_DEVICE_TYPE_IGPU) {
            return true;
        }
    }
    return false;
}

} // namespace

void initBackend(bool verbose) {
    std::lock_guard<std::mutex> lock(g_backendMu);
    g_verbose.store(verbose, std::memory_order_relaxed);
    if (g_backend_ready.load(std::memory_order_acquire)) return;
    g_backendInitError.clear();

#if defined(_WIN32) && defined(ARMISTICE_MIND_BIN_DIR)
    // Harden the process search policy once, then add a lifetime-scoped user
    // directory. Unlike the legacy single-directory API, this coexists with
    // Diffusion's independently retained cookie instead of replacing it
    // process-wide.
    if (!installMindDllDirectory()) {
        std::fprintf(stderr, "[llama] backend init refused: %s\n",
                     g_backendInitError.c_str());
        return;
    }
#endif

    llama_log_set(llama_log_sink, nullptr);
#if defined(_WIN32) && defined(ARMISTICE_MIND_BIN_DIR)
    /* The Windows loader policy lets dependencies resolve, but llama.cpp's
       dynamic backend scanner enumerates directories itself and does not
       consult that search path. Point the scanner at the shared ARMISTICE bin
       explicitly or ggml-cuda.dll sits beside us without ever registering. */
    const std::string backendDir =
        std::filesystem::path(ARMISTICE_MIND_BIN_DIR).generic_string();
    ggml_backend_load_all_from_path(backendDir.c_str());
#else
    ggml_backend_load_all();
#endif
    llama_backend_init();
    g_backend_ready.store(true, std::memory_order_release);
}

void shutdownBackend() {
    std::lock_guard<std::mutex> lock(g_backendMu);
    if (g_backend_ready.exchange(false, std::memory_order_acq_rel)) {
        llama_backend_free();
    }
#if defined(_WIN32) && defined(ARMISTICE_MIND_BIN_DIR)
    removeMindDllDirectories();
#endif
}

std::string lastLlamaLogLines(size_t n) {
    return lastLogLines(snapshotLogTail(), n);
}

void clearLlamaLogTail() {
    clearLogTail();
}

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------

struct Mind::Impl {
    MindConfig cfg;

    llama_model*       model = nullptr;
    llama_context*     ctx   = nullptr;
    const llama_vocab* vocab = nullptr;   // cached: llama_model_get_vocab(model)

    std::string error;
    std::string systemPrompt;
    std::string chatTemplate; // resolved from model metadata, else ChatML

    // Conversation accumulator. We rebuild the prompt each turn by
    // re-applying the chat template; llama.cpp's KV cache makes the
    // stable prefix (system) effectively free after the first tokenization.
    std::vector<llama_chat_message> history; // owns no memory; strings live below
    std::deque<std::string>         historyStrings;

    std::atomic<bool> running{false};
    std::atomic<bool> cancel{false};

    std::thread worker;
    std::mutex  mu;
    std::condition_variable cv;

    ~Impl() {
        if (worker.joinable()) {
            cancel.store(true);
            worker.join();
        }
        if (ctx)   llama_free(ctx);
        if (model) llama_model_free(model);
    }

    void resolveChatTemplate() {
        // Pull the model's preferred chat template directly. NULL means
        // "default" -- llama returns whatever the GGUF metadata declares,
        // or NULL if none. We fall back to ChatML at apply time.
        const char* tmpl = llama_model_chat_template(model, /*name=*/nullptr);
        chatTemplate = tmpl ? std::string(tmpl) : std::string();
    }

    std::string applyTemplate(bool addAssistant) {
        std::vector<llama_chat_message> msgs;
        msgs.reserve(1 + history.size());
        if (!systemPrompt.empty()) {
            msgs.push_back({"system", systemPrompt.c_str()});
        }
        for (auto& m : history) msgs.push_back(m);

        // New signature (post-b4500ish): no model arg. nullptr template -> ChatML.
        const char* tmpl = chatTemplate.empty() ? nullptr : chatTemplate.c_str();
        int32_t need = llama_chat_apply_template(
            tmpl, msgs.data(), msgs.size(), addAssistant, nullptr, 0);
        if (need <= 0) return {};

        std::string out;
        out.resize((size_t)need + 16);
        int32_t wrote = llama_chat_apply_template(
            tmpl, msgs.data(), msgs.size(), addAssistant,
            out.data(), (int32_t)out.size());
        if (wrote <= 0) return {};
        out.resize((size_t)wrote);
        return out;
    }

    std::vector<llama_token> tokenize(const std::string& text, bool addSpecial) {
        // post-b4500: tokenize takes vocab, not model.
        int32_t n = -llama_tokenize(vocab, text.c_str(), (int32_t)text.size(),
                                    nullptr, 0, addSpecial, /*parse_special=*/true);
        if (n <= 0) return {};
        std::vector<llama_token> toks((size_t)n);
        int32_t actual = llama_tokenize(vocab, text.c_str(), (int32_t)text.size(),
                                        toks.data(), (int32_t)toks.size(),
                                        addSpecial, true);
        if (actual < 0) return {};
        toks.resize((size_t)actual);
        return toks;
    }

    std::string tokenToPiece(llama_token id) {
        char buf[256];
        int32_t n = llama_token_to_piece(vocab, id, buf, sizeof(buf), 0, /*special=*/false);
        if (n <= 0) return {};
        return std::string(buf, (size_t)n);
    }

    llama_sampler* buildSampler(const SamplingParams& p) {
        auto sp = llama_sampler_chain_default_params();
        sp.no_perf = true;
        llama_sampler* smpl = llama_sampler_chain_init(sp);

        // Optional grammar constraint first so it gates sampling.
        if (!p.grammar.empty()) {
            llama_sampler_chain_add(smpl,
                llama_sampler_init_grammar(vocab, p.grammar.c_str(), "root"));
        }

        if (p.topK > 0)
            llama_sampler_chain_add(smpl, llama_sampler_init_top_k(p.topK));
        if (p.topP > 0.0f && p.topP < 1.0f)
            llama_sampler_chain_add(smpl, llama_sampler_init_top_p(p.topP, 1));
        if (p.minP > 0.0f)
            llama_sampler_chain_add(smpl, llama_sampler_init_min_p(p.minP, 1));
        if (p.repeatPen > 1.0f && p.repeatLast > 0) {
            llama_sampler_chain_add(smpl, llama_sampler_init_penalties(
                p.repeatLast, p.repeatPen, p.frequencyPenalty, p.presencePenalty));
        }
        // DRY: ngram-aware loop killer. Suppresses verbatim continuation
        // of any sequence the model has already produced beyond
        // dryAllowedLen. Far less destructive than repetition_penalty
        // (which suppresses individual token reuse, often nuking common
        // words). dryMultiplier=0 disables; ~1.0 is moderate; 1.5+ hard.
        if (p.dryMultiplier > 0.0f) {
            int32_t penaltyLast = p.dryPenaltyLast > 0
                ? p.dryPenaltyLast : p.repeatLast;
            // Default sequence breakers: end-of-turn markers + common
            // whitespace boundaries. llama.cpp expects const char* array.
            static const char* kSeqBreakers[] = {
                "\n", ":", "\"", "*", "."
            };
            llama_sampler_chain_add(smpl, llama_sampler_init_dry(
                vocab,
                llama_model_n_ctx_train(model),
                p.dryMultiplier,
                p.dryBase,
                p.dryAllowedLen,
                penaltyLast,
                kSeqBreakers,
                sizeof(kSeqBreakers) / sizeof(kSeqBreakers[0])
            ));
        }
        if (p.temp > 0.0f)
            llama_sampler_chain_add(smpl, llama_sampler_init_temp(p.temp));

        llama_sampler_chain_add(smpl, llama_sampler_init_dist(cfg.seed));
        return smpl;
    }
};

// ---------------------------------------------------------------------------
// Ctor / dtor
// ---------------------------------------------------------------------------

Mind::Mind(const MindConfig& cfg) : p(std::make_unique<Impl>()) {
    p->cfg = cfg;
    if (cfg.remoteChat) {
        if (!cfg.remoteChat->complete) p->error = "missing API completion adapter";
        return;
    }
    if (cfg.injectedLoadFault == ModelLoadFault::AllocationFailure) {
        p->error = "injected GPU allocation failure";
        return;
    }
    initBackend(cfg.verbose);
    p->cfg.ggufPath = resolveGguf(cfg.ggufPath);
    if (!g_backend_ready.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(g_backendMu);
        p->error = g_backendInitError.empty()
            ? "llama backend initialization failed"
            : g_backendInitError;
        return;
    }

    /* Backends are loaded dynamically from the shared Mind runtime.  A
       caller may request GPU layers even when the CUDA/Vulkan DLL is absent;
       collapse that request to the ordinary CPU profile before choosing
       model placement or GPU-sized context batches. */
    const bool gpuOffload = cfg.gpuLayers > 0 && hasGpuBackend();
    p->cfg.gpuLayers = gpuOffload ? cfg.gpuLayers : 0;

    auto mparams = llama_model_default_params();
    mparams.n_gpu_layers = p->cfg.gpuLayers;
    mparams.use_mmap     = true;
    mparams.use_mlock    = cfg.mlock;
    if (p->cfg.loadCancel) {
        mparams.progress_callback = [](float, void* user) -> bool {
            const auto* cancelled = static_cast<const std::atomic<bool>*>(user);
            return !cancelled->load(std::memory_order_relaxed);
        };
        mparams.progress_callback_user_data = p->cfg.loadCancel.get();
    }

    clearLlamaLogTail();  // start a fresh capture window for this load attempt
    p->model = llama_model_load_from_file(p->cfg.ggufPath.c_str(), mparams);
    if (!p->model) {
        if (p->cfg.loadCancel
            && p->cfg.loadCancel->load(std::memory_order_relaxed)) {
            p->error = "model load cancelled";
            return;
        }
        std::string detail = lastLlamaLogLines(/*n=*/4);
        p->error = "llama_model_load_from_file failed for " + p->cfg.ggufPath;
        if (!detail.empty()) {
            p->error += "\n  llama: ";
            for (char& c : detail) if (c == '\n') c = '|';
            p->error += detail;
        }
        return;
    }
    if (p->cfg.loadCancel
        && p->cfg.loadCancel->load(std::memory_order_relaxed)) {
        p->error = "model load cancelled";
        return;
    }
    p->vocab = llama_model_get_vocab(p->model);
    p->resolveChatTemplate();

    auto cparams = llama_context_default_params();
    cparams.n_ctx     = (uint32_t)cfg.ctxSize;
    // Loaded GPU backends get bigger batches (throughput-bound, not
    // memory-bound). CPU fallback stays at 512 to protect the L2 cache.
    if (gpuOffload) {
        cparams.n_batch  = 2048;
        cparams.n_ubatch = 2048;
        cparams.flash_attn_type = LLAMA_FLASH_ATTN_TYPE_ENABLED;
    } else {
        cparams.n_batch  = 512;
        cparams.n_ubatch = 512;
        // AUTO is fine on CPU; flash attn often gates off there anyway.
    }
    // llama.cpp asserts n_threads > 0. Auto = physical cores (approx).
    int autoThreads = (int)std::thread::hardware_concurrency();
    if (autoThreads <= 0) autoThreads = 4;
    autoThreads = std::max(1, autoThreads / 2); // logical -> physical approximation
    cparams.n_threads = cfg.threads > 0 ? cfg.threads : autoThreads;
    cparams.n_threads_batch = cparams.n_threads;
    cparams.no_perf   = true;

    p->ctx = llama_init_from_model(p->model, cparams);
    if (!p->ctx) {
        p->error = "llama_init_from_model failed";
        return;
    }
    if (p->cfg.loadCancel
        && p->cfg.loadCancel->load(std::memory_order_relaxed)) {
        llama_free(p->ctx);
        p->ctx = nullptr;
        p->error = "model load cancelled";
        return;
    }
}

Mind::~Mind() = default;

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

bool Mind::loaded() const {
    return isRemote() ? bool(p->cfg.remoteChat->complete) : p && p->model && p->ctx;
}

bool Mind::isRemote() const { return p && bool(p->cfg.remoteChat); }

const std::string& Mind::lastError() const {
    return p->error;
}

std::string Mind::describe() const {
    if (isRemote()) return p->cfg.remoteChat->label;
    if (!p || !p->model) return "<not loaded>";
    char buf[512] = {0};
    int n = llama_model_desc(p->model, buf, sizeof(buf));
    std::string desc(buf, n > 0 ? (size_t)n : 0);
    desc += "  |  n_params=";
    desc += std::to_string(llama_model_n_params(p->model));
    desc += "  size=";
    desc += std::to_string(llama_model_size(p->model));
    desc += "B";
    return desc;
}

bool Mind::busy() const { return p && p->running.load(); }

void Mind::cancel() { if (p) p->cancel.store(true); }

void Mind::wait() {
    if (!p) return;
    if (p->worker.joinable()) p->worker.join();
}

void Mind::resetContext() {
    if (!loaded()) return;
    wait();
    if (p->ctx) llama_memory_clear(llama_get_memory(p->ctx), /*data=*/true);
    p->history.clear();
    p->historyStrings.clear();
}

void Mind::setSystem(std::string_view prompt) {
    if (!p) return;
    wait();
    p->systemPrompt.assign(prompt);
    p->history.clear();
    p->historyStrings.clear();
    if (p->ctx) llama_memory_clear(llama_get_memory(p->ctx), /*data=*/true);
}

int32_t Mind::promptTokenCount(std::string_view userTurn) {
    if (!loaded()) return -1;
    wait();
    if (isRemote()) {
        const auto estimate = [](std::string_view text) {
            size_t units = 0;
            for (unsigned char byte : text) units += byte < 0x80 ? 1 : 3;
            return 6 + (units + 2) / 3;
        };
        size_t tokens = 4 + estimate(p->systemPrompt) + estimate(userTurn);
        for (const auto& message : p->historyStrings) tokens += estimate(message);
        return static_cast<int32_t>(std::min<size_t>(tokens, INT32_MAX));
    }

    const size_t historySizeBefore = p->history.size();
    const size_t stringsSizeBefore = p->historyStrings.size();
    p->historyStrings.emplace_back(userTurn);
    p->history.push_back({"user", p->historyStrings.back().c_str()});

    const std::string full = p->applyTemplate(/*addAssistant=*/true);
    p->history.resize(historySizeBefore);
    p->historyStrings.resize(stringsSizeBefore);
    if (full.empty()) return -1;

    const auto tokens = p->tokenize(full, /*addSpecial=*/true);
    if (tokens.empty()) return -1;
    return static_cast<int32_t>(tokens.size());
}

// ---------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------

void Mind::generate(std::string_view userTurn,
                    TokenCallback onToken,
                    DoneCallback onDone,
                    SamplingParams params)
{
    if (!p || !loaded()) {
        GenerationStats stats{};
        stats.failed = true;
        if (p && p->error.empty()) p->error = "mind is not loaded";
        if (onDone) onDone(stats);
        return;
    }
    wait(); // serialize generations

    // lastError() describes the current generation, not a sticky lifetime
    // state. Without this reset, one decode failure marked every later
    // otherwise-successful generation as failed.
    p->error.clear();

    // Append user turn to history.
    const size_t historySizeBefore = p->history.size();
    const size_t historyStringsSizeBefore = p->historyStrings.size();
    p->historyStrings.emplace_back(userTurn);
    p->history.push_back({"user", p->historyStrings.back().c_str()});

    p->cancel.store(false);
    p->running.store(true);

    p->worker = std::thread([this,
                             onToken = std::move(onToken),
                             onDone  = std::move(onDone),
                             params,
                             historySizeBefore,
                             historyStringsSizeBefore]() {
        auto& I = *p;
        GenerationStats stats{};
        std::string assistantOut;

        auto failGeneration = [&](std::string message) {
            I.error = std::move(message);
            stats.failed = true;
            I.history.resize(historySizeBefore);
            I.historyStrings.resize(historyStringsSizeBefore);
            I.running.store(false);
            if (onDone) onDone(stats);
        };

        auto cancelGeneration = [&]() {
            stats.stoppedByUser = true;
            I.history.resize(historySizeBefore);
            I.historyStrings.resize(historyStringsSizeBefore);
            I.running.store(false);
            if (onDone) onDone(stats);
        };

        if (I.cfg.remoteChat) {
            std::vector<ChatMessage> messages;
            messages.reserve(I.history.size() + 1);
            if (!I.systemPrompt.empty()) messages.push_back({"system", I.systemPrompt});
            for (const auto& turn : I.history) messages.push_back({turn.role, turn.content});
            detail::StreamingTextBuffer stream(params.stopStrings);
            const auto deliver = [&](const std::string& piece) {
                if (piece.empty() || I.cancel.load()) return;
                assistantOut += piece;
                if (onToken) onToken(piece);
            };
            try {
                stats = I.cfg.remoteChat->complete(messages, params,
                    [&](std::string_view piece) { deliver(stream.push(piece)); },
                    [&]() { return I.cancel.load() || stream.stopped(); }, I.error);
            } catch (...) {
                failGeneration("API adapter failed");
                return;
            }
            if (stream.stopped() && !I.cancel.load()) {
                stats.failed = false;
                stats.stoppedByUser = false;
                stats.stoppedByStop = true;
                I.error.clear();
            }
            if (I.cancel.load()) stats.stoppedByUser = true;
            if (!stats.stoppedByUser && !stats.failed) deliver(stream.finish());
            if (!stats.stoppedByUser && !stats.failed && !assistantOut.empty()) {
                I.historyStrings.emplace_back(std::move(assistantOut));
                I.history.push_back({"assistant", I.historyStrings.back().c_str()});
            } else {
                if (!stats.stoppedByUser && !stats.failed && !stats.stoppedByStop) {
                    stats.failed = true;
                    I.error = "API returned no answer text";
                }
                I.history.resize(historySizeBefore);
                I.historyStrings.resize(historyStringsSizeBefore);
            }
            I.running.store(false);
            if (onDone) onDone(stats);
            return;
        }

        auto t_prompt_start = std::chrono::steady_clock::now();

        // Apply template with add_assistant=true so the model is primed
        // to produce assistant tokens.
        std::string full = I.applyTemplate(/*addAssistant=*/true);
        if (full.empty()) {
            failGeneration("chat template produced empty prompt");
            return;
        }

        auto prompt_toks = I.tokenize(full, /*addSpecial=*/true);
        if (prompt_toks.empty()) {
            failGeneration("tokenize failed");
            return;
        }
        stats.promptTokens = (int32_t)prompt_toks.size();

        // Protect the reply lane before llama_decode. Previously an oversized
        // RAG/history prompt filled the whole context and failed only after a
        // partial or empty response had already streamed to the UI.
        const int32_t nCtx = static_cast<int32_t>(llama_n_ctx(I.ctx));
        const int32_t generationRoom = nCtx - stats.promptTokens;
        const int32_t requestedLimit = std::max<int32_t>(1, params.maxTokens);
        const int32_t minimumRoom =
            std::min<int32_t>(requestedLimit, 32);
        if (generationRoom < minimumRoom) {
            failGeneration(
                "prompt leaves insufficient context for a model reply");
            return;
        }
        const int32_t generationLimit =
            std::min<int32_t>(requestedLimit, generationRoom);

        // applyTemplate() rebuilds the complete role history every turn.
        // Decode it into a clean KV arena as one coherent prompt; appending
        // that full transcript after the previous KV contents duplicated old
        // turns and made direct multi-turn Mind users overflow unpredictably.
        llama_memory_clear(llama_get_memory(I.ctx), /*data=*/true);

        // Decode the prompt -- in chunks of n_batch. llama.cpp asserts
        // GGML_ASSERT(n_tokens_all <= cparams.n_batch) so a >n_batch-token
        // prompt (typical with RAG context) would crash if we tried to
        // decode it in one shot. Match the chunk size to whatever
        // n_batch the context was created with (512 on CPU, 2048 on GPU).
        const int32_t nBatch = (int32_t)llama_n_batch(I.ctx);
        const auto prefill = detail::decodePromptBatches(
            prompt_toks.size(), nBatch > 0 ? static_cast<size_t>(nBatch) : 0U,
            [&]() { return I.cancel.load(std::memory_order_relaxed); },
            [&](size_t cursor, size_t count) {
                llama_batch batch = llama_batch_get_one(
                    prompt_toks.data() + cursor, static_cast<int32_t>(count));
                return llama_decode(I.ctx, batch) == 0;
            });
        stats.promptMillis = millis_since(t_prompt_start);
        if (prefill == detail::PromptDecodeResult::Cancelled) {
            cancelGeneration();
            return;
        }
        if (prefill == detail::PromptDecodeResult::Failed) {
            failGeneration("llama_decode failed for prompt chunk");
            return;
        }

        // Sampler chain for this generation.
        llama_sampler* smpl = I.buildSampler(params);

        // Streaming loop.
        auto t_gen_start = std::chrono::steady_clock::now();
        int32_t generated = 0;
        llama_token tok;

        // History and the callback consume the same confirmed bytes. Keep a
        // possible stop-marker prefix (and incomplete UTF-8 codepoint) pending
        // until a later token disambiguates it; callbacks cannot retract text.
        detail::StreamingTextBuffer stream(params.stopStrings);
        auto emitConfirmed = [&](const std::string& text) {
            assistantOut.append(text);
            if (!text.empty() && onToken) onToken(text);
        };

        while (generated < generationLimit) {
            if (I.cancel.load()) {
                stats.stoppedByUser = true;
                break;
            }

            // llama_sampler_sample() applies the chain and accepts the chosen
            // token. Accepting it again corrupts stateful samplers such as a
            // grammar (and double-counts repetition/DRY history).
            tok = llama_sampler_sample(smpl, I.ctx, -1);

            if (llama_vocab_is_eog(I.vocab, tok)) break;

            emitConfirmed(stream.push(I.tokenToPiece(tok)));
            if (I.cancel.load(std::memory_order_relaxed)) {
                stats.stoppedByUser = true;
                break;
            }
            if (stream.stopped()) {
                stats.stoppedByStop = true;
                break;
            }

            // Next batch: just the one new token.
            llama_batch batch = llama_batch_get_one(&tok, 1);
            if (llama_decode(I.ctx, batch) != 0) {
                I.error = "llama_decode failed mid-generation";
                break;
            }
            ++generated;
        }
        if (I.cancel.load(std::memory_order_relaxed)) stats.stoppedByUser = true;
        // Partial stop prefixes are real text at a normal EOF/token limit;
        // cancellation/failure must not publish previously withheld fragments.
        if (!stats.stoppedByUser && I.error.empty()) emitConfirmed(stream.finish());
        if (I.cancel.load(std::memory_order_relaxed)) stats.stoppedByUser = true;

        if (generated >= generationLimit) stats.stoppedByLimit = true;

        stats.generatedTokens = generated;
        stats.generateMillis  = millis_since(t_gen_start);
        stats.failed          = !I.error.empty();

        llama_sampler_free(smpl);

        // Record the assistant turn so the next generate() has context -- but
        // NOT after a mid-generation decode failure: committing the truncated
        // reply would poison the next turn's history/KV state (QA-swarm). The
        // failure is reported via stats.failed and lastError().
        if (I.error.empty() && !stats.stoppedByUser) {
            I.historyStrings.emplace_back(std::move(assistantOut));
            I.history.push_back({"assistant", I.historyStrings.back().c_str()});
        } else {
            I.history.resize(historySizeBefore);
            I.historyStrings.resize(historyStringsSizeBefore);
        }

        I.running.store(false);
        if (onDone) onDone(stats);
    });
}

} // namespace armistice::mind
