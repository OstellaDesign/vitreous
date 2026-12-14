/*
 * PROGRESSIVE RENDERER -- Multi-resolution density rendering.
 * Compute at 256x256, then refine to 512, 1024, 2048.
 * Each level doubles both resolution and iteration count.
 *
 * Use case: interactive preview (show coarse fast, refine in background)
 * or batch mode (render all levels, export highest completed on interrupt).
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef PROGRESSIVE_H
#define PROGRESSIVE_H

#include "../engine.h"

#ifdef _WIN32
  #define EXPORT __declspec(dllexport)
#else
  #define EXPORT __attribute__((visibility("default")))
#endif

/* =========================================================================
 * CONSTANTS
 * ========================================================================= */

#define PROG_LEVELS     4
#define PROG_BASE_SIZE  256
#define PROG_BASE_ITER  50000

/* Level sizes: 256, 512, 1024, 2048 */
/* Level iters: 50k, 100k, 200k, 400k */

/* =========================================================================
 * PROGRESSIVE RENDER STATE
 * ========================================================================= */

typedef struct {
    float *levels[PROG_LEVELS];     /* density grids: 256, 512, 1024, 2048 */
    int    sizes[PROG_LEVELS];      /* {256, 512, 1024, 2048}              */
    int    iters[PROG_LEVELS];      /* {50k, 100k, 200k, 400k}            */
    int    current_level;           /* 0-3, next level to compute          */
    int    complete;                /* 1 if all levels rendered             */
} ProgressiveRender;

/* =========================================================================
 * API
 * ========================================================================= */

/*
 * Create a new progressive render state.
 * All levels start unallocated. Memory is allocated on demand per level.
 */
EXPORT ProgressiveRender *progressive_create(void);

/*
 * Free all allocated levels and the state struct.
 */
EXPORT void progressive_free(ProgressiveRender *pr);

/*
 * Render the next level of detail.
 * Computes density at sizes[current_level] with iters[current_level].
 * Returns the level index just computed (0-3), or -1 if already complete.
 *
 * Parameters are the Cosmopoiesis coordinates + scale + viscosity.
 */
EXPORT int progressive_step(
    ProgressiveRender *pr,
    double alpha, double mu, double eps,
    double scale, double v
);

/*
 * Render a specific level (0-3) without advancing current_level.
 * Useful for re-rendering a single resolution after parameter change.
 * Returns 0 on success, -1 on invalid level.
 */
EXPORT int progressive_render_level(
    ProgressiveRender *pr,
    int level,
    double alpha, double mu, double eps,
    double scale, double v
);

/*
 * Convert the current best (highest completed) level to RGB.
 * Applies log normalization and tints with the given color.
 *
 * out_rgb must be pre-allocated: out_w * out_h * 3 bytes.
 * If the best level differs from out_w/out_h, performs nearest-neighbor
 * upscale from the available level to fill the output buffer.
 */
EXPORT void progressive_to_rgb(
    const ProgressiveRender *pr,
    double r, double g, double b,
    unsigned char *out_rgb, int out_w, int out_h
);

/*
 * Get the current best level index (highest completed).
 * Returns -1 if no levels have been computed yet.
 */
EXPORT int progressive_best_level(const ProgressiveRender *pr);

/*
 * Reset the progressive render to level 0.
 * Frees all computed levels. Does not free the state struct.
 */
EXPORT void progressive_reset(ProgressiveRender *pr);

#endif /* PROGRESSIVE_H */
