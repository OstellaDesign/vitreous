/*
 * STB LOADER -- Fallback image loading via single-header libraries
 * Handles: HDR, PSD, QOI, EXR, PCX, PIC
 */
#pragma once

#include <QPixmap>
#include <QSet>

namespace StbLoader {
    QPixmap load(const QString &path);
    bool canHandle(const QString &ext);
}
