/*
 * IMAGE CANVAS -- Implementation
 */

#include "image_canvas.h"
#include "armistice/armistice_theme.h"
#include <QWheelEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTimer>
#include <QResizeEvent>
#include <QElapsedTimer>

ImageCanvas::ImageCanvas(QWidget* parent)
    : QGraphicsView(parent)
{
    m_scene = new QGraphicsScene(this);
    setScene(m_scene);
    m_pixmapItem = m_scene->addPixmap(QPixmap());
    // SmoothTransformation on the ITEM -- critical for crisp downscaled display
    m_pixmapItem->setTransformationMode(Qt::SmoothTransformation);
    // Don't let the pixmap item grab the mouse — we handle all mouse
    // events in the VIEW (text selection, link clicks, double-click expand).
    // Without this, QGraphicsView::mousePressEvent delivers the press to
    // the item, which grabs the mouse, and double-click events go to the
    // item instead of firing our mouseDoubleClickEvent override.
    m_pixmapItem->setAcceptedMouseButtons(Qt::NoButton);

    setBackgroundBrush(Armistice::Theme::BG_VOID);
    setFrameShape(QFrame::NoFrame);
    setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    // FullViewportUpdate prevents partial-redraw artifacts on zoom/pan
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    setTransformationAnchor(AnchorUnderMouse);
    setResizeAnchor(AnchorUnderMouse);
    setDragMode(NoDrag);
    setMinimumSize(200, 200);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // NoFocus: keys always go to VitreousWindow, not the canvas.
    // Space+drag and scroll zoom are handled via event overrides, not focus.
    setFocusPolicy(Qt::NoFocus);

    // Enable mouse tracking so we get mouseMoveEvent without buttons held
    // (needed for the Alt-hover color picker).
    setMouseTracking(true);

    // Color-picker chip: floating label parented on the viewport. Hidden
    // unless the Alt modifier is held during a mouse move over pixel data.
    m_colorChip = new QLabel(viewport());
    m_colorChip->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_colorChip->setTextFormat(Qt::RichText);
    m_colorChip->setStyleSheet(
        "QLabel { background: rgba(8,6,8,235); color: #D1C4D1; "
        "font-family: 'JetBrains Mono', Consolas, monospace; "
        "font-size: 10px; padding: 8px 12px; "
        "border: 1px solid rgba(255,255,255,20); border-radius: 3px; }");
    m_colorChip->hide();
}

void ImageCanvas::displayPixmap(const QPixmap& pixmap) {
    // Null dangling pointers — scene::clear or setSceneRect may
    // invalidate items we were tracking (rubber band, selection quads).
    m_rubberBand = nullptr;
    m_selectionItems.clear();
    m_textDragging = false;
    m_textDragActive = false;

    // Lazy re-create: continuous-mode teardown calls detachPixmapItem()
    // before clearing the scene, leaving m_pixmapItem nullptr. Recreate
    // it here so VitreousWindow can switch back to single-page display
    // without the caller knowing.
    if (!m_pixmapItem && m_scene) {
        m_pixmapItem = m_scene->addPixmap(QPixmap());
        m_pixmapItem->setTransformationMode(Qt::SmoothTransformation);
        m_pixmapItem->setAcceptedMouseButtons(Qt::NoButton);
    }
    if (!m_pixmapItem) return;

    // Suspend repaints for the whole swap so the view never paints with
    // a stale (old-pixmap) transform against a new pixmap. Previously,
    // fitView was deferred via QTimer::singleShot(0), which produced a
    // one-frame "super-zoomed" flash when switching to a differently-
    // sized pixmap. Fit now runs synchronously inside the hold.
    setUpdatesEnabled(false);
    m_pixmapItem->setTransform(QTransform());
    m_pixmapItem->setPixmap(pixmap);
    m_scene->setSceneRect(m_pixmapItem->boundingRect());
    resetTransform();
    fitView();
    setUpdatesEnabled(true);
    viewport()->update();
}

void ImageCanvas::setPixmapNoFit(const QPixmap& pixmap) {
    if (!m_pixmapItem) return;
    m_pixmapItem->setPixmap(pixmap);
    // No resetTransform, no fitView -- just swap the pixel data in place
}

void ImageCanvas::fitView() {
    if (!m_pixmapItem) return;
    if (m_pixmapItem->pixmap().isNull()) return;
    fitInView(m_pixmapItem->boundingRect(), Qt::KeepAspectRatio);
    scale(0.95, 0.95);  // 5% margin
}

void ImageCanvas::resetView() {
    resetTransform();
    fitView();
}

