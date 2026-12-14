/*
 * COMPARE VIEW -- Side-by-side synchronized image comparison
 * Two images at the same zoom level with linked pan/scroll.
 * Toggle with 'C' key (no modifier). Ctrl+Left/Right loads into slot B.
 *
 * Novel ARMISTICE feature -- not in Python Vitreous.
 * Designed for cross-forge entity comparison.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef COMPARE_VIEW_H
#define COMPARE_VIEW_H

#include <QWidget>
#include <QHBoxLayout>
#include <QLabel>
#include "image_canvas.h"

class CompareView : public QWidget {
    Q_OBJECT
public:
    explicit CompareView(QWidget* parent = nullptr);

    void setLeft(const QPixmap& pix, const QString& label);
    void setRight(const QPixmap& pix, const QString& label);
    ImageCanvas* leftCanvas() { return m_left; }
    ImageCanvas* rightCanvas() { return m_right; }

private:
    ImageCanvas* m_left;
    ImageCanvas* m_right;
    QLabel* m_leftLabel;
    QLabel* m_rightLabel;
};

#endif
