/*
 * ARMISTICE MATH -- Numerical primitives for analysis
 * Statistics, histograms, correlation, distance metrics, FFT.
 * Pure C, no dependencies beyond math.h and stdlib.h.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_MATH_H
#define ARMISTICE_MATH_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * DESCRIPTIVE STATISTICS
 * ═══════════════════════════════════════════════════════════════════════ */

typedef struct {
    double mean;
    double variance;
    double stddev;
    double min;
    double max;
    double median;       /* requires sorted input or uses quickselect */
    double skewness;
    double kurtosis;
    size_t count;
    double sum;
} Stats;

/* Compute full statistics on an array. Non-destructive (copies for median). */
Stats stats_compute(const double *data, size_t n);

/* Lightweight: just mean and variance (no allocation) */
void stats_mean_var(const double *data, size_t n, double *mean, double *var);

/* ═══════════════════════════════════════════════════════════════════════
 * HISTOGRAMS
 * ═══════════════════════════════════════════════════════════════════════ */

typedef struct {
    double *counts;      /* bin counts (caller-owned or internal) */
    double *edges;       /* bin edges, length n_bins + 1 */
    int     n_bins;
    double  lo, hi;      /* range */
    double  bin_width;
    size_t  total;       /* sum of all counts */
} Histogram;

/* Build histogram from data. Caller must free with histogram_free(). */
Histogram histogram_build(const double *data, size_t n, int n_bins,
                          double lo, double hi);

/* Build histogram with auto range (min/max of data) */
Histogram histogram_auto(const double *data, size_t n, int n_bins);

/* Normalize histogram to probability density (counts / total / bin_width) */
void histogram_normalize(Histogram *h);

/* Shannon entropy from histogram (must be normalized first) */
double histogram_entropy(const Histogram *h);

/* Jensen-Shannon divergence between two histograms (same binning) */
double histogram_jsd(const Histogram *a, const Histogram *b);

void histogram_free(Histogram *h);

/* ═══════════════════════════════════════════════════════════════════════
 * CORRELATION & SIMILARITY
 * ═══════════════════════════════════════════════════════════════════════ */

/* Pearson correlation coefficient */
double correlation_pearson(const double *x, const double *y, size_t n);

/* Normalized Cross-Correlation (NCC) -- used for image/signal comparison */
double correlation_ncc(const double *a, const double *b, size_t n);

/* Spearman rank correlation */
double correlation_spearman(const double *x, const double *y, size_t n);

/* Cosine similarity */
double similarity_cosine(const double *a, const double *b, size_t n);

/* Euclidean distance */
double distance_euclidean(const double *a, const double *b, size_t n);

/* ═══════════════════════════════════════════════════════════════════════
 * SORTING & SELECTION
 * ═══════════════════════════════════════════════════════════════════════ */

/* Quickselect: find k-th smallest element. Modifies input array. O(n) avg. */
double quickselect(double *data, size_t n, size_t k);

/* Percentile (0-100). Non-destructive (copies internally). */
double percentile(const double *data, size_t n, double pct);

/* Argsort: returns indices that would sort the array. Caller frees. */
size_t *argsort(const double *data, size_t n);

/* ═══════════════════════════════════════════════════════════════════════
 * LINEAR ALGEBRA (2x2 for Jacobian work)
 * ═══════════════════════════════════════════════════════════════════════ */

typedef struct { double m[2][2]; } Mat2;

Mat2 mat2_mul(Mat2 a, Mat2 b);
double mat2_det(Mat2 m);
double mat2_trace(Mat2 m);
/* Eigenvalues of 2x2 matrix (returns in eval1, eval2) */
void mat2_eigenvalues(Mat2 m, double *eval1, double *eval2);

/* ═══════════════════════════════════════════════════════════════════════
 * ANGULAR / RADIAL PROFILING (for morphology analysis)
 * ═══════════════════════════════════════════════════════════════════════ */

/* Angular density profile from 2D point cloud.
 * Points (xs, ys) profiled around centroid into n_bins angular wedges.
 * Weights are optional (NULL = uniform). Output must be n_bins doubles. */
void angular_profile(const double *xs, const double *ys, const double *weights,
                     size_t n_pts, int n_bins, double *profile);

/* Radial density profile from 2D point cloud.
 * Bins by distance from centroid. Output must be n_bins doubles. */
void radial_profile(const double *xs, const double *ys, const double *weights,
                    size_t n_pts, int n_bins, double r_max, double *profile);

/* Centroid (brightness-weighted center of mass) */
void centroid_2d(const double *xs, const double *ys, const double *weights,
                 size_t n, double *cx, double *cy);

#ifdef __cplusplus
}
#endif

#endif /* ARMISTICE_MATH_H */
