/*
 * RATINGS -- Implementation
 * JSON sidecar: .vitreous_ratings.json in each directory.
 */

#include <QDateTime>
#include "ratings.h"
#include "armistice/armistice_persistence.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QFileInfo>
#include <QDir>
#include <QLockFile>

#include <utility>

namespace {

constexpr qint64 kMaxRatingsBytes = 4LL * 1024LL * 1024LL;
constexpr int kRatingsLockTimeoutMs = 1000;

}

Armistice::AtomicWriteResult Ratings::readSnapshot(
    const QString& path, QMap<QString, int>* ratings) const
{
    if (!ratings) {
        return {false, QStringLiteral("ratings snapshot destination is null")};
    }
    ratings->clear();

    const QFileInfo info(path);
    if (!info.exists()) return {true, {}};
    if (!info.isFile()) {
        return {false, QStringLiteral("ratings sidecar is not a file: %1")
                           .arg(path)};
    }
    if (info.size() > kMaxRatingsBytes) {
        return {false, QStringLiteral("ratings sidecar exceeds %1 bytes")
                           .arg(kMaxRatingsBytes)};
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {false, QStringLiteral("could not read ratings sidecar: %1")
                           .arg(file.errorString())};
    }
    const QByteArray payload = file.read(kMaxRatingsBytes + 1);
    if (payload.size() > kMaxRatingsBytes) {
        return {false, QStringLiteral("ratings sidecar exceeds %1 bytes")
                           .arg(kMaxRatingsBytes)};
    }
    if (file.error() != QFileDevice::NoError) {
        return {false, QStringLiteral("could not read ratings sidecar: %1")
                           .arg(file.errorString())};
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return {false, QStringLiteral("ratings sidecar is invalid JSON: %1")
                           .arg(parseError.errorString())};
    }

    const QJsonObject object = doc.object();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const int value = it.value().toInt(0);
        if (!it.key().isEmpty() && value >= 1 && value <= 5)
            ratings->insert(it.key(), value);
    }
    return {true, {}};
}

void Ratings::applyPending(QMap<QString, int>* ratings) const
{
    if (!ratings) return;
    for (auto it = m_pendingChanges.cbegin();
         it != m_pendingChanges.cend(); ++it) {
        if (it.value() == 0)
            ratings->remove(it.key());
        else
            ratings->insert(it.key(), it.value());
    }
}

Armistice::AtomicWriteResult Ratings::loadForDirectory(const QString& filepath) {
    if (filepath.trimmed().isEmpty()) {
        return {false, QStringLiteral("ratings source filepath is empty")};
    }

    QString dir = QFileInfo(filepath).absolutePath();
    const QString jsonPath = QDir(dir).filePath(".vitreous_ratings.json");
    const bool changingDirectory = dir != m_dirPath;

    // A transition is transactional: failure to publish the previous
    // directory leaves both its identity and pending changes intact.
    const QFileInfo file(jsonPath);
    const qint64 bytes = file.exists() ? file.size() : -1;
    const qint64 modified = file.lastModified().toMSecsSinceEpoch();
    if (!changingDirectory && bytes == m_size && modified == m_modified) return {true, {}};
    if (changingDirectory && m_dirty) {
        const Armistice::AtomicWriteResult receipt = save();
        if (!receipt) return receipt;
    }

    QMap<QString, int> snapshot;
    const Armistice::AtomicWriteResult readReceipt =
        readSnapshot(jsonPath, &snapshot);
    if (!readReceipt) return readReceipt;

    if (!changingDirectory) applyPending(&snapshot);

    m_size = bytes;
    m_modified = modified;
    m_dirPath = dir;
    m_jsonPath = jsonPath;
    m_ratings = std::move(snapshot);
    if (changingDirectory) {
        m_pendingChanges.clear();
        m_dirty = false;
    }
    return {true, {}};
}

int Ratings::getRating(const QString& filename) const {
    return m_ratings.value(filename, 0);
}

void Ratings::setRating(const QString& filename, int stars) {
    stars = qBound(0, stars, 5);
    if (stars == 0)
        m_ratings.remove(filename);
    else
        m_ratings[filename] = stars;
    m_pendingChanges[filename] = stars;
    m_dirty = true;
}

Armistice::AtomicWriteResult Ratings::save() {
    if (!m_dirty) return {true, {}};
    if (m_jsonPath.isEmpty()) {
        return {false, QStringLiteral("ratings destination is not initialized")};
    }

    QLockFile lock(m_jsonPath + QStringLiteral(".lock"));
    lock.setStaleLockTime(30000);
    if (!lock.tryLock(kRatingsLockTimeoutMs)) {
        return {false, QStringLiteral("ratings sidecar is busy: %1")
                           .arg(m_jsonPath)};
    }

    QMap<QString, int> merged;
    const Armistice::AtomicWriteResult readReceipt =
        readSnapshot(m_jsonPath, &merged);
    if (!readReceipt) return readReceipt;
    applyPending(&merged);

    QJsonObject obj;
    for (auto it = merged.cbegin(); it != merged.cend(); ++it) {
        obj[it.key()] = it.value();
    }

    const Armistice::AtomicWriteResult result = Armistice::writeJsonAtomically(
        m_jsonPath, QJsonDocument(obj));
    if (!result) {
        qWarning("Vitreous ratings: save failed for '%s': %s",
                 qUtf8Printable(m_jsonPath), qUtf8Printable(result.error));
        return result;
    }
    m_size = -2;
    m_ratings = std::move(merged);
    m_pendingChanges.clear();
    m_dirty = false;
    return result;
}

QString Ratings::starsString(int rating) {
    if (rating <= 0) return "";
    // Alchemical rating scale -- five stages of the Great Work:
    // 1:ITE (ite/ite)           -- Lead, base matter
    // 2:ITE IGNIS (salt+fire)   -- Calcination begins
    // 3: AQUA VITAE              -- Dissolution, the solve
    // 4: AURUM                   -- Gold emerges
    // 5: RUBEDO                  -- The Red King, completion
    static const char* glyphs[] = {
        "\xF0\x9F\x9C\x8D",  // 1: alchemical symbol for earth (lead)
        "\xF0\x9F\x9C\x82",  // 2: alchemical symbol for fire
        "\xF0\x9F\x9C\x84",  // 3: alchemical symbol for aqua vitae
        "\xF0\x9F\x9C\x81",  // 4: alchemical symbol for gold/sun
        "\xF0\x9F\x9C\x88",  // 5: alchemical symbol for the red king
    };
    QString s;
    for (int i = 0; i < rating && i < 5; ++i)
        s += QString::fromUtf8(glyphs[i]);
    return s;
}
