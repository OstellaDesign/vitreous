/*
 * TEXT PREVIEW -- bounded ingestion and canvas geometry for local text files.
 *
 * The viewer deliberately renders text into a pixmap so it behaves like the
 * other Vitreous artifacts.  Every bound in this module therefore protects a
 * real allocation in the production path, not only a test-side parser.
 */
#pragma once

#include <QSize>
#include <QString>
#include <QStringList>

namespace VitreousTextPreview {

inline constexpr qint64 kMaxSourceBytes = 2LL * 1024LL * 1024LL;
inline constexpr int kMaxLines = 400;
inline constexpr int kMaxLineCodeUnits = 2048;
inline constexpr int kMinCanvasWidth = 800;
inline constexpr int kMinCanvasHeight = 600;
inline constexpr int kMaxCanvasWidth = 4096;
inline constexpr int kMaxCanvasHeight = 8192;
// Pixel accounting is explicit: this is about 64 MiB for a 32-bit pixmap.
inline constexpr qint64 kMaxCanvasPixels = 16LL * 1024LL * 1024LL;

struct Document {
    bool ok = false;
    QString error;
    QStringList lines;
    bool truncated = false;
    qint64 sourceBytesRead = 0;

    explicit operator bool() const noexcept { return ok; }
};

// Reads in fixed-size chunks and never retains more than kMaxSourceBytes.
Document load(const QString& path);

// Saturating geometry used by the QPixmap allocation in VitreousWindow.
QSize boundedCanvasSize(qint64 lineCount,
                        qint64 widestLinePixels,
                        qint64 lineHeight);

// Ensures the truncation notice remains visible if the pixel budget admits
// fewer lines than the ingestion cap.
QStringList fitLinesToCanvas(QStringList lines,
                             int lineHeight,
                             int canvasHeight);

QString truncationBanner();

}  // namespace VitreousTextPreview
