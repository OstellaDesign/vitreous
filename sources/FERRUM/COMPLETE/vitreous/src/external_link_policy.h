/* VITREOUS EXTERNAL LINK POLICY -- document links may open web URLs only. */
#pragma once

#include <QString>
#include <QUrl>

#include <functional>

namespace VitreousExternalLinks {

enum class Status {
    Opened,
    Rejected,
    LaunchFailed,
};

struct Result {
    Status status = Status::Rejected;
    QUrl url;
    QString error;

    explicit operator bool() const noexcept
    {
        return status == Status::Opened;
    }
};

using Dispatcher = std::function<bool(const QUrl&)>;

// Validates before dispatch so rejected local/custom schemes never reach the
// operating system.  Injection keeps the production failure path testable.
Result open(const QString& rawUri, const Dispatcher& dispatcher);

}  // namespace VitreousExternalLinks
