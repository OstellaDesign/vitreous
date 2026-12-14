/*
 * FORGE COMMON -- Shared infrastructure implementation.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#include "atomic_file.h"
#include "forge_common.h"
#include <limits.h>

/* stb_image_write implementation lives here (stb_image.h implementation
 * is provided by core/armistice_io.c -- we only include the declarations). */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <stb_image.h>

/* =========================================================================
 * IMAGE OUTPUT
 * ========================================================================= */

int write_png(const char *filename, int width, int height, const unsigned char *rgb_data) {
    unsigned char *encoded = NULL;
    char *temporary = NULL;
    FILE *fp = NULL;
    int encoded_size = 0;
    int result = 0;
    int stride;

    /* stb accumulates up to 128 per scanline byte into int and grows a
     * signed-size zlib buffer. Cap filtered input at 512 MiB before encoding. */
    if (!filename || !*filename || !rgb_data || width <= 0 || height <= 0
        || width > INT_MAX / (3 * 128)) return 0;
    stride = width * 3;
    if (height > (512 * 1024 * 1024) / (stride + 1)) return 0;

    /* Identical encoder/arguments to stbi_write_png; only publication changes. */
    encoded = stbi_write_png_to_mem(rgb_data, stride, width, height, 3,
                                    &encoded_size);
    if (!encoded || encoded_size <= 0) goto cleanup;
    if (!io_open_unique_temp(filename, &temporary, &fp)) goto cleanup;
    if (!io_write_exact(fp, encoded, (size_t)encoded_size)) goto cleanup;
    if (!io_commit_atomic_file(&fp, temporary, filename)) goto cleanup;
    result = 1;

cleanup:
    if (fp) fclose(fp);
    if (!result) io_remove_temp(temporary);
    free(temporary);
    STBIW_FREE(encoded);
    return result;
}

/* =========================================================================
 * COLOR UTILITIES
 * ========================================================================= */

void hsv_to_rgb(double h, double s, double v, double *r, double *g, double *b) {
    if (s <= 0.0) { *r = *g = *b = v; return; }

    double hh = fmod(h, 1.0) * 6.0;
    int i = (int)hh;
    double ff = hh - i;
    double p = v * (1.0 - s);
    double q = v * (1.0 - s * ff);
    double t = v * (1.0 - s * (1.0 - ff));

    switch (i) {
        case 0: *r = v; *g = t; *b = p; break;
        case 1: *r = q; *g = v; *b = p; break;
        case 2: *r = p; *g = v; *b = t; break;
        case 3: *r = p; *g = q; *b = v; break;
        case 4: *r = t; *g = p; *b = v; break;
        default: *r = v; *g = p; *b = q; break;
    }
}

void entity_color(double alpha, double mu, double eps, double *r, double *g, double *b) {
    /* Golden angle hue -- used by newer forges (Mirror, Filament, Bloom, Fractal) */
    double hue = fmod(fabs(alpha) * 0.618033988749895, 1.0);
    double sat = fmin(1.0, fmax(0.3, fabs(eps) * 0.5 + 0.3));
    double val = fmin(1.0, fmax(0.3, fabs(mu) * 0.15 + 0.4));
    hsv_to_rgb(hue, sat, val, r, g, b);
}

void math_color(double alpha, double mu, double *r, double *g, double *b) {
    /* get_math_color -- canonical ARMISTICE color from alchemical_forge.py */
    /* Used by OG forges: Ores, Terra, Loom, Coils, Resonance, Roots, Elixir */
    double hue = fmod(fabs(alpha) * 0.15, 1.0);
    double sat = 0.4 + fmod(fabs(mu) * 0.05, 0.6);
    hsv_to_rgb(hue, sat, 1.0, r, g, b);
}

void log_normalize(float *density, int width, int height) {
    float max_val = 0.0f;
    int total = width * height;

    for (int i = 0; i < total; i++) {
        if (density[i] > max_val) max_val = density[i];
    }

    if (max_val <= 0.0f) return;

    double log_max = log((double)max_val + 1.0);
    for (int i = 0; i < total; i++) {
        double v = log((double)density[i] + 1.0) / log_max;
        density[i] = (float)sqrt(v);  /* sqrt for gamma-like contrast */
    }
}

/* Separable 1D Gaussian blur on a row of length n into dst. radius = ceil(4σ).
 * Border samples are treated as zero (mode='constant', cval=0) — matches
 * scipy.ndimage.gaussian_filter's default for the Ananke renderers. */
static void fc_blur_1d(const float *src, float *dst, int n, int stride,
                       const double *kernel, int radius) {
    for (int i = 0; i < n; ++i) {
        double acc = 0.0;
        for (int k = -radius; k <= radius; ++k) {
            const int j = i + k;
            if (j < 0 || j >= n) continue;
            acc += (double)src[j * stride] * kernel[k + radius];
        }
        dst[i * stride] = (float)acc;
    }
}

void fc_gaussian_blur(float *grid, int width, int height, double sigma) {
    if (sigma <= 0.0 || width <= 0 || height <= 0) return;

    /* Build the 1D Gaussian kernel, truncated at 4σ. */
    int radius = (int)ceil(sigma * 4.0);
    if (radius < 1) radius = 1;
    int klen = 2 * radius + 1;
    double *kernel = (double *)malloc(sizeof(double) * (size_t)klen);
    if (!kernel) return;
    const double inv2s2 = 1.0 / (2.0 * sigma * sigma);
    double ksum = 0.0;
    for (int k = -radius; k <= radius; ++k) {
        kernel[k + radius] = exp(-(double)(k * k) * inv2s2);
        ksum += kernel[k + radius];
    }
    for (int k = 0; k < klen; ++k) kernel[k] /= ksum;

    /* Scratch buffer for separable pass output. */
    float *tmp = (float *)malloc(sizeof(float) * (size_t)width * (size_t)height);
    if (!tmp) { free(kernel); return; }

    /* Horizontal pass: rows of grid -> tmp. */
    for (int y = 0; y < height; ++y) {
        fc_blur_1d(grid + (size_t)y * width, tmp + (size_t)y * width,
                   width, 1, kernel, radius);
    }
    /* Vertical pass: columns of tmp -> grid. */
    for (int x = 0; x < width; ++x) {
        fc_blur_1d(tmp + x, grid + x, height, width, kernel, radius);
    }

    free(tmp);
    free(kernel);
}

void tint_to_rgb(
    const float *intensity, int width, int height,
    double r, double g, double b,
    unsigned char *out_rgb
) {
    int total = width * height;
    for (int i = 0; i < total; i++) {
        double v = (double)intensity[i];
        int idx = i * 3;
        out_rgb[idx + 0] = (unsigned char)(fmin(255.0, v * r * 255.0));
        out_rgb[idx + 1] = (unsigned char)(fmin(255.0, v * g * 255.0));
        out_rgb[idx + 2] = (unsigned char)(fmin(255.0, v * b * 255.0));
    }
}

/* =========================================================================
 * V2 PIPELINE  (canonical Jupyter parity, added 2026-05-05)
 * =========================================================================
 *
 * Adds the missing pipeline steps that diverged the C++ batch path
 * (engine.c::cosmo_density + log_normalize + tint_to_rgb) from the
 * canonical Jupyter notebook output. See ANIMA/COMPLETE/CRUCIBLE/
 * _payload/egregore_render.py egregore_log_normalize_v2 +
 * egregore_blend_jupyter for the Python parity reference.
 * ========================================================================= */

void log_normalize_v2(const float *density, int width, int height,
                      double sigma, double gamma,
                      float *out_H_gamma, float *out_H_norm) {
    int total = width * height;

    /* Copy input to a working buffer so we can blur in place. */
    float *work = (float *)malloc(sizeof(float) * (size_t)total);
    if (!work) return;
    memcpy(work, density, sizeof(float) * (size_t)total);

    /* Step 1: Gaussian pre-blur (sigma=0.7 by default, matches notebook). */
    if (sigma > 0.0) {
        fc_gaussian_blur(work, width, height, sigma);
    }

    /* Step 2: log1p */
    for (int i = 0; i < total; i++) {
        work[i] = (float)log((double)work[i] + 1.0);
    }

    /* Step 3: normalize by max */
    float max_val = 0.0f;
    for (int i = 0; i < total; i++) {
        if (work[i] > max_val) max_val = work[i];
    }
    if (max_val <= 0.0f) {
        memset(out_H_gamma, 0, sizeof(float) * (size_t)total);
        memset(out_H_norm,  0, sizeof(float) * (size_t)total);
        free(work);
        return;
    }
    double inv_max = 1.0 / ((double)max_val + 1e-9);

    /* Step 4: H_norm = log/max ; H_gamma = H_norm ** gamma */
    for (int i = 0; i < total; i++) {
        double n = (double)work[i] * inv_max;
        if (n < 0.0) n = 0.0;
        if (n > 1.0) n = 1.0;
        out_H_norm[i]  = (float)n;
        out_H_gamma[i] = (float)pow(n, gamma);
    }

    free(work);
}

