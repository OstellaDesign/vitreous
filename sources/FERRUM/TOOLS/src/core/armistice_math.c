/*
 * ARMISTICE MATH -- Implementation
 * Pure C numerical primitives. No dependencies beyond math.h + stdlib.h.
 *
 * AUTHOR: Star Seeker
 */

#include "armistice_math.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>

/* ═══════════════════════════════════════════════════════════════════════
 * DESCRIPTIVE STATISTICS
 * ═══════════════════════════════════════════════════════════════════════ */

void stats_mean_var(const double *data, size_t n, double *mean, double *var) {
    if (n == 0) { *mean = 0; *var = 0; return; }
    double s = 0, s2 = 0;
    for (size_t i = 0; i < n; i++) { s += data[i]; s2 += data[i] * data[i]; }
    *mean = s / n;
    *var = (s2 / n) - (*mean) * (*mean);
}

static int dbl_cmp(const void *a, const void *b) {
    double da = *(const double *)a, db = *(const double *)b;
    return (da > db) - (da < db);
}

Stats stats_compute(const double *data, size_t n) {
    Stats st = {0};
    if (n == 0) return st;

    st.count = n;
    st.min = DBL_MAX; st.max = -DBL_MAX;

    /* Pass 1: sum, min, max */
    for (size_t i = 0; i < n; i++) {
        st.sum += data[i];
        if (data[i] < st.min) st.min = data[i];
        if (data[i] > st.max) st.max = data[i];
    }
    st.mean = st.sum / n;

    /* Pass 2: variance, skewness, kurtosis */
    double m2 = 0, m3 = 0, m4 = 0;
    for (size_t i = 0; i < n; i++) {
        double d = data[i] - st.mean;
        m2 += d * d;
        m3 += d * d * d;
        m4 += d * d * d * d;
    }
    st.variance = m2 / n;
    st.stddev = sqrt(st.variance);
    if (st.stddev > 1e-15) {
        st.skewness = (m3 / n) / (st.stddev * st.stddev * st.stddev);
        st.kurtosis = (m4 / n) / (st.variance * st.variance) - 3.0;
    }

    /* Median via sorted copy */
    double *sorted = (double *)malloc(n * sizeof(double));
    if (sorted) {
        memcpy(sorted, data, n * sizeof(double));
        qsort(sorted, n, sizeof(double), dbl_cmp);
        st.median = (n % 2) ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;
        free(sorted);
    }

    return st;
}

/* ═══════════════════════════════════════════════════════════════════════
 * HISTOGRAMS
 * ═══════════════════════════════════════════════════════════════════════ */

Histogram histogram_build(const double *data, size_t n, int n_bins,
                          double lo, double hi) {
    Histogram h = {0};
    h.n_bins = n_bins;
    h.lo = lo; h.hi = hi;
    h.bin_width = (hi - lo) / n_bins;
    h.counts = (double *)calloc(n_bins, sizeof(double));
    h.edges = (double *)malloc((n_bins + 1) * sizeof(double));
    for (int i = 0; i <= n_bins; i++)
        h.edges[i] = lo + i * h.bin_width;

    for (size_t i = 0; i < n; i++) {
        if (data[i] < lo || data[i] >= hi) continue;
        int bin = (int)((data[i] - lo) / h.bin_width);
        if (bin >= n_bins) bin = n_bins - 1;
        h.counts[bin] += 1.0;
        h.total++;
    }
    return h;
}

Histogram histogram_auto(const double *data, size_t n, int n_bins) {
    double lo = DBL_MAX, hi = -DBL_MAX;
    for (size_t i = 0; i < n; i++) {
        if (data[i] < lo) lo = data[i];
        if (data[i] > hi) hi = data[i];
    }
    if (hi <= lo) hi = lo + 1.0;
    return histogram_build(data, n, n_bins, lo, hi + 1e-10);
}

void histogram_normalize(Histogram *h) {
    if (h->total == 0) return;
    for (int i = 0; i < h->n_bins; i++)
        h->counts[i] /= (double)h->total * h->bin_width;
}

double histogram_entropy(const Histogram *h) {
    double ent = 0;
    for (int i = 0; i < h->n_bins; i++) {
        double p = h->counts[i];
        if (p > 1e-15)
            ent -= p * log2(p);
    }
    return ent;
}

