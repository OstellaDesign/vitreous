#pragma once
#include <QString>
bool verifyWindowRuntime(const QString& modelFixture, const QString& pdfFixture,
                         QString* error);
bool verifyWindowGraphics(const QString& modelFixture, const QString& pdfFixture,
                          QString* error);