void blend_jupyter(
    const float *H_gamma, const float *H_norm, int width, int height,
    double pri_r, double pri_g, double pri_b,
    double sec_r, double sec_g, double sec_b,
    double void_r, double void_g, double void_b,
    unsigned char *out_rgb
) {
    int total = width * height;
    for (int i = 0; i < total; i++) {
        double hg = (double)H_gamma[i];
        double hn = (double)H_norm[i];
        double core = hn * hn * hn;          /* H_norm ** 3 */

        /* bloom = void * (1 - hg) + sec * hg
           out   = bloom * (1 - core) + pri * core */
        double br = void_r * (1.0 - hg) + sec_r * hg;
        double bg = void_g * (1.0 - hg) + sec_g * hg;
        double bb = void_b * (1.0 - hg) + sec_b * hg;

        double or_ = br * (1.0 - core) + pri_r * core;
        double og  = bg * (1.0 - core) + pri_g * core;
        double ob  = bb * (1.0 - core) + pri_b * core;

        if (or_ < 0.0) or_ = 0.0; if (or_ > 1.0) or_ = 1.0;
        if (og  < 0.0) og  = 0.0; if (og  > 1.0) og  = 1.0;
        if (ob  < 0.0) ob  = 0.0; if (ob  > 1.0) ob  = 1.0;

        int idx = i * 3;
        out_rgb[idx + 0] = (unsigned char)(or_ * 255.0);
        out_rgb[idx + 1] = (unsigned char)(og  * 255.0);
        out_rgb[idx + 2] = (unsigned char)(ob  * 255.0);
    }
}

/* Forward decls for engine.c-side multi-stream functions. */
extern void cosmo_density_streams(
    double alpha, double mu, double eps, double v,
    int n_streams, int n_points,
    double cx, double cy, double half_w, double half_h,
    int width, int height,
    unsigned int seed,
    float *out_density);

extern void cosmo_streams_probe_lens(
    double alpha, double mu, double eps, double v,
    int n_probe_streams, int n_probe_points,
    unsigned int seed,
    double *out_cx, double *out_cy,
    double *out_half_w, double *out_half_h);

int render_egregore_canonical(
    double alpha, double mu, double eps, double v,
    int n_streams, int n_points,
    int width, int height,
    double sigma, double gamma,
    double pri_r, double pri_g, double pri_b,
    double sec_r, double sec_g, double sec_b,
    double void_r, double void_g, double void_b,
    unsigned int seed,
    unsigned char *out_rgb
) {
    /* 1. Adaptive lens probe */
    double cx, cy, hw, hh;
    int n_probe = (n_streams >= 5000) ? 5000 : n_streams;
    cosmo_streams_probe_lens(alpha, mu, eps, v,
                             n_probe, 20, seed,
                             &cx, &cy, &hw, &hh);

    /* 2. Multi-stream density */
    size_t grid_n = (size_t)width * (size_t)height;
    float *density = (float *)calloc(grid_n, sizeof(float));
    if (!density) return 0;
    cosmo_density_streams(alpha, mu, eps, v,
                          n_streams, n_points,
                          cx, cy, hw, hh,
                          width, height, seed,
                          density);

    /* 3. log + gauss + gamma -> H_gamma + H_norm */
    float *H_gamma = (float *)malloc(grid_n * sizeof(float));
    float *H_norm  = (float *)malloc(grid_n * sizeof(float));
    if (!H_gamma || !H_norm) {
        free(density); free(H_gamma); free(H_norm);
        return 0;
    }
    log_normalize_v2(density, width, height, sigma, gamma, H_gamma, H_norm);

    /* 4. PRI/SEC/VOID blend */
    blend_jupyter(H_gamma, H_norm, width, height,
                  pri_r, pri_g, pri_b,
                  sec_r, sec_g, sec_b,
                  void_r, void_g, void_b,
                  out_rgb);

    free(H_norm);
    free(H_gamma);
    free(density);
    return 1;
}

/* =========================================================================
 * DENSITY RENDERING (full pipeline)
 * ========================================================================= */

int render_density_forge(
    const char *output_path,
    double alpha, double mu, double eps,
    int n_iter, int width, int height, double scale,
    int n_warmup
) {
    /* Allocate density grid */
    float *density = (float *)calloc((size_t)width * height, sizeof(float));
    if (!density) return 0;

    /* Compute density */
    cosmo_density(alpha, mu, eps, n_iter, width, height, scale, n_warmup, SACRED_V_VISC, density);

    /* Log-normalize */
    log_normalize(density, width, height);

    /* Get entity color */
    double r, g, b;
    entity_color(alpha, mu, eps, &r, &g, &b);

    /* Tint to RGB */
    unsigned char *rgb = (unsigned char *)malloc((size_t)width * height * 3);
    if (!rgb) { free(density); return 0; }
    tint_to_rgb(density, width, height, r, g, b, rgb);

    /* Write PNG */
    int ok = write_png(output_path, width, height, rgb);

    free(rgb);
    free(density);
    return ok;
}

/* =========================================================================
 * ENTITY / CODEX LOADING
 * ========================================================================= */

Codex *codex_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;

    Codex *codex = (Codex *)malloc(sizeof(Codex));
    codex->capacity = 512;
    codex->count = 0;
    codex->entities = (Entity *)malloc(sizeof(Entity) * codex->capacity);

    char line[1024];
    Entity current;
    int has_name = 0;
    int fields = 0;

    memset(&current, 0, sizeof(Entity));

    while (fgets(line, sizeof(line), f)) {
        /* Parse // [TAG] NAME lines */
        if (strncmp(line, "//", 2) == 0 && strchr(line, '[')) {
            char *bracket_start = strchr(line, '[');
            char *bracket_end = strchr(line, ']');
            if (bracket_start && bracket_end && bracket_end > bracket_start) {
                /* Save previous entity if complete */
                if (has_name && fields == 7) {
                    if (codex->count >= codex->capacity) {
                        codex->capacity *= 2;
                        codex->entities = (Entity *)realloc(codex->entities,
                            sizeof(Entity) * codex->capacity);
                    }
                    codex->entities[codex->count++] = current;
                }

                /* Start new entity */
                memset(&current, 0, sizeof(Entity));
                fields = 0;

                /* Extract tag */
                int tag_len = (int)(bracket_end - bracket_start - 1);
                if (tag_len > 63) tag_len = 63;
                strncpy(current.tag, bracket_start + 1, tag_len);
                current.tag[tag_len] = '\0';

                /* Skip PAGE BREAK and LIBER headers */
                if (strstr(current.tag, "PAGE BREAK") || strstr(current.tag, "LIBER")) {
                    has_name = 0;
                    continue;
                }

                /* Extract name (everything after '] ') */
                char *name_start = bracket_end + 1;
                while (*name_start == ' ') name_start++;
                /* Trim trailing whitespace/newline */
                char *name_end = name_start + strlen(name_start) - 1;
                while (name_end > name_start && (*name_end == '\n' || *name_end == '\r' || *name_end == ' '))
                    name_end--;
                int name_len = (int)(name_end - name_start + 1);
                if (name_len > 255) name_len = 255;
                strncpy(current.name, name_start, name_len);
                current.name[name_len] = '\0';
                has_name = 1;
            }
        }
        /* Parse #define lines */
        else if (strncmp(line, "#define", 7) == 0) {
            char key[32];
            double val;
            if (sscanf(line, "#define %31s %lf", key, &val) == 2) {
                if (strcmp(key, "ALPHA") == 0) { current.alpha = val; fields |= 1; }
                else if (strcmp(key, "MU") == 0) { current.mu = val; fields |= 2; }
                else if (strcmp(key, "EPS") == 0) { current.eps = val; fields |= 4; }
                else if (strcmp(key, "ZOOM") == 0) { current.zoom = val; }
            }
        }
    }

    /* Don't forget the last entity */
    if (has_name && fields == 7) {
        if (codex->count >= codex->capacity) {
            codex->capacity *= 2;
            codex->entities = (Entity *)realloc(codex->entities,
                sizeof(Entity) * codex->capacity);
        }
        codex->entities[codex->count++] = current;
    }

    fclose(f);
    return codex;
}

