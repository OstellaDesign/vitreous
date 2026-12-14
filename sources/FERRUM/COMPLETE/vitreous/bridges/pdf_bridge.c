/*
 * PDF_BRIDGE -- Implementation
 * Links MuPDF statically. Exports the V1-V3 surface.
 * Compiled as a DLL with its own harfbuzz -- no symbol conflicts.
 *
 * Resource hygiene: every fz_* resource (page, pixmap, device, outline,
 * stext, buffer, output) is declared OUTSIDE its fz_try block and released
 * in fz_always with a NULL guard. The pre-2026-05-10 in-try declaration
 * pattern leaked the resource if any inner fz_* call threw, filling the
 * 256MB fz_store within ~9 page renders and crashing the host process.
 * pdf_search uses per-page fz_try so one malformed page doesn't poison
 * the remainder of the document.
 *
 * Store hygiene: pdf_render_page / pdf_render_clip call fz_shrink_store
 * to keep recently-used fonts/images hot without letting the store grow
 * unboundedly across long scroll sessions.
 */

#define PDF_BRIDGE_EXPORTS
#include "pdf_bridge.h"
#include <mupdf/fitz.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    fz_context *ctx;
    fz_document *doc;
    int pages;
} PdfState;

PDF_API PdfHandle pdf_open(const char* path) {
    PdfState *s = (PdfState*)calloc(1, sizeof(PdfState));
    if (!s) return NULL;

    s->ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!s->ctx) { free(s); return NULL; }

    fz_register_document_handlers(s->ctx);

    fz_try(s->ctx) {
        s->doc = fz_open_document(s->ctx, path);
        s->pages = fz_count_pages(s->ctx, s->doc);
    }
    fz_catch(s->ctx) {
        fz_drop_context(s->ctx);
        free(s);
        return NULL;
    }

    return (PdfHandle)s;
}

PDF_API void pdf_close(PdfHandle handle) {
    PdfState *s = (PdfState*)handle;
    if (!s) return;
    if (s->doc) fz_drop_document(s->ctx, s->doc);
    if (s->ctx) fz_drop_context(s->ctx);
    free(s);
}

PDF_API int pdf_page_count(PdfHandle handle) {
    PdfState *s = (PdfState*)handle;
    return s ? s->pages : 0;
}

PDF_API unsigned char* pdf_render_page(PdfHandle handle, int page, float zoom, int* out_w, int* out_h) {
    PdfState *s = (PdfState*)handle;
    if (!s || page < 0 || page >= s->pages) return NULL;

    unsigned char *result = NULL;
    fz_page   *pg  = NULL;
    fz_pixmap *pix = NULL;

    fz_try(s->ctx) {
        pg = fz_load_page(s->ctx, s->doc, page);
        fz_matrix mat = fz_scale(zoom, zoom);
        pix = fz_new_pixmap_from_page(s->ctx, pg, mat,
                                       fz_device_rgb(s->ctx), 0);

        *out_w = fz_pixmap_width(s->ctx, pix);
        *out_h = fz_pixmap_height(s->ctx, pix);
        int stride = fz_pixmap_stride(s->ctx, pix);
        unsigned char *samples = fz_pixmap_samples(s->ctx, pix);

        size_t size = (size_t)(*out_w) * (*out_h) * 3;
        result = (unsigned char*)malloc(size);
        if (result) {
            for (int y = 0; y < *out_h; y++)
                memcpy(result + y * (*out_w) * 3, samples + y * stride, (*out_w) * 3);
        }
    }
    fz_always(s->ctx) {
        if (pix) fz_drop_pixmap(s->ctx, pix);
        if (pg)  fz_drop_page(s->ctx, pg);
    }
    fz_catch(s->ctx) {
        if (result) { free(result); result = NULL; }
        return NULL;
    }

    /* Keep fz_store from drifting toward its 256MB ceiling across long
     * scroll sessions. 50% retention keeps the recently-used fonts and
     * images hot for the next render. */
    fz_shrink_store(s->ctx, 50);

    return result;
}

PDF_API void pdf_free_pixels(unsigned char* pixels) {
    free(pixels);
}

/* ═══════════════════════════════════════════════════════════════════
 * V2 additions
 * ═══════════════════════════════════════════════════════════════════ */

