/* VITREOUS PRINT OUTPUT -- checked rendering and printer completion. */

#include "print_output.h"

#include <QPainter>
#include <QPrinter>

#include <exception>

namespace VitreousPrint {
namespace {

QString deviceFailure(const QPrinter& printer)
{
    if (printer.printerState() == QPrinter::Aborted)
        return QStringLiteral("The print job was aborted");
    if (printer.printerState() == QPrinter::Error)
        return QStringLiteral("The printer reported an error");
    return {};
}

}  // namespace

Result printPages(QPrinter& printer, int firstPage, int lastPage,
                  const std::function<QImage(int)>& renderPage)
{
    if (firstPage < 0 || lastPage < firstPage || !renderPage)
        return {0, QStringLiteral("Invalid print page range or renderer")};
    const QString initialFailure = deviceFailure(printer);
    if (!initialFailure.isEmpty()) return {0, initialFailure};

    QPainter painter;
    int pages = 0;
    const auto fail = [&](const QString& message) -> Result {
        // QPrinter may reject abort (for example a PDF engine); the explicit
        // failure result remains authoritative and is never reported printed.
        if (painter.isActive()) {
            printer.abort();
            painter.end();
        }
        return {pages, message};
    };

    for (int page = firstPage;; ++page) {
        QImage image;
        try {
            image = renderPage(page);
        } catch (const std::exception& exception) {
            return fail(QStringLiteral("Could not render page %1: %2")
                .arg(qint64(page) + 1)
                .arg(QString::fromLocal8Bit(exception.what())));
        } catch (...) {
            return fail(QStringLiteral("Could not render page %1")
                .arg(qint64(page) + 1));
        }
        if (image.isNull()) {
            return fail(QStringLiteral("Page %1 produced no printable image")
                .arg(qint64(page) + 1));
        }

        // Validate page zero before starting a job; later failures abort the
        // active job instead of silently creating a blank or skipped page.
        if (page == firstPage) {
            if (!painter.begin(&printer)) {
                const QString stateError = deviceFailure(printer);
                return fail(stateError.isEmpty()
                    ? QStringLiteral("Could not start printing to the selected destination")
                    : stateError);
            }
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
        } else if (!printer.newPage()) {
            return fail(QStringLiteral("Could not start output page %1")
                .arg(qint64(pages) + 1));
        }

        QString stateError = deviceFailure(printer);
        if (!stateError.isEmpty()) return fail(stateError);
        const QRect viewport = painter.viewport();
        if (viewport.isEmpty())
            return fail(QStringLiteral("The printer has no printable page area"));

        const QSizeF size = QSizeF(image.size()).scaled(
            QSizeF(viewport.size()), Qt::KeepAspectRatio);
        QRectF target(QPointF(), size);
        target.moveCenter(QRectF(viewport).center());
        painter.drawImage(target, image);
        stateError = deviceFailure(printer);
        if (!stateError.isEmpty()) return fail(stateError);
        ++pages;
        if (page == lastPage) break;
    }

    if (!painter.end()) {
        printer.abort();
        return {pages, QStringLiteral("Could not finish the print job")};
    }
    const QString finalFailure = deviceFailure(printer);
    if (!finalFailure.isEmpty()) {
        printer.abort();
        return {pages, finalFailure};
    }
    return {pages, {}};
}

}  // namespace VitreousPrint
