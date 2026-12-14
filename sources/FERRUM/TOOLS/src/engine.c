/*
 * ARMISTICE ENGINE -- Cosmopoiesis Core
 * Pure C99 implementation. No dependencies except math.h and omp.h.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 *
 * Compile (MSVC):
 *   cl.exe /O2 /fp:fast /arch:AVX2 /openmp /LD /Fe:armistice_engine.dll engine.c
 *
 * Compile (GCC/MinGW):
 *   gcc -O3 -mavx2 -fopenmp -shared -o armistice_engine.dll engine.c -lm
 */

#include <math.h>
#include <string.h>
#include <stdlib.h>   /* malloc, free, qsort */

#ifdef _OPENMP
#include <omp.h>
#endif

#include "engine.h"

/* =========================================================================
 * INTERNAL: Single iteration of the Cosmopoiesis map
 * Inlined for maximum performance in tight loops.
 * ========================================================================= */

static inline void cosmo_step(
    double alpha, double mu, double eps, double v,
    double x, double y,
    double *xn, double *yn
) {
    double axy = alpha * x;
    double ayy = alpha * y;
    double vxy = v * x * y;

    *xn = sin(ayy) + mu * cos(axy) + eps * sin(vxy);
    *yn = sin(axy) - mu * cos(ayy) + eps * cos(vxy);
}

/* =========================================================================
 * INTERNAL: Jacobian partial derivatives at (x, y)
 * ========================================================================= */

static inline void cosmo_jacobian(
    double alpha, double mu, double eps, double v,
    double x, double y,
    double *j00, double *j01, double *j10, double *j11
) {
    double vxy = v * x * y;

    /* dx'/dx = -alpha*mu*sin(alpha*x) + eps*v*y*cos(v*x*y) */
    *j00 = -alpha * mu * sin(alpha * x) + eps * v * y * cos(vxy);
    /* dx'/dy = alpha*cos(alpha*y) + eps*v*x*cos(v*x*y)     */
    *j01 = alpha * cos(alpha * y) + eps * v * x * cos(vxy);
    /* dy'/dx = alpha*cos(alpha*x) - eps*v*y*sin(v*x*y)     */
    *j10 = alpha * cos(alpha * x) - eps * v * y * sin(vxy);
    /* dy'/dy = alpha*mu*sin(alpha*y) - eps*v*x*sin(v*x*y)  */
    *j11 = alpha * mu * sin(alpha * y) - eps * v * x * sin(vxy);
}

/* =========================================================================
 * TRAJECTORY
 * ========================================================================= */

EXPORT int cosmo_trajectory(
    double alpha, double mu, double eps,
    int n_iter, int n_warmup, double v,
    double *out_x, double *out_y
) {
    double x = SACRED_X0, y = SACRED_Y0;
    double xn, yn;
    int converge_count = 0;

    /* --- Warmup with dynamic convergence detection --- */
    for (int i = 0; i < n_warmup; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);

        /* Divergence check */
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            return 0;
        }

        /* Fixed-point convergence detection */
        double dx = fabs(xn - x);
        double dy = fabs(yn - y);
        if (dx < SACRED_CONVERGE && dy < SACRED_CONVERGE) {
            converge_count++;
            if (converge_count > 100) {
                /* Converged to fixed point -- fill with the fixed point */
                for (int j = 0; j < n_iter; j++) {
                    out_x[j] = xn;
                    out_y[j] = yn;
                }
                return n_iter;
            }
        } else {
            converge_count = 0;
        }

        x = xn;
        y = yn;
    }

    /* --- Collection phase --- */
    int count = 0;
    for (int i = 0; i < n_iter; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);

        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            break;
        }

        out_x[count] = xn;
        out_y[count] = yn;
        count++;

        x = xn;
        y = yn;
    }

    return count;
}

/* =========================================================================
 * TRAJECTORY + LYAPUNOV (combined single pass)
 * ========================================================================= */

