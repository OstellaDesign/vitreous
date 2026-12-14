/*
 * ARMISTICE RENDER -- Computational rendering primitives
 * Port of armistice_render.py using raw C++ math (no numpy/scipy).
 * Density fields, compositors, colormaps, procedural geometry.
 *
 * All operations work on flat float arrays (row-major, RGBA or single-channel).
 * Sizes are always (width, height) = (cols, rows).
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_RENDER_H
#define ARMISTICE_RENDER_H

#include <QImage>
#include <QColor>
#include <vector>
#include <cmath>

namespace Armistice { namespace Render {

// ── Utility ────────────────────────────────────────────────────────────

inline double smoothstep(double edge0, double edge1, double x) {
    double t = std::clamp((x - edge0) / (edge1 - edge0 + 1e-12), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// ── Density Field ──────────────────────────────────────────────────────

struct Bounds {
    double xMin, xMax, yMin, yMax;
};

// Compute adaptive bounds from point cloud (median-centered, percentile-clamped)
Bounds adaptiveBounds(const double* x, const double* y, int n,
                      double percentile = 99.8, double pad = 1.15);

// Point cloud -> smoothed log-normalized density image (single channel, 0.0-1.0)
std::vector<float> densityField(const double* x, const double* y, int n,
                                int bins = 800, const Bounds* extent = nullptr,
                                double sigma = 0.7);

// In-place Gaussian blur on a 2D float array (separable, O(n*k))
void gaussianBlur(float* data, int w, int h, double sigma);

// ── Colormaps ──────────────────────────────────────────────────────────

struct RGB { float r, g, b; };

// 6-stop zeta colormap: void -> blue -> purple -> rose -> gold -> white
RGB paletteZeta(float t);

// 4-stop fire colormap: void -> red -> gold -> white
RGB paletteFire(float t);

// Apply colormap to single-channel density -> RGBA QImage
QImage applyColormap(const float* field, int w, int h,
                     RGB(*colormap)(float) = paletteZeta);

// ── Compositors ────────────────────────────────────────────────────────

// Three-layer blend: void -> secondary bloom -> primary core
QImage threeLayerBlend(const float* field, int w, int h,
                       const QColor& c1, const QColor& c2,
                       const QColor& bg = QColor("#050404"),
                       double gamma = 0.45, double corePower = 3.0);

// Deep field: dual-Gaussian nebula effect
QImage deepField(const float* field, int w, int h,
                 const QColor& c1, const QColor& c2,
                 const QColor& bg = QColor("#050404"),
                 double sharpSigma = 1.0, double softSigma = 10.0,
                 double softWeight = 0.35);

// ── Compositors (expanded) ─────────────────────────────────────────────

// Distance-field normal-map Phong shading -- glass dome effect.
// Blur -> log-normalize -> threshold -> EDT -> height^curve -> Phong.
// Returns RGBA (premultiplied) image.
QImage hyperGlass(const float* field, int w, int h,
                  const QColor& c1, const QColor& c2,
                  double threshold = 0.15, double blurSigma = 3.0,
                  double lightX = -0.5, double lightY = 0.5, double lightZ = 1.0,
                  double specularPower = 60.0, double specularStrength = 0.9,
                  double heightCurve = 0.5);

// Ambient-occlusion + diffuse Phong lit by gradient normals.
// If lightSpeed > 0, the light orbits the field at time t (radians).
QImage phongDensity(const float* field, int w, int h,
                    const QColor& c1, const QColor& c2,
                    double lightX = 0.0, double lightY = -0.5, double lightZ = 1.0,
                    bool orbitalLight = false, double lightSpeed = 0.512, double t = 0.0,
                    double aoPower = 1.3, double aoWeight = 0.75, double diffuseWeight = 0.25,
                    double edgeShadowScale = 1.8);

// ── Procedural Geometry ────────────────────────────────────────────────

// Chladni standing wave pattern (returns single-channel w x h)
std::vector<float> chladniWave(int n, int m, int resolution = 1080);

// Logarithmic spiral parameters: returns (startR, b, maxTheta)
struct SpiralParams { double startR, b, maxTheta; };
SpiralParams logSpiral(double targetR, double startR = 0.2, double rotations = 3.0);

// k-fold rotational symmetry with radially-scaled twist.
// Input points size = 2*n (interleaved xy). Output size = 2*n*petals.
std::vector<double> radialSymmetry(const double* points, int n, int petals,
                                   double twistRate = 0.25);

// Sum-of-Gaussian angular lobes -- organic petal envelope at each theta.
// Output size = thetaCount.
std::vector<double> petalLobes(const double* theta, int thetaCount,
                               int nPetals, double width = 0.25, double offset = 0.0);

// Catenary sag between two radial anchors. Inputs are parallel arrays.
std::vector<double> catenarySag(const double* r, const double* radialPhase, int n,
                                double sagFactor,
                                double rampStart = 0.0, double rampEnd = 0.3);

// ── Fractals ────────────────────────────────────────────────────────────

// Generalized Newton fractal for z^p - 1 = 0 with complex perturbation c.
// Returns normalized iteration count (resolution x resolution, row-major).
std::vector<float> newtonFractal(double p, double cRe = 1.0, double cIm = 0.0,
                                 double perturbation = 0.01,
                                 int resolution = 1024, int maxIter = 40,
                                 double extent = 1.5);

// ── Colormap utilities ─────────────────────────────────────────────────

// HSV-breathing LUT: hue cycles 4x, sat breathes via sin, value ramps.
// Returns size*3 flat RGB floats in [0,1].
std::vector<float> hsvBreathingLut(int size = 256, double hueShift = 0.0);

// Apply a flat RGB LUT (N*3 floats) to a scalar field -> RGBA QImage.
QImage interpolateLut(const float* lut, int lutSize,
                      const float* values, int w, int h, double maxVal = 1.0);

}}  // namespace Armistice::Render

#endif
