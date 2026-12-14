/*
 * ARMISTICE RENDER -- Implementation
 * Pure C++ math (no numpy/scipy). Raw loops, separable Gaussian blur.
 * AUTHOR: Star Seeker
 */

#define _USE_MATH_DEFINES
#include <cmath>
#include "armistice/armistice_render.h"
#include <algorithm>
#include <numeric>
#include <cstring>
#include <limits>
#include <vector>

namespace Armistice { namespace Render {

/* Saturating round-to-uchar — restores parity with the Python source's
   `int(round(c * 255))`. Plain `(uchar)(v * 255.0)` truncates, which
   biases every color one LSB low and visibly drifts on pure pastels. */
static inline uchar to8(double v) {
    if (v <= 0.0) return 0;
    if (v >= 1.0) return 255;
    return static_cast<uchar>(v * 255.0 + 0.5);
}

// ══════════════════════════════════════════════════════════════════════════
// GAUSSIAN BLUR (separable, 1D kernel)
// ══════════════════════════════════════════════════════════════════════════

void gaussianBlur(float* data, int w, int h, double sigma)
{
    if (sigma <= 0) return;
    int radius = (int)(sigma * 3.0) + 1;
    std::vector<float> kernel(radius * 2 + 1);
    double sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        kernel[i + radius] = (float)std::exp(-(i * i) / (2.0 * sigma * sigma));
        sum += kernel[i + radius];
    }
    for (auto& k : kernel) k /= (float)sum;

    std::vector<float> tmp(w * h);

    // Horizontal pass
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -radius; k <= radius; ++k) {
                int sx = std::clamp(x + k, 0, w - 1);
                acc += data[y * w + sx] * kernel[k + radius];
            }
            tmp[y * w + x] = acc;
        }
    }

    // Vertical pass
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -radius; k <= radius; ++k) {
                int sy = std::clamp(y + k, 0, h - 1);
                acc += tmp[sy * w + x] * kernel[k + radius];
            }
            data[y * w + x] = acc;
        }
    }
}

// ══════════════════════════════════════════════════════════════════════════
// ADAPTIVE BOUNDS
// ══════════════════════════════════════════════════════════════════════════

Bounds adaptiveBounds(const double* x, const double* y, int n,
                      double percentile, double pad)
{
    if (n <= 0) return {-1, 1, -1, 1};

    // Median
    std::vector<double> xs(x, x + n), ys(y, y + n);
    std::sort(xs.begin(), xs.end());
    std::sort(ys.begin(), ys.end());
    double cx = xs[n / 2], cy = ys[n / 2];

    // Distances from median
    std::vector<double> dists(n);
    for (int i = 0; i < n; ++i) {
        double dx = x[i] - cx, dy = y[i] - cy;
        dists[i] = std::sqrt(dx * dx + dy * dy);
    }
    std::sort(dists.begin(), dists.end());

    int pIdx = std::min((int)(n * percentile / 100.0), n - 1);
    double core = dists[n / 2];
    double edge = dists[pIdx] * pad;
    double ceiling = std::max(40.0, core * 20.0);
    double limit = std::max(std::min(edge, ceiling), 0.1);

    return {cx - limit, cx + limit, cy - limit, cy + limit};
}

// ══════════════════════════════════════════════════════════════════════════
// DENSITY FIELD
// ══════════════════════════════════════════════════════════════════════════