QPixmap ImageCanvas::currentPixmap() const {
    if (!m_pixmapItem) return QPixmap();
    return m_pixmapItem->pixmap();
}

// ═══════════════════════════════════════════════════════════════════════
//  VITREOUS PROTOCOL -- Lanczos + Sacred-Constant UnsharpMask
//  From cubic-test-bench_vitreous.py:
//    Step 1: Lanczos resample (Qt6 SmoothTransformation is bilinear, not Lanczos,
//            but we can't do true Lanczos in Qt without custom code. Qt's smooth
//            transform IS acceptable here because the UnsharpMask compensates.)
//    Step 2: UnsharpMask(radius=0.6, percent=173, threshold=3)
//            radius  = H_DECAY  (0.6065 -> 0.6)
//            percent = LEIDENFROST * 100 (1.7321 -> 173%)
//            thresh  = 3 (noise gate)
//  The sacred constants ARE the sharpening parameters.
// ═══════════════════════════════════════════════════════════════════════

QImage ImageCanvas::vitreousProtocol(const QImage& img, const QSize& targetSize) {
    // Step 1: High-quality downscale
    QImage scaled = img.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    if (scaled.isNull() || scaled.width() < 4 || scaled.height() < 4)
        return scaled;

    // Step 2: UnsharpMask -- radius=0.6 (H_DECAY), amount=1.73 (LEIDENFROST), threshold=3
    // USM = original + amount * (original - gaussian_blur(original, radius))
    // Only apply where |original - blurred| > threshold

    constexpr double RADIUS = 0.6;     // H_DECAY
    constexpr double AMOUNT = 1.73;    // LEIDENFROST
    constexpr int    THRESH = 3;       // noise gate

    // Gaussian blur approximation: 3-pass box blur at radius
    // Box radius = ceil(radius * 2) = 2 for radius=0.6
    int boxR = qMax(1, static_cast<int>(std::ceil(RADIUS * 2)));
    int w = scaled.width(), h = scaled.height();

    // Work on a copy for the blur
    QImage blurred = scaled.convertToFormat(QImage::Format_ARGB32);
    QImage temp = blurred;

    // 3-pass separable box blur
    for (int pass = 0; pass < 3; ++pass) {
        // Horizontal pass
        for (int y = 0; y < h; ++y) {
            const QRgb* src = reinterpret_cast<const QRgb*>(blurred.constScanLine(y));
            QRgb* dst = reinterpret_cast<QRgb*>(temp.scanLine(y));
            for (int x = 0; x < w; ++x) {
                int rSum = 0, gSum = 0, bSum = 0, count = 0;
                for (int dx = -boxR; dx <= boxR; ++dx) {
                    int sx = qBound(0, x + dx, w - 1);
                    QRgb px = src[sx];
                    rSum += qRed(px); gSum += qGreen(px); bSum += qBlue(px);
                    count++;
                }
                dst[x] = qRgba(rSum / count, gSum / count, bSum / count, qAlpha(src[x]));
            }
        }
        // Vertical pass
        for (int x = 0; x < w; ++x) {
            for (int y = 0; y < h; ++y) {
                int rSum = 0, gSum = 0, bSum = 0, count = 0;
                for (int dy = -boxR; dy <= boxR; ++dy) {
                    int sy = qBound(0, y + dy, h - 1);
                    QRgb px = temp.pixel(x, sy);
                    rSum += qRed(px); gSum += qGreen(px); bSum += qBlue(px);
                    count++;
                }
                blurred.setPixel(x, y, qRgba(rSum / count, gSum / count, bSum / count,
                                               qAlpha(temp.pixel(x, y))));
            }
        }
    }

    // Apply USM: result = original + amount * (original - blurred) where delta > threshold
    QImage result = scaled.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < h; ++y) {
        const QRgb* origLine = reinterpret_cast<const QRgb*>(scaled.constScanLine(y));
        const QRgb* blurLine = reinterpret_cast<const QRgb*>(blurred.constScanLine(y));
        QRgb* outLine = reinterpret_cast<QRgb*>(result.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int oR = qRed(origLine[x]),   bR = qRed(blurLine[x]);
            int oG = qGreen(origLine[x]), bG = qGreen(blurLine[x]);
            int oB = qBlue(origLine[x]),  bB = qBlue(blurLine[x]);

            int dR = oR - bR, dG = oG - bG, dB = oB - bB;

            // Threshold gate: only sharpen where delta exceeds noise floor
            int nR = (std::abs(dR) > THRESH) ? qBound(0, oR + static_cast<int>(dR * AMOUNT), 255) : oR;
            int nG = (std::abs(dG) > THRESH) ? qBound(0, oG + static_cast<int>(dG * AMOUNT), 255) : oG;
            int nB = (std::abs(dB) > THRESH) ? qBound(0, oB + static_cast<int>(dB * AMOUNT), 255) : oB;

            outLine[x] = qRgba(nR, nG, nB, qAlpha(origLine[x]));
        }
    }

    return result;
}