PDF_API int pdf_page_size(PdfHandle handle, int page, float* out_w, float* out_h) {
    PdfState *s = (PdfState*)handle;
    if (!s || page < 0 || page >= s->pages || !out_w || !out_h) return 0;

    int ok = 0;
    fz_page *pg = NULL;

    fz_try(s->ctx) {
        pg = fz_load_page(s->ctx, s->doc, page);
        fz_rect bbox = fz_bound_page(s->ctx, pg);
        *out_w = bbox.x1 - bbox.x0;
        *out_h = bbox.y1 - bbox.y0;
        ok = 1;
    }
    fz_always(s->ctx) {
        if (pg) fz_drop_page(s->ctx, pg);
    }
    fz_catch(s->ctx) {
        return 0;
    }
    return ok;
}

PDF_API unsigned char* pdf_render_clip(PdfHandle handle, int page, float zoom,
                                        float clip_x, float clip_y,
                                        float clip_w, float clip_h,
                                        int* out_w, int* out_h)
{
    PdfState *s = (PdfState*)handle;
    if (!s || page < 0 || page >= s->pages) return NULL;
    if (clip_w <= 0 || clip_h <= 0) return NULL;

    unsigned char *result = NULL;
    fz_page   *pg  = NULL;
    fz_pixmap *pix = NULL;
    fz_device *dev = NULL;

    fz_try(s->ctx) {
        pg = fz_load_page(s->ctx, s->doc, page);
        fz_matrix mat = fz_scale(zoom, zoom);

        fz_rect cr;
        cr.x0 = clip_x * zoom;
        cr.y0 = clip_y * zoom;
        cr.x1 = (clip_x + clip_w) * zoom;
        cr.y1 = (clip_y + clip_h) * zoom;
        fz_irect ir = fz_round_rect(cr);

        pix = fz_new_pixmap_with_bbox(
            s->ctx, fz_device_rgb(s->ctx), ir, NULL, 0);
        fz_clear_pixmap_with_value(s->ctx, pix, 255);

        dev = fz_new_draw_device(s->ctx, fz_identity, pix);
        fz_run_page(s->ctx, pg, dev, mat, NULL);
        fz_close_device(s->ctx, dev);

        *out_w = fz_pixmap_width(s->ctx, pix);
        *out_h = fz_pixmap_height(s->ctx, pix);
        int stride = fz_pixmap_stride(s->ctx, pix);
        unsigned char *samples = fz_pixmap_samples(s->ctx, pix);

        size_t size = (size_t)(*out_w) * (*out_h) * 3;
        result = (unsigned char*)malloc(size);
        if (result) {
            for (int y = 0; y < *out_h; y++)
                memcpy(result + y * (*out_w) * 3, samples + y * stride, (*out_w) * 3);
        }
    }
    fz_always(s->ctx) {
        if (dev) fz_drop_device(s->ctx, dev);
        if (pix) fz_drop_pixmap(s->ctx, pix);
        if (pg)  fz_drop_page(s->ctx, pg);
    }
    fz_catch(s->ctx) {
        if (result) { free(result); result = NULL; }
        return NULL;
    }

    fz_shrink_store(s->ctx, 50);

    return result;
}

