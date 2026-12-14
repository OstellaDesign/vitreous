/*
 * ARMISTICE IMAGE -- Implementation
 * Pure C image processing. No dependencies beyond math.h + stdlib.h.
 *
 * AUTHOR: Star Seeker
 */

#include "armistice_image.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * CONVOLUTION
 * ═══════════════════════════════════════════════════════════════════════ */

void img_convolve(const float *input, int w, int h,
                  const float *kernel, int kw, int kh,
                  float *output) {
    int khw = kw / 2, khh = kh / 2;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float sum = 0;
            for (int ky = -khh; ky <= khh; ky++) {
                for (int kx = -khw; kx <= khw; kx++) {
                    int sx = x + kx, sy = y + ky;
                    if (sx >= 0 && sx < w && sy >= 0 && sy < h)
                        sum += input[sy * w + sx] * kernel[(ky + khh) * kw + (kx + khw)];
                }
            }
            output[y * w + x] = sum;
        }
    }
}

void img_convolve_sep(const float *input, int w, int h,
                      const float *kernel_h, int kw,
                      const float *kernel_v, int kh,
                      float *output) {
    float *temp = (float *)calloc((size_t)w * h, sizeof(float));
    int khw = kw / 2, khh = kh / 2;

    /* Horizontal pass */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float sum = 0;
            for (int kx = -khw; kx <= khw; kx++) {
                int sx = x + kx;
                if (sx >= 0 && sx < w)
                    sum += input[y * w + sx] * kernel_h[kx + khw];
            }
            temp[y * w + x] = sum;
        }

    /* Vertical pass */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float sum = 0;
            for (int ky = -khh; ky <= khh; ky++) {
                int sy = y + ky;
                if (sy >= 0 && sy < h)
                    sum += temp[sy * w + x] * kernel_v[ky + khh];
            }
            output[y * w + x] = sum;
        }

    free(temp);
}

/* ═══════════════════════════════════════════════════════════════════════
 * BLUR
 * ═══════════════════════════════════════════════════════════════════════ */

void img_gaussian_blur(const float *input, int w, int h,
                       double sigma, float *output) {
    int r = (int)ceil(3.0 * sigma);
    if (r < 1) r = 1;
    int ks = 2 * r + 1;

    /* Build 1D Gaussian kernel */
    float *kern = (float *)malloc(ks * sizeof(float));
    float ksum = 0;
    for (int i = -r; i <= r; i++) {
        kern[i + r] = (float)exp(-(i * i) / (2.0 * sigma * sigma));
        ksum += kern[i + r];
    }
    for (int i = 0; i < ks; i++) kern[i] /= ksum;

    img_convolve_sep(input, w, h, kern, ks, kern, ks, output);
    free(kern);
}

void img_box_blur(const float *input, int w, int h, int radius, float *output) {
    int ks = 2 * radius + 1;
    float val = 1.0f / ks;
    float *kern = (float *)malloc(ks * sizeof(float));
    for (int i = 0; i < ks; i++) kern[i] = val;
    img_convolve_sep(input, w, h, kern, ks, kern, ks, output);
    free(kern);
}

void img_box_blur_3pass(const float *input, int w, int h, int radius, float *output) {
    float *temp = (float *)malloc((size_t)w * h * sizeof(float));
    img_box_blur(input, w, h, radius, output);
    img_box_blur(output, w, h, radius, temp);
    img_box_blur(temp, w, h, radius, output);
    free(temp);
}

/* ═══════════════════════════════════════════════════════════════════════
 * EDGE DETECTION
 * ═══════════════════════════════════════════════════════════════════════ */

void img_sobel_xy(const float *input, int w, int h, float *gx, float *gy) {
    static const float Kx[9] = {-1, 0, 1, -2, 0, 2, -1, 0, 1};
    static const float Ky[9] = {-1, -2, -1, 0, 0, 0, 1, 2, 1};
    img_convolve(input, w, h, Kx, 3, 3, gx);
    img_convolve(input, w, h, Ky, 3, 3, gy);
}

void img_sobel(const float *input, int w, int h, float *output) {
    float *gx = (float *)malloc((size_t)w * h * sizeof(float));
    float *gy = (float *)malloc((size_t)w * h * sizeof(float));
    img_sobel_xy(input, w, h, gx, gy);

    float maxmag = 0;
    for (int i = 0; i < w * h; i++) {
        output[i] = sqrtf(gx[i] * gx[i] + gy[i] * gy[i]);
        if (output[i] > maxmag) maxmag = output[i];
    }
    if (maxmag > 0)
        for (int i = 0; i < w * h; i++) output[i] /= maxmag;

    free(gx); free(gy);
}