std::vector<float> densityField(const double* x, const double* y, int n,
                                int bins, const Bounds* extent, double sigma)
{
    Bounds b = extent ? *extent : adaptiveBounds(x, y, n);
    std::vector<float> field(bins * bins, 0.0f);

    /* Degenerate extent (all points identical or ε-collapsed) would
       divide by zero and produce NaN bin indices; (int)NaN is UB. Bail
       with a zero field — caller gets a blank density, not a crash. */
    const double xSpan = b.xMax - b.xMin;
    const double ySpan = b.yMax - b.yMin;
    if (!(xSpan > 1e-9) || !(ySpan > 1e-9)) return field;

    // Histogram
    for (int i = 0; i < n; ++i) {
        // Skip non-finite points: (int)Inf / (int)NaN is UB and happens BEFORE
        // the bx/by bounds guard below could mask it (QA-swarm: diverging
        // trajectory tail feeds +/-Inf into densityField).
        if (!std::isfinite(x[i]) || !std::isfinite(y[i])) continue;
        int bx = (int)((x[i] - b.xMin) / xSpan * (bins - 1));
        int by = (int)((y[i] - b.yMin) / ySpan * (bins - 1));
        if (bx >= 0 && bx < bins && by >= 0 && by < bins)
            field[by * bins + bx] += 1.0f;
    }

    // Gaussian blur
    gaussianBlur(field.data(), bins, bins, sigma);

    // Log-normalize
    float maxVal = *std::max_element(field.begin(), field.end());
    if (maxVal > 0) {
        for (auto& v : field) {
            v = std::log1p(v);
        }
        maxVal = *std::max_element(field.begin(), field.end());
        if (maxVal > 0)
            for (auto& v : field) v /= maxVal;
    }

    return field;
}

// ══════════════════════════════════════════════════════════════════════════
// COLORMAPS
// ══════════════════════════════════════════════════════════════════════════

static RGB lerpRGB(const RGB& a, const RGB& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

RGB paletteZeta(float t) {
    // 6-stop: void -> blue -> purple -> rose -> gold -> white
    static const RGB stops[] = {
        {10.f/255, 10.f/255, 26.f/255},   // #0A0A1A
        {90.f/255, 126.f/255, 230.f/255}, // #5A7EE6
        {126.f/255, 90.f/255, 230.f/255}, // #7E5AE6
        {230.f/255, 90.f/255, 126.f/255}, // #E65A7E
        {230.f/255, 194.f/255, 90.f/255}, // #E6C25A
        {1.000f, 1.000f, 1.000f},  // #FFFFFF
    };
    if (std::isnan(t)) t = 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);
    float scaled = t * 5.0f;
    int idx = std::min((int)scaled, 4);
    float frac = scaled - idx;
    return lerpRGB(stops[idx], stops[idx + 1], frac);
}

RGB paletteFire(float t) {
    // 4-stop: void -> red -> gold -> white
    static const RGB stops[] = {
        {5.f/255, 4.f/255, 4.f/255},      // #050404
        {1.000f, 17.f/255, 6.f/255},      // #FF1106
        {230.f/255, 194.f/255, 90.f/255}, // #E6C25A
        {1.000f, 1.000f, 1.000f},  // #FFFFFF
    };
    // Match armistice_render.py's authored 0/.33/.66/1 stop positions.
    static constexpr float positions[] = {0.0f, 0.33f, 0.66f, 1.0f};
    if (std::isnan(t)) t = 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);
    const int idx = t < positions[1] ? 0 : (t < positions[2] ? 1 : 2);
    const float frac = (t - positions[idx]) / (positions[idx + 1] - positions[idx]);
    return lerpRGB(stops[idx], stops[idx + 1], frac);
}

QImage applyColormap(const float* field, int w, int h, RGB(*colormap)(float))
{
    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<uint8_t*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            RGB c = colormap(field[y * w + x]);
            int off = x * 4;
            row[off + 0] = (uint8_t)(c.r * 255);
            row[off + 1] = (uint8_t)(c.g * 255);
            row[off + 2] = (uint8_t)(c.b * 255);
            row[off + 3] = 255;
        }
    }
    return img;
}

// ══════════════════════════════════════════════════════════════════════════
// COMPOSITORS
// ══════════════════════════════════════════════════════════════════════════