void ImageCanvas::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    // Only auto-fit on the FIRST display. After that, user controls zoom/pan
    // and we don't want layout changes (legend toggle, etc.) to reset the view.
}

void ImageCanvas::wheelEvent(QWheelEvent* event) {
    // Ctrl+scroll = zoom (everywhere, every file type)
    // Bare scroll = scroll the viewport (natural document behavior)
    if (event->modifiers() & Qt::ControlModifier) {
        double factor = (event->angleDelta().y() > 0) ? ZOOM_FACTOR : (1.0 / ZOOM_FACTOR);
        scale(factor, factor);
        emit zoomChanged();
        event->accept();
        return;
    }
    // Default: scroll viewport
    QGraphicsView::wheelEvent(event);
}

double ImageCanvas::currentScale() const {
    return transform().m11();
}

void ImageCanvas::swapRerasterPixmap(const QPixmap& newPix, double ratio) {
    if (newPix.isNull() || ratio <= 0.0) return;
    if (!m_pixmapItem) return;

    // Covert swap: preserve the user's viewport position (so zooming does
    // not jerk the view back to scene center). Steps:
    //   1. Record the current viewport-center as a NORMALIZED position
    //      within the OLD pixmap (0..1 in each axis).
    //   2. Swap in the new (higher-res) pixmap.
    //   3. Resize the scene rect to match the new pixmap dimensions.
    //   4. Compensate the view transform by 1/ratio so visual size is
    //      preserved.
    //   5. Re-center the viewport on the SAME normalized position mapped
    //      into the new pixmap's coordinate system.
    //
    // Using normalized coords (not raw scene coords) is what keeps the
    // pin-point under the cursor steady -- raw scene coords would offset
    // by the resolution change.

    QPointF normCenter(0.5, 0.5);
    const QPixmap oldPix = m_pixmapItem->pixmap();
    if (!oldPix.isNull() && oldPix.width() > 0 && oldPix.height() > 0) {
        QPointF viewCenterScene = mapToScene(viewport()->rect().center());
        normCenter = QPointF(
            viewCenterScene.x() / double(oldPix.width()),
            viewCenterScene.y() / double(oldPix.height()));
    }

    // Temporarily block view updates while we do the triple-step swap,
    // so the user never sees a partial state.
    setUpdatesEnabled(false);

    const ViewportAnchor savedAnchor = transformationAnchor();
    setTransformationAnchor(QGraphicsView::NoAnchor);   // manual recenter

    m_pixmapItem->setPixmap(newPix);
    if (m_scene)
        m_scene->setSceneRect(QRectF(newPix.rect()));

    // Compensate view scale so visual size stays the same.
    scale(1.0 / ratio, 1.0 / ratio);

    // Restore the same normalized position as the new viewport center.
    QPointF newCenter(
        normCenter.x() * double(newPix.width()),
        normCenter.y() * double(newPix.height()));
    centerOn(newCenter);

    setTransformationAnchor(savedAnchor);
    setUpdatesEnabled(true);
}

void ImageCanvas::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        setDragMode(ScrollHandDrag);
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }
    // CRITICAL: Do NOT pass to QGraphicsView -- it consumes arrow keys,
    // Page Up/Down, Home/End for internal scrolling. We want ALL non-Space
    // keys to propagate up to VitreousWindow::keyPressEvent for navigation.
    event->ignore();
}

void ImageCanvas::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        setDragMode(NoDrag);
        setCursor(Qt::ArrowCursor);
        event->accept();
        return;
    }
    QGraphicsView::keyReleaseEvent(event);
}

void ImageCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        m_middleDragging = true;
        m_lastMiddlePos = event->pos();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton
        && dragMode() != QGraphicsView::ScrollHandDrag
        && !(event->modifiers() & Qt::AltModifier)) {
        m_textDragging = true;
        m_textDragActive = false;
        m_textDragStart = mapToScene(event->pos());
        m_textDragStartView = event->pos();
    }
    QGraphicsView::mousePressEvent(event);
}

void ImageCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (m_middleDragging) {
        QPoint delta = event->pos() - m_lastMiddlePos;
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        m_lastMiddlePos = event->pos();
        event->accept();
        return;
    }
    // Text selection drag: once threshold exceeded, show rubber band
    if (m_textDragging) {
        QPoint delta = event->pos() - m_textDragStartView;
        if (!m_textDragActive && delta.manhattanLength() >= 5) {
            m_textDragActive = true;
            setCursor(Qt::IBeamCursor);
        }
        if (m_textDragActive) {
            // Lightweight rubber band during drag
            QPointF end = mapToScene(event->pos());
            QRectF r = QRectF(m_textDragStart, end).normalized();
            if (!m_rubberBand) {
                QPen pen(QColor(68, 119, 230, 120), 0);
                pen.setCosmetic(true);
                pen.setStyle(Qt::DashLine);
                m_rubberBand = m_scene->addRect(r, pen, QBrush(QColor(68, 119, 230, 25)));
                m_rubberBand->setZValue(998);
            } else {
                m_rubberBand->setRect(r);
            }
            event->accept();
            return;
        }
    }
    // Color picker: Alt + hover
    if (event->modifiers() & Qt::AltModifier) {
        updateColorChip(mapToScene(event->pos()));
    } else if (m_colorChip && m_colorChip->isVisible()) {
        m_colorChip->hide();
    }
    QGraphicsView::mouseMoveEvent(event);
}

void ImageCanvas::leaveEvent(QEvent* event) {
    if (m_colorChip) m_colorChip->hide();
    QGraphicsView::leaveEvent(event);
}

void ImageCanvas::drawForeground(QPainter* painter, const QRectF& sceneRect) {
    // Pixel grid: when the view transform is zoomed past 4x, draw 1px
    // grid lines at every integer pixel boundary within the visible
    // region. Matches Photoshop/Affinity behaviour at extreme zoom.
    const double scale = transform().m11();
    if (scale < 4.0) return;
    if (!m_pixmapItem) return;
    const QPixmap& pix = m_pixmapItem->pixmap();
    if (pix.isNull()) return;

    // Fade grid in smoothly: faint at 4x, near-full at 12x+
    const double t = qBound(0.0, (scale - 4.0) / 8.0, 1.0);
    int alpha = int(40 + 90 * t);   // 40..130

    QPen gridPen(QColor(255, 255, 255, alpha));
    gridPen.setCosmetic(true);      // always 1 device pixel regardless of scale
    gridPen.setWidth(0);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(gridPen);

    // Clip to the pixmap bounds so we don't draw off the image
    const QRectF pixRect = m_pixmapItem->boundingRect();
    QRectF vis = sceneRect.intersected(pixRect);
    if (vis.isEmpty()) { painter->restore(); return; }

    int x0 = int(std::floor(vis.left()));
    int x1 = int(std::ceil(vis.right()));
    int y0 = int(std::floor(vis.top()));
    int y1 = int(std::ceil(vis.bottom()));

    // Hard safety: at extreme zoom where the visible region is small this
    // is cheap; at low zoom the scale<4 early-out already protected us.
    for (int x = x0; x <= x1; ++x)
        painter->drawLine(QPointF(x, vis.top()), QPointF(x, vis.bottom()));
    for (int y = y0; y <= y1; ++y)
        painter->drawLine(QPointF(vis.left(), y), QPointF(vis.right(), y));

    painter->restore();
}