EXPORT int cosmo_trajectory_lyapunov(
    double alpha, double mu, double eps,
    int n_iter, int n_warmup, double v,
    double *out_x, double *out_y,
    double *out_lambda1
) {
    double x = SACRED_X0, y = SACRED_Y0;
    double xn, yn;

    /* Perturbation vector for Lyapunov computation */
    double dx1 = 1.0, dy1 = 0.0;
    double lyap_sum = 0.0;
    int lyap_count = 0;

    /* --- Warmup --- */
    for (int i = 0; i < n_warmup; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            *out_lambda1 = 1e6;  /* divergent */
            return 0;
        }

        /* Evolve perturbation via Jacobian */
        double j00, j01, j10, j11;
        cosmo_jacobian(alpha, mu, eps, v, x, y, &j00, &j01, &j10, &j11);
        double dx1n = j00 * dx1 + j01 * dy1;
        double dy1n = j10 * dx1 + j11 * dy1;

        /* Renormalize perturbation */
        double norm = sqrt(dx1n * dx1n + dy1n * dy1n);
        if (norm > 0.0) {
            dx1 = dx1n / norm;
            dy1 = dy1n / norm;
            lyap_sum += log(norm);
            lyap_count++;
        }

        x = xn;
        y = yn;
    }

    /* --- Collection phase --- */
    int count = 0;
    for (int i = 0; i < n_iter; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            break;
        }

        out_x[count] = xn;
        out_y[count] = yn;
        count++;

        /* Continue Lyapunov computation */
        double j00, j01, j10, j11;
        cosmo_jacobian(alpha, mu, eps, v, x, y, &j00, &j01, &j10, &j11);
        double dx1n = j00 * dx1 + j01 * dy1;
        double dy1n = j10 * dx1 + j11 * dy1;
        double norm = sqrt(dx1n * dx1n + dy1n * dy1n);
        if (norm > 0.0) {
            dx1 = dx1n / norm;
            dy1 = dy1n / norm;
            lyap_sum += log(norm);
            lyap_count++;
        }

        x = xn;
        y = yn;
    }

    *out_lambda1 = (lyap_count > 0) ? lyap_sum / lyap_count : 0.0;
    return count;
}

/* =========================================================================
 * DENSITY (streaming -- no intermediate trajectory storage)
 * ========================================================================= */

EXPORT void cosmo_density(
    double alpha, double mu, double eps,
    int n_iter, int width, int height, double scale,
    int n_warmup, double v,
    float *out_density
) {
    /* Zero the grid */
    memset(out_density, 0, (size_t)width * height * sizeof(float));

    double x = SACRED_X0, y = SACRED_Y0;
    double xn, yn;
    double cx = width / 2.0;
    double cy = height / 2.0;
    double sh = scale * height;

    /* --- Warmup --- */
    for (int i = 0; i < n_warmup; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            return;  /* divergent -- leave grid zeroed */
        }
        x = xn;
        y = yn;
    }

    /* --- Streaming density accumulation --- */
    for (int i = 0; i < n_iter; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            break;
        }

        int px = (int)(cx + xn * sh);
        int py = (int)(cy + yn * sh);

        if (px >= 0 && px < width && py >= 0 && py < height) {
            out_density[py * width + px] += 1.0f;
        }

        x = xn;
        y = yn;
    }
}

/* =========================================================================
 * DENSITY + LYAPUNOV (combined pass)
 * ========================================================================= */

EXPORT void cosmo_density_lyapunov(
    double alpha, double mu, double eps,
    int n_iter, int width, int height, double scale,
    int n_warmup, double v,
    float *out_density,
    double *out_lambda1
) {
    memset(out_density, 0, (size_t)width * height * sizeof(float));

    double x = SACRED_X0, y = SACRED_Y0;
    double xn, yn;
    double cx = width / 2.0;
    double cy = height / 2.0;
    double sh = scale * height;

    double dx1 = 1.0, dy1 = 0.0;
    double lyap_sum = 0.0;
    int lyap_count = 0;

    for (int i = 0; i < n_warmup; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            *out_lambda1 = 1e6;
            return;
        }

        double j00, j01, j10, j11;
        cosmo_jacobian(alpha, mu, eps, v, x, y, &j00, &j01, &j10, &j11);
        double dx1n = j00 * dx1 + j01 * dy1;
        double dy1n = j10 * dx1 + j11 * dy1;
        double norm = sqrt(dx1n * dx1n + dy1n * dy1n);
        if (norm > 0.0) {
            dx1 = dx1n / norm;
            dy1 = dy1n / norm;
            lyap_sum += log(norm);
            lyap_count++;
        }

        x = xn;
        y = yn;
    }

    for (int i = 0; i < n_iter; i++) {
        cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
        if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) {
            break;
        }

        int px = (int)(cx + xn * sh);
        int py = (int)(cy + yn * sh);
        if (px >= 0 && px < width && py >= 0 && py < height) {
            out_density[py * width + px] += 1.0f;
        }

        double j00, j01, j10, j11;
        cosmo_jacobian(alpha, mu, eps, v, x, y, &j00, &j01, &j10, &j11);
        double dx1n = j00 * dx1 + j01 * dy1;
        double dy1n = j10 * dx1 + j11 * dy1;
        double norm = sqrt(dx1n * dx1n + dy1n * dy1n);
        if (norm > 0.0) {
            dx1 = dx1n / norm;
            dy1 = dy1n / norm;
            lyap_sum += log(norm);
            lyap_count++;
        }

        x = xn;
        y = yn;
    }

    *out_lambda1 = (lyap_count > 0) ? lyap_sum / lyap_count : 0.0;
}

