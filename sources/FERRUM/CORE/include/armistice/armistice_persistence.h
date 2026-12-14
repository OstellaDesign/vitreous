/*
 * ARMISTICE PERSISTENCE -- atomic file replacement for durable state.
 *
 * A successful return means the complete payload replaced the destination.
 * A failure leaves the previously committed destination intact and reports a
 * user/log-ready error. Callers should never delete the live file first.
 *
 * ARMISTICE Protocol // FERRUM / CORE
 */
#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QString>

namespace Armistice {

struct AtomicWriteResult {
    bool ok = false;
    QString error;

    explicit operator bool() const noexcept { return ok; }
};

AtomicWriteResult writeFileAtomically(const QString& path,
                                      const QByteArray& payload);

AtomicWriteResult writeJsonAtomically(
    const QString& path,
    const QJsonDocument& document,
    QJsonDocument::JsonFormat format = QJsonDocument::Compact);

}  // namespace Armistice
