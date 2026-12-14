/*
 * armistice_static_markdown.h -- inert crystallized chat scrollback.
 *
 * ARMISTICE Protocol // CORE
 */

#pragma once

#include <QTextBrowser>

class QResizeEvent;

namespace Armistice {

class StaticMarkdownView final : public QTextBrowser {
public:
    explicit StaticMarkdownView(QWidget* parent = nullptr);
    void setMarkdownContent(const QString& markdown);

protected:
    QVariant loadResource(int type, const QUrl& name) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void scheduleHeightSync();
    void syncHeight();
    bool m_heightSyncPending = false;
    bool m_syncingHeight = false;
};

/* Replace a finalized live-renderer widget in its existing layout with an
 * inert, selectable Markdown representation.  The caller retains ownership
 * of `liveWidget` and should stop/delete it after a successful replacement. */
StaticMarkdownView* crystallizeMarkdownWidget(
    QWidget* liveWidget,
    const QString& markdown,
    const QString& accessibleName);

}  // namespace Armistice

