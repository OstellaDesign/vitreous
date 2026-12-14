/*
 * IMAGE CANVAS -- QGraphicsView with zoom/pan
 * Matches vitreous.py ImageCanvas (line 209-288)
 *
 * AUTHOR: Star Seeker
 */

#ifndef IMAGE_CANVAS_H
#define IMAGE_CANVAS_H

#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsPixmapItem>
#include <QGraphicsPolygonItem>
#include <QGraphicsRectItem>
#include <QLabel>
#include <QPolygonF>
#include <QElapsedTimer>

class ImageCanvas : public QGraphicsView {
    Q_OBJECT
public:
    explicit ImageCanvas(QWidget* parent = nullptr);

    void displayPixmap(const QPixmap& pixmap);
    void setPixmapNoFit(const QPixmap& pixmap);  // swap without refit (GIF frames)
    void fitView();
    void resetView();
    QPixmap currentPixmap() const;

    // External code that plans to clear the scene (continuous-mode
    // rebuild) must call this FIRST. Sets m_pixmapItem to nullptr
    // without touching it, so a subsequent scene->clear() + our own
    // dereference paths don't use-after-free. displayPixmap re-creates
    // the item on demand, so callers never need to reattach manually.
    void detachPixmapItem() { m_pixmapItem = nullptr; }

    // Current view-transform scale (just returns transform().m11()).
    double currentScale() const;

    // Chromium-style "re-raster" pixmap swap for PDFs: replace the backing
    // pixmap with a higher-resolution one (from MuPDF rasterized at a new
    // zoom) and compensate the view transform so the visual size stays
    // the same but the underlying pixels are sharp. `ratio` is the new
    // pixmap resolution divided by the old one (new/old).
    void swapRerasterPixmap(const QPixmap& newPix, double ratio);

    // Vitreous Protocol: Lanczos + sacred-constant UnsharpMask
    static QImage vitreousProtocol(const QImage& img, const QSize& targetSize);

    // ── Text selection overlay ──────────────────────────────────────
    void showSelectionQuads(const QVector<QPolygonF>& quadsScene);
    void clearSelection();
    bool hasSelection() const;

signals:
    void zoomChanged();     // emitted after a user-driven zoom (wheel)
    void doubleClicked();
    // Left-click on scene -- VitreousWindow uses this for PDF link hit-test.
    void sceneLeftClicked(const QPointF& scenePt);
    // Text selection: emitted on mouseRelease after a drag that exceeded
    // the 5 px threshold. Points are in scene coordinates.
    void textSelectionDrag(const QPointF& startScene, const QPointF& endScene);
    // Text selection: emitted on double-click for word snapping.
    void textSelectionWord(const QPointF& scenePoint);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    // drawForeground is used for the pixel grid at high zoom levels.
    void drawForeground(QPainter* painter, const QRectF& rect) override;

private:
    void updateColorChip(const QPointF& scenePt);

    QGraphicsScene* m_scene = nullptr;
    QGraphicsPixmapItem* m_pixmapItem = nullptr;
    bool m_middleDragging = false;
    QPoint m_lastMiddlePos;
    static constexpr double ZOOM_FACTOR = 1.15;

    // Color picker chip (Alt+hover). Child of the viewport so it floats
    // above the scene, hidden unless the Alt modifier is held.
    QLabel* m_colorChip = nullptr;

    // ── Text selection drag state ──
    bool m_textDragging = false;
    bool m_textDragActive = false;    // true once drag exceeds threshold
    QPointF m_textDragStart;          // scene coords at press
    QPoint  m_textDragStartView;      // viewport coords at press
    QGraphicsRectItem* m_rubberBand = nullptr;

    // ── Manual double-click detection ──
    // Qt's built-in double-click detection gets swallowed inside
    // QGraphicsView's viewport event pipeline. Roll our own.
    QElapsedTimer m_dblClickTimer;
    QPoint m_dblClickPos;

    // ── Text selection highlight quads ──
    QList<QGraphicsPolygonItem*> m_selectionItems;
};

#endif