void codex_free(Codex *codex) {
    if (codex) {
        free(codex->entities);
        free(codex);
    }
}

/* =========================================================================
 * NAME SANITIZATION
 * ========================================================================= */

static int strcasecmp_portable(const char *a, const char *b) {
    while (*a && *b) {
        char ca = (*a >= 'a' && *a <= 'z') ? *a - 32 : *a;
        char cb = (*b >= 'a' && *b <= 'z') ? *b - 32 : *b;
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int strcasestr_portable(const char *haystack, const char *needle) {
    if (!*needle) return 1;
    for (; *haystack; haystack++) {
        const char *h = haystack, *n = needle;
        while (*h && *n) {
            char ch = (*h >= 'a' && *h <= 'z') ? *h - 32 : *h;
            char cn = (*n >= 'a' && *n <= 'z') ? *n - 32 : *n;
            if (ch != cn) break;
            h++; n++;
        }
        if (!*n) return 1;
    }
    return 0;
}

int codex_find_exact(const Codex *codex, const char *name) {
    if (!codex || !name) return -1;
    for (int i = 0; i < codex->count; i++) {
        if (strcasecmp_portable(codex->entities[i].name, name) == 0)
            return i;
    }
    return -1;
}

int codex_find(const Codex *codex, const char *search) {
    if (!codex || !search) return -1;
    /* Try exact match first */
    int exact = codex_find_exact(codex, search);
    if (exact >= 0) return exact;
    /* Fall back to substring */
    for (int i = 0; i < codex->count; i++) {
        if (strcasestr_portable(codex->entities[i].name, search))
            return i;
    }
    return -1;
}

void sanitize_name(const char *input, char *output, int max_len) {
    int j = 0;
    for (int i = 0; input[i] && j < max_len - 1; i++) {
        unsigned char c = (unsigned char)input[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' ||
            (c >= 0xCE && c <= 0xCF)) {  /* Greek UTF-8 range */
            output[j++] = c;
            /* Copy continuation bytes for Greek */
            if (c >= 0xCE && c <= 0xCF && input[i+1]) {
                output[j++] = input[++i];
            }
        } else if (c == ' ' || c == '(' || c == ')' || c == '/' || c == '.') {
            output[j++] = '_';
        }
    }
    /* Trim trailing underscores */
    while (j > 0 && output[j-1] == '_') j--;
    output[j] = '\0';

    /* Uppercase */
    for (int i = 0; output[i]; i++) {
        if (output[i] >= 'a' && output[i] <= 'z')
            output[i] -= 32;
    }
}

/* =========================================================================
 * ARTIFACT PATH
 *
 * Updated 2026-04-14: post Three-Pillars reorg the canonical layout is
 *   {root}/CODEX/ARTIFACTS/CANON/MATERIA/FORGE/{forge_name}/{entity}.png
 * (was ARTIFACTS/MATERIA/FORGE/...). Both helpers below auto-create the
 * forge subdirectory so a fresh checkout / first run JUST WORKS.
 * ========================================================================= */

#ifdef _WIN32
  #include <direct.h>
  #define MKDIR_ONE(p) _mkdir(p)
#else
  #include <sys/stat.h>
  #include <sys/types.h>
  #define MKDIR_ONE(p) mkdir(p, 0755)
#endif


/* Runtime roots never depend on cwd. An explicit invalid override is final. */
static int fc_root_directory(const char *path) {
#ifdef _WIN32
    wchar_t wide[4096];
    DWORD attrs;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 4096))
        return 0;
    attrs = GetFileAttributesW(wide);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
#endif
}
static int fc_valid_root(const char *candidate, char *out, size_t capacity) {
    char root[4096], pillar[4096];
    const char *pillars[] = {"ANIMA", "FERRUM", "CODEX"};
    size_t length, i;
    int n;
    if (!candidate || !(length = strlen(candidate)) || length >= sizeof(root))
        return 0;
    memcpy(root, candidate, length + 1);
    for (i = 0; i < length; ++i) if (root[i] == '\\') root[i] = '/';
#ifdef _WIN32
    if (!((length >= 3 && ((root[0] >= 'A' && root[0] <= 'Z') ||
                           (root[0] >= 'a' && root[0] <= 'z')) &&
           root[1] == ':' && root[2] == '/') ||
          (length > 3 && root[0] == '/' && root[1] == '/'))) return 0;
#else
    if (root[0] != '/') return 0;
#endif
    while (length > 1 && root[length - 1] == '/') root[--length] = '\0';
    if (length >= capacity || !fc_root_directory(root)) return 0;
    for (i = 0; i < 3; ++i) {
        n = snprintf(pillar, sizeof(pillar), "%s/%s", root, pillars[i]);
        if (n < 0 || (size_t)n >= sizeof(pillar) || !fc_root_directory(pillar)) return 0;
    }
    memcpy(out, root, length + 1);
    return 1;
}
int fc_armistice_root(char *out, size_t capacity) {
    char candidate[4096];
    if (!out || !capacity) return 0;
    out[0] = '\0';
#ifdef _WIN32
    {
        wchar_t wide[4096];
        DWORD n, error;
        SetLastError(ERROR_SUCCESS);
        n = GetEnvironmentVariableW(L"ARMISTICE_ROOT", wide, 4096);
        error = GetLastError();
        if (n || error != ERROR_ENVVAR_NOT_FOUND) {
            if (n && n < 4096 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                    wide, -1, candidate, sizeof(candidate), NULL, NULL) &&
                    fc_valid_root(candidate, out, capacity)) return 1;
            fprintf(stderr, "ARMISTICE_ROOT is invalid; set an absolute root containing ANIMA, FERRUM and CODEX.\n");
            return 0;
        }
        n = GetModuleFileNameW(NULL, wide, 4096);
        if (!n || n >= 4096 || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                wide, -1, candidate, sizeof(candidate), NULL, NULL)) candidate[0] = '\0';
    }
#else
    {
        const char *configured = getenv("ARMISTICE_ROOT");
        if (configured) {
            if (fc_valid_root(configured, out, capacity)) return 1;
            fprintf(stderr, "ARMISTICE_ROOT is invalid; set an absolute root containing ANIMA, FERRUM and CODEX.\n");
            return 0;
        }
        candidate[0] = '\0';
#ifdef __linux__
        {
            ssize_t n = readlink("/proc/self/exe", candidate, sizeof(candidate) - 1);
            if (n > 0 && (size_t)n < sizeof(candidate) - 1) candidate[n] = '\0';
            else candidate[0] = '\0';
        }
#endif
    }
#endif
    for (char *p = candidate; *p; ++p) if (*p == '\\') *p = '/';
    for (;;) {
        char *slash = strrchr(candidate, '/');
        if (!slash) break;
        *slash = '\0';
        if (fc_valid_root(candidate, out, capacity)) return 1;
    }
#if ARMISTICE_CANONICAL_PATH_FALLBACK
    if (fc_valid_root("C:/ARMISTICE", out, capacity)) return 1;
#endif
    fprintf(stderr, "No ARMISTICE corpus was found. Configure ARMISTICE_ROOT before rendering.\n");
    return 0;
}

/* Recursively create directory path. Tolerates existing dirs. */
static void mkdir_p(const char *path) {
    if (!path || !*path) return;
    char buf[1024];
    size_t n = strlen(path);
    if (n >= sizeof(buf)) return;
    memcpy(buf, path, n + 1);
    /* Walk separators */
    for (size_t i = 1; i < n; i++) {
        if (buf[i] == '/' || buf[i] == '\\') {
            char saved = buf[i];
            buf[i] = '\0';
            MKDIR_ONE(buf);
            buf[i] = saved;
        }
    }
    MKDIR_ONE(buf);
}

