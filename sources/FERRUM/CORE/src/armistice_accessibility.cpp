/* ARMISTICE ACCESSIBILITY -- Implementation */

#include "armistice/armistice_accessibility.h"

#include <QAccessible>
#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariant>
#include <algorithm>

namespace Armistice {
namespace {

constexpr const char* kLastMessage = "_arm_a11y_last_message";
constexpr const char* kLastAt = "_arm_a11y_last_at";
constexpr const char* kPendingMessage = "_arm_a11y_pending_message";
constexpr const char* kPendingPoliteness = "_arm_a11y_pending_politeness";
constexpr const char* kGeneration = "_arm_a11y_generation";

void deliver(QObject* source,
             const QString& message,
             AnnouncementPoliteness politeness)
{
    if (!source || message.isEmpty()) return;

    QAccessibleAnnouncementEvent event(source, message);
    event.setPoliteness(
        politeness == AnnouncementPoliteness::Assertive
            ? QAccessible::AnnouncementPoliteness::Assertive
            : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);

    source->setProperty(kLastMessage, message);
    source->setProperty(kLastAt, QDateTime::currentMSecsSinceEpoch());
    source->setProperty(kPendingMessage, QVariant());
}

}  // namespace

void announceStatus(QObject* source,
                    const QString& rawMessage,
                    AnnouncementPoliteness politeness,
                    int minimumIntervalMs,
                    int duplicateWindowMs)
{
    if (!source) return;
    const QString message = rawMessage.simplified();
    if (message.isEmpty()) return;

    minimumIntervalMs = std::max(0, minimumIntervalMs);
    duplicateWindowMs = std::max(0, duplicateWindowMs);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 lastAt = source->property(kLastAt).toLongLong();
    const QString lastMessage = source->property(kLastMessage).toString();

    if (message == lastMessage && lastAt > 0
        && now - lastAt < duplicateWindowMs) {
        return;
    }

    quint64 generation = source->property(kGeneration).toULongLong() + 1;
    source->setProperty(kGeneration, QVariant::fromValue(generation));

    const bool immediate = politeness == AnnouncementPoliteness::Assertive
        || lastAt <= 0 || now - lastAt >= minimumIntervalMs;
    if (immediate) {
        deliver(source, message, politeness);
        return;
    }

    /* Coalesce a polite burst at the trailing edge. Every new message bumps
       the generation; older timers wake harmlessly and see that they lost. */
    source->setProperty(kPendingMessage, message);
    source->setProperty(kPendingPoliteness,
                        static_cast<int>(politeness));
    const int delayMs = std::max(1, minimumIntervalMs - int(now - lastAt));
    QPointer<QObject> guard(source);
    QTimer::singleShot(delayMs, source, [guard, generation]() {
        if (!guard || guard->property(kGeneration).toULongLong() != generation)
            return;
        const QString pending = guard->property(kPendingMessage).toString();
        const auto pendingPoliteness = static_cast<AnnouncementPoliteness>(
            guard->property(kPendingPoliteness).toInt());
        deliver(guard, pending, pendingPoliteness);
    });
}

}  // namespace Armistice
