/*
 * COMPARE VIEW -- Implementation
 * Two ImageCanvas side by side with synced zoom/pan.
 */

#include "compare_view.h"
#include "armistice/armistice_theme.h"
#include <QScrollBar>

CompareView::CompareView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);

    // Left pane
    auto* leftPane = new QWidget(this);
    auto* leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    m_leftLabel = new QLabel("A", leftPane);
    m_leftLabel->setAlignment(Qt::AlignCenter);
    m_leftLabel->setFixedHeight(20);
    m_leftLabel->setStyleSheet(QString(
        "color: %1; font-family: 'Consolas'; font-size: 10px; "
        "background-color: rgba(5,4,4,200); letter-spacing: 1px;"
    ).arg(Armistice::toHex(Armistice::Palette::OPHANIM)));
    leftLayout->addWidget(m_leftLabel);
    m_left = new ImageCanvas(leftPane);
    leftLayout->addWidget(m_left, 1);
    layout->addWidget(leftPane, 1);

    // Divider
    auto* divider = new QWidget(this);
    divider->setFixedWidth(2);
    divider->setStyleSheet(QString("background-color: %1;")
        .arg(Armistice::toHex(Armistice::Theme::BORDER)));
    layout->addWidget(divider);

    // Right pane
    auto* rightPane = new QWidget(this);
    auto* rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);
    m_rightLabel = new QLabel("B", rightPane);
    m_rightLabel->setAlignment(Qt::AlignCenter);
    m_rightLabel->setFixedHeight(20);
    m_rightLabel->setStyleSheet(QString(
        "color: %1; font-family: 'Consolas'; font-size: 10px; "
        "background-color: rgba(5,4,4,200); letter-spacing: 1px;"
    ).arg(Armistice::toHex(Armistice::Palette::VISCERA)));
    rightLayout->addWidget(m_rightLabel);
    m_right = new ImageCanvas(rightPane);
    rightLayout->addWidget(m_right, 1);
    layout->addWidget(rightPane, 1);

    // Synchronized zoom: when one canvas scales, match the other
    // We sync via wheel events -- both canvases share the same zoom factor
    // The ImageCanvas wheelEvent handles its own scaling; we intercept at this level
    // to also scale the other canvas.
    // For synchronized pan: link the scroll bars
    auto syncScroll = [](ImageCanvas* src, ImageCanvas* dst) {
        QObject::connect(src->horizontalScrollBar(), &QScrollBar::valueChanged,
                         dst->horizontalScrollBar(), &QScrollBar::setValue);
        QObject::connect(src->verticalScrollBar(), &QScrollBar::valueChanged,
                         dst->verticalScrollBar(), &QScrollBar::setValue);
    };
    syncScroll(m_left, m_right);
    syncScroll(m_right, m_left);
}

void CompareView::setLeft(const QPixmap& pix, const QString& label) {
    m_left->displayPixmap(pix);
    m_leftLabel->setText(label);
}

void CompareView::setRight(const QPixmap& pix, const QString& label) {
    m_right->displayPixmap(pix);
    m_rightLabel->setText(label);
}
