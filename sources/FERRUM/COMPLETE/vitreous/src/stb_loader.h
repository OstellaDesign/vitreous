/*
 * STB LOADER -- Fallback image loading via single-header libraries
 * Handles: HDR, PSD, QOI, EXR, PCX, PIC
 */
#pragma once

#include <QImage>
#include <QSet>

namespace StbLoader {
    QImage load(const QString &path);
    bool canHandle(const QString &ext);
}