PDF_API int pdf_search(PdfHandle handle, const char* needle, int maxHits,
                       void* userdata, pdf_search_cb_t cb)
{
    PdfState *s = (PdfState*)handle;
    if (!s || !needle || !cb || maxHits <= 0) return 0;

    int emitted = 0;

    /* Per-page fz_try: a malformed page surfaces as a skip, not as a
     * full search abort with the offending page leaked. */
    for (int pn = 0; pn < s->pages && emitted < maxHits; pn++) {
        fz_page *pg = NULL;
        fz_try(s->ctx) {
            pg = fz_load_page(s->ctx, s->doc, pn);

            enum { MAX_PER_PAGE = 64 };
            fz_quad quads[MAX_PER_PAGE];
            int marks[MAX_PER_PAGE];
            memset(marks, 0, sizeof(marks));
            int n = fz_search_page(s->ctx, pg, needle, marks, quads, MAX_PER_PAGE);
            for (int i = 0; i < n && emitted < maxHits; i++) {
                fz_quad q = quads[i];
                float x0 = q.ul.x, y0 = q.ul.y, x1 = q.ul.x, y1 = q.ul.y;
                if (q.ur.x < x0) x0 = q.ur.x; if (q.ur.x > x1) x1 = q.ur.x;
                if (q.ll.x < x0) x0 = q.ll.x; if (q.ll.x > x1) x1 = q.ll.x;
                if (q.lr.x < x0) x0 = q.lr.x; if (q.lr.x > x1) x1 = q.lr.x;
                if (q.ur.y < y0) y0 = q.ur.y; if (q.ur.y > y1) y1 = q.ur.y;
                if (q.ll.y < y0) y0 = q.ll.y; if (q.ll.y > y1) y1 = q.ll.y;
                if (q.lr.y < y0) y0 = q.lr.y; if (q.lr.y > y1) y1 = q.lr.y;
                cb(userdata, pn, x0, y0, x1 - x0, y1 - y0);
                emitted++;
            }
        }
        fz_always(s->ctx) {
            if (pg) fz_drop_page(s->ctx, pg);
        }
        fz_catch(s->ctx) {
            /* Skip this page; loop continues. */
        }
    }
    return emitted;
}

PDF_API int pdf_page_links(PdfHandle handle, int page,
                           void* userdata, pdf_link_cb_t cb)
{
    PdfState *s = (PdfState*)handle;
    if (!s || !cb || page < 0 || page >= s->pages) return 0;

    int emitted = 0;
    fz_page *pg   = NULL;
    fz_link *head = NULL;

    fz_try(s->ctx) {
        pg = fz_load_page(s->ctx, s->doc, page);
        head = fz_load_links(s->ctx, pg);
        for (fz_link *l = head; l; l = l->next) {
            int target_page = -1;
            const char *uri_out = NULL;
            if (l->uri) {
                /* If the URI starts with '#', it's an internal link --
                 * resolve to a target page and pass NULL for uri. */
                if (l->uri[0] == '#') {
                    fz_location loc = fz_resolve_link(s->ctx, s->doc, l->uri, NULL, NULL);
                    target_page = loc.page;
                } else {
                    uri_out = l->uri;
                }
            }
            cb(userdata,
               l->rect.x0, l->rect.y0,
               l->rect.x1 - l->rect.x0,
               l->rect.y1 - l->rect.y0,
               uri_out, target_page);
            emitted++;
        }
    }
    fz_always(s->ctx) {
        if (head) fz_drop_link(s->ctx, head);
        if (pg)   fz_drop_page(s->ctx, pg);
    }
    fz_catch(s->ctx) {
        return emitted;
    }
    return emitted;
}

static void walk_outline(fz_context *ctx, fz_document *doc, fz_outline *o,
                         int depth, void *userdata, pdf_outline_cb_t cb,
                         int *emitted)
{
    while (o) {
        int target = -1;
        if (o->uri) {
            fz_location loc = fz_resolve_link(ctx, doc, o->uri, NULL, NULL);
            target = loc.page;
        }
        cb(userdata, depth, target, o->title ? o->title : "");
        (*emitted)++;
        if (o->down) walk_outline(ctx, doc, o->down, depth + 1, userdata, cb, emitted);
        o = o->next;
    }
}

PDF_API int pdf_outline(PdfHandle handle, void* userdata, pdf_outline_cb_t cb)
{
    PdfState *s = (PdfState*)handle;
    if (!s || !cb) return 0;

    int emitted = 0;
    fz_outline *o = NULL;

    fz_try(s->ctx) {
        o = fz_load_outline(s->ctx, s->doc);
        if (o) walk_outline(s->ctx, s->doc, o, 0, userdata, cb, &emitted);
    }
    fz_always(s->ctx) {
        if (o) fz_drop_outline(s->ctx, o);
    }
    fz_catch(s->ctx) {
        return emitted;
    }
    return emitted;
}

/* ═══════════════════════════════════════════════════════════════════
 * V3 additions: text selection + extraction
 * ═══════════════════════════════════════════════════════════════════ */

