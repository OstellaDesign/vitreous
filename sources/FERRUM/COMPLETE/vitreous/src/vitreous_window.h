/*
 * VITREOUS WINDOW -- Main application window
 * Carbon copy of vitreous.py VitreousWindow
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef VITREOUS_WINDOW_H
#define VITREOUS_WINDOW_H

#include <QCache>
#include <atomic>
#include <memory>
#include <QMainWindow>
#include <QLabel>
#include <QVBoxLayout>
#include <QTimer>
#include <QStackedWidget>
#include "armistice/armistice_chrome.h"
#include "image_canvas.h"
#include "gif_player.h"
#include "filmstrip.h"
#include "compare_view.h"
#include "model_canvas.h"
#include "ratings.h"
#include "help_panel.h"
#include "playlist.h"
#include <armistice/armistice_toast.h>
#include "gs_renderer_bridge.h"
#include "raw_renderer_bridge.h"
#include "avif_renderer_bridge.h"
#include "heif_renderer_bridge.h"
#include "djvu_renderer_bridge.h"
#include "jxl_renderer_bridge.h"
#ifdef VITREOUS_NO_PDF
// Static build: PDF via embedded DLL bridge (MuPDF isolated from Qt's harfbuzz)
#include "pdf_renderer_bridge.h"
#else
// Dynamic build: MuPDF linked directly
#include "pdf_renderer.h"
#endif
#include "pdf_page_cache.h"
namespace Armistice { class Worker; }
class QPushButton;
struct VitreousAsyncProbe;

class VitreousWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit VitreousWindow(const QString& filepath = {}, QWidget* parent = nullptr,
                            bool embedded = false);
    // Drains in-flight MuPDF workers before children (including their
    // QThreads) are torn down. Without this, a mid-render PDF worker
    // can still hold the fz_context when Qt destroys the parented
    // QThread, tripping QThread's "destroyed while running" assertion.
    ~VitreousWindow() override;
    void openFileDialog();
    QString currentFilePath() const { return m_playlist.current(); }

signals:
    void filesOpenRequested(const QStringList& paths);
    void closeRequested();
    void expandRequested();
    void artifactChanged(const QString& path);

protected:
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void showEvent(QShowEvent* event) override;

#ifdef _WIN32
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif

private slots:
    // Chromium-style PDF re-rasterization: re-render the current page at
    // whatever effective zoom the user has scrolled to, so text stays sharp
    // at any magnification instead of blurring from bitmap scaling.
    void onPrint();              // Ctrl+P — print the current view
    void onCanvasZoomChanged();
    void onPdfRerasterDebounced();

private:
    friend struct VitreousAsyncProbe;
    friend struct VitreousWindowProbe;

    // `snapWindow` forces the window to resize around the image (like the
    // initial cmdline/explorer-double-click open) instead of just refitting
    // the canvas. Set by explicit open actions -- F5, drag-drop -- so the
    // frame tracks the artifact's aspect. Arrow-key playlist nav leaves it
    // false so viewport size stays stable while flipping through a folder.
    void loadCurrent(bool snapWindow = false);
    void requestImage(const QString& path, bool snapWindow, bool prefetch = false);
    void displayImage(const QImage& image, bool animated, bool snapWindow, const QString& diagnostic = {});
    void refreshOverlays();
    void rememberOption(const QString& key, bool value);
    QCache<QString, QImage> m_neighbors{65536}; // KiB
    std::shared_ptr<std::atomic_bool> m_cancelImages;
    QString m_confirmedRatingDir;
    bool m_pendingLoad = false;
    bool m_preferContinuous = false;
    bool m_printing = false;
    QString m_printSource;
    void applyChameleon(const QPixmap& pixmap);
    void commitOrthusFrame(const QPixmap& pixmap, quint64 generation);
    void commitPageNavigationRender(const QImage& image, int page, int bucket,
                                    quint64 generation);
    bool acceptsArtifactGeneration(quint64 generation) const;
    bool releasePdfWorkerSlot(quint64 serial);
    bool releaseContinuousWorkerSlot(quint64 serial);
    bool releasePageNavWorkerSlot(quint64 serial);
    void setArtifactTitle(const QString& fileName, bool loadFailed = false);
    void showLoadFailure(const QString& fileName, const QString& summary,
                         const QString& diagnostic);
    void updateHud();
    void toggleHud();
    void updateLegend();
    void buildBottomBar();
    void styleBottomBar(const QColor& accent);
    void refreshReaderActions();
    void invokeViewerKey(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    QString contextMenuCss() const;
    void showArtifactMenu(const QPoint& globalPosition);
    void showMsg(const QString& text);
    void repositionOverlays();
    void toggleExpanded();
    void recoverViewport();
    void applyRotation();
    void copyToClipboard();
    QPixmap snapshotForOutput();
    void releaseModelCanvas();
    void snapToImage(int pixW, int pixH);
    void enforceMinimumSize();
    void fitView();

    // Quick-wins bundle toggles
    void toggleExifHud();
    void toggleHistogram();
    void buildExifHudContent();     // fill m_exifHud with EXIF metadata
    void buildHistogramPixmap();    // fill m_histogramOverlay with a histogram

    // Re-raster the current PDF page at `targetZoom` (MuPDF fz_scale
    // factor) and swap the result into the canvas, compensating the view
    // transform so visual size stays constant. Updates m_pdfRenderZoom.
    void rerasterPdfAtZoom(double targetZoom);

    // Block until every in-flight MuPDF/DJVU worker has finished, so the
    // caller can safely close/reload the document handle. Pumps the Qt
    // event loop so finished() signals dispatch.
    //
    // deadlineMs > 0  : soft deadline; return false if it elapses (caller
    //                   accepts the risk of a stale finished() landing
    //                   after they proceed). Used by loadCurrent.
    // deadlineMs < 0  : unbounded wait; only returns when the worker
    //                   exits. Used by ~VitreousWindow because the
    //                   destructor cannot safely proceed past in-flight
    //                   workers that capture `this`.
    //
    // Returns true if drained cleanly, false if the soft deadline elapsed.
    bool drainRenderWorkers(int deadlineMs = 2000);

    bool m_embedded = false;
    ArmisticeTitleBar* m_titleBar = nullptr;
    ImageCanvas* m_canvas = nullptr;
    QLabel* m_hud = nullptr;
    bool m_hudVisible = true;
    QLabel* m_legend = nullptr;
    QWidget* m_bottomBar = nullptr;
    QWidget* m_legendBalance = nullptr;
    QWidget* m_readerActions = nullptr;
    QPushButton* m_fitButton = nullptr;
    QPushButton* m_infoButton = nullptr;
    QPushButton* m_compareButton = nullptr;
    QPushButton* m_filmstripButton = nullptr;
    QPushButton* m_findButton = nullptr;
    QPushButton* m_outlineButton = nullptr;
    QWidget* m_centralContainer = nullptr;
    // PDF state (stub in static builds)
    PdfRenderer m_pdf;
    int m_pageNum = 0;
    bool m_isDoc = false;   // PDF or text (page-like nav)
    bool m_isText = false;  // text/code only (L toggle, light mode)

    // PDF re-raster state: the zoom level MuPDF most recently rasterized
    // at (baseline is 2.0f). When the effective zoom on the canvas drifts
    // more than ~30% from this baseline, we re-render the page at the new
    // effective zoom and replace the backing pixmap.
    //
    // The reraster runs on a background thread via Armistice::Worker so
    // the UI doesn't stall mid-zoom. m_pdfRerasterInFlight is true while
    // a worker is running; if the user keeps zooming we queue the next
    // reraster by re-triggering the debounce on finished.
    float   m_pdfRenderZoom = 2.0f;
    QTimer* m_pdfRerasterTimer = nullptr;
    bool    m_pdfRerasterInFlight = false;
    // Staging for async render result. Only touched from the worker
    // thread (write) and the UI thread after finished() (read).
    QImage  m_pdfPendingImage;
    double  m_pdfPendingZoom = 2.0;
    int     m_pdfPendingPage = -1;

    // Performance pass: LRU pixmap cache + cancellation + prerender
    PdfPageCache m_pdfCache;   // 64 MB default
    Armistice::Worker* m_activeReraster = nullptr;
    // Generation counter bumped on every new reraster request. A worker
    // compares its captured generation to m_rerasterGen when it finishes;
    // if they differ, the result is stale and discarded.
    quint64 m_rerasterGen = 0;
    // Ownership serial for the shared reraster/prerender busy slot. Artifact
    // generation rejects stale UI effects; this serial prevents an older
    // completion from clearing a newer worker's in-flight flag.
    quint64 m_pdfWorkerSerial = 0;
    quint64 m_pdfBusySerial = 0;
    QTimer* m_prerenderIdleTimer = nullptr;
    void schedulePrerender();
    void prerenderNeighbor();

    // ── Continuous scroll mode (PDF) ───────────────────────────────
    // Stacks all pages vertically in the scene, lazy-rendering pages
    // as they scroll into view. Toggled with `C`.
    bool m_continuousMode = false;
    QList<class QGraphicsPixmapItem*> m_pageItems;
    QList<QSizeF> m_pageSizes;        // native MuPDF points per page
    QList<bool>   m_pageRendered;     // true once we have a real raster
    float         m_continuousZoom = 2.0f;
    QTimer*       m_continuousVisTimer = nullptr;
    // Reusable gray placeholder cache -- one per unique page size.
    QPixmap m_placeholder;
    // One continuous-mode worker at a time. The bridge wrapper's
    // QMutex (2026-05-10) makes concurrent renderPage calls safe, so
    // this is now a queue-management gate — it prevents redundant
    // workers piling up during rapid scroll/zoom and keeps the render
    // pipeline deterministic for stale-gen cancellation.
    bool m_continuousRenderBusy = false;
    quint64 m_continuousGen = 0;       // generation counter for stale detection
    quint64 m_continuousWorkerSerial = 0;
    quint64 m_continuousBusySerial = 0;

    void enterContinuousMode();
    // `restoreSinglePage` controls whether we re-render the current page
    // into a single-page view after tearing down. Default true matches
    // the C-key toggle behavior; loadCurrent passes false because it's
    // about to load a different file and the re-render would be wasted
    // work against about-to-be-closed m_pdf state.
    void exitContinuousMode(bool restoreSinglePage = true);
    void toggleContinuousMode();
    void rebuildContinuousScene();
    // Rebuild the continuous-scroll scene at a new raster zoom, preserving
    // scroll position. Invalidates any in-flight continuous render.
    void rebuildContinuousAtZoom(double targetZoom);
    void updateVisiblePageRenders();
    QPixmap placeholderFor(const QSize& sz);

    // Quick-wins state
    QLabel* m_exifHud = nullptr;
    QLabel* m_histogramOverlay = nullptr;

    // ── Daily-driver PDF state ─────────────────────────────────────
    // Find-in-page
    QWidget*     m_findBar = nullptr;            // docked at top of body
    class QLineEdit* m_findInput = nullptr;
    QLabel*      m_findStatus = nullptr;
    QVector<PdfSearchHit> m_findHits;
    int          m_findCurrent = -1;
    // Scene items for highlight rects on the currently-displayed page.
    // Regenerated when the page changes or a new search runs.
    QList<class QGraphicsRectItem*> m_findHighlightItems;

    // Clickable hyperlinks for the current page (cached on page-load)
    QList<PdfLink> m_currentPageLinks;

    // ── Text selection state ──────────────────────────────────────
    QVector<QPolygonF> m_selectionQuadsNative;  // quads in native page coords
    QString m_selectionText;
    int m_selectionPage = -1;

    // Outline sidebar (toggle O)
    class QTreeWidget* m_outlineTree = nullptr;
    QWidget*           m_outlinePanel = nullptr;

    // Find-bar / outline handlers + helpers
    void toggleFindBar();
    void runFind();
    void jumpToSearchHit(int index);
    void clearFindHighlights();
    void rebuildFindHighlights();
    void toggleOutline();
    void populateOutlineTree(class QTreeWidgetItem* parent,
                             const QList<PdfOutlineEntry>& entries);
    void onOutlineItemActivated(class QTreeWidgetItem* item, int column);
    void loadPageLinks();                // called after each page render
    bool maybeFollowLinkClick(const QPointF& scenePt);

    // Text selection
    void onTextSelectionDrag(const QPointF& startScene, const QPointF& endScene);
    void onTextSelectionWord(const QPointF& scenePoint);
    void clearTextSelection();
    void rebuildSelectionHighlights();

    Playlist m_playlist;
    OrthusPlayer* m_orthus = nullptr;
    Filmstrip* m_filmstrip = nullptr;
    CompareView* m_compareView = nullptr;
    ModelCanvas* m_modelCanvas = nullptr;
    bool m_is3d = false;
    QStackedWidget* m_viewStack = nullptr;
    bool m_compareMode = false;
    QPixmap m_compareSlotA;
    Ratings m_ratings;
    GsRendererBridge m_gs;
    DjvuRenderer m_djvu;
    bool m_isGif = false;
    int m_rotation = 0;
    bool m_lightMode = false;
    Toast* m_toast = nullptr;
    HelpPanel* m_hotkeyOverlay = nullptr;
    bool m_legendVisible = false;
    bool m_initialFitDone = false;
    // Re-fit guard: the ctor runs loadCurrent (which does fitView) BEFORE
    // QWidget::show() in main.cpp, so fitView measures a pre-show viewport
    // and locks in a tiny scale. First showEvent flips this and re-fits
    // against the real, post-show viewport geometry.
    bool m_firstShowFitDone = false;
    bool m_recoveringViewport = false;  // re-entry guard for processEvents inside recoverViewport
    // Arrow-key PDF page navigation guard. Synchronous renderPage on the
    // UI thread blocks on MuPDF's mutex; held arrow keys auto-repeat and
    // stack, starving the event loop. We throttle to one nav per 90ms and
    // block re-entry while a page render is in flight.
    bool   m_pageNavInFlight  = false;
    quint64 m_pageNavWorkerSerial = 0;
    quint64 m_pageNavBusySerial = 0;
    qint64 m_lastPageNavMs    = 0;
    // Flipped true by ~VitreousWindow before it drains in-flight workers.
    // Checked by async-reraster callbacks so a finished() signal landing
    // during teardown doesn't re-schedule another render against a dying
    // canvas/pdf handle.
    bool   m_closing          = false;
    // Monotonic ownership token for the complete displayed artifact. Every
    // queued frame/render completion captures this value; load/cancel bumps it
    // before any old worker can publish pixels into the replacement state.
    quint64 m_artifactGeneration = 0;
    int m_escCount = 0;
    int m_maxDim = 4096;

    static constexpr int RESIZE_BORDER = 6;
};

#endif
