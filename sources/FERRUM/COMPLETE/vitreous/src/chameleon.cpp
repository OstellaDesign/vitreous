/*
 * CHAMELEON PROTOCOL -- Implementation
 * Exact port of vitreous.py get_armistice_harmony() (lines 768-818)
 *
 * Downsample to 64x64, convert to HSV, build 12-bucket hue histogram
 * weighted by saturation^2 * value, with sat>25 and val>35 gating.
 * Desaturation fallback (avg sat < 20 -> ARGENT).
 * Match to nearest ARMISTICE_PALETTE color by hue distance.
 */

#include "chameleon.h"
#include "armistice/armistice_theme.h"
#include <QImage>
#include <cmath>

namespace Chameleon {

QColor extractAccent(const QPixmap& pixmap) {
    if (pixmap.isNull())
        return Armistice::Palette::ARGENT;

    // Downsample to 64x64 (matches Python line 770)
    QImage img = pixmap.toImage().scaled(64, 64, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    if (img.isNull())
        return Armistice::Palette::ARGENT;

    // 12 hue buckets, weighted by saturation^2 * value
    double buckets[12] = {};
    int totalSat = 0;
    int pixelCount = 0;

    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            QColor c(img.pixelColor(x, y));
            int h, s, v;
            c.getHsv(&h, &s, &v);

            pixelCount++;
            totalSat += s;

            if (h < 0 || s <= 25 || v <= 35) continue;

            int bucket = static_cast<int>((h / 360.0) * 11.99);
            if (bucket >= 12) bucket = 11;
            if (bucket < 0) bucket = 0;

            double weight = static_cast<double>(s) * static_cast<double>(s) * static_cast<double>(v);
            buckets[bucket] += weight;
        }
    }

    if (pixelCount > 0 && (totalSat / pixelCount) < 20)
        return Armistice::Palette::ARGENT;

    int best = 0;
    for (int i = 1; i < 12; ++i) {
        if (buckets[i] > buckets[best]) best = i;
    }

    if (buckets[best] < 1.0)
        return Armistice::Palette::ARGENT;

    double targetHue = (best + 0.5) / 12.0;

    // Match to nearest ARMISTICE_PALETTE color by hue distance
    const auto& palette = Armistice::Palette::map();
    QColor bestMatch = Armistice::Palette::ARGENT;
    double bestDist = 1.0;

    for (auto it = palette.begin(); it != palette.end(); ++it) {
        if (it.key() == "ARGENT") continue;

        // CRITICAL: pass real float pointers, NOT nullptr.
        // Qt6 static build crashes or returns garbage with nullptr args.
        float phF = 0, psF = 0, pvF = 0;
        it.value().getHsvF(&phF, &psF, &pvF);
        if (phF < 0) continue;  // achromatic

        double dist = std::abs(static_cast<double>(phF) - targetHue);
        if (dist > 0.5) dist = 1.0 - dist;

        if (dist < bestDist) {
            bestDist = dist;
            bestMatch = it.value();
        }
    }

    return bestMatch;
}

}  // namespace Chameleon