PDF_API int pdf_select_text(PdfHandle handle, int page,
                            float x0, float y0, float x1, float y1,
                            int snap_mode,
                            float* out_quads, int max_quads,
                            char* out_text, int text_buf_size)
{
    PdfState *s = (PdfState*)handle;
    if (!s || page < 0 || page >= s->pages) return 0;
    if (!out_quads || max_quads <= 0) return 0;
    if (out_text && text_buf_size > 0) out_text[0] = '\0';

    int nquads = 0;
    fz_page       *pg    = NULL;
    fz_stext_page *stext = NULL;
    fz_quad       *qbuf  = NULL;
    char          *txt   = NULL;

    fz_try(s->ctx) {
        pg = fz_load_page(s->ctx, s->doc, page);

        fz_stext_options opts = { 0 };
        stext = fz_new_stext_page_from_page(s->ctx, pg, &opts);

        fz_point a = { x0, y0 };
        fz_point b = { x1, y1 };
        int fz_snap = FZ_SELECT_CHARS;
        if (snap_mode == 1) fz_snap = FZ_SELECT_WORDS;
        else if (snap_mode == 2) fz_snap = FZ_SELECT_LINES;
        fz_snap_selection(s->ctx, stext, &a, &b, fz_snap);

        qbuf = (fz_quad*)malloc(max_quads * sizeof(fz_quad));
        if (qbuf) {
            nquads = fz_highlight_selection(s->ctx, stext, a, b, qbuf, max_quads);
            for (int i = 0; i < nquads; i++) {
                float *dst = out_quads + i * 8;
                dst[0] = qbuf[i].ul.x; dst[1] = qbuf[i].ul.y;
                dst[2] = qbuf[i].ur.x; dst[3] = qbuf[i].ur.y;
                dst[4] = qbuf[i].ll.x; dst[5] = qbuf[i].ll.y;
                dst[6] = qbuf[i].lr.x; dst[7] = qbuf[i].lr.y;
            }
        }

        if (out_text && text_buf_size > 0) {
            txt = fz_copy_selection(s->ctx, stext, a, b, 1 /* crlf */);
            if (txt) {
                size_t len = strlen(txt);
                if (len >= (size_t)text_buf_size)
                    len = text_buf_size - 1;
                memcpy(out_text, txt, len);
                out_text[len] = '\0';
            }
        }
    }
    fz_always(s->ctx) {
        if (txt)   fz_free(s->ctx, txt);
        if (qbuf)  free(qbuf);
        if (stext) fz_drop_stext_page(s->ctx, stext);
        if (pg)    fz_drop_page(s->ctx, pg);
    }
    fz_catch(s->ctx) {
        return 0;
    }
    return nquads;
}

PDF_API int pdf_page_text(PdfHandle handle, int page,
                          char* out_text, int text_buf_size)
{
    PdfState *s = (PdfState*)handle;
    if (!s || page < 0 || page >= s->pages) return 0;
    if (!out_text || text_buf_size <= 0) return 0;
    out_text[0] = '\0';

    int written = 0;
    fz_page       *pg    = NULL;
    fz_stext_page *stext = NULL;
    fz_buffer     *buf   = NULL;
    fz_output     *out   = NULL;

    fz_try(s->ctx) {
        pg = fz_load_page(s->ctx, s->doc, page);

        fz_stext_options opts = { 0 };
        stext = fz_new_stext_page_from_page(s->ctx, pg, &opts);

        buf = fz_new_buffer(s->ctx, 4096);
        out = fz_new_output_with_buffer(s->ctx, buf);
        fz_print_stext_page_as_text(s->ctx, out, stext);
        fz_close_output(s->ctx, out);

        size_t len = fz_buffer_storage(s->ctx, buf, NULL);
        unsigned char *data;
        fz_buffer_storage(s->ctx, buf, &data);
        if (len >= (size_t)text_buf_size)
            len = text_buf_size - 1;
        memcpy(out_text, data, len);
        out_text[len] = '\0';
        written = (int)len;
    }
    fz_always(s->ctx) {
        if (out)   fz_drop_output(s->ctx, out);
        if (buf)   fz_drop_buffer(s->ctx, buf);
        if (stext) fz_drop_stext_page(s->ctx, stext);
        if (pg)    fz_drop_page(s->ctx, pg);
    }
    fz_catch(s->ctx) {
        return 0;
    }
    return written;
}