void ImageCanvas::updateColorChip(const QPointF& scenePt) {
    if (!m_pixmapItem || !m_colorChip) return;
    const QPixmap& pix = m_pixmapItem->pixmap();
    if (pix.isNull()) { m_colorChip->hide(); return; }

    // Sample the backing image. toImage() is cheap -- Qt caches it.
    QImage img = pix.toImage();
    const int ix = int(scenePt.x());
    const int iy = int(scenePt.y());
    if (ix < 0 || iy < 0 || ix >= img.width() || iy >= img.height()) {
        m_colorChip->hide();
        return;
    }
    QColor c = img.pixelColor(ix, iy);

    // Color swatch + RGB/hex text
    QString html = QString(
        "<table cellspacing='0' cellpadding='0'>"
        "<tr>"
        "<td style='background: rgb(%1,%2,%3); width: 18px; "
        "border: 1px solid rgba(255,255,255,40);'>"
        "&nbsp;&nbsp;&nbsp;</td>"
        "<td style='padding: 0 0 0 10px; color: #D1C4D1;'>"
        "#%4%5%6<br/>"
        "<span style='color: #787178;'>RGB %1, %2, %3</span><br/>"
        "<span style='color: #787178;'>PX  %7, %8</span>"
        "</td></tr></table>")
        .arg(c.red()).arg(c.green()).arg(c.blue())
        .arg(c.red(),   2, 16, QChar('0'))
        .arg(c.green(), 2, 16, QChar('0'))
        .arg(c.blue(),  2, 16, QChar('0'))
        .arg(ix).arg(iy);
    m_colorChip->setText(html);
    m_colorChip->adjustSize();

    // Position chip 16px offset from cursor (in viewport coords), nudging
    // it onto the opposite side if it would overflow.
    QPoint viewPt = mapFromScene(scenePt);
    int cx = viewPt.x() + 16;
    int cy = viewPt.y() + 16;
    if (cx + m_colorChip->width() > viewport()->width())
        cx = viewPt.x() - m_colorChip->width() - 16;
    if (cy + m_colorChip->height() > viewport()->height())
        cy = viewPt.y() - m_colorChip->height() - 16;
    m_colorChip->move(qMax(4, cx), qMax(4, cy));
    m_colorChip->raise();
    m_colorChip->show();
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        m_middleDragging = false;
        setCursor(Qt::ArrowCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_textDragging) {
        m_textDragging = false;
        // Remove rubber band
        if (m_rubberBand) {
            if (m_rubberBand->scene())
                m_scene->removeItem(m_rubberBand);
            delete m_rubberBand;
            m_rubberBand = nullptr;
        }
        if (m_textDragActive) {
            // Drag exceeded threshold → text selection
            m_textDragActive = false;
            setCursor(Qt::ArrowCursor);
            emit textSelectionDrag(m_textDragStart, mapToScene(event->pos()));
            m_dblClickTimer.invalidate();   // drag kills double-click
        } else {
            // Short click. Check for manual double-click (Qt's built-in
            // detection gets swallowed inside QGraphicsView's viewport
            // event pipeline, so we roll our own).
            QPointF scenePt = m_textDragStart;
            if (m_dblClickTimer.isValid()
                && m_dblClickTimer.elapsed() < 400
                && (event->pos() - m_dblClickPos).manhattanLength() < 10) {
                // Double-click! Route through a single signal so we never
                // double-dispatch (see mouseDoubleClickEvent for the twin path).
                m_dblClickTimer.invalidate();
                emit textSelectionWord(scenePt);
            } else {
                // Single click → link hit-test / clear selection
                m_dblClickTimer.start();
                m_dblClickPos = event->pos();
                emit sceneLeftClicked(scenePt);
            }
        }
    }
    QGraphicsView::mouseReleaseEvent(event);
}

void ImageCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_textDragging = false;
        m_textDragActive = false;
        m_dblClickTimer.invalidate();
        // Single-signal dispatch -- doubleClicked() is retired (was duplicate
        // of the textSelectionWord path); emitting only one signal prevents
        // the receiver from running toggleExpanded twice per gesture.
        emit textSelectionWord(mapToScene(event->pos()));
        event->accept();
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

// ═══════════════════════════════════════════════════════════════════════
// TEXT SELECTION OVERLAY
// ═══════════════════════════════════════════════════════════════════════

void ImageCanvas::showSelectionQuads(const QVector<QPolygonF>& quadsScene)
{
    clearSelection();
    if (!m_scene) return;
    QColor fill(68, 119, 230, 60);
    QPen pen(QColor(68, 119, 230, 140), 0);
    pen.setCosmetic(true);
    for (const QPolygonF& quad : quadsScene) {
        auto* item = m_scene->addPolygon(quad, pen, QBrush(fill));
        item->setZValue(999);
        m_selectionItems.append(item);
    }
}

void ImageCanvas::clearSelection()
{
    // Invariant: every code path that calls scene->clear()
    // (rebuildContinuousScene, exitContinuousMode) routes through
    // VitreousWindow::clearTextSelection -> this method FIRST, so
    // items are still alive when we get here.
    //
    // The previous "if (item->scene()) ..." defense was worse than
    // useless: dereferencing a dangling QGraphicsItem* (which is
    // exactly what we'd be doing if scene->clear had already deleted
    // the item) is undefined behavior. A latent UAF that "didn't
    // crash in testing" because the invariant happened to hold.
    // If a future caller violates the invariant, fail loudly at the
    // delete site instead of pretending to be defensive.
    for (auto* item : m_selectionItems) {
        m_scene->removeItem(item);
        delete item;
    }
    m_selectionItems.clear();
    if (m_rubberBand) {
        m_scene->removeItem(m_rubberBand);
        delete m_rubberBand;
        m_rubberBand = nullptr;
    }
}

bool ImageCanvas::hasSelection() const
{
    return !m_selectionItems.isEmpty();
}
