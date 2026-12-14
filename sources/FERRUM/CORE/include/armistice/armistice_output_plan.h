/*
 * ARMISTICE OUTPUT PLAN -- collision-safe output naming and publication.
 *
 * Batch utilities must never let a generated name alias an input, another
 * planned output, or an existing artifact. Existing leaves and parent
 * directories are physically canonicalized before Windows case folding, so
 * junction/symlink spellings share one reservation namespace.
 * NewFileTransaction stages beside the destination, durably flushes the
 * staged bytes, pins both the physical parent and staged file identity, and
 * publishes the opened file with a no-replace handle rename on Windows. A
 * junction may legitimately retarget after open; the transaction remains
 * bound to the physical directory selected at open. External encoders may
 * rewrite the stage, but replacing its leaf is detected and rejected.
 *
 * ARMISTICE Protocol // FERRUM / CORE
 */
#pragma once

#include <QFile>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>

class QTemporaryFile;

namespace Armistice {

struct NewFileTransactionPins;

/* Terminal publication outcome for one NewFileTransaction destination.
   NoTerminalOutcome includes retryable commit failures and transactions that
   have not yet committed or been cancelled. `commit()` remains true only for
   PublishedDurably; PublishedDurabilityUnconfirmed means the destination was
   renamed into place but its final durability flush failed. */
enum class NewFilePublicationOutcome {
    NoTerminalOutcome,
    DefinitelyNotPublished,
    PublishedDurably,
    PublishedDurabilityUnconfirmed,
};

class OutputPlan final {
public:
    explicit OutputPlan(const QStringList& protectedPaths = {});

    void protectPath(const QString& path);

    /* Returns an unused path and reserves it in this plan. When the desired
       name is unavailable, `collisionTag` is inserted before the extension;
       an already-tagged basename is not tagged twice. A stable numeric suffix
       follows the single tag only when necessary. */
    QString reserve(const QString& desiredPath,
                    const QString& collisionTag,
                    QString* error = nullptr);

private:
    static QString comparisonKey(const QString& path);
    bool unavailable(const QString& path) const;

    QSet<QString> m_protected;
    QSet<QString> m_reserved;
};

class NewFileTransaction final {
public:
    explicit NewFileTransaction(QString destination);
    ~NewFileTransaction();

    NewFileTransaction(const NewFileTransaction&) = delete;
    NewFileTransaction& operator=(const NewFileTransaction&) = delete;

    bool open(QString* error = nullptr);
    QFile* device() noexcept;
    /* After an external-writer caller closes device(), this call releases the
       Qt file engine while the Windows file-identity pin remains live. */
    QString stagingPath();
    QString destinationPath() const { return m_destination; }

    /* Durably flushes, verifies both pinned identities, and atomically
       renames the opened stage. The operation fails if the stage was replaced
       or another writer created the destination after preflight. */
    bool commit(QString* error = nullptr);

    /* As commit(), but refuses publication when the frozen staged file is
       larger than maximumBytes. On Windows the size is read from the opened,
       identity-verified publication handle after write/rename sharing has
       been denied and immediately before rename. An over-limit stage is
       terminally cleaned and reports DefinitelyNotPublished. Other platforms
       perform the same check immediately before their atomic rename on a
       best-effort basis because they lack mandatory Windows share denial. */
    bool commitBounded(qint64 maximumBytes, QString* error = nullptr);
    void cancel();

    NewFilePublicationOutcome publicationOutcome() const noexcept {
        return m_publicationOutcome;
    }

private:
    QString m_destination;
    QString m_pinnedDestination;
    std::unique_ptr<QTemporaryFile> m_staging;
    std::unique_ptr<NewFileTransactionPins> m_parentPin;
    QString m_stagingPath;
    bool m_committed = false;
    bool m_finished = false;
    NewFilePublicationOutcome m_publicationOutcome =
        NewFilePublicationOutcome::NoTerminalOutcome;

    bool commitImpl(qint64 maximumBytes, QString* error);
};

}  // namespace Armistice
