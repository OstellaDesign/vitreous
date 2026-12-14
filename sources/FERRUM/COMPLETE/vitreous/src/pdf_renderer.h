/*
 * PDF RENDERER -- MuPDF-based PDF page rendering
 * Replaces Qt6::Pdf for static builds. Works in both static and dynamic.
 * Pure C API (fz_context/fz_document/fz_page/fz_pixmap) wrapped in C++.
 *
 * AUTHOR: Star Seeker
 */

#ifndef PDF_RENDERER_H
#define PDF_RENDERER_H

#include <QImage>
#include <QString>
#include <QVector>
#include <QRectF>
#include <QList>

// ── PDF reading primitives (exposed for daily-driver features) ────────
//
// A search hit is a (pageNum, rect) pair where the rect is in MuPDF's
// native page coordinate system (before any zoom is applied -- multiply
// by the current render zoom to get pixel coords).
struct PdfSearchHit {
    int   page = 0;
    QRectF rect;       // in native points (MuPDF units)
};

// A clickable link. URI is non-empty for external URLs; for internal
// links, page >= 0 is the target page number.
struct PdfLink {
    QRectF  rect;      // in native points
    QString uri;       // empty for internal
    int     page = -1; // -1 for external
};

// An outline (TOC) entry. Nested entries form a tree.
struct PdfOutlineEntry {
    QString title;
    int     page = -1; // target page (-1 if unknown)
    QList<PdfOutlineEntry> children;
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

    // Return the native page size (in MuPDF points) for the given page,
    // or an empty size if the page is invalid.
    QSizeF pageSize(int pageNum);

    // Render only the specified sub-rectangle of the page at the given
    // zoom. `clipNative` is in native page coordinates (points). Used by
    // the tile renderer for extreme-zoom efficiency.
    QImage renderPageClip(int pageNum, float zoom, const QRectF& clipNative);

    // Search all pages for a literal string, returning hit rects in
    // native page coordinates. Case-insensitive. Respect a caller-
    // supplied max to bound cost on huge documents.
    QVector<PdfSearchHit> search(const QString& needle, int maxHits = 512);

    // Extract the clickable links on a given page. URI links get the
    // uri field; internal links get the page field.
    QList<PdfLink> links(int pageNum);

    // Extract the document outline / TOC. Returns an empty list if the
    // PDF has no outline.
    QList<PdfOutlineEntry> outline();

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

#endif
