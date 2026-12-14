/*
 * PDF RENDERER (BRIDGE) -- Implementation
 * Extracts and verifies embedded pdf_bridge.dll, then loads it with a
 * restricted dependency search.
 *
 * Threading: every public method acquires m_mutex before touching the
 * bridge handle. fz_context inside the DLL is not thread-safe when
 * shared, and the DLL has no internal mutex, so the wrapper serializes
 * concurrent access from VitreousWindow's UI thread (search, outline,
 * selectText, links, arrow-key renderPage) and its render workers
 * (reraster, continuous-mode, prerender-neighbor). Mirrors the QMutex
 * pattern in pdf_renderer.cpp.
 */

#include "pdf_renderer_bridge.h"
#include "embedded_bridge_loader.h"

#include <QDebug>
#include <QMutexLocker>
#include <windows.h>

#define IDR_PDF_BRIDGE 201

PdfRenderer::PdfRenderer() = default;

PdfRenderer::~PdfRenderer() {
    close();
    QMutexLocker lock(&m_mutex);
    resetDll();
}

void PdfRenderer::resetDll()
{
    if (m_handle && m_pfnClose) m_pfnClose(m_handle);
    m_handle = nullptr;

    m_pfnOpen = nullptr;
    m_pfnClose = nullptr;
    m_pfnPageCount = nullptr;
    m_pfnRender = nullptr;
    m_pfnFreePixels = nullptr;
    m_pfnPageSize = nullptr;
    m_pfnRenderClip = nullptr;
    m_pfnSearch = nullptr;
    m_pfnLinks = nullptr;
    m_pfnOutline = nullptr;
    m_pfnSelectText = nullptr;
    m_pfnPageText = nullptr;
    m_dllLoaded = false;
    if (m_dll) FreeLibrary(static_cast<HMODULE>(m_dll));
    m_dll = nullptr;
    m_dllPath.clear();
}

bool PdfRenderer::ensureDll() {
    // Caller (load) holds m_mutex.
    if (m_dllLoaded && m_dll && m_pfnOpen && m_pfnClose &&
        m_pfnPageCount && m_pfnRender && m_pfnFreePixels) {
        return true;
    }
    resetDll();

    const VitreousBridge::ExtractedBundle bundle =
        VitreousBridge::extractBundle({{IDR_PDF_BRIDGE, "pdf_bridge.dll"}});
    if (!bundle) {
        qWarning().noquote() << "Vitreous PDF bridge extraction failed:"
                             << bundle.error;
        return false;
    }
    m_dllPath = bundle.path("pdf_bridge.dll");

    QString loadError;
    m_dll = VitreousBridge::loadLibrarySecure(m_dllPath, &loadError);
    if (!m_dll) {
        qWarning().noquote() << "Vitreous PDF bridge load failed:" << loadError;
        resetDll();
        return false;
    }

    // Resolve functions (V1)
    m_pfnOpen = (void*(*)(const char*))GetProcAddress((HMODULE)m_dll, "pdf_open");
    m_pfnClose = (void(*)(void*))GetProcAddress((HMODULE)m_dll, "pdf_close");
    m_pfnPageCount = (int(*)(void*))GetProcAddress((HMODULE)m_dll, "pdf_page_count");
    m_pfnRender = (unsigned char*(*)(void*,int,float,int*,int*))GetProcAddress((HMODULE)m_dll, "pdf_render_page");
    m_pfnFreePixels = (void(*)(unsigned char*))GetProcAddress((HMODULE)m_dll, "pdf_free_pixels");

    // Resolve V2 -- optional. If the DLL is older, these stay nullptr
    // and the corresponding methods degrade to empty results.
    m_pfnPageSize = (int(*)(void*,int,float*,float*))
        GetProcAddress((HMODULE)m_dll, "pdf_page_size");
    m_pfnRenderClip = (unsigned char*(*)(void*,int,float,float,float,float,float,int*,int*))
        GetProcAddress((HMODULE)m_dll, "pdf_render_clip");
    m_pfnSearch = (int(*)(void*,const char*,int,void*,SearchCb))
        GetProcAddress((HMODULE)m_dll, "pdf_search");
    m_pfnLinks = (int(*)(void*,int,void*,LinkCb))
        GetProcAddress((HMODULE)m_dll, "pdf_page_links");
    m_pfnOutline = (int(*)(void*,void*,OutlineCb))
        GetProcAddress((HMODULE)m_dll, "pdf_outline");

    // Resolve V3 -- text selection (optional, graceful degradation)
    m_pfnSelectText = (int(*)(void*,int,float,float,float,float,int,float*,int,char*,int))
        GetProcAddress((HMODULE)m_dll, "pdf_select_text");
    m_pfnPageText = (int(*)(void*,int,char*,int))
        GetProcAddress((HMODULE)m_dll, "pdf_page_text");

    m_dllLoaded = (m_pfnOpen && m_pfnClose && m_pfnPageCount && m_pfnRender && m_pfnFreePixels);
    if (!m_dllLoaded) {
        qWarning("Vitreous PDF bridge is missing required V1 exports");
        resetDll();
    }
    return m_dllLoaded;
}

