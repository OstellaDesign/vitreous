#pragma once

#include "armistice_toast.h"
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QUrl>
#include <QVariant>

namespace Armistice {
inline QString exportStamp() {
    return QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
}

// Keep the destination out of the HTML link. It may contain spaces, quotes or ampersands.
inline QString exportPngName(const QString& prefix, QString entity = {}) {
    entity = entity.trimmed();
    entity.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]+")), QStringLiteral("_"));
    return prefix + (entity.isEmpty() ? QString() : QStringLiteral("_") + entity.left(120))
        + QStringLiteral("_") + exportStamp() + QStringLiteral(".png");
}

inline void showExportNotice(QWidget *window, const QString &path) {
    auto *notice = window->findChild<Toast *>(QStringLiteral("armisticeExportNotice"),
                                             Qt::FindDirectChildrenOnly);
    if (!notice) {
        notice = new Toast(window);
        notice->setObjectName(QStringLiteral("armisticeExportNotice"));
        notice->setTextFormat(Qt::RichText);
        notice->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        notice->setOpenExternalLinks(false);
        QObject::connect(notice, &QLabel::linkActivated, notice, [notice](const QString &action) {
            if (action != QStringLiteral("folder")) return;
            const auto folder = notice->property("savedFolder").toString();
            if (!folder.isEmpty() && !QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
                notice->show(QObject::tr("Could not open the folder"));
        });
    }
    const QFileInfo file(path);
    const QString full = QDir::toNativeSeparators(file.absoluteFilePath());
    notice->setProperty("savedFolder", file.absolutePath());
    notice->setToolTip(full);
    notice->setAccessibleName(QObject::tr("Saved %1. Open folder").arg(full));
    const QString brief = notice->fontMetrics().elidedText(full, Qt::ElideMiddle,
                                                         qMax(100, window->width() - 110));
    notice->show(QObject::tr("Saved %1<br><a style='color:#b9d6ff' href='folder'>Open folder</a>")
                 .arg(brief.toHtmlEscaped()), 8500);
}

inline void confirmEscape(QWidget *window, QKeyEvent *event) {
    if (event->isAutoRepeat()) return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (now - window->property("armisticeLastEscape").toLongLong() < 650) {
        window->setProperty("armisticeLastEscape", 0);
        window->close();
        return;
    }
    window->setProperty("armisticeLastEscape", now);
    auto *notice = window->findChild<Toast *>(QStringLiteral("armisticeEscapeNotice"),
                                             Qt::FindDirectChildrenOnly);
    if (!notice) {
        notice = new Toast(window);
        notice->setObjectName(QStringLiteral("armisticeEscapeNotice"));
    }
    notice->show(QObject::tr("Press Esc again to close"), 700);
}
} // namespace Armistice
