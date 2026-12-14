/*
 * armistice_static_markdown.cpp -- inert crystallized chat scrollback.
 *
 * ARMISTICE Protocol // CORE
 */

#include "armistice/armistice_static_markdown.h"

#include "armistice/armistice_theme.h"

#include <QLayout>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTextDocument>
#include <QTimer>
#include <cmath>

namespace Armistice {

StaticMarkdownView::StaticMarkdownView(QWidget* parent)
    : QTextBrowser(parent)
{
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setReadOnly(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setTextInteractionFlags(Qt::TextSelectableByMouse
                            | Qt::TextSelectableByKeyboard);
    setStyleSheet(QStringLiteral(
        "QTextBrowser { color: %1; background: transparent; border: none; "
        "font-family: %2; font-size: 11px; padding: 0; }"
        "QTextBrowser a { color: %3; text-decoration: underline; }")
        .arg(toHex(Palette::PRUINA), Fonts::BODY_CHAIN,
             toHex(Theme::ACCENT)));
}

void StaticMarkdownView::setMarkdownContent(const QString& markdown)
{
    document()->setMarkdown(markdown,
        QTextDocument::MarkdownDialectGitHub);
    scheduleHeightSync();
}

QVariant StaticMarkdownView::loadResource(int type, const QUrl& name)
{
    Q_UNUSED(name);
    /* Historical scrollback is content, not a network/file capability.
       Images become empty placeholders; links remain selectable text and are
       deliberately not dispatched by this widget. */
    if (type == QTextDocument::ImageResource)
        return QVariant();
    return QVariant();
}

void StaticMarkdownView::resizeEvent(QResizeEvent* event)
{
    QTextBrowser::resizeEvent(event);
    scheduleHeightSync();
}

void StaticMarkdownView::scheduleHeightSync()
{
    if (m_heightSyncPending) return;
    m_heightSyncPending = true;
    QTimer::singleShot(0, this, [this]() { syncHeight(); });
}

void StaticMarkdownView::syncHeight()
{
    m_heightSyncPending = false;
    if (m_syncingHeight) return;
    m_syncingHeight = true;

    const int width = qMax(80, viewport()->width());
    document()->setTextWidth(width);
    const int desired = qBound(
        40, static_cast<int>(std::ceil(document()->size().height())) + 8,
        4000);
    if (height() != desired)
        setFixedHeight(desired);

    m_syncingHeight = false;
}

StaticMarkdownView* crystallizeMarkdownWidget(
    QWidget* liveWidget,
    const QString& markdown,
    const QString& accessibleName)
{
    if (!liveWidget || !liveWidget->parentWidget()) return nullptr;
    QWidget* parent = liveWidget->parentWidget();
    QLayout* layout = parent->layout();
    if (!layout) return nullptr;

    auto* frozen = new StaticMarkdownView(parent);
    frozen->setAccessibleName(accessibleName);
    frozen->setProperty("armisticeStaticMarkdown", true);
    frozen->setFixedHeight(qBound(40, liveWidget->height(), 4000));
    frozen->setMarkdownContent(markdown);

    QLayoutItem* replaced = layout->replaceWidget(liveWidget, frozen);
    if (!replaced) {
        delete frozen;
        return nullptr;
    }
    delete replaced;
    liveWidget->hide();
    return frozen;
}

}  // namespace Armistice