double histogram_jsd(const Histogram *a, const Histogram *b) {
    if (a->n_bins != b->n_bins) return -1;
    double jsd = 0;
    for (int i = 0; i < a->n_bins; i++) {
        double p = a->counts[i], q = b->counts[i];
        double m = (p + q) / 2.0;
        if (m < 1e-15) continue;
        if (p > 1e-15) jsd += p * log2(p / m);
        if (q > 1e-15) jsd += q * log2(q / m);
    }
    return jsd / 2.0;
}

void histogram_free(Histogram *h) {
    free(h->counts); h->counts = NULL;
    free(h->edges); h->edges = NULL;
}

/* ═══════════════════════════════════════════════════════════════════════
 * CORRELATION & SIMILARITY
 * ═══════════════════════════════════════════════════════════════════════ */

double correlation_pearson(const double *x, const double *y, size_t n) {
    if (n < 2) return 0;
    double mx, my, vx, vy;
    stats_mean_var(x, n, &mx, &vx);
    stats_mean_var(y, n, &my, &vy);
    double sx = sqrt(vx), sy = sqrt(vy);
    if (sx < 1e-15 || sy < 1e-15) return 0;
    double cov = 0;
    for (size_t i = 0; i < n; i++)
        cov += (x[i] - mx) * (y[i] - my);
    return (cov / n) / (sx * sy);
}

double correlation_ncc(const double *a, const double *b, size_t n) {
    double ma, mb, va, vb;
    stats_mean_var(a, n, &ma, &va);
    stats_mean_var(b, n, &mb, &vb);
    double denom = sqrt(va * n) * sqrt(vb * n);
    if (denom < 1e-15) return 0;
    double sum = 0;
    for (size_t i = 0; i < n; i++)
        sum += (a[i] - ma) * (b[i] - mb);
    return sum / denom;
}

double correlation_spearman(const double *x, const double *y, size_t n) {
    /* Rank-based: convert to ranks then Pearson */
    size_t *rx = argsort(x, n);
    size_t *ry = argsort(y, n);
    double *rank_x = (double *)malloc(n * sizeof(double));
    double *rank_y = (double *)malloc(n * sizeof(double));
    for (size_t i = 0; i < n; i++) { rank_x[rx[i]] = (double)i; rank_y[ry[i]] = (double)i; }
    double r = correlation_pearson(rank_x, rank_y, n);
    free(rx); free(ry); free(rank_x); free(rank_y);
    return r;
}

double similarity_cosine(const double *a, const double *b, size_t n) {
    double dot = 0, na = 0, nb = 0;
    for (size_t i = 0; i < n; i++) {
        dot += a[i] * b[i];
        na += a[i] * a[i];
        nb += b[i] * b[i];
    }
    double denom = sqrt(na) * sqrt(nb);
    return denom > 1e-15 ? dot / denom : 0;
}

double distance_euclidean(const double *a, const double *b, size_t n) {
    double sum = 0;
    for (size_t i = 0; i < n; i++) {
        double d = a[i] - b[i];
        sum += d * d;
    }
    return sqrt(sum);
}

/* ═══════════════════════════════════════════════════════════════════════
 * SORTING & SELECTION
 * ═══════════════════════════════════════════════════════════════════════ */

double quickselect(double *data, size_t n, size_t k) {
    if (n <= 1) return data[0];
    double pivot = data[n / 2];
    size_t lo = 0, hi = 0, eq = 0;
    double *below = (double *)malloc(n * sizeof(double));
    double *above = (double *)malloc(n * sizeof(double));
    for (size_t i = 0; i < n; i++) {
        if (data[i] < pivot) below[lo++] = data[i];
        else if (data[i] > pivot) above[hi++] = data[i];
        else eq++;
    }
    double result;
    if (k < lo) result = quickselect(below, lo, k);
    else if (k < lo + eq) result = pivot;
    else result = quickselect(above, hi, k - lo - eq);
    free(below); free(above);
    return result;
}

double percentile(const double *data, size_t n, double pct) {
    double *copy = (double *)malloc(n * sizeof(double));
    memcpy(copy, data, n * sizeof(double));
    size_t k = (size_t)(pct / 100.0 * (n - 1));
    if (k >= n) k = n - 1;
    double result = quickselect(copy, n, k);
    free(copy);
    return result;
}

typedef struct { double val; size_t idx; } IdxVal;
static int idxval_cmp(const void *a, const void *b) {
    double da = ((const IdxVal *)a)->val, db = ((const IdxVal *)b)->val;
    return (da > db) - (da < db);
}

