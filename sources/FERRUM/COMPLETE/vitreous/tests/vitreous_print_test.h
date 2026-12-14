#pragma once

#include <QString>

// Test-only probe: creates temporary QPrinter::PdfFormat output, never a
// native printer job or dialog. Reads the PDF through the production decoder.
bool verifyPrintOutput(QString* error);