double img_edge_density(const float *input, int w, int h, float threshold) {
    float *edges = (float *)malloc((size_t)w * h * sizeof(float));
    img_sobel(input, w, h, edges);
    int count = 0;
    for (int i = 0; i < w * h; i++)
        if (edges[i] > threshold) count++;
    free(edges);
    return (double)count / (w * h);
}

/* ═══════════════════════════════════════════════════════════════════════
 * THRESHOLDING
 * ═══════════════════════════════════════════════════════════════════════ */

void img_threshold(const float *input, int w, int h,
                   float threshold, float *output) {
    for (int i = 0; i < w * h; i++)
        output[i] = (input[i] > threshold) ? 1.0f : 0.0f;
}

float img_otsu_threshold(const float *input, int w, int h) {
    /* 256-bin histogram */
    int hist[256] = {0};
    int n = w * h;
    for (int i = 0; i < n; i++) {
        int bin = (int)(input[i] * 255.0f);
        if (bin > 255) bin = 255;
        if (bin < 0) bin = 0;
        hist[bin]++;
    }

    /* Otsu's method: maximize between-class variance */
    double best_thresh = 0, best_var = -1;
    double sum_total = 0;
    for (int i = 0; i < 256; i++) sum_total += i * hist[i];

    double sum_bg = 0;
    int w_bg = 0;
    for (int t = 0; t < 256; t++) {
        w_bg += hist[t];
        if (w_bg == 0) continue;
        int w_fg = n - w_bg;
        if (w_fg == 0) break;

        sum_bg += t * hist[t];
        double mean_bg = sum_bg / w_bg;
        double mean_fg = (sum_total - sum_bg) / w_fg;
        double var = (double)w_bg * w_fg * (mean_bg - mean_fg) * (mean_bg - mean_fg);
        if (var > best_var) {
            best_var = var;
            best_thresh = t;
        }
    }
    return (float)(best_thresh / 255.0);
}

double img_fill_fraction(const float *input, int w, int h, float threshold) {
    int count = 0;
    for (int i = 0; i < w * h; i++)
        if (input[i] > threshold) count++;
    return (double)count / (w * h);
}

/* ═══════════════════════════════════════════════════════════════════════
 * MORPHOLOGICAL OPERATIONS
 * ═══════════════════════════════════════════════════════════════════════ */

void img_dilate(const float *input, int w, int h, int radius, float *output) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float maxv = -FLT_MAX;
            for (int dy = -radius; dy <= radius; dy++)
                for (int dx = -radius; dx <= radius; dx++) {
                    int sx = x + dx, sy = y + dy;
                    if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                        float v = input[sy * w + sx];
                        if (v > maxv) maxv = v;
                    }
                }
            output[y * w + x] = maxv;
        }
}

void img_erode(const float *input, int w, int h, int radius, float *output) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float minv = FLT_MAX;
            for (int dy = -radius; dy <= radius; dy++)
                for (int dx = -radius; dx <= radius; dx++) {
                    int sx = x + dx, sy = y + dy;
                    if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                        float v = input[sy * w + sx];
                        if (v < minv) minv = v;
                    }
                }
            output[y * w + x] = minv;
        }
}

void img_opening(const float *input, int w, int h, int radius, float *output) {
    float *temp = (float *)malloc((size_t)w * h * sizeof(float));
    img_erode(input, w, h, radius, temp);
    img_dilate(temp, w, h, radius, output);
    free(temp);
}

void img_closing(const float *input, int w, int h, int radius, float *output) {
    float *temp = (float *)malloc((size_t)w * h * sizeof(float));
    img_dilate(input, w, h, radius, temp);
    img_erode(temp, w, h, radius, output);
    free(temp);
}

/* ═══════════════════════════════════════════════════════════════════════
 * CONNECTED COMPONENTS (Union-Find)
 * ═══════════════════════════════════════════════════════════════════════ */

static int uf_find(int *parent, int x) {
    while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
    return x;
}

static void uf_union(int *parent, int *rank, int a, int b) {
    a = uf_find(parent, a); b = uf_find(parent, b);
    if (a == b) return;
    if (rank[a] < rank[b]) { int t = a; a = b; b = t; }
    parent[b] = a;
    if (rank[a] == rank[b]) rank[a]++;
}

