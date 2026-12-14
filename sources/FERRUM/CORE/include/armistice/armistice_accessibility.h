/*
 * ARMISTICE ACCESSIBILITY -- Shared status-announcement primitives
 *
 * Dynamic status belongs on one governed path: callers announce meaningful
 * lifecycle transitions, while this helper suppresses duplicate chatter and
 * coalesces bursts before they reach Qt's accessibility bridge / Windows UIA.
 */

#ifndef ARMISTICE_ACCESSIBILITY_H
#define ARMISTICE_ACCESSIBILITY_H

#include <QString>

class QObject;

namespace Armistice {

enum class AnnouncementPoliteness {
    Polite,
    Assertive,
};

/* Announce a meaningful status transition through Qt accessibility.
 *
 * - Exact duplicates from the same source are suppressed for
 *   duplicateWindowMs.
 * - Polite bursts are trailing-edge coalesced to one announcement per
 *   minimumIntervalMs; the newest message wins.
 * - Assertive messages bypass the interval but still deduplicate.
 *
 * The source owns the pending timer, so destroying it cancels queued speech.
 */
void announceStatus(QObject* source,
                    const QString& message,
                    AnnouncementPoliteness politeness = AnnouncementPoliteness::Polite,
                    int minimumIntervalMs = 250,
                    int duplicateWindowMs = 1500);

}  // namespace Armistice

#endif
