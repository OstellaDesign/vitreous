/*
 * armistice/diffusion/diffusion.h -- C++ wrapper around stable-diffusion.cpp.
 *
 * Sister to armistice::mind. Loads a stable-diffusion model GGUF (SDXL,
 * SD 1.5, SD3, Flux Schnell, etc.) and exposes a single synchronous
 * `generate(prompt) -> QImage` API. Currently used by OVERSEER to
 * paint character portraits without an A1111 dependency.
 *
 * Backend: stable-diffusion.cpp (leejet, ggml-org family). CORE consumes the
 * canonical dynamic ggml family and isolates diffusion and llama search roots
 * by engine and flavor so one profile cannot overwrite or preempt another.
 *
 * Requires ARMISTICE_DIFFUSION=ON at CMake configure time. The DLL is
 * delay-loaded from FERRUM/ENGINES/sd_cpp/bin/.
 *
 * ARMISTICE Protocol // CORE / DIFFUSION
 * AUTHOR: Star Seeker
 */

#pragma once

#include <QImage>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>
#include <string>

namespace armistice::diffusion {

/* On-load weight quantization. The wtype field in stable-diffusion.cpp's
 * sd_ctx_params triggers a FULL conversion of the model weights into
 * the requested format at LOAD time. For a 6.5GB FP16 safetensors that
 * conversion can take many minutes -- it's not the in-place trick the
 * name suggests. PRE-CONVERTING the model to a GGUF of the desired
 * quant (via sd-cpp's separate `sd-cli --convert` step) is much
 * faster at runtime: load a Q8 GGUF directly = no conversion, just
 * memory-map.
 *
 * Default=load whatever the file already is. If you're VRAM-tight,
 * pre-convert your SDXL safetensors -> Q8 GGUF once and use that
 * file path. */
enum class Quant : int {
    Default = 0,    // no conversion -- load the file as-is (fastest)
    F16     = 1,    // SD_TYPE_F16
    Q4_0    = 2,
    Q4_K    = 12,
    Q5_K    = 13,
    Q8_0    = 8,
};

struct DiffusionConfig {
    /* For all-in-one models (SDXL/Flux/SD3 single safetensors), set
     * `ggufPath` and leave the diffusion fields empty -- sd-cpp loads
     * the whole stack from one file.
     *
     * For modular models (Wan 2.x video), the diffusion model ships
     * SEPARATELY from VAE / text encoder / clip_vision, so set
     * `diffusionModelPath` (the main / "low noise" file), `t5xxlPath`,
     * `vaePath`, optionally `clipVisionPath` (for Wan 2.1 i2v/flf2v),
     * and optionally `highNoiseDiffusionPath` (for Wan 2.2 i2v/t2v
     * A14B which uses a two-stage pipeline). Leave `ggufPath` empty in
     * this case -- sd-cpp uses model_path XOR diffusion_model_path. */
    std::string ggufPath;          // all-in-one model (SDXL/Flux/SD3)
    std::string diffusionModelPath; // Wan diffusion (low-noise for 2.2)
    std::string highNoiseDiffusionPath; // Wan 2.2 high-noise companion (optional)
    std::string vaePath;           // optional separate VAE
    std::string t5xxlPath;         // T5-XXL text encoder (REQUIRED for Wan/Flux)
    std::string clipVisionPath;    // CLIP-Vision (REQUIRED for Wan 2.1 i2v/flf2v)
    int32_t     threads    = -1;   // -1 = auto (physical cores)
    bool        flashAttn  = true; // big perf win on modern GPUs
    bool        verbose    = false;
    bool        offloadToCpu = false;          // diffusion weights -> CPU between calls
    bool        keepClipOnCpu = false;         // T5XXL stays on CPU permanently (huge VRAM win for Wan)
    bool        keepVaeOnCpu  = false;         // VAE stays on CPU until decode
    bool        freeParamsImmediately = false; // free weights after each gen (single-shot mode)
    /* Direct-conv kernel flags. sd-cpp's default path uses im2col + matmul
     * which is portable but loses ~25-40% throughput on modern GPUs vs
     * direct conv2d. These flags route through the direct kernel where
     * the backend supports it; safe to leave true on Ada/Hopper CUDA
     * (the user's 4080 Super) where they're a clean speedup. */
    bool        diffusionConvDirect = false;
    bool        vaeConvDirect       = false;
    /* Default = no conversion. Set explicitly only if you want sd-cpp
     * to convert the model on load (slow for FP16 safetensors -- prefer
     * pre-converting to a Q* GGUF and loading that). */
    Quant       quant      = Quant::Default;
};

/* Sampler / scheduler choice. Mirrors stable-diffusion.cpp's enums but
 * exposed under our names so the wrapper stays self-contained. */
enum class Sampler : int {
    Default        = -1,    // use sd_get_default_sample_method
    Euler          = 0,
    EulerA         = 1,
    Heun           = 2,
    Dpm2           = 3,
    DpmppS         = 4,
    DpmppM         = 5,     // DPM++ 2M -- canonical SDXL choice
    DpmppMv2       = 6,
    Lcm            = 9,
};

enum class Scheduler : int {
    Default      = -1,
    Discrete     = 0,
    Karras       = 1,       // canonical SDXL pairing with DPM++ 2M
    Exponential  = 2,
    Lcm          = 9,
};

/* Image-to-video / first-last-frame-to-video parameters. The video
 * models supported by stable-diffusion.cpp (Wan 2.x, SVD, HunyuanVideo,
 * Wan FLF2V) all want a single conditioning image (and optionally an
 * end-frame for FLF2V). The model generates a fixed number of frames;
 * each is a full-color image. The wrapper returns them as a vector
 * of QImages so the studio can stream them into a frame-strip viewport. */
/* DiT-class cache modes (Wan / Flux / SD3). Skip redundant compute on
 * later sampling steps by reusing cached intermediate residuals. The
 * default DiTCache (= sd-cpp's "cache-dit", combined DBCache + TaylorSeer)
 * cuts wallclock 30-50% on Wan video gen with no visible quality loss
 * past warmup. Set None to disable. */
enum class CacheMode : int {
    None       = 0,
    EasyCache  = 1,
    UCache     = 2,
    DbCache    = 3,
    TaylorSeer = 4,
    DiTCache   = 5,   // combined DBCache + TaylorSeer (recommended for Wan)
    Spectrum   = 6,
};

struct VideoGenParams {
    std::string prompt;
    std::string negativePrompt;
    QImage      initImage;        // REQUIRED for i2v -- the conditioning frame
    QImage      endImage;         // OPTIONAL -- for first-last-frame models
    int32_t     width    = 480;
    int32_t     height   = 832;
    int32_t     frames   = 49;    // Wan 2.2 i2v default; SVD wants 14 or 25
    int32_t     steps    = 20;
    float       cfgScale = 5.0f;
    int64_t     seed     = -1;
    Sampler     sampler   = Sampler::Default;
    Scheduler   scheduler = Scheduler::Default;
    /* Wan-recommended timestep flow shift. 3.0 is the reference value
     * from sd-cpp's Wan examples; 0 means "let sd-cpp pick its default"
     * (which is fine for non-Wan video models that don't use this knob). */
    float       flowShift = 0.0f;
    /* Cache acceleration for DiT models. Applies to Wan video gen and
     * Flux/SD3 still gen. Default None = standard sampling. */
    CacheMode   cacheMode             = CacheMode::None;
    float       cacheThreshold        = 0.08f;   // L1 residual reuse threshold
    int32_t     cacheWarmupSteps      = 4;       // skip caching for first N steps
};

struct GenParams {
    std::string prompt;
    std::string negativePrompt;
    /* SDXL-native portrait dimensions. SDXL was trained on 1024x1024
     * latent area; portraits at 832x1216 (3:4 ratio, ~1024x1024 area)
     * are the canonical choice. SD 1.5 era 512x768 produces blurry
     * SDXL output -- the model is undertrained at that resolution. */
    int32_t     width    = 832;
    int32_t     height   = 1216;
    /* 28 steps is the sweet spot for SDXL fine-tunes: past that the
     * marginal quality gain doesn't pay for the latency. Below 20 the
     * detail starts to fall apart. */
    int32_t     steps    = 28;
    /* CFG 5.5 reads as natural-but-on-prompt for photoreal SDXL fine-
     * tunes (Juggernaut, RealVisXL). Higher CFG (8+) overcooks the
     * subject; lower (3-) drifts off-prompt. Adjust per-checkpoint:
     * Illustrious / NovaFurry want 6-7, Flux wants 1 (special case). */
    float       cfgScale = 5.5f;
    int64_t     seed     = -1;      // -1 = random per-call
    Sampler     sampler   = Sampler::DpmppM;
    Scheduler   scheduler = Scheduler::Karras;
};

class Diffusion {
public:
    explicit Diffusion(const DiffusionConfig& cfg);
    ~Diffusion();