int img_connected_components(const float *binary, int w, int h, int *labels) {
    int n = w * h;
    int *parent = (int *)malloc(n * sizeof(int));
    int *rank_arr = (int *)calloc(n, sizeof(int));

    for (int i = 0; i < n; i++) parent[i] = i;

    /* Pass 1: build equivalences */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int idx = y * w + x;
            if (binary[idx] < 0.5f) { labels[idx] = 0; continue; }
            labels[idx] = idx + 1;  /* temporary label */

            /* Check left and above neighbors */
            if (x > 0 && binary[idx - 1] >= 0.5f)
                uf_union(parent, rank_arr, idx, idx - 1);
            if (y > 0 && binary[idx - w] >= 0.5f)
                uf_union(parent, rank_arr, idx, idx - w);
        }

    /* Pass 2: flatten labels */
    int n_components = 0;
    int *label_map = (int *)calloc(n, sizeof(int));
    for (int i = 0; i < n; i++) {
        if (binary[i] < 0.5f) { labels[i] = 0; continue; }
        int root = uf_find(parent, i);
        if (label_map[root] == 0)
            label_map[root] = ++n_components;
        labels[i] = label_map[root];
    }

    free(parent); free(rank_arr); free(label_map);
    return n_components;
}

ComponentInfo *img_component_info(const float *image, const int *labels,
                                  int w, int h, int n_components, int *out_count) {
    ComponentInfo *info = (ComponentInfo *)calloc(n_components, sizeof(ComponentInfo));
    for (int i = 0; i < n_components; i++) {
        info[i].label = i + 1;
        info[i].bbox_x = w; info[i].bbox_y = h;
    }

    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int lab = labels[y * w + x];
            if (lab <= 0 || lab > n_components) continue;
            ComponentInfo *ci = &info[lab - 1];
            ci->pixel_count++;
            ci->centroid_x += x;
            ci->centroid_y += y;
            ci->mean_intensity += image[y * w + x];
            if (x < ci->bbox_x) ci->bbox_x = x;
            if (y < ci->bbox_y) ci->bbox_y = y;
            if (x + 1 > ci->bbox_x + ci->bbox_w) ci->bbox_w = x + 1 - ci->bbox_x;
            if (y + 1 > ci->bbox_y + ci->bbox_h) ci->bbox_h = y + 1 - ci->bbox_y;
        }

    for (int i = 0; i < n_components; i++) {
        if (info[i].pixel_count > 0) {
            info[i].centroid_x /= info[i].pixel_count;
            info[i].centroid_y /= info[i].pixel_count;
            info[i].mean_intensity /= info[i].pixel_count;
        }
    }

    *out_count = n_components;
    return info;
}

/* ═══════════════════════════════════════════════════════════════════════
 * TRANSFORMS
 * ═══════════════════════════════════════════════════════════════════════ */

void img_resize(const float *input, int w, int h,
                float *output, int new_w, int new_h) {
    double sx = (double)w / new_w;
    double sy = (double)h / new_h;
    for (int ny = 0; ny < new_h; ny++)
        for (int nx = 0; nx < new_w; nx++) {
            double ox = nx * sx, oy = ny * sy;
            int x0 = (int)ox, y0 = (int)oy;
            int x1 = x0 + 1, y1 = y0 + 1;
            if (x1 >= w) x1 = w - 1;
            if (y1 >= h) y1 = h - 1;
            double fx = ox - x0, fy = oy - y0;
            float v00 = input[y0 * w + x0], v10 = input[y0 * w + x1];
            float v01 = input[y1 * w + x0], v11 = input[y1 * w + x1];
            output[ny * new_w + nx] = (float)(
                v00 * (1 - fx) * (1 - fy) + v10 * fx * (1 - fy) +
                v01 * (1 - fx) * fy + v11 * fx * fy);
        }
}

void img_rotate90(const float *input, int w, int h, float *output) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            output[x * h + (h - 1 - y)] = input[y * w + x];
}

void img_flip_h(const float *input, int w, int h, float *output) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            output[y * w + (w - 1 - x)] = input[y * w + x];
}

void img_flip_v(const float *input, int w, int h, float *output) {
    for (int y = 0; y < h; y++)
        memcpy(output + (h - 1 - y) * w, input + y * w, w * sizeof(float));
}

/* ═══════════════════════════════════════════════════════════════════════
 * NORMALIZATION
 * ═══════════════════════════════════════════════════════════════════════ */

void img_normalize(float *data, int w, int h) {
    float lo = FLT_MAX, hi = -FLT_MAX;
    int n = w * h;
    for (int i = 0; i < n; i++) {
        if (data[i] < lo) lo = data[i];
        if (data[i] > hi) hi = data[i];
    }
    float range = hi - lo;
    if (range < 1e-10f) range = 1.0f;
    for (int i = 0; i < n; i++)
        data[i] = (data[i] - lo) / range;
}

void img_log_normalize(float *data, int w, int h) {
    float maxv = -FLT_MAX;
    int n = w * h;
    for (int i = 0; i < n; i++) {
        data[i] = logf(1.0f + data[i]);
        if (data[i] > maxv) maxv = data[i];
    }
    if (maxv > 0)
        for (int i = 0; i < n; i++) data[i] /= maxv;
}

