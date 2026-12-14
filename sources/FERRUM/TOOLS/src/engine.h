/*
 * ARMISTICE ENGINE -- Cosmopoiesis Core
 * Pure C99 implementation of the attractor engine.
 * Compiled as shared library for ctypes bridge.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 *
 * The Cosmopoiesis Map:
 *   x[n+1] = sin(a*y) + mu*cos(a*x) + eps*sin(v*x*y)
 *   y[n+1] = sin(a*x) - mu*cos(a*y) + eps*cos(v*x*y)
 *
 * where v = 0.3 (The Tax, canonical viscosity)
 */

#ifndef ARMISTICE_ENGINE_H
#define ARMISTICE_ENGINE_H

#ifdef _WIN32
  #define EXPORT __declspec(dllexport)
#else
  #define EXPORT __attribute__((visibility("default")))
#endif

/* ---------------------------------------------------------------------------
 * SACRED CONSTANTS (Delta Pura era)
 * --------------------------------------------------------------------------- */

#define SACRED_V_VISC       0.3036887665730936  /* ln(F^3) = 3*ln(F); canonized 2026-05-22 (was 0.3 legacy) */
#define SACRED_DIVERGE      1e10      /* Divergence threshold                 */
#define SACRED_CONVERGE     1e-12     /* Fixed-point convergence threshold    */
#define SACRED_X0           0.1       /* Initial condition x                  */
#define SACRED_Y0           0.1       /* Initial condition y                  */

/* ---------------------------------------------------------------------------
 * TRAJECTORY
 *
 * Compute the Cosmopoiesis attractor trajectory.
 * Writes (x, y) pairs into pre-allocated output arrays.
 * Returns the number of valid points written (<= n_iter).
 * Early terminates on divergence (|x| or |y| > 1e10).
 * Includes dynamic warmup detection: if trajectory converges
 * to a fixed point during warmup, stops early.
 * --------------------------------------------------------------------------- */

EXPORT int cosmo_trajectory(
    double alpha, double mu, double eps,
    int n_iter, int n_warmup, double v,
    double *out_x, double *out_y
);

/* ---------------------------------------------------------------------------
 * TRAJECTORY + LYAPUNOV (combined pass)
 *
 * Same as cosmo_trajectory but also computes the maximal
 * Lyapunov exponent during iteration at zero extra allocation cost.
 * Returns lambda_1 via pointer. Negative = stable, positive = chaotic.
 * --------------------------------------------------------------------------- */

EXPORT int cosmo_trajectory_lyapunov(
    double alpha, double mu, double eps,
    int n_iter, int n_warmup, double v,
    double *out_x, double *out_y,
    double *out_lambda1
);

/* ---------------------------------------------------------------------------
 * DENSITY
 *
 * Compute attractor density on a 2D histogram grid.
 * Streams trajectory points directly into bins (no intermediate storage).
 * Writes into pre-allocated float grid of size (height * width).
 * --------------------------------------------------------------------------- */

EXPORT void cosmo_density(
    double alpha, double mu, double eps,
    int n_iter, int width, int height, double scale,
    int n_warmup, double v,
    float *out_density
);

/* ---------------------------------------------------------------------------
 * DENSITY + LYAPUNOV (combined pass)
 * --------------------------------------------------------------------------- */

EXPORT void cosmo_density_lyapunov(
    double alpha, double mu, double eps,
    int n_iter, int width, int height, double scale,
    int n_warmup, double v,
    float *out_density,
    double *out_lambda1
);

/* ---------------------------------------------------------------------------
 * JACOBIAN DETERMINANT
 *
 * Compute det(J) of the Cosmopoiesis map at a single point (x, y).
 * Used for stability analysis and sacred resonance sweeps.
 * --------------------------------------------------------------------------- */

EXPORT double cosmo_jacobian_det(
    double alpha, double mu, double eps,
    double x, double y, double v
);

/* ---------------------------------------------------------------------------
 * BATCH TRAJECTORY (OpenMP parallel)
 *
 * Compute trajectories for N entities simultaneously.
 * Each entity gets its own thread (up to OMP_NUM_THREADS).
 * Output arrays must be pre-allocated: n_entities * n_iter elements each.
 * out_counts[i] = number of valid points for entity i.
 * --------------------------------------------------------------------------- */

EXPORT void cosmo_trajectory_batch(
    const double *alphas, const double *mus, const double *epsilons,
    int n_entities, int n_iter, int n_warmup, double v,
    double *out_x, double *out_y, int *out_counts
);

/* ---------------------------------------------------------------------------
 * BATCH DENSITY (OpenMP parallel)
 *
 * Compute density grids for N entities simultaneously.
 * Output: n_entities contiguous grids of (height * width) floats.
 * out_lambda[i] = Lyapunov exponent for entity i.
 * --------------------------------------------------------------------------- */

EXPORT void cosmo_density_batch(
    const double *alphas, const double *mus, const double *epsilons,
    int n_entities, int n_iter,
    int width, int height, double scale,
    int n_warmup, double v,
    float *out_densities, double *out_lambdas
);

/* ---------------------------------------------------------------------------
 * MULTI-STREAM DENSITY  (canonical Jupyter parity, added 2026-05-05)
 *
 * Accumulate Cosmopoiesis density using n_streams independent initial
 * conditions (Mulberry32-seeded), each iterated n_points steps. Total
 * samples = n_streams * n_points.
 *
 * Window is [cx-half_w, cx+half_w] x [cy-half_h, cy+half_h]. Pass
 * cosmo_streams_probe_lens() output to use the canonical adaptive lens.
 *
 * This matches the JUPYTER `_titan_cuda_kernel + _titan_histogram_kernel`
 * architecture; the OG cosmo_density() is single-IC accumulation. For
 * FP attractors, single-IC produces 1 bright pixel; multi-stream
 * produces a wide luminous halo because n_streams trajectories approach
 * the FP from different directions.
 * --------------------------------------------------------------------------- */

EXPORT void cosmo_density_streams(
    double alpha, double mu, double eps, double v,
    int n_streams, int n_points,
    double cx, double cy, double half_w, double half_h,
    int width, int height,
    unsigned int seed,
    float *out_density
);

/* ---------------------------------------------------------------------------
 * ADAPTIVE LENS PROBE  (canonical Jupyter parity, added 2026-05-05)
 *
 * Run a small sample of streams to estimate the bounding window for the
 * attractor. Returns center (cx, cy) and half-extents (half_w, half_h)
 * matching the Jupyter notebook's median + 99.8 percentile lens.
 *
 * Typical usage: ~5000 probe streams × 10 steps before the main render.
 * Output is suitable as input to cosmo_density_streams().
 * --------------------------------------------------------------------------- */

EXPORT void cosmo_streams_probe_lens(
    double alpha, double mu, double eps, double v,
    int n_probe_streams, int n_probe_points,
    unsigned int seed,
    double *out_cx, double *out_cy,
    double *out_half_w, double *out_half_h
);

#endif /* ARMISTICE_ENGINE_H */
