/*
 * RATINGS -- Star rating system (1-5) with persistent storage
 * Stored in .vitreous_ratings.json per directory.
 * Keys 1-5 set rating, 0 clears. Ratings survive across sessions.
 *
 * Novel ARMISTICE feature -- not in Python Vitreous.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef RATINGS_H
#define RATINGS_H

#include "armistice/armistice_persistence.h"

#include <QString>
#include <QMap>

class Ratings {
public:
    // Load ratings for the directory containing `filepath`
    // If a dirty previous directory cannot be saved, the transition is
    // rejected and the failure receipt prevents callers from misrouting data.
    Armistice::AtomicWriteResult loadForDirectory(const QString& filepath);

    // Get/set rating for a specific file (by basename)
    int getRating(const QString& filename) const;
    void setRating(const QString& filename, int stars);  // 0-5, 0 = unrated

    // Save to disk. Success means the complete JSON payload was atomically
    // committed; failure preserves the dirty in-memory state for retry.
    Armistice::AtomicWriteResult save();

    // Rating display string (stars)
    static QString starsString(int rating);

private:
    Armistice::AtomicWriteResult readSnapshot(
        const QString& path, QMap<QString, int>* ratings) const;
    void applyPending(QMap<QString, int>* ratings) const;

    QMap<QString, int> m_ratings;
    // Only user-authored changes live here. A zero is a tombstone. Saving
    // reloads the latest sidecar under its process lock and applies this
    // delta, so an older instance never republishes a stale whole snapshot.
    QMap<QString, int> m_pendingChanges;
    QString m_dirPath;
    QString m_jsonPath;
    qint64 m_size = -2;
    qint64 m_modified = -1;
    bool m_dirty = false;
};

#endif