/* =========================================================================
 * JACOBIAN DETERMINANT (single point)
 * ========================================================================= */

EXPORT double cosmo_jacobian_det(
    double alpha, double mu, double eps,
    double x, double y, double v
) {
    double j00, j01, j10, j11;
    cosmo_jacobian(alpha, mu, eps, v, x, y, &j00, &j01, &j10, &j11);
    return j00 * j11 - j01 * j10;
}

/* =========================================================================
 * BATCH TRAJECTORY (OpenMP parallel)
 * ========================================================================= */

EXPORT void cosmo_trajectory_batch(
    const double *alphas, const double *mus, const double *epsilons,
    int n_entities, int n_iter, int n_warmup, double v,
    double *out_x, double *out_y, int *out_counts
) {
    int e;
    #pragma omp parallel for schedule(dynamic)
    for (e = 0; e < n_entities; e++) {
        int offset = e * n_iter;
        out_counts[e] = cosmo_trajectory(
            alphas[e], mus[e], epsilons[e],
            n_iter, n_warmup, v,
            out_x + offset, out_y + offset
        );
    }
}

/* =========================================================================
 * BATCH DENSITY (OpenMP parallel)
 * ========================================================================= */

EXPORT void cosmo_density_batch(
    const double *alphas, const double *mus, const double *epsilons,
    int n_entities, int n_iter,
    int width, int height, double scale,
    int n_warmup, double v,
    float *out_densities, double *out_lambdas
) {
    size_t grid_size = (size_t)width * height;

    int e;
    #pragma omp parallel for schedule(dynamic)
    for (e = 0; e < n_entities; e++) {
        cosmo_density_lyapunov(
            alphas[e], mus[e], epsilons[e],
            n_iter, width, height, scale,
            n_warmup, v,
            out_densities + e * grid_size,
            out_lambdas + e
        );
    }
}

/* =========================================================================
 * MULTI-STREAM DENSITY  (canonical Jupyter parity, added 2026-05-05)
 * =========================================================================
 *
 * Mirrors the v2 pipeline added to ANIMA/COMPLETE/CRUCIBLE/_payload/
 * egregore_render.py (egregore_density_streams). Each of n_streams
 * uses a unique Mulberry32-seeded initial condition in [-1.5, 1.5]^2,
 * and accumulates n_points iterations into the density grid.
 *
 * Mulberry32 reference: same one used in egregore_maps.cpp::Rng — small,
 * fast, decent statistical quality, deterministic from `seed`.
 * ========================================================================= */

static inline unsigned int mulberry32(unsigned int *state) {
    unsigned int z = (*state += 0x6D2B79F5u);
    z = (z ^ (z >> 15)) * (z | 1u);
    z ^= z + (z ^ (z >> 7)) * (z | 61u);
    return z ^ (z >> 14);
}

static inline double mulberry32_uniform(unsigned int *state) {
    return (double)(mulberry32(state) & 0xFFFFFFu) / (double)0xFFFFFFu;
}

static inline double mulberry32_range(unsigned int *state, double a, double b) {
    return a + (b - a) * mulberry32_uniform(state);
}

EXPORT void cosmo_density_streams(
    double alpha, double mu, double eps, double v,
    int n_streams, int n_points,
    double cx, double cy, double half_w, double half_h,
    int width, int height,
    unsigned int seed,
    float *out_density
) {
    memset(out_density, 0, (size_t)width * height * sizeof(float));

    if (half_w <= 0.0 || half_h <= 0.0) return;
    double sx = (double)width  / (2.0 * half_w);
    double sy = (double)height / (2.0 * half_h);
    double xmin = cx - half_w;
    double ymin = cy - half_h;

    /* One PRNG state per call (deterministic from seed). For OpenMP
       parallelism we'd want per-thread state; the simple serial loop
       below keeps the deterministic ordering. */
    unsigned int rng_state = seed ? seed : 0xE6E60Eu;

    for (int s = 0; s < n_streams; s++) {
        double x = mulberry32_range(&rng_state, -1.5, 1.5);
        double y = mulberry32_range(&rng_state, -1.5, 1.5);
        double xn, yn;

        for (int p = 0; p < n_points; p++) {
            cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
            if (xn != xn || yn != yn) break;     /* NaN */
            if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) break;
            x = xn; y = yn;
            int px = (int)((x - xmin) * sx);
            int py = (int)((y - ymin) * sy);
            if (px >= 0 && px < width && py >= 0 && py < height) {
                out_density[py * width + px] += 1.0f;
            }
        }
    }
}

