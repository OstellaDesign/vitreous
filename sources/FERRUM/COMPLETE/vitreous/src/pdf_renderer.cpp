/*
 * PDF RENDERER -- Implementation using MuPDF C API
 * fz_context -> fz_document -> fz_page -> fz_pixmap -> QImage
 *
 * NOTE: fz_context is NOT thread-safe when shared. We guard every fz
 * call with a QMutex so the Vitreous background reraster worker can
 * call renderPage concurrently with UI-thread page navigation without
 * corrupting MuPDF state.
 */

#include "pdf_renderer.h"

#include <QMutex>
#include <QMutexLocker>

extern "C" {
#include <mupdf/fitz.h>
}

struct PdfRenderer::Impl {
    fz_context *ctx = nullptr;
    fz_document *doc = nullptr;
    int pages = 0;
    QMutex mutex;   // serializes all fz_* calls on this renderer
};

PdfRenderer::PdfRenderer() {
    m_impl = new Impl;
    m_impl->ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (m_impl->ctx) {
        fz_register_document_handlers(m_impl->ctx);
    }
}

PdfRenderer::~PdfRenderer() {
    close();
    if (m_impl->ctx) fz_drop_context(m_impl->ctx);
    delete m_impl;
}

bool PdfRenderer::load(const QString& path) {
    close();
    QMutexLocker lock(&m_impl->mutex);
    if (!m_impl->ctx) return false;

    fz_try(m_impl->ctx) {
        m_impl->doc = fz_open_document(m_impl->ctx, path.toUtf8().constData());
        m_impl->pages = fz_count_pages(m_impl->ctx, m_impl->doc);
    }
    fz_catch(m_impl->ctx) {
        m_impl->doc = nullptr;
        m_impl->pages = 0;
        return false;
    }

    return m_impl->pages > 0;
}

void PdfRenderer::close() {
    QMutexLocker lock(&m_impl->mutex);
    if (m_impl->doc) {
        fz_drop_document(m_impl->ctx, m_impl->doc);
        m_impl->doc = nullptr;
        m_impl->pages = 0;
    }
}

bool PdfRenderer::isOpen() const {
    // Intentionally unlocked -- reading a pointer is atomic enough for
    // the "is this PDF loaded" query, and locking here would deadlock
    // when called from inside another locked method.
    return m_impl->doc != nullptr;
}

int PdfRenderer::pageCount() const {
    return m_impl->pages;
}

QImage PdfRenderer::renderPage(int pageNum, float zoom) {
    QMutexLocker lock(&m_impl->mutex);
    if (!m_impl->doc || pageNum < 0 || pageNum >= m_impl->pages)
        return {};

    QImage result;

    // fz resources declared outside fz_try so fz_always can always release
    // them. The old in-try decl pattern leaked `page` if fz_new_pixmap
    // threw -- by page 9 or so the 256MB fz_store would fill and crash.
    fz_page   *page = nullptr;
    fz_pixmap *pix  = nullptr;

    fz_try(m_impl->ctx) {
        page = fz_load_page(m_impl->ctx, m_impl->doc, pageNum);
        fz_matrix mat = fz_scale(zoom, zoom);
        pix = fz_new_pixmap_from_page(m_impl->ctx, page, mat,
                                       fz_device_rgb(m_impl->ctx), 0);

        int w = fz_pixmap_width(m_impl->ctx, pix);
        int h = fz_pixmap_height(m_impl->ctx, pix);
        unsigned char *samples = fz_pixmap_samples(m_impl->ctx, pix);

        // MuPDF RGB pixels -> QImage RGB888
        result = QImage(w, h, QImage::Format_RGB888);
        for (int y = 0; y < h; y++) {
            unsigned char *src = samples + y * fz_pixmap_stride(m_impl->ctx, pix);
            memcpy(result.scanLine(y), src, w * 3);
        }
        // Detach so the QImage owns its own buffer (we're about to free
        // the fz_pixmap which holds the source data).
        result = result.copy();
    }
    fz_always(m_impl->ctx) {
        if (pix)  fz_drop_pixmap(m_impl->ctx, pix);
        if (page) fz_drop_page(m_impl->ctx, page);
    }
    fz_catch(m_impl->ctx) {
        return {};
    }

    // Keep the document store from growing unboundedly across many renders.
    // fz_shrink_store(ctx, 50) keeps 50% of the current contents -- enough
    // to keep recently-used fonts/images hot without letting the store fill
    // the 256MB ceiling during long scrolls.
    fz_shrink_store(m_impl->ctx, 50);

    return result;
}