bool PdfRenderer::load(const QString& path) {
    // close() takes the lock briefly, then we re-acquire it for the
    // load itself. Matches pdf_renderer.cpp's pattern. load() is only
    // ever called from the UI thread (VitreousWindow::loadCurrent),
    // after drainRenderWorkers has cleared any in-flight worker.
    close();
    QMutexLocker lock(&m_mutex);
    if (!ensureDll()) return false;
    m_handle = m_pfnOpen(path.toUtf8().constData());
    return m_handle != nullptr;
}

void PdfRenderer::close() {
    QMutexLocker lock(&m_mutex);
    if (m_handle && m_pfnClose) m_pfnClose(m_handle);
    m_handle = nullptr;
}

bool PdfRenderer::isOpen() const {
    // Intentionally unlocked -- reading a pointer is atomic enough for
    // the "is this PDF loaded" query, and locking here would deadlock
    // when called from inside another locked method. Mirrors the same
    // choice in pdf_renderer.cpp.
    return m_handle != nullptr;
}

int PdfRenderer::pageCount() const {
    // Read-only after load(). Unlocked for the same reasons as isOpen().
    if (!m_handle || !m_pfnPageCount) return 0;
    return m_pfnPageCount(m_handle);
}

QImage PdfRenderer::renderPage(int pageNum, float zoom) {
    QMutexLocker lock(&m_mutex);
    if (!m_handle || !m_pfnRender) return {};
    int w = 0, h = 0;
    unsigned char *pixels = m_pfnRender(m_handle, pageNum, zoom, &w, &h);
    if (!pixels) return {};

    QImage img(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; y++)
        memcpy(img.scanLine(y), pixels + y * w * 3, w * 3);

    m_pfnFreePixels(pixels);
    // Detach so the QImage owns its own buffer independent of any DLL state.
    return img.copy();
}

// ═══════════════════════════════════════════════════════════════════
// V2 -- daily-driver bridge methods
// ═══════════════════════════════════════════════════════════════════

QSizeF PdfRenderer::pageSize(int pageNum)
{
    QMutexLocker lock(&m_mutex);
    if (!m_handle || !m_pfnPageSize) return {};
    float w = 0, h = 0;
    if (!m_pfnPageSize(m_handle, pageNum, &w, &h)) return {};
    return QSizeF(w, h);
}

QImage PdfRenderer::renderPageClip(int pageNum, float zoom, const QRectF& clipNative)
{
    QMutexLocker lock(&m_mutex);
    if (!m_handle || !m_pfnRenderClip) return {};
    int w = 0, h = 0;
    unsigned char* pixels = m_pfnRenderClip(
        m_handle, pageNum, zoom,
        float(clipNative.left()),  float(clipNative.top()),
        float(clipNative.width()), float(clipNative.height()),
        &w, &h);
    if (!pixels) return {};
    QImage img(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; y++)
        memcpy(img.scanLine(y), pixels + y * w * 3, w * 3);
    m_pfnFreePixels(pixels);
    return img.copy();
}

// Trampolines -- the DLL calls these; they forward into a caller-
// supplied Qt container via the `userdata` pointer.

