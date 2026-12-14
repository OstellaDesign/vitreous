/* VITREOUS PRINT TEST -- virtual PDFs, rendered pages and failure receipts. */

#include "vitreous_print_test.h"
#include "print_output.h"
#include "pdf_renderer_bridge.h"

#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QPageSize>
#include <QPrinter>
#include <QTemporaryDir>
#include <QVector>

#include <cmath>

namespace {

void configurePdf(QPrinter& printer, const QString& output)
{
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(output);
    printer.setResolution(144);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
}

QRect colorBounds(const QImage& image, const QColor& color)
{
    int left = image.width(), top = image.height(), right = -1, bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            if (std::abs(qRed(pixel) - color.red()) > 12 ||
                std::abs(qGreen(pixel) - color.green()) > 12 ||
                std::abs(qBlue(pixel) - color.blue()) > 12) continue;
            left = qMin(left, x);
            right = qMax(right, x);
            top = qMin(top, y);
            bottom = qMax(bottom, y);
        }
    }
    return right < left ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

}  // namespace

bool verifyPrintOutput(QString* error)
{
    if (error) error->clear();
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };
    QTemporaryDir temp(QDir::tempPath() + QStringLiteral("/vitreous_print_XXXXXX"));
    if (!temp.isValid()) return fail(QStringLiteral("temporary print directory"));
    const QDir root(temp.path());
    const QString output = root.filePath(QStringLiteral("two_pages.pdf"));
    const QVector<QColor> colors = {QColor("#D92E52"), QColor("#256EC5")};
    const QVector<QSize> sizes = {QSize(160, 80), QSize(80, 160)};
    QVector<int> renderedIndices;
    {
        QPrinter printer(QPrinter::HighResolution);
        configurePdf(printer, output);
        const auto result = VitreousPrint::printPages(printer, 3, 4, [&](int page) {
            renderedIndices.append(page);
            if (page < 3 || page > 4) return QImage();
            QImage image(sizes.at(page - 3), QImage::Format_RGB32);
            image.fill(colors.at(page - 3));
            return image;
        });
        if (!result || result.pages != 2 || renderedIndices != QVector<int>({3, 4}))
            return fail(QStringLiteral("two-page output or source page range: ") + result.error);
    }
    {
        PdfRenderer pdf;
        if (!pdf.load(output) || pdf.pageCount() != 2)
            return fail(QStringLiteral("printed PDF did not reopen with exactly two pages"));
        for (int page = 0; page < 2; ++page) {
            const QImage image = pdf.renderPage(page, 1.0f);
            if (image.isNull())
                return fail(QStringLiteral("printed page could not be rendered"));
            const QRect bounds = colorBounds(image, colors.at(page));
            if (bounds.width() < 20 || bounds.height() < 20)
                return fail(QStringLiteral("printed page lacks its expected image color"));
            const double expectedRatio = double(sizes.at(page).width()) / sizes.at(page).height();
            const double actualRatio = double(bounds.width()) / bounds.height();
            if (std::abs(actualRatio - expectedRatio) > 0.04 ||
                std::abs(bounds.center().x() - image.rect().center().x()) > 3 ||
                std::abs(bounds.center().y() - image.rect().center().y()) > 3) {
                return fail(QStringLiteral("printed image was distorted or not centered"));
            }
        }
    }

    {
        QPrinter printer(QPrinter::HighResolution);
        configurePdf(printer, root.filePath(QStringLiteral("null_page.pdf")));
        const auto result = VitreousPrint::printPages(printer, 0, 1, [](int page) {
            if (page == 1) return QImage();
            QImage image(32, 32, QImage::Format_RGB32);
            image.fill(Qt::red);
            return image;
        });
        if (result || result.pages != 1 || !result.error.contains("Page 2"))
            return fail(QStringLiteral("null second page was reported as a successful print"));
    }
    {
        QPrinter printer(QPrinter::HighResolution);
        // Existing directory as output exercises an unwritable destination
        // without changing ACLs, relying on privilege level or a native device.
        configurePdf(printer, root.filePath(QStringLiteral("destination.pdf")));
        if (!QDir().mkpath(printer.outputFileName()))
            return fail(QStringLiteral("invalid print destination fixture"));
        const auto result = VitreousPrint::printPages(printer, 0, 0, [](int) {
            QImage image(32, 32, QImage::Format_RGB32);
            image.fill(Qt::blue);
            return image;
        });
        if (result || result.pages != 0 || result.error.isEmpty())
            return fail(QStringLiteral("invalid destination was reported as a successful print"));
    }
    return true;
}
