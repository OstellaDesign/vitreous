/*
 * ANANKE MAPS -- implementation. See header for design.
 *
 * Direct port of ANIMA/TOOLS/FORGE/ananke_maps.py. Trajectories blow-up
 * sentinel: NaN propagates from the first overflow point onward (matches
 * the Python behavior — easier than vector-fitting valid prefixes later).
 *
 * AUTHOR: Star Seeker
 */

#include "ananke_maps.h"
#include "forge_common.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ── GEMINUS ────────────────────────────────────────────────────────────── */
void ananke_geminus_traj(double alpha, double mu, double eps, int n,
                         double *xs, double *ys) {
    if (n <= 0) return;
    xs[0] = 0.1; ys[0] = 0.1;
    for (int i = 1; i < n; ++i) {
        const double px = xs[i - 1], py = ys[i - 1];
        const double nx = sin(alpha * py) + eps * cos(alpha * px);
        const double ny = sin(mu    * px) - eps * cos(mu    * py);
        xs[i] = nx; ys[i] = ny;
        if (fabs(nx) > 1e6 || fabs(ny) > 1e6) {
            for (int j = i; j < n; ++j) { xs[j] = NAN; ys[j] = NAN; }
            return;
        }
    }
}

/* ── NUMINOSUM (3D, with per-step speed) ───────────────────────────────── */
void ananke_numinosum_traj(double alpha, double mu, double eps, int n,
                           double *xs, double *ys, double *zs,
                           double *speeds) {
    if (n <= 0) return;
    const double V = 0.3;
    xs[0] = 0.1; ys[0] = 0.1; zs[0] = 0.1; speeds[0] = 0.0;
    for (int i = 1; i < n; ++i) {
        const double x = xs[i - 1], y = ys[i - 1], z = zs[i - 1];
        const double xn = sin(alpha * y) + mu * cos(alpha * x) + eps * sin(V * x * y);
        const double yn = sin(alpha * z) - mu * cos(alpha * y) + eps * cos(V * y * z);
        const double zn = sin(alpha * x) + mu * cos(alpha * z) + eps * sin(V * z * x);
        xs[i] = xn; ys[i] = yn; zs[i] = zn;
        const double dx = xn - x, dy = yn - y, dz = zn - z;
        speeds[i] = sqrt(dx * dx + dy * dy + dz * dz);
        if (fabs(xn) > 1e6 || fabs(yn) > 1e6 || fabs(zn) > 1e6) {
            for (int j = i; j < n; ++j) {
                xs[j] = NAN; ys[j] = NAN; zs[j] = NAN; speeds[j] = 0.0;
            }
            return;
        }
    }
}

/* ── QUADRUP TWO ───────────────────────────────────────────────────────── */
void ananke_quadrup_two_traj(double alpha, double mu, double eps, int n,
                             double *xs, double *ys) {
    if (n <= 0) return;
    const double a = alpha;
    const double b = fabs(mu)  + 0.1;
    const double c = fabs(eps) + 0.1;
    xs[0] = 0.1; ys[0] = 0.1;
    for (int i = 1; i < n; ++i) {
        const double px = xs[i - 1], py = ys[i - 1];
        const double sgn = (px >= 0.0) ? 1.0 : -1.0;
        const double inner = b * px - c;
        const double log_term = log(fabs(inner) + 1e-12);
        const double atan_arg = (px * px * c - b) * (px * px * c - b);
        const double nx = py - sgn * sin(log_term) * atan(atan_arg);
        const double ny = a - px;
        xs[i] = nx; ys[i] = ny;
        if (fabs(nx) > 1e6 || fabs(ny) > 1e6) {
            for (int j = i; j < n; ++j) { xs[j] = NAN; ys[j] = NAN; }
            return;
        }
    }
}

