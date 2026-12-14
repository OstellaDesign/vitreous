/* Text-only composer recovery shared by the Oracle / Simulacra twins. */
#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>
#include <functional>
#include <memory>
#include <utility>

namespace Armistice {

class ComposerDraft final : public QObject {
public:
    // A caller may hold a trusted directory lease for the entire transaction.
    struct Location {
        QString path;
        std::shared_ptr<void> lease;
    };
    using Resolve = std::function<Location()>;
    using Notice = std::function<void(const QString&)>;
    static constexpr qsizetype MaxFileBytes = 1024 * 1024;

    static bool automatedSession() {
        return qEnvironmentVariableIsSet("ARMISTICE_AUTO_CHAT")
            || qEnvironmentVariableIsSet("ARMISTICE_AUTO_CHAT_SCRIPT")
            || qEnvironmentVariableIsSet("ARMISTICE_AUTO_EXERCISE")
            || qEnvironmentVariableIsSet("ARMISTICE_AUTO_GRAB")
            || QCoreApplication::arguments().contains(QStringLiteral("--smoketest"));
    }

    static QString identity(const QStringList& parts) {
        QByteArray bytes;
        for (const QString& part : parts) {
            const QByteArray value = part.toUtf8();
            bytes += QByteArray::number(value.size()) + ':' + value;
        }
        return QString::fromLatin1(QCryptographicHash::hash(
            bytes, QCryptographicHash::Sha256).toHex());
    }

    ComposerDraft(QPlainTextEdit* input, Notice notice,
                  bool ephemeral = automatedSession())
        : QObject(input), m_input(input), m_notice(std::move(notice)),
          m_ephemeral(ephemeral) {
        m_saveTimer.setSingleShot(true);
        m_saveTimer.setInterval(350);
        connect(&m_saveTimer, &QTimer::timeout, this, [this] { flush(); });
        connect(input, &QPlainTextEdit::textChanged, this, [this] {
            if (m_restoring) return;
            ++m_editRevision;
            m_dirty = true;
            m_saveTimer.start();
        });
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
                this, [this] { flush(); });
    }

    QString scopeKey() const { return m_key; }
    bool hasRestoredText() const { return m_hasRestoredText; }

    // A failed save or read leaves the current scope and editor untouched.
    bool switchScope(const QString& key, Resolve resolve) {
        if (key == m_key) return true;
        if (!flush()) return false;
        QString text;
        if (m_ephemeral) {
            text = m_memory.value(key);
        } else {
            if (!resolve) return fail("Draft storage is unavailable.");
            const Location location = resolve();
            if (location.path.isEmpty()) return fail("Draft storage is unavailable.");
            const QFileInfo info(location.path);
            if (info.exists() || info.isSymLink()) {
                if (!safeFile(info))
                    return fail("The saved draft could not be read safely; its file was preserved.");
                if (info.size() > MaxFileBytes)
                    return unreadableInitialScope(key, std::move(resolve));
                QFile file(location.path);
                if (!file.open(QIODevice::ReadOnly))
                    return fail("The saved draft could not be opened; its file was preserved.");
                const QByteArray bytes = file.read(MaxFileBytes + 1);
                QJsonParseError error;
                const auto document = QJsonDocument::fromJson(bytes, &error);
                const auto object = document.object();
                if (file.error() != QFileDevice::NoError || bytes.size() > MaxFileBytes
                    || error.error != QJsonParseError::NoError || !document.isObject()
                    || object.value("version").toInt() != 1
                    || object.value("identity").toString() != key
                    || !object.value("text").isString())
                    return unreadableInitialScope(key, std::move(resolve));
                text = object.value("text").toString();
            }
        }
        m_key = key;
        ++m_editRevision;
        m_resolve = std::move(resolve);
        m_restoring = true;
        m_input->setPlainText(text);
        m_input->moveCursor(QTextCursor::End);
        m_restoring = false;
        m_dirty = false;
        m_quarantineUnreadable = false;
        m_hasRestoredText = !text.isEmpty();
        m_lastError.clear();
        if (!text.isEmpty() && m_notice)
            m_notice(QStringLiteral("Text draft restored. Reattach any files or images before sending."));
        return true;
    }

    // Queueing is not acceptance: retain both the visible text and the durable
    // draft until the worker has written its own accepted-turn journal.
    QString beginSend() {
        if (!flush()) return {};
        m_sendReceipt = QUuid::createUuid().toString(QUuid::Id128);
        m_sendScope = m_key;
        m_sendRevision = m_editRevision;
        return m_sendReceipt;
    }