/* =========================================================================
 * ADAPTIVE LENS PROBE
 * =========================================================================
 *
 * Match Egregore.ipynb cell 2 lines 73-80:
 *     cx, cy = np.median(...)
 *     core_size = max(percentile(50%), percentile(50%))
 *     edge_limit = max(percentile(99.8%), percentile(99.8%)) * 1.15
 *     adaptive_ceiling = max(40.0, core_size * 20.0)
 *     limit = max(min(edge_limit, adaptive_ceiling), 0.1)
 *
 * We collect probe samples, qsort, and pick percentiles directly.
 * ========================================================================= */

static int dbl_cmp(const void *a, const void *b) {
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da < db) ? -1 : (da > db) ? 1 : 0;
}

EXPORT void cosmo_streams_probe_lens(
    double alpha, double mu, double eps, double v,
    int n_probe_streams, int n_probe_points,
    unsigned int seed,
    double *out_cx, double *out_cy,
    double *out_half_w, double *out_half_h
) {
    /* Collect up to n_probe_streams * n_probe_points samples. */
    int max_samples = n_probe_streams * n_probe_points;
    double *xs = (double *)malloc(sizeof(double) * (size_t)max_samples);
    double *ys = (double *)malloc(sizeof(double) * (size_t)max_samples);
    if (!xs || !ys) {
        free(xs); free(ys);
        *out_cx = 0.0; *out_cy = 0.0;
        *out_half_w = 6.0; *out_half_h = 6.0;
        return;
    }

    unsigned int rng_state = seed ? seed : 0xE6E60Eu;
    int n = 0;
    for (int s = 0; s < n_probe_streams; s++) {
        double x = mulberry32_range(&rng_state, -1.5, 1.5);
        double y = mulberry32_range(&rng_state, -1.5, 1.5);
        double xn, yn;
        for (int p = 0; p < n_probe_points; p++) {
            cosmo_step(alpha, mu, eps, v, x, y, &xn, &yn);
            if (xn != xn || yn != yn) break;
            if (fabs(xn) > SACRED_DIVERGE || fabs(yn) > SACRED_DIVERGE) break;
            x = xn; y = yn;
            xs[n] = x; ys[n] = y;
            n++;
        }
    }

    if (n < 8) {
        /* Not enough samples - return safe default. */
        *out_cx = 0.0; *out_cy = 0.0;
        *out_half_w = 6.0; *out_half_h = 6.0;
        free(xs); free(ys);
        return;
    }

    qsort(xs, (size_t)n, sizeof(double), dbl_cmp);
    qsort(ys, (size_t)n, sizeof(double), dbl_cmp);

    double cx = xs[n / 2];
    double cy = ys[n / 2];

    /* Compute |xs - cx| and |ys - cy| arrays for percentile of distance. */
    double *dx = (double *)malloc(sizeof(double) * (size_t)n);
    double *dy = (double *)malloc(sizeof(double) * (size_t)n);
    if (!dx || !dy) {
        *out_cx = cx; *out_cy = cy;
        *out_half_w = 6.0; *out_half_h = 6.0;
        free(dx); free(dy); free(xs); free(ys);
        return;
    }
    for (int i = 0; i < n; i++) {
        dx[i] = fabs(xs[i] - cx);
        dy[i] = fabs(ys[i] - cy);
    }
    qsort(dx, (size_t)n, sizeof(double), dbl_cmp);
    qsort(dy, (size_t)n, sizeof(double), dbl_cmp);

    int idx_50  = (int)(0.500 * n);
    int idx_998 = (int)(0.998 * n);
    if (idx_50  >= n) idx_50  = n - 1;
    if (idx_998 >= n) idx_998 = n - 1;

    double core_size = (dx[idx_50]  > dy[idx_50])  ? dx[idx_50]  : dy[idx_50];
    double edge_lim  = ((dx[idx_998] > dy[idx_998]) ? dx[idx_998] : dy[idx_998]) * 1.15;
    double ceiling   = (40.0 > core_size * 20.0) ? 40.0 : core_size * 20.0;
    double limit     = (edge_lim < ceiling) ? edge_lim : ceiling;
    if (limit < 0.1) limit = 0.1;

    *out_cx = cx;
    *out_cy = cy;
    *out_half_w = limit;
    *out_half_h = limit;

    free(dx); free(dy); free(xs); free(ys);
}
