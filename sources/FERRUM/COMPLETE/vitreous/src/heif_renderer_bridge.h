/*
 * HEIF/HEIC loader using the Windows system codec.
 */
#pragma once

#include <QImage>
#include <QPixmap>
#include <QString>

class HeifRenderer {
public:
    QPixmap decode(const QString& path, QString* error = nullptr);
    static QImage decodeImage(const QString& path, QString* error = nullptr, int maximumEdge = 0);
};