void artifact_path(
    const char *armistice_root,
    const char *forge_name,
    const char *entity_name,
    char *output, int max_len
) {
    char safe[256];
    sanitize_name(entity_name, safe, sizeof(safe));
    char resolved_root[4096];
    const char *root = resolved_root;
    if (!output || max_len <= 0) return;
    output[0] = '\0';
    if (armistice_root && *armistice_root) {
        if (!fc_valid_root(armistice_root, resolved_root, sizeof(resolved_root))) {
            fprintf(stderr, "The requested forge root is invalid.\n");
            return;
        }
    } else if (!fc_armistice_root(resolved_root, sizeof(resolved_root))) return;
    char dir[4096];
    const int n = snprintf(dir, sizeof(dir),
             "%s/CODEX/ARTIFACTS/CANON/MATERIA/FORGE/%s",
             root, forge_name);
    if (n < 0 || (size_t)n >= sizeof(dir)) return;
    mkdir_p(dir);
    if (snprintf(output, max_len, "%s/%s.png", dir, safe) >= max_len)
        output[0] = '\0';
}

void materia_path(
    const char *armistice_root,
    const char *forge_name,
    const char *forge_prefix,
    const char *entity_name,
    char *output, int max_len
) {
    char safe[256];
    sanitize_name(entity_name, safe, sizeof(safe));
    char resolved_root[4096];
    const char *root = resolved_root;
    if (!output || max_len <= 0) return;
    output[0] = '\0';
    if (armistice_root && *armistice_root) {
        if (!fc_valid_root(armistice_root, resolved_root, sizeof(resolved_root))) {
            fprintf(stderr, "The requested forge root is invalid.\n");
            return;
        }
    } else if (!fc_armistice_root(resolved_root, sizeof(resolved_root))) return;
    char dir[4096];
    const int n = snprintf(dir, sizeof(dir),
             "%s/CODEX/ARTIFACTS/CANON/MATERIA/FORGE/%s",
             root, forge_name);
    if (n < 0 || (size_t)n >= sizeof(dir)) return;
    mkdir_p(dir);
    if (forge_prefix && forge_prefix[0] != '\0') {
        if (snprintf(output, max_len, "%s/%s_%s.png", dir, forge_prefix, safe) >= max_len)
            output[0] = '\0';
    } else {
        if (snprintf(output, max_len, "%s/%s.png", dir, safe) >= max_len)
        output[0] = '\0';
    }
}

/* =========================================================================
 * RASTER PRIMITIVES (shared)
 * Lifted from topology_forge.c as part of the panel API rollout.
 * ========================================================================= */

#include "font.h"  /* for HUD_* color constants and font_draw_string */

void fc_put_px(unsigned char *rgb, int W, int H, int x, int y,
               unsigned char r, unsigned char g, unsigned char b) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    int idx = (y * W + x) * 3;
    rgb[idx + 0] = r;
    rgb[idx + 1] = g;
    rgb[idx + 2] = b;
}

void fc_put_px_blend(unsigned char *rgb, int W, int H, int x, int y,
                     unsigned char r, unsigned char g, unsigned char b,
                     float alpha) {
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    if (alpha <= 0.0f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    int idx = (y * W + x) * 3;
    rgb[idx + 0] = (unsigned char)(rgb[idx + 0] * (1.0f - alpha) + r * alpha);
    rgb[idx + 1] = (unsigned char)(rgb[idx + 1] * (1.0f - alpha) + g * alpha);
    rgb[idx + 2] = (unsigned char)(rgb[idx + 2] * (1.0f - alpha) + b * alpha);
}

void fc_draw_line(unsigned char *rgb, int W, int H,
                  int x0, int y0, int x1, int y1,
                  unsigned char r, unsigned char g, unsigned char b) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    for (;;) {
        fc_put_px(rgb, W, H, x0, y0, r, g, b);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void fc_fill_rect(unsigned char *rgb, int W, int H,
                  int x0, int y0, int x1, int y1,
                  unsigned char r, unsigned char g, unsigned char b) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            fc_put_px(rgb, W, H, x, y, r, g, b);
}

void fc_stroke_rect(unsigned char *rgb, int W, int H,
                    int x0, int y0, int x1, int y1,
                    unsigned char r, unsigned char g, unsigned char b) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int x = x0; x <= x1; x++) {
        fc_put_px(rgb, W, H, x, y0, r, g, b);
        fc_put_px(rgb, W, H, x, y1, r, g, b);
    }
    for (int y = y0; y <= y1; y++) {
        fc_put_px(rgb, W, H, x0, y, r, g, b);
        fc_put_px(rgb, W, H, x1, y, r, g, b);
    }
}

void fc_draw_dot(unsigned char *rgb, int W, int H, int cx, int cy, int rad,
                 unsigned char r, unsigned char g, unsigned char b) {
    int r2 = rad * rad;
    for (int dy = -rad; dy <= rad; dy++)
        for (int dx = -rad; dx <= rad; dx++)
            if (dx * dx + dy * dy <= r2)
                fc_put_px(rgb, W, H, cx + dx, cy + dy, r, g, b);
}

void fc_draw_arrow(unsigned char *rgb, int W, int H,
                   int tip_x, int tip_y,
                   double dir_x, double dir_y,
                   int length,
                   unsigned char r, unsigned char g, unsigned char b) {
    double m = sqrt(dir_x * dir_x + dir_y * dir_y);
    if (m < 1e-9) return;
    double nx = dir_x / m;
    double ny = dir_y / m;
    /* Reverse direction (barbs extend backward from the tip) */
    double bx = -nx;
    double by = -ny;
    /* ±25° rotation */
    double c25 = 0.9063;  /* cos(25°)  */
    double s25 = 0.4226;  /* sin(25°)  */
    double lx_x = bx * c25 - by * s25;
    double lx_y = bx * s25 + by * c25;
    double rx_x = bx * c25 + by * s25;
    double rx_y = -bx * s25 + by * c25;
    int tail_lx = tip_x + (int)(lx_x * length + 0.5);
    int tail_ly = tip_y + (int)(lx_y * length + 0.5);
    int tail_rx = tip_x + (int)(rx_x * length + 0.5);
    int tail_ry = tip_y + (int)(rx_y * length + 0.5);
    fc_draw_line(rgb, W, H, tip_x, tip_y, tail_lx, tail_ly, r, g, b);
    fc_draw_line(rgb, W, H, tip_x, tip_y, tail_rx, tail_ry, r, g, b);
    /* Thicken by 1px */
    fc_draw_line(rgb, W, H, tip_x + 1, tip_y, tail_lx + 1, tail_ly, r, g, b);
    fc_draw_line(rgb, W, H, tip_x + 1, tip_y, tail_rx + 1, tail_ry, r, g, b);
}

/* =========================================================================
 * PANEL CHROME
 * ========================================================================= */

/* Panel palette -- DIM border, GOLD title, paper-tone tick labels */
#define PANEL_DIM_R     120
#define PANEL_DIM_G     113
#define PANEL_DIM_B     120
#define PANEL_GOLD_R    230
#define PANEL_GOLD_G    194
#define PANEL_GOLD_B     90
#define PANEL_PAPER_R   209
#define PANEL_PAPER_G   196
#define PANEL_PAPER_B   209

/* CHROME GATE — bare by default; chrome is opt-in (FORGE_CHROME=1). The
 * panel helpers (borders, titles, tick labels) short-circuit to no-ops when
 * bare, leaving only the raw forge render. One source of truth: the shared
 * forge_chrome_on() in font.c, which also gates write_png_card. */
#include <stdlib.h>
static int fc_bare_mode(void) { return !forge_chrome_on(); }

void fc_panel_init(Panel *p, int x, int y, int w, int h) {
    p->x = x; p->y = y; p->w = w; p->h = h;
    if (fc_bare_mode()) {
        /* Bare: the plot fills the whole panel — no title/axis margins. */
        p->plot_x = x; p->plot_y = y;
        p->plot_w = w; p->plot_h = h;
    } else {
        p->plot_x = x + 80;
        p->plot_y = y + 50;
        p->plot_w = w - 80 - 30;
        p->plot_h = h - 50 - 60;
    }
}

void fc_panel_chrome(unsigned char *rgb, int W, int H, const Panel *p,
                     const char *title) {
    if (fc_bare_mode()) return;
    /* Outer border */
    fc_stroke_rect(rgb, W, H, p->x, p->y, p->x + p->w - 1, p->y + p->h - 1,
                   PANEL_DIM_R, PANEL_DIM_G, PANEL_DIM_B);
    /* Inner plot border (subtle) */
    fc_stroke_rect(rgb, W, H,
                   p->plot_x - 1, p->plot_y - 1,
                   p->plot_x + p->plot_w, p->plot_y + p->plot_h,
                   40, 36, 40);
    /* Title -- scale-2 GOLD, left-aligned with 12px indent */
    font_draw_string_scaled(rgb, W, H,
                            p->x + 12, p->y + 12, title,
                            PANEL_GOLD_R, PANEL_GOLD_G, PANEL_GOLD_B,
                            1.0f, 2);
}