QImage threeLayerBlend(const float* field, int w, int h,
                       const QColor& c1, const QColor& c2, const QColor& bg,
                       double gamma, double corePower)
{
    float cp[] = {(float)c1.redF(), (float)c1.greenF(), (float)c1.blueF()};
    float cs[] = {(float)c2.redF(), (float)c2.greenF(), (float)c2.blueF()};
    float cv[] = {(float)bg.redF(), (float)bg.greenF(), (float)bg.blueF()};

    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<uint8_t*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            float v = field[y * w + x];
            float fg = (float)std::pow(v, gamma);       // bloom
            float fc = (float)std::pow(v, corePower);    // core
            int off = x * 4;
            for (int c = 0; c < 3; ++c) {
                float bloom = cv[c] * (1.0f - fg) + cs[c] * fg;
                float final_ = bloom * (1.0f - fc) + cp[c] * fc;
                row[off + c] = (uint8_t)(std::clamp(final_, 0.0f, 1.0f) * 255);
            }
            row[off + 3] = 255;
        }
    }
    return img;
}

QImage deepField(const float* field, int w, int h,
                 const QColor& c1, const QColor& c2, const QColor& bg,
                 double sharpSigma, double softSigma, double softWeight)
{
    // Sharp + soft channels
    std::vector<float> sharp(field, field + w * h);
    std::vector<float> soft(field, field + w * h);
    gaussianBlur(sharp.data(), w, h, sharpSigma);
    gaussianBlur(soft.data(), w, h, softSigma);

    // Log-normalize both
    auto logNorm = [](std::vector<float>& f) {
        for (auto& v : f) v = std::log1p(v);
        float mx = *std::max_element(f.begin(), f.end());
        if (mx > 0) for (auto& v : f) v /= mx;
    };
    logNorm(sharp);
    logNorm(soft);

    float cp[] = {(float)c1.redF(), (float)c1.greenF(), (float)c1.blueF()};
    float cs[] = {(float)c2.redF(), (float)c2.greenF(), (float)c2.blueF()};
    float cv[] = {(float)bg.redF(), (float)bg.greenF(), (float)bg.blueF()};

    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<uint8_t*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            float ns = soft[y * w + x] * (float)softWeight;
            float nh = sharp[y * w + x];
            int off = x * 4;
            for (int c = 0; c < 3; ++c) {
                float base = cv[c] * (1.0f - ns) + cs[c] * ns;
                float final_ = base * (1.0f - nh) + cp[c] * nh;
                row[off + c] = (uint8_t)(std::clamp(final_, 0.0f, 1.0f) * 255);
            }
            row[off + 3] = 255;
        }
    }
    return img;
}

// ══════════════════════════════════════════════════════════════════════════
// PROCEDURAL GEOMETRY
// ══════════════════════════════════════════════════════════════════════════

std::vector<float> chladniWave(int n, int m, int resolution)
{
    std::vector<float> field(resolution * resolution);
    for (int yi = 0; yi < resolution; ++yi) {
        double Y = -M_PI + 2.0 * M_PI * yi / (resolution - 1);
        for (int xi = 0; xi < resolution; ++xi) {
            double X = -M_PI + 2.0 * M_PI * xi / (resolution - 1);
            double Z = std::cos(n*2*X)*std::cos(m*2*Y) - std::cos(m*2*X)*std::cos(n*2*Y);
            field[yi * resolution + xi] = (float)(1.0 - std::clamp(std::abs(Z) * 5.0, 0.0, 1.0));
        }
    }
    return field;
}

SpiralParams logSpiral(double targetR, double startR, double rotations)
{
    double maxTheta = rotations * 2.0 * M_PI;
    double b = std::log(targetR / startR) / maxTheta;
    return {startR, b, maxTheta};
}

