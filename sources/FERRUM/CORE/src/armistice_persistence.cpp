/* ARMISTICE PERSISTENCE -- implementation. */

#include "armistice/armistice_persistence.h"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace Armistice {

AtomicWriteResult writeFileAtomically(const QString& path,
                                      const QByteArray& payload)
{
    if (path.trimmed().isEmpty()) {
        return {false, QStringLiteral("destination path is empty")};
    }

    const QFileInfo target(path);
    const QString parent = target.absolutePath();
    if (!QDir().mkpath(parent)) {
        return {false, QStringLiteral("could not create destination directory: %1")
                           .arg(parent)};
    }

    QSaveFile file(target.absoluteFilePath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        return {false, QStringLiteral("could not open atomic destination: %1")
                           .arg(file.errorString())};
    }
    if (file.write(payload) != payload.size()) {
        const QString error = QStringLiteral("incomplete atomic write: %1")
                                  .arg(file.errorString());
        file.cancelWriting();
        return {false, error};
    }
    if (!file.commit()) {
        return {false, QStringLiteral("could not commit atomic replacement: %1")
                           .arg(file.errorString())};
    }
    return {true, {}};
}

AtomicWriteResult writeJsonAtomically(const QString& path,
                                      const QJsonDocument& document,
                                      QJsonDocument::JsonFormat format)
{
    return writeFileAtomically(path, document.toJson(format));
}

}  // namespace Armistice
