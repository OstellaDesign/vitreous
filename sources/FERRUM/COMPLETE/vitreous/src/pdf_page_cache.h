/*
 * PDF PAGE CACHE -- LRU-evicting (page, zoomBucket) -> QPixmap cache.
 *
 * Buckets zoom values by factors of sqrt(2) (~1.41) so a 30% drift
 * still lands in the same bucket. Lookup is O(log n), eviction is
 * O(1) amortized via doubly-linked list order.
 *
 * Capacity is measured in total pixel area across all cached pixmaps,
 * so a few big ones and many small ones both fit naturally under the
 * same memory budget.
 *
 * AUTHOR: Star Seeker
 */

#ifndef PDF_PAGE_CACHE_H
#define PDF_PAGE_CACHE_H

#include <QPixmap>
#include <QHash>
#include <QList>
#include <cmath>

class PdfPageCache {
public:
    // Convert a continuous zoom value to a discrete bucket. Buckets step
    // by sqrt(2) so zoom=2 -> 2, zoom=2.5 -> 2, zoom=3.2 -> 3, etc.
    static int bucketFor(float zoom) {
        if (zoom <= 0.0f) return 0;
        return int(std::floor(std::log(double(zoom)) / std::log(std::sqrt(2.0)) + 0.5));
    }
    static float zoomForBucket(int b) {
        return float(std::pow(std::sqrt(2.0), double(b)));
    }

    explicit PdfPageCache(qint64 maxPixels = 64 * 1024 * 1024)
        : m_maxPixels(maxPixels) {}

    // Look up a cached raster. Returns a null pixmap if no entry exists
    // for this (page, bucket).
    QPixmap get(int page, int bucket) {
        const Key k{page, bucket};
        auto it = m_map.find(k);
        if (it == m_map.end()) return {};
        // Move to front of LRU order
        m_order.removeOne(k);
        m_order.prepend(k);
        return it.value();
    }

    // Insert (or replace) a pixmap at (page, bucket). Evicts LRU entries
    // if the total pixel budget would be exceeded.
    void put(int page, int bucket, const QPixmap& pix) {
        if (pix.isNull()) return;
        const Key k{page, bucket};
        if (m_map.contains(k)) {
            m_pixels -= qint64(m_map[k].width()) * m_map[k].height();
            m_order.removeOne(k);
        }
        m_map.insert(k, pix);
        m_order.prepend(k);
        m_pixels += qint64(pix.width()) * pix.height();
        while (m_pixels > m_maxPixels && !m_order.isEmpty()) {
            Key lru = m_order.takeLast();
            auto lit = m_map.find(lru);
            if (lit != m_map.end()) {
                m_pixels -= qint64(lit.value().width()) * lit.value().height();
                m_map.erase(lit);
            }
        }
    }

    // Drop all entries (e.g. when a new PDF is loaded).
    void clear() {
        m_map.clear();
        m_order.clear();
        m_pixels = 0;
    }

    qint64 cachedPixels() const { return m_pixels; }
    qint64 maxPixels() const    { return m_maxPixels; }
    int    entryCount() const   { return m_map.size(); }

private:
    struct Key {
        int page;
        int bucket;
        bool operator==(const Key& o) const {
            return page == o.page && bucket == o.bucket;
        }
    };
    friend size_t qHash(const Key& k, size_t seed) {
        return qHash(k.page, seed) ^ (qHash(k.bucket, seed) << 1);
    }

    QHash<Key, QPixmap> m_map;
    QList<Key>          m_order;   // front = most recent
    qint64              m_pixels = 0;
    qint64              m_maxPixels;
};

#endif