/* ── 3D → 2D iso projection ────────────────────────────────────────────── */
void ananke_project_3d(const double *xs, const double *ys, const double *zs,
                       int n, double elev_deg, double azim_deg,
                       double *xs_out, double *ys_out) {
    const double e = elev_deg * M_PI / 180.0;
    const double a = azim_deg * M_PI / 180.0;
    const double ca = cos(a), sa = sin(a);
    const double ce = cos(e), se = sin(e);
    for (int i = 0; i < n; ++i) {
        if (isnan(xs[i]) || isnan(ys[i]) || isnan(zs[i])) {
            xs_out[i] = NAN; ys_out[i] = NAN;
            continue;
        }
        xs_out[i] =  xs[i] * ca + ys[i] * sa;
        ys_out[i] = -xs[i] * sa * se + ys[i] * ca * se + zs[i] * ce;
    }
}

/* ── HSV→RGB helper for velocity colormap ──────────────────────────────── */
static void hsv_to_rgb_local(double h, double c, double *r, double *g, double *b) {
    /* h in degrees; c is the value/luminance (we use 0..1) */
    const double hh = h / 60.0;
    const double xc = c * (1.0 - fabs(fmod(hh, 2.0) - 1.0));
    double rr = 0, gg = 0, bb = 0;
    int seg = (int)hh;
    if      (seg == 0) { rr = c;  gg = xc; bb = 0;  }
    else if (seg == 1) { rr = xc; gg = c;  bb = 0;  }
    else if (seg == 2) { rr = 0;  gg = c;  bb = xc; }
    else if (seg == 3) { rr = 0;  gg = xc; bb = c;  }
    else if (seg == 4) { rr = xc; gg = 0;  bb = c;  }
    else               { rr = c;  gg = 0;  bb = xc; }
    *r = rr; *g = gg; *b = bb;
}