// ══════════════════════════════════════════════════════════════════════
// NEW: page size, clip render, search, links, outline
// ══════════════════════════════════════════════════════════════════════

QSizeF PdfRenderer::pageSize(int pageNum)
{
    QMutexLocker lock(&m_impl->mutex);
    if (!m_impl->doc || pageNum < 0 || pageNum >= m_impl->pages)
        return {};

    QSizeF result;
    fz_page* page = nullptr;

    fz_try(m_impl->ctx) {
        page = fz_load_page(m_impl->ctx, m_impl->doc, pageNum);
        fz_rect bbox = fz_bound_page(m_impl->ctx, page);
        result = QSizeF(bbox.x1 - bbox.x0, bbox.y1 - bbox.y0);
    }
    fz_always(m_impl->ctx) {
        if (page) fz_drop_page(m_impl->ctx, page);
    }
    fz_catch(m_impl->ctx) {
        return {};
    }
    return result;
}

QImage PdfRenderer::renderPageClip(int pageNum, float zoom, const QRectF& clipNative)
{
    QMutexLocker lock(&m_impl->mutex);
    if (!m_impl->doc || pageNum < 0 || pageNum >= m_impl->pages)
        return {};
    if (clipNative.isEmpty())
        return {};

    QImage result;
    fz_page*   page = nullptr;
    fz_pixmap* pix  = nullptr;
    fz_device* dev  = nullptr;

    fz_try(m_impl->ctx) {
        page = fz_load_page(m_impl->ctx, m_impl->doc, pageNum);
        fz_matrix mat = fz_scale(zoom, zoom);

        // Build a scaled bbox from the native clip rect
        fz_rect cr;
        cr.x0 = float(clipNative.left()   * zoom);
        cr.y0 = float(clipNative.top()    * zoom);
        cr.x1 = float(clipNative.right()  * zoom);
        cr.y1 = float(clipNative.bottom() * zoom);

        // Render into a pre-sized pixmap that matches the clip rect
        fz_irect ir = fz_round_rect(cr);
        pix = fz_new_pixmap_with_bbox(
            m_impl->ctx, fz_device_rgb(m_impl->ctx), ir, nullptr, 0);
        fz_clear_pixmap_with_value(m_impl->ctx, pix, 255);

        dev = fz_new_draw_device(m_impl->ctx, fz_identity, pix);
        fz_run_page(m_impl->ctx, page, dev, mat, nullptr);
        fz_close_device(m_impl->ctx, dev);

        int w = fz_pixmap_width(m_impl->ctx, pix);
        int h = fz_pixmap_height(m_impl->ctx, pix);
        unsigned char* samples = fz_pixmap_samples(m_impl->ctx, pix);
        result = QImage(w, h, QImage::Format_RGB888);
        for (int y = 0; y < h; y++) {
            unsigned char* src = samples + y * fz_pixmap_stride(m_impl->ctx, pix);
            memcpy(result.scanLine(y), src, w * 3);
        }
        result = result.copy();
    }
    fz_always(m_impl->ctx) {
        if (dev)  fz_drop_device(m_impl->ctx, dev);
        if (pix)  fz_drop_pixmap(m_impl->ctx, pix);
        if (page) fz_drop_page(m_impl->ctx, page);
    }
    fz_catch(m_impl->ctx) {
        return {};
    }

    // Keep the store bounded across long sessions, matching renderPage.
    fz_shrink_store(m_impl->ctx, 50);

    return result;
}