size_t *argsort(const double *data, size_t n) {
    IdxVal *iv = (IdxVal *)malloc(n * sizeof(IdxVal));
    for (size_t i = 0; i < n; i++) { iv[i].val = data[i]; iv[i].idx = i; }
    qsort(iv, n, sizeof(IdxVal), idxval_cmp);
    size_t *indices = (size_t *)malloc(n * sizeof(size_t));
    for (size_t i = 0; i < n; i++) indices[i] = iv[i].idx;
    free(iv);
    return indices;
}

/* ═══════════════════════════════════════════════════════════════════════
 * LINEAR ALGEBRA (2x2)
 * ═══════════════════════════════════════════════════════════════════════ */

Mat2 mat2_mul(Mat2 a, Mat2 b) {
    Mat2 r;
    r.m[0][0] = a.m[0][0]*b.m[0][0] + a.m[0][1]*b.m[1][0];
    r.m[0][1] = a.m[0][0]*b.m[0][1] + a.m[0][1]*b.m[1][1];
    r.m[1][0] = a.m[1][0]*b.m[0][0] + a.m[1][1]*b.m[1][0];
    r.m[1][1] = a.m[1][0]*b.m[0][1] + a.m[1][1]*b.m[1][1];
    return r;
}

double mat2_det(Mat2 m) {
    return m.m[0][0]*m.m[1][1] - m.m[0][1]*m.m[1][0];
}

double mat2_trace(Mat2 m) {
    return m.m[0][0] + m.m[1][1];
}

void mat2_eigenvalues(Mat2 m, double *eval1, double *eval2) {
    double tr = mat2_trace(m);
    double det = mat2_det(m);
    double disc = tr * tr - 4.0 * det;
    if (disc < 0) disc = 0;  /* complex eigenvalues: return real part */
    double sq = sqrt(disc);
    *eval1 = (tr + sq) / 2.0;
    *eval2 = (tr - sq) / 2.0;
}

/* ═══════════════════════════════════════════════════════════════════════
 * ANGULAR / RADIAL PROFILING
 * ═══════════════════════════════════════════════════════════════════════ */

void centroid_2d(const double *xs, const double *ys, const double *weights,
                 size_t n, double *cx, double *cy) {
    double sx = 0, sy = 0, sw = 0;
    for (size_t i = 0; i < n; i++) {
        double w = weights ? weights[i] : 1.0;
        sx += xs[i] * w;
        sy += ys[i] * w;
        sw += w;
    }
    *cx = sw > 1e-15 ? sx / sw : 0;
    *cy = sw > 1e-15 ? sy / sw : 0;
}

void angular_profile(const double *xs, const double *ys, const double *weights,
                     size_t n_pts, int n_bins, double *profile) {
    double cx, cy;
    centroid_2d(xs, ys, weights, n_pts, &cx, &cy);

    memset(profile, 0, n_bins * sizeof(double));
    double bin_width = 2.0 * M_PI / n_bins;

    for (size_t i = 0; i < n_pts; i++) {
        double theta = atan2(ys[i] - cy, xs[i] - cx);  /* [-pi, pi] */
        int bin = (int)((theta + M_PI) / bin_width);
        if (bin >= n_bins) bin = n_bins - 1;
        if (bin < 0) bin = 0;
        profile[bin] += weights ? weights[i] : 1.0;
    }

    /* Normalize to sum=1 */
    double total = 0;
    for (int i = 0; i < n_bins; i++) total += profile[i];
    if (total > 1e-15)
        for (int i = 0; i < n_bins; i++) profile[i] /= total;
}

void radial_profile(const double *xs, const double *ys, const double *weights,
                    size_t n_pts, int n_bins, double r_max, double *profile) {
    double cx, cy;
    centroid_2d(xs, ys, weights, n_pts, &cx, &cy);

    memset(profile, 0, n_bins * sizeof(double));
    double *counts = (double *)calloc(n_bins, sizeof(double));
    double bin_width = r_max / n_bins;

    for (size_t i = 0; i < n_pts; i++) {
        double dx = xs[i] - cx, dy = ys[i] - cy;
        double r = sqrt(dx * dx + dy * dy);
        int bin = (int)(r / bin_width);
        if (bin >= n_bins) continue;
        profile[bin] += weights ? weights[i] : 1.0;
        counts[bin] += 1.0;
    }

    /* Mean per bin (not sum) */
    for (int i = 0; i < n_bins; i++)
        if (counts[i] > 0) profile[i] /= counts[i];

    free(counts);
}