// Point-cloud k-fold rotational symmetry with radially-scaled twist.
std::vector<double> radialSymmetry(const double* points, int n, int petals, double twistRate)
{
    if (petals < 3) petals = 3;
    std::vector<double> out;
    out.reserve(static_cast<size_t>(n) * petals * 2);
    for (int k = 0; k < petals; ++k) {
        double ang = 2.0 * M_PI * k / petals;
        for (int i = 0; i < n; ++i) {
            double x = points[i * 2];
            double y = points[i * 2 + 1];
            double r = std::sqrt(x * x + y * y);
            double a = std::atan2(y, x);
            double thetaNew = a + ang + r * twistRate;
            out.push_back(r * std::cos(thetaNew));
            out.push_back(r * std::sin(thetaNew));
        }
    }
    return out;
}

std::vector<double> petalLobes(const double* theta, int thetaCount,
                               int nPetals, double width, double offset)
{
    std::vector<double> r(thetaCount, 0.0);
    if (width <= 0.0) width = 1e-6;
    const double twoSigmaSq = 2.0 * width * width;
    for (int p = 0; p < nPetals; ++p) {
        double center = offset + 2.0 * M_PI * p / nPetals;
        for (int i = 0; i < thetaCount; ++i) {
            double d = std::atan2(std::sin(theta[i] - center), std::cos(theta[i] - center));
            r[i] += std::exp(-(d * d) / twoSigmaSq);
        }
    }
    return r;
}

std::vector<double> catenarySag(const double* r, const double* radialPhase, int n,
                                double sagFactor, double rampStart, double rampEnd)
{
    std::vector<double> sag(n);
    for (int i = 0; i < n; ++i) {
        double mid = std::sin(radialPhase[i] * M_PI);
        sag[i] = sagFactor * mid * mid * smoothstep(rampStart, rampEnd, r[i]);
    }
    return sag;
}

// ══════════════════════════════════════════════════════════════════════════
// EXPANDED COMPOSITORS (hyperGlass, phongDensity)
// ══════════════════════════════════════════════════════════════════════════

// Exact Euclidean distance transform via Felzenszwalb-Huttenlocher
// generalized-parabola method. O(n) per row/column. Background = 0 pixels.
// Writes sqrt of squared distance into `out` (w*h floats).
static void edtSqr1D(const float* f, float* d, int* v, float* z, int n)
{
    int k = 0;
    v[0] = 0;
    z[0] = -std::numeric_limits<float>::infinity();
    z[1] = +std::numeric_limits<float>::infinity();
    for (int q = 1; q < n; ++q) {
        float s;
        while (true) {
            int vk = v[k];
            s = ((f[q] + (float)(q * q)) - (f[vk] + (float)(vk * vk)))
              / (float)(2 * (q - vk));
            if (s > z[k]) break;
            --k;
            if (k < 0) { k = 0; break; }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = +std::numeric_limits<float>::infinity();
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < (float)q) ++k;
        int vk = v[k];
        float diff = (float)(q - vk);
        d[q] = diff * diff + f[vk];
    }
}

static std::vector<float> edt(const char* mask, int w, int h)
{
    const float INF = (float)(w * w + h * h);
    std::vector<float> g((size_t)w * h);
    for (int i = 0; i < w * h; ++i) g[i] = mask[i] ? 0.0f : INF;

    int nmax = std::max(w, h);
    std::vector<float> f(nmax), d(nmax), z(nmax + 1);
    std::vector<int> v(nmax);

    // Transform along columns
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) f[y] = g[y * w + x];
        edtSqr1D(f.data(), d.data(), v.data(), z.data(), h);
        for (int y = 0; y < h; ++y) g[y * w + x] = d[y];
    }
    // Transform along rows
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) f[x] = g[y * w + x];
        edtSqr1D(f.data(), d.data(), v.data(), z.data(), w);
        for (int x = 0; x < w; ++x) g[y * w + x] = d[x];
    }
    // Sqrt in-place
    for (int i = 0; i < w * h; ++i) g[i] = std::sqrt(g[i]);
    return g;
}