/* ── Golden density renderer ──────────────────────────────────────────── */
int ananke_render_golden(const double *xs, const double *ys,
                         const double *weights, int n, int size,
                         unsigned char *out_rgb) {
    if (n <= 0 || size <= 0 || !out_rgb) return 0;

    /* Black out the buffer first; we may early-return on degenerate input. */
    memset(out_rgb, 0, (size_t)size * (size_t)size * 3);

    /* Find valid range over non-NaN points. */
    double xmin =  1e300, xmax = -1e300;
    double ymin =  1e300, ymax = -1e300;
    int valid = 0;
    for (int i = 0; i < n; ++i) {
        if (isnan(xs[i]) || isnan(ys[i])) continue;
        ++valid;
        if (xs[i] < xmin) xmin = xs[i];
        if (xs[i] > xmax) xmax = xs[i];
        if (ys[i] < ymin) ymin = ys[i];
        if (ys[i] > ymax) ymax = ys[i];
    }
    if (valid < 10) return 0;

    /* 5% margin on each side, with floor to avoid /0 on degenerate fixed pts. */
    double dx = (xmax - xmin) * 0.05; if (dx < 0.01) dx = 0.01;
    double dy = (ymax - ymin) * 0.05; if (dy < 0.01) dy = 0.01;
    xmin -= dx; xmax += dx; ymin -= dy; ymax += dy;
    const double xrange = xmax - xmin;
    const double yrange = ymax - ymin;
    if (xrange <= 0.0 || yrange <= 0.0) return 0;

    /* Allocate density + (optional) weight grids. */
    const size_t cells = (size_t)size * (size_t)size;
    float *H = (float *)calloc(cells, sizeof(float));
    if (!H) return 0;
    float *W = NULL;
    if (weights) {
        W = (float *)calloc(cells, sizeof(float));
        if (!W) { free(H); return 0; }
    }

    /* Bin valid points. */
    for (int i = 0; i < n; ++i) {
        if (isnan(xs[i]) || isnan(ys[i])) continue;
        int xi = (int)((xs[i] - xmin) / xrange * (double)(size - 1));
        int yi = (int)((ys[i] - ymin) / yrange * (double)(size - 1));
        if (xi < 0) xi = 0; else if (xi >= size) xi = size - 1;
        if (yi < 0) yi = 0; else if (yi >= size) yi = size - 1;
        const size_t idx = (size_t)yi * (size_t)size + (size_t)xi;
        H[idx] += 1.0f;
        if (W) W[idx] += (float)weights[i];
    }

    /* Adaptive σ from raw occupancy (matches Python). */
    int occ_raw = 0;
    for (size_t i = 0; i < cells; ++i) if (H[i] > 0.0f) ++occ_raw;
    const double frac = (double)occ_raw / (double)cells;
    double sigma;
    if      (frac < 0.001) sigma = 5.0;
    else if (frac < 0.01)  sigma = 3.0;
    else if (frac < 0.05)  sigma = 1.5;
    else                    sigma = 0.7;

    fc_gaussian_blur(H, size, size, sigma);
    if (W) fc_gaussian_blur(W, size, size, sigma);

    /* Find max for log-normalization. */
    float Hmax = 0.0f;
    for (size_t i = 0; i < cells; ++i) if (H[i] > Hmax) Hmax = H[i];
    if (Hmax <= 0.0f) { free(H); free(W); return 0; }
    const double log_hmax = log(1.0 + (double)Hmax);

    int occupied = 0;
    for (size_t i = 0; i < cells; ++i) if (H[i] > 0.0f) ++occupied;

    if (W) {
        /* Velocity HSV path: per-bin mean weight, normalized to [0,1]. */
        for (size_t i = 0; i < cells; ++i) {
            if (H[i] > 0.0f) W[i] /= H[i];
        }
        float wmin =  1e30f, wmax = -1e30f;
        for (size_t i = 0; i < cells; ++i) {
            if (H[i] > 0.0f) {
                if (W[i] < wmin) wmin = W[i];
                if (W[i] > wmax) wmax = W[i];
            }
        }
        const float wspan = wmax - wmin;
        for (size_t i = 0; i < cells; ++i) {
            if (H[i] <= 0.0f) continue;
            const double L  = log(1.0 + (double)H[i]) / log_hmax;
            const double WN = (wspan > 0.0f) ? (double)((W[i] - wmin) / wspan) : 0.0;
            /* hue: 270° (violet, slow) → 45° (gold, fast) */
            double hue = 270.0 - WN * 225.0;
            if (hue < 45.0)  hue = 45.0;
            if (hue > 270.0) hue = 270.0;
            double r, g, b;
            hsv_to_rgb_local(hue, L, &r, &g, &b);
            unsigned char *p = out_rgb + i * 3;
            int rv = (int)(r * 255.0); if (rv < 0) rv = 0; else if (rv > 255) rv = 255;
            int gv = (int)(g * 255.0); if (gv < 0) gv = 0; else if (gv > 255) gv = 255;
            int bv = (int)(b * 255.0); if (bv < 0) bv = 0; else if (bv > 255) bv = 255;
            p[0] = (unsigned char)rv;
            p[1] = (unsigned char)gv;
            p[2] = (unsigned char)bv;
        }
    } else {
        /* Golden colormap: void → amber → near-white. */
        for (size_t i = 0; i < cells; ++i) {
            const double L = log(1.0 + (double)H[i]) / log_hmax;
            int rv = (int)(L * 255.0 * 0.90);  if (rv > 230) rv = 230; else if (rv < 0) rv = 0;
            int gv = (int)(L * 255.0 * 0.76);  if (gv > 194) gv = 194; else if (gv < 0) gv = 0;
            int bv = (int)(L * 255.0 * 0.35);  if (bv >  90) bv =  90; else if (bv < 0) bv = 0;
            unsigned char *p = out_rgb + i * 3;
            p[0] = (unsigned char)rv;
            p[1] = (unsigned char)gv;
            p[2] = (unsigned char)bv;
        }
    }

    free(H);
    free(W);
    return occupied;
}