QVector<PdfSearchHit> PdfRenderer::search(const QString& needle, int maxHits)
{
    QMutexLocker lock(&m_impl->mutex);
    QVector<PdfSearchHit> hits;
    if (!m_impl->doc || needle.isEmpty()) return hits;

    const QByteArray needleUtf8 = needle.toUtf8();

    // Per-page fz_try: a malformed page surfaces as a skip, not as a
    // full search abort with the offending page leaked.
    for (int pn = 0; pn < m_impl->pages && hits.size() < maxHits; ++pn) {
        fz_page* page = nullptr;
        fz_try(m_impl->ctx) {
            page = fz_load_page(m_impl->ctx, m_impl->doc, pn);

            // fz_search_page writes up to N quads into a caller-supplied array.
            // 64 hits per page is a generous cap for most documents.
            constexpr int MAX_PER_PAGE = 64;
            fz_quad quads[MAX_PER_PAGE];
            int marks[MAX_PER_PAGE] = {0};
            int n = fz_search_page(m_impl->ctx, page,
                                    needleUtf8.constData(),
                                    marks, quads, MAX_PER_PAGE);
            for (int i = 0; i < n && hits.size() < maxHits; ++i) {
                const fz_quad& q = quads[i];
                // Tight rect around the quad (handles slanted text OK)
                float x0 = qMin(qMin(q.ul.x, q.ur.x), qMin(q.ll.x, q.lr.x));
                float y0 = qMin(qMin(q.ul.y, q.ur.y), qMin(q.ll.y, q.lr.y));
                float x1 = qMax(qMax(q.ul.x, q.ur.x), qMax(q.ll.x, q.lr.x));
                float y1 = qMax(qMax(q.ul.y, q.ur.y), qMax(q.ll.y, q.lr.y));
                PdfSearchHit hit;
                hit.page = pn;
                hit.rect = QRectF(x0, y0, x1 - x0, y1 - y0);
                hits.append(hit);
            }
        }
        fz_always(m_impl->ctx) {
            if (page) fz_drop_page(m_impl->ctx, page);
        }
        fz_catch(m_impl->ctx) {
            // Skip this page; loop continues with the next.
        }
    }
    return hits;
}

QList<PdfLink> PdfRenderer::links(int pageNum)
{
    QMutexLocker lock(&m_impl->mutex);
    QList<PdfLink> out;
    if (!m_impl->doc || pageNum < 0 || pageNum >= m_impl->pages) return out;

    fz_page* page = nullptr;
    fz_link* head = nullptr;

    fz_try(m_impl->ctx) {
        page = fz_load_page(m_impl->ctx, m_impl->doc, pageNum);
        head = fz_load_links(m_impl->ctx, page);
        for (fz_link* l = head; l; l = l->next) {
            PdfLink lk;
            lk.rect = QRectF(l->rect.x0, l->rect.y0,
                             l->rect.x1 - l->rect.x0,
                             l->rect.y1 - l->rect.y0);
            if (l->uri) {
                QString uri = QString::fromUtf8(l->uri);
                // Internal links look like "#page=<N>" or similar;
                // external are http(s)://...
                if (uri.startsWith('#')) {
                    fz_location loc = fz_resolve_link(
                        m_impl->ctx, m_impl->doc, l->uri, nullptr, nullptr);
                    lk.page = loc.page;
                } else {
                    lk.uri = uri;
                }
            }
            out.append(lk);
        }
    }
    fz_always(m_impl->ctx) {
        if (head) fz_drop_link(m_impl->ctx, head);
        if (page) fz_drop_page(m_impl->ctx, page);
    }
    fz_catch(m_impl->ctx) {
        return out;
    }
    return out;
}

static void walkOutline(fz_context* ctx, fz_document* doc, fz_outline* o,
                        QList<PdfOutlineEntry>& into)
{
    while (o) {
        PdfOutlineEntry e;
        e.title = o->title ? QString::fromUtf8(o->title) : QString();
        if (o->uri) {
            fz_location loc = fz_resolve_link(ctx, doc, o->uri, nullptr, nullptr);
            e.page = loc.page;
        }
        if (o->down) walkOutline(ctx, doc, o->down, e.children);
        into.append(e);
        o = o->next;
    }
}

QList<PdfOutlineEntry> PdfRenderer::outline()
{
    QMutexLocker lock(&m_impl->mutex);
    QList<PdfOutlineEntry> out;
    if (!m_impl->doc) return out;

    fz_outline* o = nullptr;

    fz_try(m_impl->ctx) {
        o = fz_load_outline(m_impl->ctx, m_impl->doc);
        if (o) walkOutline(m_impl->ctx, m_impl->doc, o, out);
    }
    fz_always(m_impl->ctx) {
        if (o) fz_drop_outline(m_impl->ctx, o);
    }
    fz_catch(m_impl->ctx) {
        return out;
    }
    return out;
}
