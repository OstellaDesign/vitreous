#pragma once
#include <QString>
class QApplication;
int previewHelp(QApplication& app, const QString& fixture, const QString& output,
                int width, int height, int tab);
int verifyHelpOverlay(QApplication& app, const QString& fixture);