static void fc_format_tick(double val, char *buf, size_t bufsz) {
    if (fabs(val) < 1.0)
        snprintf(buf, bufsz, "%.2f", val);
    else if (fabs(val) < 100.0)
        snprintf(buf, bufsz, "%.1f", val);
    else
        snprintf(buf, bufsz, "%.0f", val);
}

void fc_panel_xticks(unsigned char *rgb, int W, int H, const Panel *p,
                     double x_min, double x_max, int n_ticks) {
    if (fc_bare_mode()) return;
    if (n_ticks < 2) n_ticks = 2;
    int axis_y = p->plot_y + p->plot_h;
    for (int i = 0; i < n_ticks; i++) {
        double t = (double)i / (n_ticks - 1);
        int px = p->plot_x + (int)(t * p->plot_w);
        for (int dy = 0; dy < 5; dy++)
            fc_put_px(rgb, W, H, px, axis_y + dy,
                      PANEL_DIM_R, PANEL_DIM_G, PANEL_DIM_B);
        char buf[32];
        double val = x_min + t * (x_max - x_min);
        fc_format_tick(val, buf, sizeof(buf));
        int tw = font_string_width(buf);
        font_draw_string(rgb, W, H, px - tw / 2, axis_y + 10, buf,
                         PANEL_PAPER_R, PANEL_PAPER_G, PANEL_PAPER_B, 0.85f);
    }
}

void fc_panel_yticks(unsigned char *rgb, int W, int H, const Panel *p,
                     double y_min, double y_max, int n_ticks) {
    if (fc_bare_mode()) return;
    if (n_ticks < 2) n_ticks = 2;
    int axis_x = p->plot_x;
    for (int i = 0; i < n_ticks; i++) {
        double t = (double)i / (n_ticks - 1);
        int py = p->plot_y + p->plot_h - (int)(t * p->plot_h);
        for (int dx = 0; dx < 5; dx++)
            fc_put_px(rgb, W, H, axis_x - 1 - dx, py,
                      PANEL_DIM_R, PANEL_DIM_G, PANEL_DIM_B);
        char buf[32];
        double val = y_min + t * (y_max - y_min);
        fc_format_tick(val, buf, sizeof(buf));
        int tw = font_string_width(buf);
        font_draw_string(rgb, W, H, axis_x - 10 - tw, py - FONT_GLYPH_H / 2, buf,
                         PANEL_PAPER_R, PANEL_PAPER_G, PANEL_PAPER_B, 0.85f);
    }
}

void fc_panel_data_to_px(const Panel *p,
                         double dx, double dy,
                         double x_min, double x_max,
                         double y_min, double y_max,
                         int *out_px, int *out_py) {
    double xr = x_max - x_min;
    double yr = y_max - y_min;
    if (xr < 1e-12) xr = 1.0;
    if (yr < 1e-12) yr = 1.0;
    *out_px = p->plot_x + (int)(((dx - x_min) / xr) * p->plot_w);
    *out_py = p->plot_y + p->plot_h - (int)(((dy - y_min) / yr) * p->plot_h);
}

/* =========================================================================
 * INTERACTIVE TUI -- forge_tui
 *
 * Matching the Python forge menu:
 *   [1] RENDER FROM CODEX (single or ALL)
 *   [2] RENDER FROM RAW COORDINATES
 *   [B] BATCH ALL
 *   [X] EXIT
 * ========================================================================= */

#ifdef _WIN32
#include <windows.h>
static void enable_ansi(void) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(h, &mode);
    SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
#else
static void enable_ansi(void) {}
#endif

static void tui_banner(const char *forge_name, int n_entities, const char *grimoire) {
    printf("\n");
    printf("     " ANSI_GOLD "========================================" ANSI_RESET "\n");
    printf("     " ANSI_GOLD "%s" ANSI_RESET " // C Engine\n", forge_name);
    printf("     " ANSI_DIM  "Codex: %d entities" ANSI_RESET "\n", n_entities);
    printf("     " ANSI_DIM  "%s" ANSI_RESET "\n", grimoire);
    printf("     " ANSI_GOLD "========================================" ANSI_RESET "\n\n");
    printf("     [ 1 ] RENDER FROM CODEX (single or ALL)\n");
    printf("     [ 2 ] RENDER FROM RAW COORDINATES\n");
    printf("     [ B ] BATCH ALL\n");
    printf("     [ X ] EXIT\n");
    printf("\n     >> ");
}

/* Keep interactive render outcomes truthful for every menu route. */
static int tui_render_one(
    FILE *report, const char *name, double alpha, double mu, double eps,
    double zoom, const char *path,
    ForgeTuiRenderFn render_fn, ForgeTuiRenderZoomFn render_zoom_fn,
    int needs_zoom)
{
    int ok = 0;
    if (needs_zoom && render_zoom_fn)
        ok = render_zoom_fn(name, alpha, mu, eps, zoom, path);
    else if (render_fn)
        ok = render_fn(name, alpha, mu, eps, path);
    if (!ok) fprintf(report, "\n     [!] RENDER FAILED: %s\n", name);
    return ok;
}

static void tui_report_batch(FILE *report, int failures, int attempted) {
    if (attempted <= 0) {
        fprintf(report, "\n     [!] BATCH FAILED: no entities to render\n");
    } else if (failures > 0) {
        fprintf(report, "\n     [!] BATCH FAILED: %d/%d render(s) failed\n",
                failures, attempted);
    } else {
        fprintf(report, "\n     " ANSI_GOLD "[+] BATCH COMPLETE" ANSI_RESET "\n");
    }
}

const char *fc_default_grimoire(void) {
    const char *configured = getenv("ARMISTICE_GRIMOIRE");
    return configured ? configured : DEFAULT_GRIMOIRE;
}

