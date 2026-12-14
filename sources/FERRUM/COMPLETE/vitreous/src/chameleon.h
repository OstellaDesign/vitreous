/*
 * CHAMELEON PROTOCOL -- Dynamic accent color from image content
 * Matches vitreous.py get_armistice_harmony / apply_chameleon_protocol
 *
 * AUTHOR: Star Seeker
 */

#ifndef CHAMELEON_H
#define CHAMELEON_H

#include <QPixmap>
#include <QColor>

namespace Chameleon {

// Extract dominant hue from image, match to nearest ARMISTICE_PALETTE color
QColor extractAccent(const QPixmap& pixmap);

}  // namespace Chameleon

#endif
