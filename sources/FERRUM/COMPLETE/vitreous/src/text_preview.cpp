/* VITREOUS TEXT PREVIEW -- bounded implementation. */

#include "text_preview.h"

#include <QFile>
#include <QtGlobal>

namespace VitreousTextPreview {
namespace {

constexpr qint64 kReadChunkBytes = 64LL * 1024LL;

QString lineTruncationSuffix()
{
    return QStringLiteral(" ... [LINE TRUNCATED]");
}

QString boundedLine(QString line, bool truncated)
{
    if (!truncated) return line;

    const QString suffix = lineTruncationSuffix();
    const int keep = qMax(0, kMaxLineCodeUnits - suffix.size());
    return line.left(keep) + suffix;
}

}  // namespace

QString truncationBanner()
{
    return QStringLiteral(
        "... PREVIEW TRUNCATED // OPEN IN AN EDITOR FOR COMPLETE CONTENT ...");
}

Document load(const QString& path)
{
    Document result;
    if (path.trimmed().isEmpty()) {
        result.error = QStringLiteral("text preview path is empty");
        return result;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("could not open text preview: %1")
                           .arg(file.errorString());
        return result;
    }

    QByteArray raw;
    raw.reserve(int(qBound<qint64>(
        qint64(0), file.size(), qint64(kMaxSourceBytes))));
    while (raw.size() < kMaxSourceBytes) {
        const qint64 remaining = kMaxSourceBytes - raw.size();
        const QByteArray chunk = file.read(qMin(kReadChunkBytes, remaining));
        if (chunk.isEmpty()) {
            if (!file.atEnd() && file.error() != QFileDevice::NoError) {
                result.error = QStringLiteral("could not read text preview: %1")
                                   .arg(file.errorString());
                return result;
            }
            break;
        }
        raw.append(chunk);
    }
    result.sourceBytesRead = raw.size();
    result.truncated = !file.atEnd();
    file.close();

    QString text = QString::fromUtf8(raw);
    if (text.isEmpty() && !raw.isEmpty())
        text = QString::fromLatin1(raw);

    QString current;
    current.reserve(qMin(kMaxLineCodeUnits, text.size()));
    bool currentTruncated = false;
    bool stoppedForLineLimit = false;

    auto appendLine = [&]() {
        result.lines.append(boundedLine(current, currentTruncated));
        result.truncated = result.truncated || currentTruncated;
        current.clear();
        currentTruncated = false;
    };

    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch == QLatin1Char('\r')) continue;
        if (ch == QLatin1Char('\n')) {
            appendLine();
            if (result.lines.size() >= kMaxLines) {
                stoppedForLineLimit = (i + 1 < text.size()) || result.truncated;
                break;
            }
            continue;
        }

        if (current.size() < kMaxLineCodeUnits)
            current.append(ch);
        else
            currentTruncated = true;
    }

    if (!stoppedForLineLimit && result.lines.size() < kMaxLines
        && (!current.isEmpty() || text.isEmpty()
            || (!text.isEmpty() && text.back() != QLatin1Char('\n')))) {
        appendLine();
    }

    result.truncated = result.truncated || stoppedForLineLimit;
    if (result.lines.isEmpty()) result.lines.append(QString());

    if (result.truncated) {
        if (result.lines.size() < kMaxLines)
            result.lines.append(truncationBanner());
        else
            result.lines.last() = truncationBanner();
    }

    result.ok = true;
    return result;
}

QSize boundedCanvasSize(qint64 lineCount,
                        qint64 widestLinePixels,
                        qint64 lineHeight)
{
    const qint64 safeLines = qBound<qint64>(
        qint64(0), lineCount, qint64(kMaxLines));
    const qint64 safeWidest = qBound<qint64>(
        qint64(0), widestLinePixels, qint64(kMaxCanvasWidth));
    const qint64 safeLineHeight = qBound<qint64>(
        qint64(1), lineHeight, qint64(kMaxCanvasHeight));

    qint64 width = qBound<qint64>(
        qint64(kMinCanvasWidth), safeWidest + 80,
        qint64(kMaxCanvasWidth));
    qint64 height = qBound<qint64>(
        qint64(kMinCanvasHeight), safeLines * safeLineHeight + 80,
        qint64(kMaxCanvasHeight));

    const qint64 pixelLimitedHeight = kMaxCanvasPixels / width;
    height = qMax<qint64>(
        kMinCanvasHeight, qMin(height, pixelLimitedHeight));

    return QSize(int(width), int(height));
}

QStringList fitLinesToCanvas(QStringList lines,
                             int lineHeight,
                             int canvasHeight)
{
    const int safeLineHeight = qMax(1, lineHeight);
    const int availableHeight = qMax(0, canvasHeight - 80);
    const int capacity = qMax(1, availableHeight / safeLineHeight);
    if (lines.size() <= capacity) return lines;

    lines = lines.mid(0, capacity);
    lines.last() = truncationBanner();
    return lines;
}

}  // namespace VitreousTextPreview