void forge_tui(
    const char *forge_name,
    const char *forge_prefix,
    ForgeTuiRenderFn render_fn,
    ForgeTuiRenderZoomFn render_zoom_fn,
    int needs_zoom)
{
    enable_ansi();

    /* An explicit input never falls through to a different private corpus. */
    const char *grimoire = fc_default_grimoire();
    if (!grimoire[0]) {
        fprintf(stderr, "No forge corpus configured. Set ARMISTICE_GRIMOIRE to a readable Translexicon-format file before opening the interactive forge.\n");
        return;
    }
    Codex *codex = codex_load(grimoire);
    if (!codex) {
        printf("\n     [!] Could not load: %s\n", grimoire);
        printf("     Set ARMISTICE_GRIMOIRE to a readable Translexicon-format file.\n");
        printf("     >> PRESS ENTER\n");
        getchar();
        return;
    }

    char input_buf[512];

    while (1) {
        tui_banner(forge_name, codex->count, grimoire);
        fflush(stdout);

        if (!fgets(input_buf, sizeof(input_buf), stdin)) break;

        /* Trim newline */
        char *nl = strchr(input_buf, '\n');
        if (nl) *nl = '\0';
        nl = strchr(input_buf, '\r');
        if (nl) *nl = '\0';

        /* Trim leading spaces */
        char *cmd = input_buf;
        while (*cmd == ' ') cmd++;

        /* To uppercase for comparison */
        char choice = (*cmd >= 'a' && *cmd <= 'z') ? *cmd - 32 : *cmd;

        if (choice == 'X' || choice == 'Q') {
            break;
        }
        else if (choice == '1') {
            /* Render from codex -- ask for entity name */
            printf("\n     Enter entity name (or ALL):\n     >> ");
            fflush(stdout);
            if (!fgets(input_buf, sizeof(input_buf), stdin)) break;
            nl = strchr(input_buf, '\n'); if (nl) *nl = '\0';
            nl = strchr(input_buf, '\r'); if (nl) *nl = '\0';
            cmd = input_buf;
            while (*cmd == ' ') cmd++;

            /* Check for ALL */
            if ((cmd[0] == 'A' || cmd[0] == 'a') &&
                (cmd[1] == 'L' || cmd[1] == 'l') &&
                (cmd[2] == 'L' || cmd[2] == 'l') && cmd[3] == '\0') {
                /* Batch all */
                int failures = 0;
                int i;
                for (i = 0; i < codex->count; i++) {
                    Entity *e = &codex->entities[i];
                    char safe[256], path[1024];
                    sanitize_name(e->name, safe, sizeof(safe));
                    materia_path(NULL, forge_prefix, forge_prefix, e->name, path, sizeof(path));
                    printf("\n     [%d/%d] %s\n", i + 1, codex->count, e->name);
                    if (!tui_render_one(stdout, safe, e->alpha, e->mu, e->eps,
                                        e->zoom > 0 ? e->zoom : 10.0, path,
                                        render_fn, render_zoom_fn, needs_zoom)) {
                        failures++;
                    }
                }
                tui_report_batch(stdout, failures, codex->count);
            } else {
                /* Search for matching entities */
                int found = 0;
                int i;
                for (i = 0; i < codex->count; i++) {
                    Entity *e = &codex->entities[i];
                    /* Case-insensitive substring match */
                    char name_upper[256], search_upper[256];
                    int j;
                    for (j = 0; e->name[j] && j < 255; j++)
                        name_upper[j] = (e->name[j] >= 'a' && e->name[j] <= 'z') ? e->name[j] - 32 : e->name[j];
                    name_upper[j] = '\0';
                    for (j = 0; cmd[j] && j < 255; j++)
                        search_upper[j] = (cmd[j] >= 'a' && cmd[j] <= 'z') ? cmd[j] - 32 : cmd[j];
                    search_upper[j] = '\0';

                    if (strstr(name_upper, search_upper)) {
                        char safe[256], path[1024];
                        sanitize_name(e->name, safe, sizeof(safe));
                        materia_path(NULL, forge_prefix, forge_prefix, e->name, path, sizeof(path));
                        printf("\n     " ANSI_DIM "[*]" ANSI_RESET " %s\n", e->name);
                        tui_render_one(stdout, safe, e->alpha, e->mu, e->eps,
                                       e->zoom > 0 ? e->zoom : 10.0, path,
                                       render_fn, render_zoom_fn, needs_zoom);
                        found++;
                    }
                }
                if (!found) printf("\n     [!] NOT FOUND\n");
            }
            printf("\n     >> PRESS ENTER");
            fflush(stdout);
            getchar();
        }
        else if (choice == '2') {
            /* Render from raw coordinates */
            double a, m, e;
            printf("\n     Enter: alpha, mu, eps\n     >> ");
            fflush(stdout);
            if (!fgets(input_buf, sizeof(input_buf), stdin)) break;
            if (sscanf(input_buf, "%lf , %lf , %lf", &a, &m, &e) == 3 ||
                sscanf(input_buf, "%lf %lf %lf", &a, &m, &e) == 3) {
                char path[1024];
                materia_path(NULL, forge_prefix, forge_prefix, "MANUAL", path, sizeof(path));
                printf("\n     " ANSI_DIM "a=%.4f  m=%.4f  e=%.4f" ANSI_RESET "\n", a, m, e);
                tui_render_one(stdout, "MANUAL", a, m, e, 10.0, path,
                               render_fn, render_zoom_fn, needs_zoom);
            } else {
                printf("\n     [!] PARSE ERROR -- use: alpha, mu, eps\n");
            }
            printf("\n     >> PRESS ENTER");
            fflush(stdout);
            getchar();
        }
        else if (choice == 'B') {
            /* Batch all */
            printf("\n     " ANSI_GOLD "[*] BATCH ALL: %d entities" ANSI_RESET "\n\n", codex->count);
            int failures = 0;
            int i;
            for (i = 0; i < codex->count; i++) {
                Entity *ent = &codex->entities[i];
                char safe[256], path[1024];
                sanitize_name(ent->name, safe, sizeof(safe));
                materia_path(NULL, forge_prefix, forge_prefix, ent->name, path, sizeof(path));
                printf("     [%d/%d] ", i + 1, codex->count);
                if (!tui_render_one(stdout, safe, ent->alpha, ent->mu, ent->eps,
                                    ent->zoom > 0 ? ent->zoom : 10.0, path,
                                    render_fn, render_zoom_fn, needs_zoom)) {
                    failures++;
                }
            }
            tui_report_batch(stdout, failures, codex->count);
            printf("     >> PRESS ENTER");
            fflush(stdout);
            getchar();
        }
    }

    codex_free(codex);
}

/* =========================================================================
 * ATLAS COMPILATION
 *
 * PERIODIC_TABLE_EGREGORE aesthetic: gold title, subtitle, rule, grid of
 * thumbnails with corner chip labels, footer. All text rendered at native
 * resolution via the bitmap font -- no up-scaled matplotlib labels.
 *
 * stb_image is already included at the top of this file via the master
 * STB_IMAGE_IMPLEMENTATION define, so stbi_load / stbi_image_free are
 * available here without re-including.
 * ========================================================================= */

/* Directory listing via _findfirst/_findnext on Windows, dirent elsewhere.
 * We only need a simple "list *.png files in dir, sorted alphabetically". */
#ifdef _WIN32
  #include <io.h>
#else
  #include <dirent.h>
#endif

/* Palette (local to atlas code) */
#define ATLAS_BG_R        8
#define ATLAS_BG_G        6
#define ATLAS_BG_B        8
#define ATLAS_SERAPH_R   17
#define ATLAS_SERAPH_G   12
#define ATLAS_SERAPH_B   17
#define ATLAS_GOLD_R    230
#define ATLAS_GOLD_G    194
#define ATLAS_GOLD_B     90
#define ATLAS_DIM_R     120
#define ATLAS_DIM_G     113
#define ATLAS_DIM_B     120
#define ATLAS_PAPER_R   209
#define ATLAS_PAPER_G   196
#define ATLAS_PAPER_B   209

/* String comparator for qsort */
static int atlas_cmp_str(const void *a, const void *b) {
    const char *sa = *(const char * const *)a;
    const char *sb = *(const char * const *)b;
    return strcmp(sa, sb);
}

/* List PNG files in `dir` matching `{prefix}_*.png`. Allocates an array of
 * strdup'd basenames. Caller frees each entry and the array.
 *
 * Returns the number of files, or -1 on error. */
static int atlas_list_files(const char *dir,
                            const char *prefix,
                            char ***out_files)
{
    size_t plen = strlen(prefix);
    char **files = NULL;
    int n = 0, cap = 0;

#ifdef _WIN32
    char pattern[1024];
    snprintf(pattern, sizeof(pattern), "%s/*.png", dir);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h == -1) { *out_files = NULL; return 0; }
    do {
        const char *name = fd.name;
        /* Skip "." and ".." just in case, and atlas files themselves */
        if (name[0] == '.') continue;
        if (name[0] == '_') continue;  /* skip _ATLAS_*, _BINDINGS_, etc. */
        /* Must start with prefix_ */
        if (strncmp(name, prefix, plen) != 0) continue;
        if (name[plen] != '_') continue;
        /* Grow */
        if (n >= cap) {
            cap = cap ? cap * 2 : 64;
            char **nf = (char **)realloc(files, (size_t)cap * sizeof(char *));
            if (!nf) break;
            files = nf;
        }
        files[n++] = _strdup(name);
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#else
    DIR *d = opendir(dir);
    if (!d) { *out_files = NULL; return 0; }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        if (name[0] == '.' || name[0] == '_') continue;
        size_t nlen = strlen(name);
        if (nlen < plen + 5) continue;  /* prefix_X.png */
        if (strncmp(name, prefix, plen) != 0) continue;
        if (name[plen] != '_') continue;
        if (strcmp(name + nlen - 4, ".png") != 0) continue;
        if (n >= cap) {
            cap = cap ? cap * 2 : 64;
            char **nf = (char **)realloc(files, (size_t)cap * sizeof(char *));
            if (!nf) break;
            files = nf;
        }
        files[n] = strdup(name);
        n++;
    }
    closedir(d);
#endif

    if (files && n > 1) qsort(files, n, sizeof(char *), atlas_cmp_str);
    *out_files = files;
    return n;
}

/* Extract the entity name from "FLOW_STAR_SEEKER.png" -> "STAR_SEEKER" */
static void atlas_extract_entity(const char *filename,
                                 const char *prefix,
                                 char *out, int max_len)
{
    size_t plen = strlen(prefix);
    const char *start = filename;
    if (strncmp(filename, prefix, plen) == 0 && filename[plen] == '_') {
        start = filename + plen + 1;
    }
    /* Strip .png extension */
    int i;
    for (i = 0; i < max_len - 1 && start[i] && start[i] != '.'; i++) {
        out[i] = start[i];
    }
    out[i] = '\0';
}

