/*
 * armistice/diffusion/diffusion.cpp -- stable-diffusion.cpp wrapper impl.
 *
 * Loads the model via new_sd_ctx(), generates via generate_image(),
 * converts the returned sd_image_t (RGB byte buffer) to QImage, frees
 * the SD image. No streaming -- SD is one-shot per call.
 *
 * ARMISTICE Protocol // CORE / DIFFUSION
 */

#include "armistice/diffusion/diffusion.h"

#include "armistice/armistice_logging.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0602
    #elif _WIN32_WINNT < 0x0602
    #undef _WIN32_WINNT
    #define _WIN32_WINNT 0x0602
    #endif
    #include <windows.h>
#endif

#include "stable-diffusion.h"

namespace armistice::diffusion {

namespace {

std::atomic<bool> g_backend_ready{false};
std::atomic<bool> g_verbose{false};
std::mutex        g_backend_mutex;
std::string       g_backend_error;

#if defined(_WIN32) && defined(ARMISTICE_DIFFUSION_BIN_DIR)
DLL_DIRECTORY_COOKIE g_diffusion_dll_cookie = nullptr;
#if defined(ARMISTICE_CUDA_BIN_DIR)
DLL_DIRECTORY_COOKIE g_diffusion_cuda_dll_cookie = nullptr;
#endif

bool isDllDirectory(const wchar_t* path) {
    const DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES
        && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

void removeDllDirectoryCookie(DLL_DIRECTORY_COOKIE& cookie, const char* label) {
    if (!cookie) return;
    if (!RemoveDllDirectory(cookie)) {
        LOG_ERR("[sd-cpp] RemoveDllDirectory for %s failed (Win32 %lu)",
                label, static_cast<unsigned long>(GetLastError()));
    }
    cookie = nullptr;
}

void removeDiffusionDllDirectories() {
#if defined(ARMISTICE_CUDA_BIN_DIR)
    removeDllDirectoryCookie(g_diffusion_cuda_dll_cookie, "CUDA runtime");
#endif
    removeDllDirectoryCookie(g_diffusion_dll_cookie, "Diffusion runtime");
}

bool installDiffusionDllDirectory() {
    if (!isDllDirectory(ARMISTICE_DIFFUSION_BIN_DIR)) {
        g_backend_error = "Diffusion runtime directory is missing or not a directory";
        return false;
    }
#if defined(ARMISTICE_CUDA_BIN_DIR)
    if (!isDllDirectory(ARMISTICE_CUDA_BIN_DIR)) {
        g_backend_error = "CUDA runtime directory is missing or not a directory";
        return false;
    }
#endif
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
        g_backend_error = "SetDefaultDllDirectories failed (Win32 "
            + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!g_diffusion_dll_cookie) {
        g_diffusion_dll_cookie = AddDllDirectory(ARMISTICE_DIFFUSION_BIN_DIR);
        if (!g_diffusion_dll_cookie) {
            g_backend_error = "AddDllDirectory for Diffusion failed (Win32 "
                + std::to_string(GetLastError()) + ")";
            return false;
        }
    }
#if defined(ARMISTICE_CUDA_BIN_DIR)
    if (!g_diffusion_cuda_dll_cookie) {
        g_diffusion_cuda_dll_cookie = AddDllDirectory(ARMISTICE_CUDA_BIN_DIR);
        if (!g_diffusion_cuda_dll_cookie) {
            g_backend_error = "AddDllDirectory for CUDA runtime failed (Win32 "
                + std::to_string(GetLastError()) + ")";
            removeDiffusionDllDirectories();
            return false;
        }
    }
#endif
    return true;
}
#endif

/* Step-progress sink. sd-cpp calls the registered C function from the
 * thread driving generate*; we forward into a std::function so callers
 * (EidolonWorker) can install Qt-emitting lambdas. The mutex guards
 * the function-pointer swap; the call itself releases the lock before
 * dispatching so callbacks can be expensive without serializing future
 * progress ticks. */
std::mutex     g_progress_mutex;
ProgressCb     g_progress_fn;

void sd_progress_sink(int step, int steps, float time, void* /*data*/) {
    ProgressCb fn;
    {
        std::lock_guard<std::mutex> lock(g_progress_mutex);
        fn = g_progress_fn;
    }
    if (fn) fn(step, steps, time);
}

void sd_log_sink(enum sd_log_level_t level, const char* text, void* /*data*/) {
    if (!text) return;
    if (g_verbose.load(std::memory_order_relaxed) ||
        level == SD_LOG_WARN || level == SD_LOG_ERROR) {
        // Strip trailing newline that SD emits.
        size_t n = std::strlen(text);
        std::string s(text, n);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (!s.empty()) {
            if (level == SD_LOG_ERROR)      LOG_ERR( "[sd-cpp] %s", s.c_str());
            else if (level == SD_LOG_WARN)  LOG_WARN("[sd-cpp] %s", s.c_str());
            else                            LOG_INFO("[sd-cpp] %s", s.c_str());
        }
    }
}

}  // namespace

void initBackend(bool verbose) {
    std::lock_guard<std::mutex> lock(g_backend_mutex);
    g_verbose.store(verbose, std::memory_order_relaxed);
    if (g_backend_ready.load(std::memory_order_acquire)) return;
    g_backend_error.clear();

#if defined(_WIN32) && defined(ARMISTICE_DIFFUSION_BIN_DIR)
    // Retain a dedicated user-directory cookie for the backend lifetime.
    // Mind retains its own cookie, so initializing either backend no longer
    // mutates or invalidates the other's process-wide search state.
    if (!installDiffusionDllDirectory()) {
        LOG_ERR("[sd-cpp] backend init refused: %s", g_backend_error.c_str());
        return;
    }
#endif

    sd_set_log_callback(sd_log_sink, nullptr);
    sd_set_progress_callback(sd_progress_sink, nullptr);
    g_backend_ready.store(true, std::memory_order_release);
}

void setProgressCallback(ProgressCb cb) {
    std::lock_guard<std::mutex> lock(g_progress_mutex);
    g_progress_fn = std::move(cb);
}

void shutdownBackend() {
    std::lock_guard<std::mutex> lock(g_backend_mutex);
    g_backend_ready.store(false, std::memory_order_release);
    // stable-diffusion.cpp doesn't expose a global shutdown -- per-ctx
    // free_sd_ctx() is enough. The DLL search cookie is still ours to release.
#if defined(_WIN32) && defined(ARMISTICE_DIFFUSION_BIN_DIR)
    removeDiffusionDllDirectories();
#endif
}

// ── Diffusion::Impl ────────────────────────────────────────────────────

struct Diffusion::Impl {
    sd_ctx_t*    ctx = nullptr;
    std::string  lastErr;
    DiffusionConfig cfg;
};

Diffusion::Diffusion(const DiffusionConfig& cfg) : p(std::make_unique<Impl>()) {
    p->cfg = cfg;
    initBackend(cfg.verbose);
    if (!g_backend_ready.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(g_backend_mutex);
        p->lastErr = g_backend_error.empty()
            ? "stable-diffusion backend initialization failed"
            : g_backend_error;
        return;
    }

    if (cfg.ggufPath.empty() && cfg.diffusionModelPath.empty()) {
        p->lastErr = "DiffusionConfig: need either ggufPath (all-in-one) "
                     "or diffusionModelPath (modular, e.g. Wan)";
        return;
    }

    sd_ctx_params_t params;
    sd_ctx_params_init(&params);

    /* sd-cpp distinguishes:
     *   - model_path           -- all-in-one checkpoint (SDXL / SD3 / Flux dev)
     *   - diffusion_model_path -- modular pipeline's diffusion weights only;
     *                             VAE + text encoder must be supplied
     *                             separately (Wan, some Flux setups)
     * Pick whichever the caller filled in. */
    if (!cfg.ggufPath.empty()) {
        params.model_path = cfg.ggufPath.c_str();
    }
    if (!cfg.diffusionModelPath.empty()) {
        params.diffusion_model_path = cfg.diffusionModelPath.c_str();
    }
    if (!cfg.highNoiseDiffusionPath.empty()) {
        params.high_noise_diffusion_model_path = cfg.highNoiseDiffusionPath.c_str();
    }
    params.vae_path           = cfg.vaePath.empty()        ? nullptr : cfg.vaePath.c_str();
    params.t5xxl_path         = cfg.t5xxlPath.empty()      ? nullptr : cfg.t5xxlPath.c_str();
    params.clip_vision_path   = cfg.clipVisionPath.empty() ? nullptr : cfg.clipVisionPath.c_str();
    params.n_threads          = cfg.threads;
    params.flash_attn         = cfg.flashAttn;
    params.diffusion_flash_attn = cfg.flashAttn;
    /* Wan 14B FP8 needs ~14GB VRAM for the diffusion model alone; on
     * 16GB cards (4080 Super) you must offload to CPU or it OOMs the
     * second the t5xxl + vae try to fit alongside. The two CLIP/VAE
     * pinning flags are independent of the diffusion offload -- they
     * keep those auxiliary models permanently on CPU so VRAM is reserved
     * for the diffusion sampler. T5XXL Q8 is 6GB on its own; pinning it
     * to CPU is the single biggest VRAM win for Wan on consumer cards. */
    params.offload_params_to_cpu   = cfg.offloadToCpu;
    params.keep_clip_on_cpu        = cfg.keepClipOnCpu;
    params.keep_vae_on_cpu         = cfg.keepVaeOnCpu;
    params.free_params_immediately = cfg.freeParamsImmediately;
    params.diffusion_conv_direct   = cfg.diffusionConvDirect;
    params.vae_conv_direct         = cfg.vaeConvDirect;
    /* Weight quantization on load -- SDXL FP16 is 6.5GB; Q8_0 brings
     * it to ~3.5GB at near-lossless quality. Lets a chat Mind coexist
     * comfortably on 16GB cards. Quant::Default leaves the file's
     * native type untouched (sd-cpp's default behaviour). */
    if (cfg.quant != Quant::Default) {
        params.wtype = (enum sd_type_t)(int)cfg.quant;
    }

    /* Defaults for repeated-gen ergonomics:
     *   - vae_decode_only: false (we may want to encode init images later)
     *   - enable_mmap: true (faster cold start, OS pages weights as needed)
     * Note: free_params_immediately is set above from cfg, do NOT
     * stomp it here. */
    params.vae_decode_only         = false;
    params.enable_mmap             = true;

    p->ctx = new_sd_ctx(&params);
    if (!p->ctx) {
        p->lastErr = "new_sd_ctx failed -- check log for SD-side details "
                     "(model file readable? format supported? VRAM?)";
        return;
    }
    const char* loaded = !cfg.ggufPath.empty() ? cfg.ggufPath.c_str()
                                               : cfg.diffusionModelPath.c_str();
    LOG_INFO("diffusion: model loaded -- %s", loaded);
}

Diffusion::~Diffusion() {
    if (p && p->ctx) {
        free_sd_ctx(p->ctx);
        p->ctx = nullptr;
    }
}

bool Diffusion::loaded() const {
    return p && p->ctx != nullptr;
}

const std::string& Diffusion::lastError() const {
    static const std::string empty;
    return p ? p->lastErr : empty;
}

QImage Diffusion::generate(const GenParams& params, std::string* err) {
    if (!loaded()) {
        if (err) *err = "Diffusion not loaded: " + (p ? p->lastErr : std::string());
        return QImage();
    }

    sd_img_gen_params_t gp;
    sd_img_gen_params_init(&gp);

    gp.prompt           = params.prompt.c_str();
    gp.negative_prompt  = params.negativePrompt.c_str();
    gp.width            = params.width;
    gp.height           = params.height;
    gp.sample_params.sample_steps = params.steps;
    gp.sample_params.guidance.txt_cfg = params.cfgScale;
    gp.seed             = params.seed;
    gp.batch_count      = 1;

    /* Sampler / scheduler: caller can override via GenParams; otherwise
     * use the model's defaults (e.g. Flux wants Euler+Discrete, SDXL
     * usually wants Euler-A or DPM++ 2M+Karras, etc.). */
    if (params.sampler == Sampler::Default) {
        gp.sample_params.sample_method = sd_get_default_sample_method(p->ctx);
    } else {
        gp.sample_params.sample_method = (enum sample_method_t)(int)params.sampler;
    }
    if (params.scheduler == Scheduler::Default) {
        gp.sample_params.scheduler = sd_get_default_scheduler(
            p->ctx, gp.sample_params.sample_method);
    } else {
        gp.sample_params.scheduler = (enum scheduler_t)(int)params.scheduler;
    }

    sd_image_t* result = generate_image(p->ctx, &gp);
    if (!result) {
        if (err) *err = "generate_image returned null (check log)";
        return QImage();
    }
    if (!result->data || result->width == 0 || result->height == 0) {
        if (err) *err = "generate_image returned empty image";
        if (result) {
            std::free(result->data);
            std::free(result);
        }
        return QImage();
    }

    /* sd_image_t is RGB tightly packed (3 bytes per pixel). Copy into
     * a QImage that owns its own buffer so the caller can free SD's. */
    QImage out((const uchar*)result->data,
               (int)result->width, (int)result->height,
               (int)result->width * 3,
               QImage::Format_RGB888);
    out = out.copy();   // detach from SD-owned buffer

    std::free(result->data);
    std::free(result);

    LOG_INFO("diffusion: generated %dx%d image (steps=%d cfg=%.2f)",
             out.width(), out.height(), params.steps, (double)params.cfgScale);
    return out;
}

bool Diffusion::supportsVideo() const {
    if (!loaded()) return false;
    return sd_ctx_supports_video_generation(p->ctx);
}

namespace {

/* Convert a QImage into a heap-owned RGB sd_image_t. The caller is
 * responsible for free()-ing buf.data when done with the input. SD's
 * sd_image_t expects tightly-packed RGB bytes (3 channels, 8-bit each),
 * so we convert non-RGB888 inputs first. */
struct OwnedSdImage {
    sd_image_t img{};
    bool ownsData = false;
    ~OwnedSdImage() { if (ownsData && img.data) std::free(img.data); }
};

bool qimageToSd(const QImage& src, OwnedSdImage& out) {
    if (src.isNull()) return false;
    QImage rgb = src;
    if (rgb.format() != QImage::Format_RGB888) {
        rgb = rgb.convertToFormat(QImage::Format_RGB888);
    }
    const int w = rgb.width();
    const int h = rgb.height();
    const size_t sz = (size_t)w * (size_t)h * 3u;
    uint8_t* buf = (uint8_t*)std::malloc(sz);
    if (!buf) return false;
    /* QImage may have row stride > w*3 (alignment); copy row-by-row. */
    const int stride = (int)rgb.bytesPerLine();
    for (int y = 0; y < h; ++y) {
        std::memcpy(buf + (size_t)y * (size_t)w * 3,
                    rgb.constScanLine(y),
                    (size_t)w * 3);
    }
    out.img.width   = (uint32_t)w;
    out.img.height  = (uint32_t)h;
    out.img.channel = 3;
    out.img.data    = buf;
    out.ownsData    = true;
    return true;
}

}  // namespace

QVector<QImage> Diffusion::generateVideo(const VideoGenParams& params,
                                         std::string* err) {
    QVector<QImage> out;
    if (!loaded()) {
        if (err) *err = "Diffusion not loaded: " + (p ? p->lastErr : std::string());
        return out;
    }
    if (!sd_ctx_supports_video_generation(p->ctx)) {
        if (err) *err = "loaded model does not support video generation "
                        "(it's a still-image model, not Wan / SVD / Hunyuan / etc.)";
        return out;
    }
    if (params.initImage.isNull()) {
        if (err) *err = "VideoGenParams.initImage is required for i2v";
        return out;
    }

    OwnedSdImage initOwned, endOwned;
    if (!qimageToSd(params.initImage, initOwned)) {
        if (err) *err = "could not convert initImage to sd_image_t";
        return out;
    }
    const bool haveEnd = !params.endImage.isNull();
    if (haveEnd && !qimageToSd(params.endImage, endOwned)) {
        if (err) *err = "could not convert endImage to sd_image_t";
        return out;
    }

    sd_vid_gen_params_t vp;
    sd_vid_gen_params_init(&vp);

    vp.prompt          = params.prompt.c_str();
    vp.negative_prompt = params.negativePrompt.c_str();
    vp.init_image      = initOwned.img;
    if (haveEnd) vp.end_image = endOwned.img;
    vp.width           = params.width;
    vp.height          = params.height;
    vp.video_frames    = params.frames;
    vp.seed            = params.seed;
    vp.sample_params.sample_steps           = params.steps;
    vp.sample_params.guidance.txt_cfg       = params.cfgScale;
    if (params.sampler == Sampler::Default) {
        vp.sample_params.sample_method = sd_get_default_sample_method(p->ctx);
    } else {
        vp.sample_params.sample_method = (enum sample_method_t)(int)params.sampler;
    }
    if (params.scheduler == Scheduler::Default) {
        vp.sample_params.scheduler = sd_get_default_scheduler(
            p->ctx, vp.sample_params.sample_method);
    } else {
        vp.sample_params.scheduler = (enum scheduler_t)(int)params.scheduler;
    }
    /* Wan-recommended timestep flow shift. sd-cpp's reference Wan
     * commands all set this to 3.0; leaving it at 0 falls back to
     * sd-cpp's per-model default (which is correct for non-Wan video
     * models that don't use this knob). */
    if (params.flowShift > 0.0f) {
        vp.sample_params.flow_shift = params.flowShift;
    }
    /* Wan 2.x has a high-noise + low-noise stage. The Mixture-of-Experts
     * boundary is set per-model; sd-cpp picks a sane default in
     * sd_vid_gen_params_init so we don't override here. */

    /* Cache acceleration. ONLY touch vp.cache when caller explicitly
     * asked for a non-None mode; otherwise leave whatever
     * sd_vid_gen_params_init() set, since that's the path that worked
     * at the prior ~1.5 s/it baseline. (Calling sd_cache_params_init
     * unconditionally was overwriting good defaults and tanking
     * throughput on subsequent video gens by 30x+.) */
    if (params.cacheMode != CacheMode::None) {
        sd_cache_params_init(&vp.cache);
        vp.cache.mode = (enum sd_cache_mode_t)(int)params.cacheMode;
        vp.cache.residual_diff_threshold = params.cacheThreshold;
        vp.cache.max_warmup_steps        = params.cacheWarmupSteps;
    }

    int frameCountOut = 0;
    sd_image_t* result = generate_video(p->ctx, &vp, &frameCountOut);
    if (!result || frameCountOut <= 0) {
        if (err) *err = "generate_video returned no frames (check log)";
        if (result) {
            for (int i = 0; i < frameCountOut; ++i) std::free(result[i].data);
            std::free(result);
        }
        return out;
    }

    out.reserve(frameCountOut);
    for (int i = 0; i < frameCountOut; ++i) {
        if (!result[i].data || result[i].width == 0 || result[i].height == 0) {
            std::free(result[i].data);
            continue;
        }
        QImage frame((const uchar*)result[i].data,
                     (int)result[i].width, (int)result[i].height,
                     (int)result[i].width * 3,
                     QImage::Format_RGB888);
        out.append(frame.copy());
        std::free(result[i].data);
    }
    std::free(result);

    LOG_INFO("diffusion: generated video %dx%d x %d frames (steps=%d cfg=%.2f)",
             params.width, params.height, (int)out.size(),
             params.steps, (double)params.cfgScale);
    return out;
}

}  // namespace armistice::diffusion