    bool acceptSend(const QString& receipt) {
        if (receipt.isEmpty() || receipt != m_sendReceipt
            || m_key != m_sendScope || m_editRevision != m_sendRevision)
            return false;
        if (!clear()) return false;
        m_sendReceipt.clear();
        return true;
    }

    bool flush() {
        m_saveTimer.stop();
        if (!m_dirty || !m_input) return true;
        if (m_key.isEmpty()) return fail("Draft recovery is unavailable. Keep this text before closing.");
        const QString text = m_input->toPlainText();
        if (m_ephemeral) {
            m_memory[m_key] = text;
            m_dirty = false;
            return true;
        }
        if (!m_resolve) return fail("Draft storage is unavailable.");
        const Location location = m_resolve();
        if (location.path.isEmpty()) return fail("Draft could not be saved. Your text is still in the composer.");
        const QFileInfo info(location.path);
        if ((info.exists() || info.isSymLink()) && !safeFile(info))
            return fail("Draft storage is not a regular file. Your text is still in the composer.");
        const QByteArray bytes = QJsonDocument(QJsonObject{
            {"version", 1}, {"identity", m_key}, {"text", text}
        }).toJson(QJsonDocument::Compact);
        if (bytes.size() > MaxFileBytes)
            return fail("This draft is too large to save. Keep a copy before closing.");
        // Empty text is an atomic tombstone: a cleared/sent draft cannot return
        // after a crash, and there is no delete-then-write loss window.
        QSaveFile file(location.path);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            return fail("Draft could not be saved. Your text is still in the composer.");
        QString preserved;
        if (m_quarantineUnreadable && info.exists()) {
            preserved = info.absolutePath() + '/' + info.completeBaseName()
                + QStringLiteral("_rejected_")
                + QUuid::createUuid().toString(QUuid::Id128) + QStringLiteral(".json");
            if (!QFile::rename(location.path, preserved)) {
                file.cancelWriting();
                return fail("The unreadable draft could not be preserved. Your new text is still in the composer.");
            }
        }
        if (!file.commit()) {
            if (!preserved.isEmpty()) QFile::rename(preserved, location.path);
            return fail("Draft could not be saved. Your text is still in the composer.");
        }
        m_dirty = false;
        m_quarantineUnreadable = false;
        m_lastError.clear();
        return true;
    }

    // Persist the clear before removing the visible text; failure preserves it.
    bool clear() {
        const QString previous = m_input->toPlainText();
        m_restoring = true;
        m_input->clear();
        m_restoring = false;
        m_dirty = true;
        if (flush()) {
            m_hasRestoredText = false;
            return true;
        }
        m_restoring = true;
        m_input->setPlainText(previous);
        m_input->moveCursor(QTextCursor::End);
        m_restoring = false;
        m_dirty = true;
        return false;
    }

private:
    bool unreadableInitialScope(const QString& key, Resolve resolve) {
        fail("The saved draft is unreadable or belongs to another conversation; its file was preserved.");
        if (!m_key.isEmpty()) return false;
        // A malformed startup record must not lock the composer forever.
        // Keep its bytes; only an intentional new edit creates a fresh record.
        m_key = key;
        m_resolve = std::move(resolve);
        m_quarantineUnreadable = true;
        m_dirty = !m_input->toPlainText().isEmpty();
        return true;
    }
    static bool safeFile(const QFileInfo& info) {
        if (!info.isFile() || info.isSymLink()) return false;
#ifdef Q_OS_WIN
        if (info.isJunction()) return false;
#endif
        return true;
    }
    bool fail(const char* text) {
        const QString message = QString::fromUtf8(text);
        if (message != m_lastError && m_notice) m_notice(message);
        m_lastError = message;
        return false;
    }

    QPointer<QPlainTextEdit> m_input;
    Notice m_notice;
    bool m_ephemeral = false;
    QString m_key;
    Resolve m_resolve;
    QMap<QString, QString> m_memory;
    QTimer m_saveTimer;
    bool m_restoring = false;
    bool m_dirty = false;
    bool m_quarantineUnreadable = false;
    bool m_hasRestoredText = false;
    QString m_lastError;
    quint64 m_editRevision = 0;
    quint64 m_sendRevision = 0;
    QString m_sendReceipt;
    QString m_sendScope;
};

} // namespace Armistice