/* Box-filter downsample src_rgb (sw x sh, 3ch) to dst_rgb (dw x dh, 3ch).
 * Each destination pixel averages the source pixels covering its rectangle. */
static void atlas_resize_box(
    const unsigned char *src, int sw, int sh,
    unsigned char *dst, int dw, int dh
) {
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    for (int dy = 0; dy < dh; dy++) {
        int y0 = (dy * sh) / dh;
        int y1 = ((dy + 1) * sh) / dh;
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > sh) y1 = sh;
        for (int dx = 0; dx < dw; dx++) {
            int x0 = (dx * sw) / dw;
            int x1 = ((dx + 1) * sw) / dw;
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > sw) x1 = sw;
            int sr = 0, sg = 0, sb = 0, count = 0;
            for (int sy = y0; sy < y1; sy++) {
                for (int sx = x0; sx < x1; sx++) {
                    int idx = (sy * sw + sx) * 3;
                    sr += src[idx + 0];
                    sg += src[idx + 1];
                    sb += src[idx + 2];
                    count++;
                }
            }
            if (count > 0) {
                int di = (dy * dw + dx) * 3;
                dst[di + 0] = (unsigned char)(sr / count);
                dst[di + 1] = (unsigned char)(sg / count);
                dst[di + 2] = (unsigned char)(sb / count);
            }
        }
    }
}

/* Blit an RGB tile into the main canvas at (dst_x, dst_y). */
static void atlas_blit_tile(
    unsigned char *canvas, int cw, int ch,
    const unsigned char *tile, int tw, int th,
    int dst_x, int dst_y
) {
    for (int y = 0; y < th; y++) {
        int cy = dst_y + y;
        if (cy < 0 || cy >= ch) continue;
        for (int x = 0; x < tw; x++) {
            int cx = dst_x + x;
            if (cx < 0 || cx >= cw) continue;
            int ci = (cy * cw + cx) * 3;
            int ti = (y * tw + x) * 3;
            canvas[ci + 0] = tile[ti + 0];
            canvas[ci + 1] = tile[ti + 1];
            canvas[ci + 2] = tile[ti + 2];
        }
    }
}

/* Draw a SERAPH-tinted corner chip at the bottom-left of a cell with
 * an entity name. Rendered at native resolution -- always legible. */