extern "C" {
static void searchTrampoline(void* userdata, int page, float x, float y, float w, float h)
{
    auto *out = static_cast<QVector<PdfSearchHit>*>(userdata);
    PdfSearchHit hit;
    hit.page = page;
    hit.rect = QRectF(x, y, w, h);
    out->append(hit);
}

static void linkTrampoline(void* userdata, float x, float y, float w, float h,
                           const char* uri, int target_page)
{
    auto *out = static_cast<QList<PdfLink>*>(userdata);
    PdfLink lk;
    lk.rect = QRectF(x, y, w, h);
    if (uri) lk.uri = QString::fromUtf8(uri);
    lk.page = target_page;
    out->append(lk);
}

// Outline is flat-serialized (depth, page, title) in depth-first order;
// we rebuild a tree on the C++ side by tracking a stack of parent
// pointers indexed by depth.
struct OutlineAccum {
    QList<PdfOutlineEntry>* root;
    QVector<QList<PdfOutlineEntry>*> stack;   // parents per depth
};
static void outlineTrampoline(void* userdata, int depth, int page, const char* title)
{
    auto *acc = static_cast<OutlineAccum*>(userdata);
    PdfOutlineEntry e;
    e.title = title ? QString::fromUtf8(title) : QString();
    e.page = page;
    // Ensure the stack has a slot for this depth
    while (acc->stack.size() <= depth) acc->stack.append(acc->root);
    QList<PdfOutlineEntry>* parent = acc->stack[depth];
    parent->append(e);
    if (acc->stack.size() <= depth + 1) acc->stack.append(nullptr);
    acc->stack[depth + 1] = &parent->last().children;
}
}  // extern "C"

QVector<PdfSearchHit> PdfRenderer::search(const QString& needle, int maxHits)
{
    QMutexLocker lock(&m_mutex);
    QVector<PdfSearchHit> out;
    if (!m_handle || !m_pfnSearch || needle.isEmpty()) return out;
    const QByteArray utf8 = needle.toUtf8();
    m_pfnSearch(m_handle, utf8.constData(), maxHits, &out, &searchTrampoline);
    return out;
}

QList<PdfLink> PdfRenderer::links(int pageNum)
{
    QMutexLocker lock(&m_mutex);
    QList<PdfLink> out;
    if (!m_handle || !m_pfnLinks) return out;
    m_pfnLinks(m_handle, pageNum, &out, &linkTrampoline);
    return out;
}

QList<PdfOutlineEntry> PdfRenderer::outline()
{
    QMutexLocker lock(&m_mutex);
    QList<PdfOutlineEntry> out;
    if (!m_handle || !m_pfnOutline) return out;
    OutlineAccum acc;
    acc.root = &out;
    acc.stack.append(&out);
    m_pfnOutline(m_handle, &acc, &outlineTrampoline);
    return out;
}

// ═══════════════════════════════════════════════════════════════════════
// V3: Text selection + extraction
// ═══════════════════════════════════════════════════════════════════════

PdfTextSelection PdfRenderer::selectText(int page, const QPointF& a, const QPointF& b, int snap)
{
    QMutexLocker lock(&m_mutex);
    PdfTextSelection sel;
    if (!m_handle || !m_pfnSelectText) return sel;

    constexpr int MAX_QUADS = 1024;
    constexpr int TEXT_BUF  = 65536;
    QVector<float> qbuf(MAX_QUADS * 8);
    QByteArray tbuf(TEXT_BUF, '\0');

    int nq = m_pfnSelectText(m_handle, page,
                             float(a.x()), float(a.y()),
                             float(b.x()), float(b.y()),
                             snap, qbuf.data(), MAX_QUADS,
                             tbuf.data(), TEXT_BUF);

    sel.quads.reserve(nq);
    for (int i = 0; i < nq; ++i) {
        const float* q = qbuf.constData() + i * 8;
        // UL, UR, LR, LL — closed polygon for rendering
        QPolygonF poly;
        poly << QPointF(q[0], q[1])   // UL
             << QPointF(q[2], q[3])   // UR
             << QPointF(q[6], q[7])   // LR  (ll in MuPDF = lr visually)
             << QPointF(q[4], q[5]);  // LL  (lr in MuPDF = ll visually)
        sel.quads.append(poly);
    }
    sel.text = QString::fromUtf8(tbuf.constData());
    return sel;
}

QString PdfRenderer::pageText(int page)
{
    QMutexLocker lock(&m_mutex);
    if (!m_handle || !m_pfnPageText) return {};
    constexpr int BUF_SIZE = 262144;  // 256 KB
    QByteArray buf(BUF_SIZE, '\0');
    int n = m_pfnPageText(m_handle, page, buf.data(), BUF_SIZE);
    if (n <= 0) return {};
    return QString::fromUtf8(buf.constData(), n);
}