QImage hyperGlass(const float* field, int w, int h,
                  const QColor& c1, const QColor& c2,
                  double threshold, double blurSigma,
                  double lightX, double lightY, double lightZ,
                  double specularPower, double specularStrength,
                  double heightCurve)
{
    // Stage 1: blur + log-normalize + threshold
    std::vector<float> blurred(field, field + (size_t)w * h);
    gaussianBlur(blurred.data(), w, h, blurSigma);
    /* Pre-compute log1p once into its own buffer; the original code
       called log1p twice per pixel (once to find the max, again to
       normalize) and on a 1024² field that's ~2M extra calls. */
    std::vector<float> logBuf(blurred.size());
    float mx = 0.0f;
    for (size_t i = 0; i < blurred.size(); ++i) {
        const float lv = std::log1p(blurred[i]);
        logBuf[i] = lv;
        if (lv > mx) mx = lv;
    }
    std::vector<char> mask((size_t)w * h, 0);
    if (mx <= 0.0f) mx = 1.0f;
    const float invMx = 1.0f / mx;
    for (size_t i = 0; i < blurred.size(); ++i) {
        const float n = logBuf[i] * invMx;
        mask[i] = (n > (float)threshold) ? 1 : 0;
    }

    // Stage 2: distance transform -> height map
    std::vector<float> dist = edt(mask.data(), w, h);
    float dmax = 0.0f;
    for (float v : dist) if (v > dmax) dmax = v;
    if (dmax <= 0.0f) dmax = 1.0f;
    std::vector<float> height((size_t)w * h);
    for (size_t i = 0; i < height.size(); ++i)
        height[i] = (float)std::pow(dist[i] / dmax, heightCurve);

    // Stage 3: gradients + Phong
    double llen = std::sqrt(lightX * lightX + lightY * lightY + lightZ * lightZ);
    if (llen == 0.0) llen = 1.0;
    lightX /= llen; lightY /= llen; lightZ /= llen;

    // Stage 4: anti-aliased mask alpha
    std::vector<float> maskF((size_t)w * h);
    for (size_t i = 0; i < maskF.size(); ++i) maskF[i] = mask[i] ? 1.0f : 0.0f;
    gaussianBlur(maskF.data(), w, h, 1.0);

    const double c1R = c1.redF(),   c1G = c1.greenF(),   c1B = c1.blueF();
    const double c2R = c2.redF(),   c2G = c2.greenF(),   c2B = c2.blueF();

    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            double dxv = (x < w - 1 ? height[y * w + x + 1] : height[y * w + x])
                       - (x > 0     ? height[y * w + x - 1] : height[y * w + x]);
            double dyv = (y < h - 1 ? height[(y + 1) * w + x] : height[y * w + x])
                       - (y > 0     ? height[(y - 1) * w + x] : height[y * w + x]);
            dxv *= 0.5; dyv *= 0.5;
            double diffuse = std::clamp(-dxv * lightX + -dyv * lightY + lightZ, 0.5, 1.2);
            double spec = std::pow(std::clamp(diffuse - 0.2, 0.0, 1.0), specularPower) * specularStrength;
            double g = (x / (double)std::max(w, 1) + y / (double)std::max(h, 1)) * 0.5;
            double br = c1R * (1.0 - g) + c2R * g;
            double bg = c1G * (1.0 - g) + c2G * g;
            double bb = c1B * (1.0 - g) + c2B * g;
            double rv = std::clamp(br * diffuse + spec, 0.0, 1.0);
            double gv = std::clamp(bg * diffuse + spec, 0.0, 1.0);
            double bv = std::clamp(bb * diffuse + spec, 0.0, 1.0);
            double av = std::clamp(maskF[y * w + x] * 5.0, 0.0, 1.0);
            row[x * 4 + 0] = to8(rv);
            row[x * 4 + 1] = to8(gv);
            row[x * 4 + 2] = to8(bv);
            row[x * 4 + 3] = to8(av);
        }
    }
    return img;
}

