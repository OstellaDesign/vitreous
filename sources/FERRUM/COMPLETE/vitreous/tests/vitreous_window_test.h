#pragma once
#include <QString>
bool verifyWindowRuntime(const QString& modelFixture, const QString& pdfFixture,
                         QString* error);
bool verifyWindowGraphics(const QString& modelFixture, const QString& pdfFixture,
                          QString* error);

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QVariant>

// Process only in-process completions. Bound even a missing callback.
inline void awaitVitreousLoad(QObject& view) {
    QElapsedTimer timeout;
    timeout.start();
    while (view.property("vitreousArtifactState").toString() == "loading" && timeout.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
        QThread::msleep(1);
    }
}
