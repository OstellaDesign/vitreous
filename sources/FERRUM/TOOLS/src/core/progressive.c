/*
 * PROGRESSIVE RENDERER -- Implementation.
 * Multi-resolution density: 256 -> 512 -> 1024 -> 2048.
 * Each level doubles resolution and iteration count.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#include "progressive.h"
#include "forge_common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* =========================================================================
 * progressive_create
 * ========================================================================= */

EXPORT ProgressiveRender *progressive_create(void)
{
    ProgressiveRender *pr = (ProgressiveRender *)calloc(1, sizeof(ProgressiveRender));
    if (!pr) return NULL;

    for (int i = 0; i < PROG_LEVELS; i++) {
        pr->levels[i] = NULL;
        pr->sizes[i]  = PROG_BASE_SIZE << i;   /* 256, 512, 1024, 2048 */
        pr->iters[i]  = PROG_BASE_ITER << i;   /* 50k, 100k, 200k, 400k */
    }

    pr->current_level = 0;
    pr->complete      = 0;

    return pr;
}

/* =========================================================================
 * progressive_free
 * ========================================================================= */

EXPORT void progressive_free(ProgressiveRender *pr)
{
    if (!pr) return;
    for (int i = 0; i < PROG_LEVELS; i++) {
        free(pr->levels[i]);
    }
    free(pr);
}

/* =========================================================================
 * progressive_reset
 * ========================================================================= */

EXPORT void progressive_reset(ProgressiveRender *pr)
{
    if (!pr) return;
    for (int i = 0; i < PROG_LEVELS; i++) {
        free(pr->levels[i]);
        pr->levels[i] = NULL;
    }
    pr->current_level = 0;
    pr->complete      = 0;
}

/* =========================================================================
 * progressive_render_level -- Render a specific level
 * ========================================================================= */

EXPORT int progressive_render_level(
    ProgressiveRender *pr,
    int level,
    double alpha, double mu, double eps,
    double scale, double v)
{
    if (!pr || level < 0 || level >= PROG_LEVELS) return -1;

    int sz   = pr->sizes[level];
    int iter = pr->iters[level];

    /* Allocate if needed */
    if (!pr->levels[level]) {
        pr->levels[level] = (float *)calloc((size_t)sz * sz, sizeof(float));
        if (!pr->levels[level]) {
            fprintf(stderr, "[!] progressive: alloc failed for level %d (%dx%d)\n",
                    level, sz, sz);
            return -1;
        }
    } else {
        /* Clear for re-render */
        memset(pr->levels[level], 0, (size_t)sz * sz * sizeof(float));
    }

    /* Compute density at this resolution */
    int warmup = iter / 10;
    cosmo_density(alpha, mu, eps, iter, sz, sz, scale, warmup, v, pr->levels[level]);

    /* Log-normalize in place */
    log_normalize(pr->levels[level], sz, sz);

    return 0;
}

/* =========================================================================
 * progressive_step -- Render next level, advance cursor
 * ========================================================================= */

EXPORT int progressive_step(
    ProgressiveRender *pr,
    double alpha, double mu, double eps,
    double scale, double v)
{
    if (!pr || pr->complete) return -1;

    int level = pr->current_level;

    if (progressive_render_level(pr, level, alpha, mu, eps, scale, v) != 0) {
        return -1;
    }

    printf(ANSI_DIM "  [.] Progressive level %d: %dx%d @ %dk iter"
           ANSI_RESET "\n",
           level, pr->sizes[level], pr->sizes[level],
           pr->iters[level] / 1000);

    pr->current_level++;
    if (pr->current_level >= PROG_LEVELS) {
        pr->complete = 1;
    }

    return level;
}

/* =========================================================================
 * progressive_best_level -- Highest completed level index
 * ========================================================================= */

EXPORT int progressive_best_level(const ProgressiveRender *pr)
{
    if (!pr) return -1;

    for (int i = PROG_LEVELS - 1; i >= 0; i--) {
        if (pr->levels[i]) return i;
    }
    return -1;
}

/* =========================================================================
 * progressive_to_rgb -- Convert best level to tinted RGB output
 *
 * If the best level resolution differs from the requested output size,
 * uses nearest-neighbor upscale to fill the buffer.
 * ========================================================================= */

EXPORT void progressive_to_rgb(
    const ProgressiveRender *pr,
    double r, double g, double b,
    unsigned char *out_rgb, int out_w, int out_h)
{
    if (!pr || !out_rgb) return;

    int best = progressive_best_level(pr);
    if (best < 0) {
        /* No levels computed -- fill black */
        memset(out_rgb, 0, (size_t)out_w * out_h * 3);
        return;
    }

    const float *src    = pr->levels[best];
    int          src_sz = pr->sizes[best];

    if (src_sz == out_w && src_sz == out_h) {
        /* Direct tint -- no scaling needed */
        tint_to_rgb(src, out_w, out_h, r, g, b, out_rgb);
        return;
    }

    /* Nearest-neighbor upscale/downscale from src_sz to out_w x out_h */
    for (int y = 0; y < out_h; y++) {
        int sy = (y * src_sz) / out_h;
        if (sy >= src_sz) sy = src_sz - 1;

        for (int x = 0; x < out_w; x++) {
            int sx = (x * src_sz) / out_w;
            if (sx >= src_sz) sx = src_sz - 1;

            float intensity = src[sy * src_sz + sx];

            int idx = (y * out_w + x) * 3;
            out_rgb[idx + 0] = (unsigned char)(intensity * r * 255.0 + 0.5);
            out_rgb[idx + 1] = (unsigned char)(intensity * g * 255.0 + 0.5);
            out_rgb[idx + 2] = (unsigned char)(intensity * b * 255.0 + 0.5);
        }
    }
}