QImage phongDensity(const float* field, int w, int h,
                    const QColor& c1, const QColor& c2,
                    double lightX, double lightY, double lightZ,
                    bool orbitalLight, double lightSpeed, double t,
                    double aoPower, double aoWeight, double diffuseWeight,
                    double edgeShadowScale)
{
    float maxD = 0.0f;
    for (int i = 0; i < w * h; ++i) if (field[i] > maxD) maxD = field[i];
    if (maxD <= 0.0f) maxD = 1.0f;
    const double logMax = std::log1p((double)maxD);

    if (orbitalLight) {
        double omega = (lightSpeed > 0.0) ? lightSpeed : 0.512;
        lightX = std::sin(t * omega);
        lightY = -0.5;
        lightZ = std::cos(t * omega);
    }
    double llen = std::sqrt(lightX * lightX + lightY * lightY + lightZ * lightZ);
    if (llen == 0.0) llen = 1.0;
    lightX /= llen; lightY /= llen; lightZ /= llen;

    const double c1R = c1.redF(), c1G = c1.greenF(), c1B = c1.blueF();
    const double c2R = c2.redF(), c2G = c2.greenF(), c2B = c2.blueF();

    QImage img(w, h, QImage::Format_RGBA8888);
    const double nz = maxD * 0.3;
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            double fv = field[y * w + x];
            if (fv <= 0.0) {
                row[x * 4 + 0] = 0; row[x * 4 + 1] = 0;
                row[x * 4 + 2] = 0; row[x * 4 + 3] = 0;
                continue;
            }
            double dxv = ((x < w - 1 ? field[y * w + x + 1] : fv)
                       -  (x > 0     ? field[y * w + x - 1] : fv)) * 0.5;
            double dyv = ((y < h - 1 ? field[(y + 1) * w + x] : fv)
                       -  (y > 0     ? field[(y - 1) * w + x] : fv)) * 0.5;
            double nlen = std::sqrt(dxv * dxv + dyv * dyv + nz * nz);
            if (nlen <= 0.0) nlen = 1.0;
            double nx = dxv / nlen, ny = dyv / nlen, nzN = nz / nlen;
            double ao = std::pow(std::log1p(fv) / std::max(logMax, 1e-12), aoPower);
            double diffuse = std::clamp(nx * lightX + ny * lightY + nzN * lightZ, 0.0, 1.0);
            double gradMag = std::sqrt(dxv * dxv + dyv * dyv);
            double edgeShadow = std::clamp(1.0 - (gradMag / maxD * edgeShadowScale), 0.5, 1.0);
            double illum = (ao * aoWeight + diffuse * diffuseWeight) * edgeShadow;
            double rv = std::clamp(c2R + (c1R - c2R) * illum, 0.0, 1.0);
            double gv = std::clamp(c2G + (c1G - c2G) * illum, 0.0, 1.0);
            double bv = std::clamp(c2B + (c1B - c2B) * illum, 0.0, 1.0);
            row[x * 4 + 0] = to8(rv);
            row[x * 4 + 1] = to8(gv);
            row[x * 4 + 2] = to8(bv);
            row[x * 4 + 3] = 255;
        }
    }
    return img;
}

// ══════════════════════════════════════════════════════════════════════════
// FRACTALS
// ══════════════════════════════════════════════════════════════════════════