    Diffusion(const Diffusion&) = delete;
    Diffusion& operator=(const Diffusion&) = delete;

    /** Returns true if the model loaded successfully. */
    bool loaded() const;
    const std::string& lastError() const;

    /** Synchronous generate. Returns a populated QImage on success
     *  (Format_RGB888, width x height), or null QImage on failure
     *  (caller checks isNull()). Sets *err if non-null on failure. */
    QImage generate(const GenParams& params, std::string* err = nullptr);

    /** Synchronous video generate. Loads a video model (must
     *  sd_ctx_supports_video_generation() == true), conditions on
     *  initImage (and optionally endImage), produces `frames`
     *  generated frames as a QVector<QImage> in temporal order.
     *  Returns empty vector on failure; sets *err if non-null. */
    QVector<QImage> generateVideo(const VideoGenParams& params,
                                  std::string* err = nullptr);

    /** True iff the loaded model supports video generation (i.e. it's
     *  Wan / SVD / HunyuanVideo / etc., not a still-image SDXL/Flux).
     *  EidolonStudio uses this to gate the GO button. */
    bool supportsVideo() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

/** One-time global init: installs SD log hook, sets DLL search path
 *  to FERRUM/ENGINES/sd_cpp/bin/. Idempotent. */
void initBackend(bool verbose = false);

/** Optional explicit shutdown. Auto-runs at process exit. */
void shutdownBackend();

/** Step-progress callback. Fires from sd-cpp's per-iteration hook for
 *  every sampling step during generate() / generateVideo(). Args:
 *    step       -- 1-indexed current step number
 *    totalSteps -- target step count for this generation
 *    secPerIt   -- seconds elapsed for the most recent iteration
 *  The callback runs on the SAME thread that called generate*; the
 *  Eidolon worker installs a callback that emits a Qt signal, so the
 *  studio gets live "step 7/10 (1.4 s/it)" updates instead of staring
 *  at a frozen UI for 25 s per chunk wondering if anything's happening.
 *
 *  Setter is global / thread-safe; only one callback is active at a
 *  time. Pass an empty function to clear. */
using ProgressCb = std::function<void(int step, int totalSteps, float secPerIt)>;
void setProgressCallback(ProgressCb cb);

}  // namespace armistice::diffusion
