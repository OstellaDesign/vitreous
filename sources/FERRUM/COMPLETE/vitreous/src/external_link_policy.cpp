/* VITREOUS EXTERNAL LINK POLICY -- implementation. */

#include "external_link_policy.h"

namespace VitreousExternalLinks {

Result open(const QString& rawUri, const Dispatcher& dispatcher)
{
    const QString candidate = rawUri.trimmed();
    if (candidate.isEmpty()) {
        return {Status::Rejected, {}, QStringLiteral("link is empty")};
    }

    const QUrl url(candidate, QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || url.isRelative()
        || (scheme != QStringLiteral("http")
            && scheme != QStringLiteral("https"))
        || url.host().isEmpty()) {
        return {Status::Rejected, url,
                QStringLiteral("only valid HTTP and HTTPS links are allowed")};
    }

    if (!dispatcher) {
        return {Status::LaunchFailed, url,
                QStringLiteral("no browser dispatcher is available")};
    }
    if (!dispatcher(url)) {
        return {Status::LaunchFailed, url,
                QStringLiteral("the operating system did not open the link")};
    }
    return {Status::Opened, url, {}};
}

}  // namespace VitreousExternalLinks