void img_gamma(float *data, int w, int h, double gamma) {
    int n = w * h;
    for (int i = 0; i < n; i++)
        data[i] = powf(data[i], (float)gamma);
}

/* ═══════════════════════════════════════════════════════════════════════
 * UNSHARP MASK (THE VITREOUS PROTOCOL)
 * Sacred constants: radius=H_DECAY(0.6065), amount=LEIDENFROST(1.7321), threshold=3/255
 * ═══════════════════════════════════════════════════════════════════════ */

void img_unsharp_mask(float *data, int w, int h,
                      double radius, double amount, double threshold) {
    int n = w * h;
    float *blurred = (float *)malloc(n * sizeof(float));
    img_gaussian_blur(data, w, h, radius, blurred);

    for (int i = 0; i < n; i++) {
        float d = data[i] - blurred[i];
        if (fabsf(d) > (float)threshold)
            data[i] = fminf(1.0f, fmaxf(0.0f, data[i] + (float)(d * amount)));
    }
    free(blurred);
}

void img_vitreous_sharpen(float *data, int w, int h) {
    /* Sacred constants from 1.106.txt:
     * radius  = H_DECAY      = 0.6065 (The Iron Spiral persistence)
     * amount  = LEIDENFROST   = 1.7321 (sqrt(3), equilateral geometry)
     * threshold = 3/255       = 0.01176 (noise gate) */
    img_unsharp_mask(data, w, h, 0.6065, 1.7321, 3.0 / 255.0);
}

/* ═══════════════════════════════════════════════════════════════════════
 * SYMMETRY ANALYSIS
 * ═══════════════════════════════════════════════════════════════════════ */

double img_symmetry_c4(const float *data, int w, int h) {
    /* Compare image with 90, 180, 270 degree rotations */
    if (w != h) return 0;  /* C4 requires square */
    int n = w * h;
    float *rot = (float *)malloc(n * sizeof(float));

    double total_corr = 0;
    /* 90 degree rotation */
    img_rotate90(data, w, h, rot);
    double dot = 0, na = 0, nb = 0;
    for (int i = 0; i < n; i++) {
        dot += data[i] * rot[i];
        na += data[i] * data[i];
        nb += rot[i] * rot[i];
    }
    double denom = sqrt(na) * sqrt(nb);
    total_corr += (denom > 1e-10) ? dot / denom : 0;

    /* 180 degree = two 90 rotations */
    float *rot2 = (float *)malloc(n * sizeof(float));
    img_rotate90(rot, h, w, rot2);
    dot = 0; na = 0; nb = 0;
    for (int i = 0; i < n; i++) {
        dot += data[i] * rot2[i];
        na += data[i] * data[i];
        nb += rot2[i] * rot2[i];
    }
    denom = sqrt(na) * sqrt(nb);
    total_corr += (denom > 1e-10) ? dot / denom : 0;

    /* 270 degree = three 90 rotations */
    img_rotate90(rot2, w, h, rot);
    dot = 0; na = 0; nb = 0;
    for (int i = 0; i < n; i++) {
        dot += data[i] * rot[i];
        na += data[i] * data[i];
        nb += rot[i] * rot[i];
    }
    denom = sqrt(na) * sqrt(nb);
    total_corr += (denom > 1e-10) ? dot / denom : 0;

    free(rot); free(rot2);
    return total_corr / 3.0;  /* average of 3 rotation correlations */
}

double img_symmetry_mirror_h(const float *data, int w, int h) {
    int n = w * h;
    float *flipped = (float *)malloc(n * sizeof(float));
    img_flip_h(data, w, h, flipped);
    double dot = 0, na = 0, nb = 0;
    for (int i = 0; i < n; i++) {
        dot += data[i] * flipped[i];
        na += data[i] * data[i];
        nb += flipped[i] * flipped[i];
    }
    free(flipped);
    double denom = sqrt(na) * sqrt(nb);
    return (denom > 1e-10) ? dot / denom : 0;
}

double img_symmetry_mirror_v(const float *data, int w, int h) {
    int n = w * h;
    float *flipped = (float *)malloc(n * sizeof(float));
    img_flip_v(data, w, h, flipped);
    double dot = 0, na = 0, nb = 0;
    for (int i = 0; i < n; i++) {
        dot += data[i] * flipped[i];
        na += data[i] * data[i];
        nb += flipped[i] * flipped[i];
    }
    free(flipped);
    double denom = sqrt(na) * sqrt(nb);
    return (denom > 1e-10) ? dot / denom : 0;
}
