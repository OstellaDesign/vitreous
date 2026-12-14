/*
 * ARMISTICE IMAGE -- Image processing primitives
 * Convolution kernels, morphological ops, edge detection, blur,
 * connected components, thresholding. Pure C, operates on float arrays.
 *
 * All functions operate on flat float arrays [0,1] of size w*h.
 * Caller allocates output buffers unless noted otherwise.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_IMAGE_H
#define ARMISTICE_IMAGE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * CONVOLUTION
 * ═══════════════════════════════════════════════════════════════════════ */

/* General 2D convolution. Kernel is kw*kh, centered.
 * Output must be pre-allocated (w * h floats). Zero-padded border. */
void img_convolve(const float *input, int w, int h,
                  const float *kernel, int kw, int kh,
                  float *output);

/* Separable convolution (horizontal then vertical). Faster for large kernels.
 * kernel_h is 1D horizontal (kw elements), kernel_v is 1D vertical (kh elements). */
void img_convolve_sep(const float *input, int w, int h,
                      const float *kernel_h, int kw,
                      const float *kernel_v, int kh,
                      float *output);

/* ═══════════════════════════════════════════════════════════════════════
 * BLUR
 * ═══════════════════════════════════════════════════════════════════════ */

/* Gaussian blur (separable, sigma-parameterized).
 * Kernel radius = ceil(3 * sigma). Output pre-allocated. */
void img_gaussian_blur(const float *input, int w, int h,
                       double sigma, float *output);

/* Box blur (fast, separable). radius = box half-width. */
void img_box_blur(const float *input, int w, int h,
                  int radius, float *output);

/* 3-pass iterated box blur (approximates Gaussian, very fast). */
void img_box_blur_3pass(const float *input, int w, int h,
                        int radius, float *output);

/* ═══════════════════════════════════════════════════════════════════════
 * EDGE DETECTION
 * ═══════════════════════════════════════════════════════════════════════ */

/* Sobel edge magnitude. Output = sqrt(Gx^2 + Gy^2), normalized to [0,1]. */
void img_sobel(const float *input, int w, int h, float *output);

/* Sobel with separate Gx, Gy outputs (for gradient direction analysis) */
void img_sobel_xy(const float *input, int w, int h,
                  float *gx, float *gy);

/* Edge density: fraction of pixels where sobel magnitude > threshold */
double img_edge_density(const float *input, int w, int h, float threshold);

/* ═══════════════════════════════════════════════════════════════════════
 * THRESHOLDING
 * ═══════════════════════════════════════════════════════════════════════ */

/* Binary threshold: output = (input > threshold) ? 1.0 : 0.0 */
void img_threshold(const float *input, int w, int h,
                   float threshold, float *output);

/* Otsu's automatic threshold (returns optimal threshold value) */
float img_otsu_threshold(const float *input, int w, int h);

/* Fill fraction: percentage of pixels above threshold */
double img_fill_fraction(const float *input, int w, int h, float threshold);

/* ═══════════════════════════════════════════════════════════════════════
 * MORPHOLOGICAL OPERATIONS
 * ═══════════════════════════════════════════════════════════════════════ */

/* Dilate (max in neighborhood). radius = structuring element half-size (square). */
void img_dilate(const float *input, int w, int h, int radius, float *output);

/* Erode (min in neighborhood). */
void img_erode(const float *input, int w, int h, int radius, float *output);

/* Opening (erode then dilate). Removes small bright features. */
void img_opening(const float *input, int w, int h, int radius, float *output);

/* Closing (dilate then erode). Fills small dark gaps. */
void img_closing(const float *input, int w, int h, int radius, float *output);

/* ═══════════════════════════════════════════════════════════════════════
 * CONNECTED COMPONENTS (for topology analysis)
 * ═══════════════════════════════════════════════════════════════════════ */

/* Label connected components on a binary image (thresholded).
 * Output: integer label per pixel (0 = background). Returns component count.
 * labels must be pre-allocated (w * h ints). */
int img_connected_components(const float *binary, int w, int h, int *labels);

/* Component properties */
typedef struct {
    int label;
    int pixel_count;
    double centroid_x, centroid_y;
    int bbox_x, bbox_y, bbox_w, bbox_h;
    double mean_intensity;  /* from original (non-binary) image */
} ComponentInfo;

/* Get info for all components. Caller frees returned array. */
ComponentInfo *img_component_info(const float *image, const int *labels,
                                  int w, int h, int n_components, int *out_count);

/* ═══════════════════════════════════════════════════════════════════════
 * TRANSFORMS
 * ═══════════════════════════════════════════════════════════════════════ */

/* Resize (bilinear interpolation). Caller allocates output (new_w * new_h). */
void img_resize(const float *input, int w, int h,
                float *output, int new_w, int new_h);

/* Rotate 90 degrees clockwise. Output must be h * w floats. */
void img_rotate90(const float *input, int w, int h, float *output);

/* Flip horizontal */
void img_flip_h(const float *input, int w, int h, float *output);

/* Flip vertical */
void img_flip_v(const float *input, int w, int h, float *output);

/* ═══════════════════════════════════════════════════════════════════════
 * NORMALIZATION
 * ═══════════════════════════════════════════════════════════════════════ */

/* Normalize to [0,1] range (in-place) */
void img_normalize(float *data, int w, int h);

/* Log-normalize: output = log(1 + input) / log(1 + max). In-place. */
void img_log_normalize(float *data, int w, int h);

/* Gamma correction: output = input^gamma. In-place. */
void img_gamma(float *data, int w, int h, double gamma);

/* ═══════════════════════════════════════════════════════════════════════
 * UNSHARP MASK (THE VITREOUS PROTOCOL)
 * ═══════════════════════════════════════════════════════════════════════ */

/* Sacred-constant UnsharpMask:
 * radius  = H_DECAY  (0.6065)
 * amount  = LEIDENFROST (1.7321)
 * threshold = 3/255
 * In-place operation. */
void img_vitreous_sharpen(float *data, int w, int h);

/* General UnsharpMask: result = original + amount * (original - blurred)
 * where |original - blurred| > threshold. In-place. */
void img_unsharp_mask(float *data, int w, int h,
                      double radius, double amount, double threshold);

/* ═══════════════════════════════════════════════════════════════════════
 * SYMMETRY ANALYSIS
 * ═══════════════════════════════════════════════════════════════════════ */

/* C4 symmetry score: correlate image with its 90-degree rotations.
 * Returns 0 (asymmetric) to 1 (perfect C4 symmetry). */
double img_symmetry_c4(const float *data, int w, int h);

/* Mirror symmetry (horizontal). Returns correlation coefficient. */
double img_symmetry_mirror_h(const float *data, int w, int h);

/* Mirror symmetry (vertical). */
double img_symmetry_mirror_v(const float *data, int w, int h);

#ifdef __cplusplus
}
#endif

#endif /* ARMISTICE_IMAGE_H */