static void atlas_draw_chip(
    unsigned char *rgb, int W, int H,
    int cell_x, int cell_y, int cell_w, int cell_h,
    const char *entity_name,
    int font_scale
) {
    if (!entity_name || !*entity_name) return;

    /* Truncate long names to keep the chip readable.
     * Limit char count by available cell width at the given font scale. */
    char buf[32];
    int max_chars = (cell_w - 16) / (FONT_GLYPH_W * font_scale);
    if (max_chars < 4) max_chars = 4;
    if (max_chars > 30) max_chars = 30;
    int elen = (int)strlen(entity_name);
    if (elen <= max_chars) {
        strncpy(buf, entity_name, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
    } else {
        int keep = max_chars - 1;
        if (keep < 1) keep = 1;
        if (keep > (int)sizeof(buf) - 2) keep = (int)sizeof(buf) - 2;
        memcpy(buf, entity_name, keep);
        buf[keep] = '.';
        buf[keep + 1] = '\0';
    }

    int text_w = font_string_width_scaled(buf, font_scale);
    int text_h = FONT_GLYPH_H * font_scale;
    int pad_x = 4;
    int pad_y = 3;
    int chip_w = text_w + 2 * pad_x;
    int chip_h = text_h + 2 * pad_y;

    int chip_x = cell_x + 4;
    int chip_y = cell_y + cell_h - 4 - chip_h;

    /* Alpha-blend the chip background over the existing pixels */
    float bg_alpha = 0.85f;
    for (int y = 0; y < chip_h; y++) {
        for (int x = 0; x < chip_w; x++) {
            fc_put_px_blend(rgb, W, H, chip_x + x, chip_y + y,
                            ATLAS_SERAPH_R, ATLAS_SERAPH_G, ATLAS_SERAPH_B,
                            bg_alpha);
        }
    }
    /* 1px DIM border */
    fc_stroke_rect(rgb, W, H,
                   chip_x, chip_y,
                   chip_x + chip_w - 1, chip_y + chip_h - 1,
                   ATLAS_DIM_R, ATLAS_DIM_G, ATLAS_DIM_B);
    /* Entity name in OPHANIM */
    font_draw_string_scaled(rgb, W, H,
                            chip_x + pad_x, chip_y + pad_y, buf,
                            ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B,
                            1.0f, font_scale);
}

int fc_atlas_compile(
    const char *source_dir,
    const char *forge_prefix,
    const char *title,
    const char *output_path,
    const AtlasConfig *cfg
) {
    /* Defaults */
    AtlasConfig defaults = {0};
    defaults.canvas_w = 0;       /* auto */
    defaults.canvas_h = 0;       /* auto */
    defaults.cols = 0;           /* auto */
    defaults.outer_margin = 60;
    defaults.gutter = 8;
    defaults.cell_border_px = 2;
    defaults.label_chip = 1;
    defaults.title_reserve = 130;
    defaults.footer_reserve = 70;
    defaults.corpus = "CANON";
    defaults.codex = NULL;

    const AtlasConfig *c = cfg ? cfg : &defaults;
    int outer = c->outer_margin > 0 ? c->outer_margin : 60;
    int gutter = c->gutter > 0 ? c->gutter : 8;
    int border_px = c->cell_border_px >= 0 ? c->cell_border_px : 2;
    int title_reserve = c->title_reserve > 0 ? c->title_reserve : 130;
    int footer_reserve = c->footer_reserve > 0 ? c->footer_reserve : 70;
    int label_chip = c->label_chip;
    const char *corpus = c->corpus ? c->corpus : "CANON";

    /* 1. List and count files */
    char **files = NULL;
    int n_files = atlas_list_files(source_dir, forge_prefix, &files);
    if (n_files <= 0) {
        printf("     " ANSI_DIM "[~]" ANSI_RESET " atlas: no %s_*.png in %s\n",
               forge_prefix, source_dir);
        if (files) free(files);
        return 0;
    }

    /* 2. Compute canvas dimensions from entity count.
     *
     * Target: minimum ~160 px per cell so thumbnails stay readable and
     * the corner chip can comfortably fit 10-14 character names. Scales
     * up aggressively for large counts rather than squeezing cells. */
    int canvas_w = c->canvas_w > 0 ? c->canvas_w : 0;
    int canvas_h = c->canvas_h > 0 ? c->canvas_h : 0;
    if (canvas_w <= 0 || canvas_h <= 0) {
        if (n_files <= 64)        { canvas_w = 2048; canvas_h = 2048; }
        else if (n_files <= 144)  { canvas_w = 2560; canvas_h = 2560; }
        else if (n_files <= 256)  { canvas_w = 3072; canvas_h = 3072; }
        else if (n_files <= 400)  { canvas_w = 3584; canvas_h = 3584; }
        else if (n_files <= 625)  { canvas_w = 4096; canvas_h = 4096; }
        else if (n_files <= 900)  { canvas_w = 4608; canvas_h = 4608; }
        else                       { canvas_w = 5120; canvas_h = 5120; }
    }

    /* 3. Compute grid dimensions (near-square) */
    int cols = c->cols > 0 ? c->cols : 0;
    int rows;
    if (cols <= 0) {
        /* Near-square: cols = ceil(sqrt(n)) */
        cols = (int)ceil(sqrt((double)n_files));
        if (cols < 1) cols = 1;
    }
    rows = (n_files + cols - 1) / cols;

    /* 4. Compute cell size from canvas - chrome space */
    int grid_x = outer;
    int grid_y = outer + title_reserve;
    int grid_w = canvas_w - 2 * outer;
    int grid_h = canvas_h - 2 * outer - title_reserve - footer_reserve;

    int cell_w = (grid_w - (cols - 1) * gutter) / cols;
    int cell_h = (grid_h - (rows - 1) * gutter) / rows;
    if (cell_w > cell_h) cell_w = cell_h;
    else cell_h = cell_w;
    if (cell_w < 48) {
        /* Too many entities for canvas -- shrink gutter and retry */
        gutter = 4;
        cell_w = (grid_w - (cols - 1) * gutter) / cols;
        cell_h = (grid_h - (rows - 1) * gutter) / rows;
        if (cell_w > cell_h) cell_w = cell_h;
        else cell_h = cell_w;
    }
    if (cell_w < 32) cell_w = 32;
    if (cell_h < 32) cell_h = 32;

    /* 5. Allocate canvas with dark background */
    unsigned char *canvas = (unsigned char *)malloc((size_t)canvas_w * canvas_h * 3);
    if (!canvas) {
        for (int i = 0; i < n_files; i++) free(files[i]);
        free(files);
        return 0;
    }
    for (int i = 0; i < canvas_w * canvas_h; i++) {
        canvas[i * 3 + 0] = ATLAS_BG_R;
        canvas[i * 3 + 1] = ATLAS_BG_G;
        canvas[i * 3 + 2] = ATLAS_BG_B;
    }

    /* 6. Title + subtitle + top rule */
    {
        int title_tw = font_string_width_scaled(title, 4);
        int title_x = (canvas_w - title_tw) / 2;
        if (title_x < outer) title_x = outer;
        font_draw_string_scaled(canvas, canvas_w, canvas_h,
                                title_x, outer, title,
                                ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B,
                                1.0f, 4);

        char sub[256];
        snprintf(sub, sizeof(sub),
                 "%d ENTITIES // %s // COSMOPOIESIS v1.0",
                 n_files, corpus);
        int sub_tw = font_string_width_scaled(sub, 2);
        int sub_x = (canvas_w - sub_tw) / 2;
        font_draw_string_scaled(canvas, canvas_w, canvas_h,
                                sub_x, outer + FONT_GLYPH_H * 4 + 14, sub,
                                ATLAS_DIM_R, ATLAS_DIM_G, ATLAS_DIM_B,
                                1.0f, 2);

        /* Gold rule under subtitle */
        int rule_y = outer + title_reserve - 18;
        for (int x = outer; x < canvas_w - outer; x++) {
            fc_put_px_blend(canvas, canvas_w, canvas_h, x, rule_y,
                            ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B, 0.7f);
            fc_put_px_blend(canvas, canvas_w, canvas_h, x, rule_y + 1,
                            ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B, 0.35f);
        }
    }

    /* 7. Grid of cells: load each forge render, box-filter, blit, chip label */
    int tile_content = cell_w - 2 * border_px;
    if (tile_content < 16) tile_content = cell_w;

    /* Recenter grid so whole block is centered horizontally */
    int actual_grid_w = cols * cell_w + (cols - 1) * gutter;
    grid_x = (canvas_w - actual_grid_w) / 2;
    if (grid_x < outer) grid_x = outer;

    /* Label font scale -- shrink for smaller cells so the chip fits */
    int chip_scale = 2;
    if (cell_w < 140) chip_scale = 1;

    int n_placed = 0;
    for (int i = 0; i < n_files; i++) {
        int row = i / cols;
        int col = i % cols;
        int cx = grid_x + col * (cell_w + gutter);
        int cy = grid_y + row * (cell_h + gutter);

        /* Load source PNG (stbi forces 3 channels RGB) */
        char full_path[1024];
        snprintf(full_path, sizeof(full_path), "%s/%s", source_dir, files[i]);
        int sw, sh, sch;
        unsigned char *src = stbi_load(full_path, &sw, &sh, &sch, 3);
        if (!src) continue;

        /* Box-filter downsample directly into a cell sub-buffer, then
         * blit into the canvas inside the border margin. */
        unsigned char *cell_rgb = (unsigned char *)malloc((size_t)tile_content * tile_content * 3);
        if (cell_rgb) {
            atlas_resize_box(src, sw, sh, cell_rgb, tile_content, tile_content);
            atlas_blit_tile(canvas, canvas_w, canvas_h,
                            cell_rgb, tile_content, tile_content,
                            cx + border_px, cy + border_px);
            free(cell_rgb);
        }
        stbi_image_free(src);

        /* Cell border */
        if (border_px > 0) {
            /* Entity color from codex if available, else DIM */
            unsigned char br = ATLAS_DIM_R;
            unsigned char bg = ATLAS_DIM_G;
            unsigned char bb = ATLAS_DIM_B;
            if (c->codex) {
                char entity_name[256];
                atlas_extract_entity(files[i], forge_prefix, entity_name, sizeof(entity_name));
                int idx = codex_find_exact(c->codex, entity_name);
                if (idx >= 0) {
                    double er, eg, eb;
                    entity_color(c->codex->entities[idx].alpha,
                                 c->codex->entities[idx].mu,
                                 c->codex->entities[idx].eps, &er, &eg, &eb);
                    br = (unsigned char)(fmin(255.0, fmax(60.0, er * 255.0)));
                    bg = (unsigned char)(fmin(255.0, fmax(60.0, eg * 255.0)));
                    bb = (unsigned char)(fmin(255.0, fmax(60.0, eb * 255.0)));
                }
            }
            /* Thick border: stroke twice, once 1px smaller */
            fc_stroke_rect(canvas, canvas_w, canvas_h,
                           cx, cy, cx + cell_w - 1, cy + cell_h - 1,
                           br, bg, bb);
            if (border_px >= 2) {
                fc_stroke_rect(canvas, canvas_w, canvas_h,
                               cx + 1, cy + 1, cx + cell_w - 2, cy + cell_h - 2,
                               br, bg, bb);
            }
        }

        /* Label chip */
        if (label_chip) {
            char entity_name[256];
            atlas_extract_entity(files[i], forge_prefix, entity_name, sizeof(entity_name));
            atlas_draw_chip(canvas, canvas_w, canvas_h,
                            cx, cy, cell_w, cell_h,
                            entity_name, chip_scale);
        }
        n_placed++;
    }

    /* 8. Bottom rule + footer stats */
    {
        int rule_y = canvas_h - outer - footer_reserve + 14;
        for (int x = outer; x < canvas_w - outer; x++) {
            fc_put_px_blend(canvas, canvas_w, canvas_h, x, rule_y,
                            ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B, 0.7f);
            fc_put_px_blend(canvas, canvas_w, canvas_h, x, rule_y + 1,
                            ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B, 0.35f);
        }

        char footer[256];
        snprintf(footer, sizeof(footer),
                 "%s   %d/%d PLACED   CELL=%dpx   GRID=%dx%d",
                 forge_prefix, n_placed, n_files, cell_w, cols, rows);
        int fw = font_string_width_scaled(footer, 2);
        int fx = (canvas_w - fw) / 2;
        font_draw_string_scaled(canvas, canvas_w, canvas_h,
                                fx, rule_y + 18, footer,
                                ATLAS_GOLD_R, ATLAS_GOLD_G, ATLAS_GOLD_B,
                                1.0f, 2);
    }

    /* 9. Write PNG */
    int ok = write_png(output_path, canvas_w, canvas_h, canvas);

    free(canvas);
    for (int i = 0; i < n_files; i++) free(files[i]);
    free(files);

    if (ok) {
        printf("     " ANSI_GREEN "[+]" ANSI_RESET " atlas: %s (%d entities, %dx%d)\n",
               output_path, n_placed, canvas_w, canvas_h);
    } else {
        printf("     " ANSI_DIM "[!]" ANSI_RESET " atlas: failed to write %s\n",
               output_path);
    }
    return ok;
}

int fc_forge_atlas(Codex *codex, const char *forge_prefix, const char *title) {
    char root[4096], source_dir[4096];
    if (!fc_armistice_root(root, sizeof(root))) return 0;
    const int n = snprintf(source_dir, sizeof(source_dir),
             "%s/CODEX/ARTIFACTS/CANON/MATERIA/FORGE/%s",
             root, forge_prefix);
    if (n < 0 || (size_t)n >= sizeof(source_dir)) return 0;
    char atlas_out[1024];
    const int out_length = snprintf(atlas_out, sizeof(atlas_out),
             "%s/_ATLAS_%s.png", source_dir, forge_prefix);
    if (out_length < 0 || (size_t)out_length >= sizeof(atlas_out)) return 0;
    AtlasConfig cfg = {0};
    cfg.codex = codex;
    cfg.corpus = "CANON";
    return fc_atlas_compile(source_dir, forge_prefix, title, atlas_out, &cfg);
}