std::vector<float> newtonFractal(double p, double cRe, double cIm, double perturbation,
                                 int resolution, int maxIter, double extent)
{
    std::vector<float> iters((size_t)resolution * resolution, 0.0f);
    for (int yi = 0; yi < resolution; ++yi) {
        double yy = extent - 2.0 * extent * yi / (resolution - 1);
        for (int xi = 0; xi < resolution; ++xi) {
            double xx = -extent + 2.0 * extent * xi / (resolution - 1);
            double zr = xx, zi = yy;
            double lastIter = 0.0;
            for (int i = 0; i < maxIter; ++i) {
                double zmag = std::hypot(zr, zi);
                if (zmag < 1e-4) break;
                // z^(p-1) via polar form
                double theta = std::atan2(zi, zr);
                double rpm1 = std::pow(zmag, p - 1.0);
                double denomR = p * rpm1 * std::cos((p - 1.0) * theta);
                double denomI = p * rpm1 * std::sin((p - 1.0) * theta);
                double denomMag = denomR * denomR + denomI * denomI;
                if (denomMag < 1e-24) denomMag = 1e-24;
                // z^p - 1
                double rp = std::pow(zmag, p);
                double numR = rp * std::cos(p * theta) - 1.0;
                double numI = rp * std::sin(p * theta);
                // num / denom  (complex division)
                double qR = (numR * denomR + numI * denomI) / denomMag;
                double qI = (numI * denomR - numR * denomI) / denomMag;
                double prevR = zr, prevI = zi;
                zr = zr - qR + cRe * perturbation;
                zi = zi - qI + cIm * perturbation;
                double moved = std::hypot(zr - prevR, zi - prevI);
                if (moved > 0.001) lastIter = (double)i;
            }
            iters[(size_t)yi * resolution + xi] = (float)(lastIter / std::max(1, maxIter));
        }
    }
    return iters;
}

// ══════════════════════════════════════════════════════════════════════════
// COLORMAP UTILITIES (HSV breathing + LUT interpolation)
// ══════════════════════════════════════════════════════════════════════════

static void hsvToRgb(double h, double s, double v, double& r, double& g, double& b)
{
    double i = std::floor(h * 6.0);
    double f = h * 6.0 - i;
    double p = v * (1.0 - s);
    double q = v * (1.0 - f * s);
    double t = v * (1.0 - (1.0 - f) * s);
    int seg = ((int)i) % 6;
    switch (seg) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

std::vector<float> hsvBreathingLut(int size, double hueShift)
{
    std::vector<float> lut((size_t)size * 3);
    for (int i = 0; i < size; ++i) {
        double t = (double)i / std::max(size - 1, 1);
        double hue = hueShift + t * 4.0;
        hue = hue - std::floor(hue);   // mod 1.0
        double sat = 0.7 + 0.3 * std::sin(t * M_PI);
        double val = 0.15 + 0.85 * t;
        double r, g, b;
        hsvToRgb(hue, sat, val, r, g, b);
        lut[i * 3 + 0] = (float)r;
        lut[i * 3 + 1] = (float)g;
        lut[i * 3 + 2] = (float)b;
    }
    return lut;
}

QImage interpolateLut(const float* lut, int lutSize,
                      const float* values, int w, int h, double maxVal)
{
    QImage img(w, h, QImage::Format_RGBA8888);
    /* Degenerate LUT: need at least two stops to interpolate. Fill with
       either the single stop (lutSize==1) or transparent black (empty)
       rather than reading OOB via `lut + (idx+1)*3`. */
    if (!lut || lutSize < 2) {
        img.fill((lut && lutSize == 1)   // guard: (null,1) entered here via !lut, must not deref lut[0]
            ? QColor::fromRgbF(lut[0], lut[1], lut[2])
            : QColor(0, 0, 0, 0));
        return img;
    }
    if (maxVal <= 0.0) maxVal = 1.0;
    const int last = lutSize - 1;
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            double v = (double)values[y * w + x] / maxVal;
            if (v < 0.0) v = 0.0; else if (v > 1.0) v = 1.0;
            double t = v * last;
            int idx = (int)t;
            if (idx < 0) idx = 0; else if (idx > last - 1) idx = last - 1;
            double f = t - idx;
            const float* a = lut + idx * 3;
            const float* b = lut + (idx + 1) * 3;
            row[x * 4 + 0] = to8(a[0] + (b[0] - a[0]) * f);
            row[x * 4 + 1] = to8(a[1] + (b[1] - a[1]) * f);
            row[x * 4 + 2] = to8(a[2] + (b[2] - a[2]) * f);
            row[x * 4 + 3] = 255;
        }
    }
    return img;
}

}}  // namespace Armistice::Render
