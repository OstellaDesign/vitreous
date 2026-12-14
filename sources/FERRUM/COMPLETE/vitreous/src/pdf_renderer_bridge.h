/*
 * PDF RENDERER (BRIDGE) -- Loads pdf_bridge.dll from embedded resource.
 * Extracts to a per-user content-addressed cache and hash-verifies before use.
 * The DLL contains MuPDF with its own harfbuzz -- no symbol conflicts.
 * One-file exe: DLL is embedded as a Win32 resource.
 *
 * AUTHOR: Star Seeker
 */

#ifndef PDF_RENDERER_BRIDGE_H
#define PDF_RENDERER_BRIDGE_H

#include <QImage>
#include <QString>
#include <QVector>
#include <QRectF>
#include <QSizeF>
#include <QList>
#include <QPolygonF>
#include <QMutex>

// ── PDF reading primitives ───────────────────────────────────────────
struct PdfSearchHit {
    int    page = 0;
    QRectF rect;   // MuPDF native points
};

struct PdfLink {
    QRectF  rect;
    QString uri;
    int     page = -1;
};

struct PdfOutlineEntry {
    QString title;
    int     page = -1;
    QList<PdfOutlineEntry> children;
};

struct PdfTextSelection {
    QVector<QPolygonF> quads;   // each polygon has 4 vertices (native page coords)
    QString text;               // UTF-8 selected text
};

class PdfRenderer {
public:
    PdfRenderer();
    ~PdfRenderer();
    bool load(const QString& path);
    void close();
    bool isOpen() const;
    int pageCount() const;
    QImage renderPage(int pageNum, float zoom = 2.0f);

    // V2: daily-driver features
    QSizeF pageSize(int pageNum);
    QImage renderPageClip(int pageNum, float zoom, const QRectF& clipNative);
    QVector<PdfSearchHit> search(const QString& needle, int maxHits = 512);
    QList<PdfLink> links(int pageNum);
    QList<PdfOutlineEntry> outline();

    // V3: text selection + extraction
    // Select text between two points (native page coords).
    // snap: 0=chars, 1=words, 2=lines
    PdfTextSelection selectText(int page, const QPointF& a, const QPointF& b, int snap = 0);
    // Full page text (for Ctrl+A).
    QString pageText(int page);

private:
    bool ensureDll();
    // Caller must hold m_mutex (or be in destruction after close()).
    void resetDll();

    // Serializes every call into the bridge DLL. MuPDF's fz_context is
    // not thread-safe when shared, and the bridge has no internal mutex,
    // so VitreousWindow's worker-thread renderPage calls race the UI
    // thread's search/outline/selectText/links/pageSize accesses unless
    // we serialize here. Mirrors pdf_renderer.cpp's QMutex pattern.
    mutable QMutex m_mutex;

    void* m_dll = nullptr;     // HMODULE
    void* m_handle = nullptr;  // PdfHandle from bridge

    // Function pointers (V1)
    void* (*m_pfnOpen)(const char*) = nullptr;
    void  (*m_pfnClose)(void*) = nullptr;
    int   (*m_pfnPageCount)(void*) = nullptr;
    unsigned char* (*m_pfnRender)(void*, int, float, int*, int*) = nullptr;
    void  (*m_pfnFreePixels)(unsigned char*) = nullptr;

    // Function pointers (V2)
    int   (*m_pfnPageSize)(void*, int, float*, float*) = nullptr;
    unsigned char* (*m_pfnRenderClip)(void*, int, float, float, float, float, float, int*, int*) = nullptr;
    // Callback-based: DLL calls the callback once per result.
    using SearchCb  = void (*)(void*, int, float, float, float, float);
    using LinkCb    = void (*)(void*, float, float, float, float, const char*, int);
    using OutlineCb = void (*)(void*, int, int, const char*);
    int   (*m_pfnSearch)(void*, const char*, int, void*, SearchCb) = nullptr;
    int   (*m_pfnLinks)(void*, int, void*, LinkCb) = nullptr;
    int   (*m_pfnOutline)(void*, void*, OutlineCb) = nullptr;

    // Function pointers (V3) -- text selection
    int   (*m_pfnSelectText)(void*, int, float, float, float, float, int,
                             float*, int, char*, int) = nullptr;
    int   (*m_pfnPageText)(void*, int, char*, int) = nullptr;

    bool m_dllLoaded = false;
    QString m_dllPath;
};

#endif
