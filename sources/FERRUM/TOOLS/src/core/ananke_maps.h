/*
 * ANANKE MAPS -- shared trajectory math + density rendering for the
 * Ananke-family forges (GEMINUS, NUMINOSUM, QUADRUP).
 *
 * Direct C port of ANIMA/TOOLS/FORGE/ananke_maps.py. All three trajectory
 * functions return their points into caller-allocated double arrays. The
 * golden density renderer accumulates points into a 2D bin grid, applies
 * an adaptive Gaussian blur, and either tints by log-luminance (golden)
 * or by per-point weights (velocity HSV for NUMINOSUM).
 *
 * AUTHOR: Star Seeker
 */

#ifndef ANANKE_MAPS_H
#define ANANKE_MAPS_H

#ifdef __cplusplus
extern "C" {
#endif

/* ── Trajectory functions ────────────────────────────────────────────────
 * Each writes n points into caller-allocated arrays. NaN sentinel marks
 * trajectory blow-up (|x|>1e6 or |y|>1e6); subsequent points are NaN. */

/* GEMINUS map — twinned Cosmopoiesis (no V*x*y coupling).
 *   x' = sin(α·y) + ε·cos(α·x)
 *   y' = sin(μ·x) − ε·cos(μ·y)
 */
void ananke_geminus_traj(double alpha, double mu, double eps, int n,
                         double *xs, double *ys);

/* NUMINOSUM map — 3D Cosmopoiesis with cyclic permutation x→y→z→x.
 * speeds[i] = ‖p[i] − p[i−1]‖ (used as velocity weight for HSV cmap). */
void ananke_numinosum_traj(double alpha, double mu, double eps, int n,
                           double *xs, double *ys, double *zs,
                           double *speeds);

/* QUADRUP TWO (Ananke engine 28) — Hopalong-trig bridge.
 *   b = |μ| + 0.1; c = |ε| + 0.1
 *   x' = y − sgn(x)·sin(log|b·x − c|)·atan((x²·c − b)²)
 *   y' = α − x
 */
void ananke_quadrup_two_traj(double alpha, double mu, double eps, int n,
                             double *xs, double *ys);

/* ── 3D → 2D iso-ish projection (NUMINOSUM only) ───────────────────────── */
void ananke_project_3d(const double *xs, const double *ys, const double *zs,
                       int n, double elev_deg, double azim_deg,
                       double *xs_out, double *ys_out);

/* ── Golden density renderer ──────────────────────────────────────────────
 * Bins (xs, ys) into a size×size grid, applies adaptive Gaussian blur,
 * and writes RGB into out_rgb (3*size*size bytes, caller-allocated).
 *
 * If weights == NULL: golden colormap (void→amber→white) on log-luminance.
 * If weights != NULL: HSV velocity colormap (slow=violet, fast=gold)
 *                     using mean-weight per occupied bin.
 *
 * Returns the number of occupied bins, or 0 if too few valid points. */
int ananke_render_golden(const double *xs, const double *ys,
                         const double *weights, int n, int size,
                         unsigned char *out_rgb);

#ifdef __cplusplus
}
#endif

#endif /* ANANKE_MAPS_H */
