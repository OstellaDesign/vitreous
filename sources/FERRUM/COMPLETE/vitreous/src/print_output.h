#pragma once

#include <QImage>
#include <QString>

#include <functional>

class QPrinter;

namespace VitreousPrint {

struct Result {
    // Images drawn before the result. A nonzero count on failure does not
    // mean that the printer finalized or physically produced those pages.
    int pages = 0;
    QString error;
    explicit operator bool() const { return error.isEmpty() && pages > 0; }
};

// Inclusive, zero-based source page range. Each image fits inside the current
// printable viewport, preserving its aspect ratio and centering both axes.
Result printPages(QPrinter& printer, int firstPage, int lastPage,
                  const std::function<QImage(int)>& renderPage);

}  // namespace VitreousPrint
