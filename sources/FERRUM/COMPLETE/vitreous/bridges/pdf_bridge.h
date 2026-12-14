/*
 * PDF_BRIDGE -- Minimal PDF rendering DLL interface
 * Isolates MuPDF (and its harfbuzz) in a separate DLL
 * so it doesn't conflict with Qt's harfbuzz in the main exe.
 */

#ifndef PDF_BRIDGE_H
#define PDF_BRIDGE_H

#ifdef PDF_BRIDGE_EXPORTS
#define PDF_API __declspec(dllexport)
#else
#define PDF_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void* PdfHandle;

PDF_API PdfHandle pdf_open(const char* path);
PDF_API void pdf_close(PdfHandle handle);
PDF_API int pdf_page_count(PdfHandle handle);
/* Renders page to RGB buffer. Returns pixel data (caller frees with pdf_free_pixels).
 * width/height written to *w, *h. */
PDF_API unsigned char* pdf_render_page(PdfHandle h, int page, float zoom, int* out_w, int* out_h);
PDF_API void pdf_free_pixels(unsigned char* pixels);

/* ─── V2 additions: page size, clip render, search, links, outline ─── */

/* Page size in native MuPDF points. Returns 0 on error. */
PDF_API int pdf_page_size(PdfHandle h, int page, float* out_w, float* out_h);

/* Render just a sub-rectangle of the page (in native points) at the
 * given zoom. Otherwise identical to pdf_render_page. */
PDF_API unsigned char* pdf_render_clip(PdfHandle h, int page, float zoom,
                                        float clip_x, float clip_y,
                                        float clip_w, float clip_h,
                                        int* out_w, int* out_h);

/* Callback-based search: DLL calls `cb` once per hit with (page, x, y, w, h)
 * rects in native page coords. `userdata` passes through. maxHits is a
 * hard cap on total hits reported. Returns the number of hits emitted. */
typedef void (*pdf_search_cb_t)(void* userdata,
                                int page, float x, float y, float w, float h);
PDF_API int pdf_search(PdfHandle h, const char* needle, int maxHits,
                       void* userdata, pdf_search_cb_t cb);

/* Callback-based link enumeration for a single page. For external URLs,
 * uri is non-NULL and target_page is -1. For internal links, uri is NULL
 * (or #-prefixed) and target_page is the 0-based page index. */
typedef void (*pdf_link_cb_t)(void* userdata,
                              float x, float y, float w, float h,
                              const char* uri, int target_page);
PDF_API int pdf_page_links(PdfHandle h, int page,
                           void* userdata, pdf_link_cb_t cb);

/* Callback-based outline walker. DLL calls `cb` once per entry in a
 * depth-first traversal of the TOC tree. `depth` is the indentation
 * level (0-based). page is -1 if the entry has no page target. */
typedef void (*pdf_outline_cb_t)(void* userdata,
                                 int depth, int page, const char* title);
PDF_API int pdf_outline(PdfHandle h, void* userdata, pdf_outline_cb_t cb);

/* ─── V3 additions: text selection + extraction ─── */

/* Select text between two points on a page (native MuPDF page coords).
 *
 * snap_mode: 0 = char-level, 1 = snap to words, 2 = snap to lines
 *
 * out_quads: caller-allocated float array. Each quad is 8 floats:
 *   (ul.x, ul.y, ur.x, ur.y, ll.x, ll.y, lr.x, lr.y).
 * max_quads: capacity in quads (array must hold max_quads * 8 floats).
 *
 * out_text: caller-allocated buffer for null-terminated UTF-8 text.
 * text_buf_size: byte capacity including the null terminator.
 *
 * Returns: number of highlight quads written. */
PDF_API int pdf_select_text(PdfHandle h, int page,
                            float x0, float y0, float x1, float y1,
                            int snap_mode,
                            float* out_quads, int max_quads,
                            char* out_text, int text_buf_size);

/* Extract all text from a page as UTF-8.
 * Returns bytes written (excluding null). 0 on error or empty page. */
PDF_API int pdf_page_text(PdfHandle h, int page,
                          char* out_text, int text_buf_size);

#ifdef __cplusplus
}
#endif

#endif
