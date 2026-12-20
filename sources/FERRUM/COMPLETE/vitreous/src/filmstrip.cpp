/*
 * FILMSTRIP -- Implementation
 * Background-threaded thumbnail loading + painted strip.
 */

#include "filmstrip.h"
#include "armistice/armistice_theme.h"
#include "heif_renderer_bridge.h"
#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QImageReader>
#include <QSet>
#include <QFileInfo>
#include <QResizeEvent>

// ═══════════════════════════════════════════════════════════════════════
//  THUMBNAIL LOADER THREAD
// ═══════════════════════════════════════════════════════════════════════

ThumbLoader::ThumbLoader(QObject* parent) : QThread(parent) {
    m_decoder = [](const QString& path, int thumbSize) {
        const QString extension = QFileInfo(path).suffix().toLower();
        if (extension == QStringLiteral("heic") || extension == QStringLiteral("heif"))
            return HeifRenderer::decodeImage(path, nullptr, thumbSize);

        QImageReader reader(path);
        reader.setAutoTransform(true);
        QSize size = reader.size();
        if (size.isValid()) {
            size.scale(thumbSize, thumbSize, Qt::KeepAspectRatio);
            reader.setScaledSize(size);
        }
        const QImage image = reader.read();
        return image.isNull() ? QImage()
                             : image.scaled(thumbSize, thumbSize, Qt::KeepAspectRatio,
                                            Qt::SmoothTransformation);
    };
}

ThumbLoader::~ThumbLoader() {
    shutdown();
}

quint64 ThumbLoader::requestThumbs(const QStringList& paths, int thumbSize) {
    QMutexLocker lock(&m_mutex);
    if (m_stopping) return m_generation;
    ++m_generation;
    m_pendingPaths = paths;
    m_pendingSize = qMax(1, thumbSize);
    m_hasRequest = !paths.isEmpty();
    m_requests.wakeOne();
    if (m_hasRequest && !isRunning()) start();
    return m_generation;
}

quint64 ThumbLoader::abort() {
    QMutexLocker lock(&m_mutex);
    ++m_generation;
    m_pendingPaths.clear();
    m_hasRequest = false;
    return m_generation;
}

void ThumbLoader::shutdown() {
    {
        QMutexLocker lock(&m_mutex);
        m_stopping = true;
        ++m_generation;
        m_pendingPaths.clear();
        m_hasRequest = false;
        m_requests.wakeOne();
    }
    // QImageReader cannot interrupt an active codec call. Only teardown
    // joins that one decode; playlist changes never block the GUI. Keep
    // ownership until it returns rather than destroying a running QThread.
    wait();
}

bool ThumbLoader::cancelled(quint64 generation) {
    QMutexLocker lock(&m_mutex);
    return m_stopping || generation != m_generation;
}

void ThumbLoader::run() {
    for (;;) {
        QStringList paths;
        int thumbSize;
        quint64 generation;
        Decoder decoder;
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stopping && !m_hasRequest)
                m_requests.wait(&m_mutex);
            if (m_stopping) return;
            paths = m_pendingPaths;
            thumbSize = m_pendingSize;
            generation = m_generation;
            decoder = m_decoder;
            m_hasRequest = false;
        }
        // This immutable snapshot survives any replacement request.
        for (const QString& path : paths) {
            if (cancelled(generation)) break;
            const QImage thumb = decoder(path, thumbSize);
            if (cancelled(generation)) break;
            if (!thumb.isNull()) emit thumbReady(path, thumb, generation);
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  FILMSTRIP WIDGET
// ═══════════════════════════════════════════════════════════════════════

Filmstrip::Filmstrip(QWidget* parent) : QWidget(parent) {
    setFixedHeight(0);  // Hidden by default
    m_loader = new ThumbLoader(this);
    connect(m_loader, &ThumbLoader::thumbReady, this, &Filmstrip::onThumbReady,
            Qt::QueuedConnection);
}

Filmstrip::~Filmstrip() {
    m_loader->shutdown();
}

void Filmstrip::toggle() {
    m_visible = !m_visible;
    setFixedHeight(m_visible ? STRIP_HEIGHT : 0);
    ensureCurrentVisible();
    requestVisible();
    update();
}

void Filmstrip::setPlaylist(const QStringList& paths, int currentIndex) {
    m_paths = paths;
    m_thumbCache.clear();
    m_scrollOffset = 0;
    setCurrentIndex(currentIndex);
    update();
}

void Filmstrip::setCurrentIndex(int index) {
    m_currentIndex = m_paths.isEmpty() ? -1 : qBound(0, index, m_paths.size() - 1);
    ensureCurrentVisible();
    requestVisible();
    update();
}

int Filmstrip::visibleCount() const {
    return qMax(1, (width() - THUMB_PAD) / THUMB_TOTAL);
}

void Filmstrip::ensureCurrentVisible() {
    const int visible = visibleCount();
    const int maxOffset = qMax(0, m_paths.size() - visible);
    m_scrollOffset = qBound(0, m_scrollOffset, maxOffset);
    if (m_currentIndex < 0) return;
    if (m_currentIndex < m_scrollOffset)
        m_scrollOffset = m_currentIndex;
    else if (m_currentIndex >= m_scrollOffset + visible)
        m_scrollOffset = m_currentIndex - visible + 1;
}

void Filmstrip::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    ensureCurrentVisible();
    requestVisible();
}

void Filmstrip::requestVisible() {
    if (!m_visible || m_paths.isEmpty()) {
        m_requestGeneration = m_loader->abort();
        return;
    }
    const int count = visibleCount() + 2;
    const int start = qBound(m_scrollOffset, m_currentIndex, m_scrollOffset + count - 1);
    const int first = qMax(0, m_scrollOffset - count);
    const int last = qMin(int(m_paths.size()), m_scrollOffset + count * 2);
    QStringList needed;
    QSet<QString> near;
    auto append = [&](int index) {
        if (index < first || index >= last) return;
        const auto& path = m_paths.at(index);
        near.insert(path);
        if (!m_thumbCache.contains(path)) needed.append(path);
    };
    append(start);
    for (int step = 1; step <= last - first; ++step) {
        append(start + step);
        append(start - step);
    }
    for (auto it = m_thumbCache.begin(); it != m_thumbCache.end(); )
        if (!near.contains(it.key())) it = m_thumbCache.erase(it);
        else ++it;
    m_requestGeneration = m_loader->requestThumbs(needed, THUMB_SIZE);
}

void Filmstrip::onThumbReady(const QString& path, const QImage& thumb,
                            quint64 generation) {
    if (generation != m_requestGeneration || !m_paths.contains(path)) return;
    m_thumbCache[path] = QPixmap::fromImage(thumb);
    update();
}

void Filmstrip::paintEvent(QPaintEvent*) {
    if (!m_visible || m_paths.isEmpty()) return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Background
    p.fillRect(rect(), QColor("#0A0908"));

    // Top border line
    p.setPen(Armistice::Theme::BORDER);
    p.drawLine(0, 0, width(), 0);

    int stripW = width();
    int y = (STRIP_HEIGHT - THUMB_SIZE) / 2;

    for (int i = m_scrollOffset; i < m_paths.size(); ++i) {
        int x = (i - m_scrollOffset) * THUMB_TOTAL + THUMB_PAD;
        if (x > stripW) break;

        bool isCurrent = (i == m_currentIndex);
        const QString& path = m_paths[i];

        // Draw thumbnail or placeholder
        if (m_thumbCache.contains(path)) {
            const QPixmap& thumb = m_thumbCache[path];
            int tx = x + (THUMB_SIZE - thumb.width()) / 2;
            int ty = y + (THUMB_SIZE - thumb.height()) / 2;
            p.drawPixmap(tx, ty, thumb);
        } else {
            // Placeholder: dark rect with dim filename
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#111111"));
            p.drawRect(x, y, THUMB_SIZE, THUMB_SIZE);
            p.setPen(Armistice::Theme::DIM);
            QFont f("Consolas", 7);
            p.setFont(f);
            QString shortName = QFileInfo(path).baseName().left(8);
            p.drawText(QRect(x, y, THUMB_SIZE, THUMB_SIZE), Qt::AlignCenter, shortName);
        }

        // Current file highlight border
        if (isCurrent) {
            p.setPen(QPen(Armistice::Palette::OPHANIM, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(x - 1, y - 1, THUMB_SIZE + 2, THUMB_SIZE + 2);
        }
    }

    // File count indicator
    p.setPen(Armistice::Theme::DIM);
    p.setFont(QFont("Consolas", 9));
    QString countStr = QString("%1/%2").arg(m_currentIndex + 1).arg(m_paths.size());
    p.drawText(width() - 80, STRIP_HEIGHT - 8, countStr);
}

void Filmstrip::mousePressEvent(QMouseEvent* event) {
    int idx = indexAtPos(event->pos().x());
    if (idx >= 0 && idx < m_paths.size()) {
        m_currentIndex = idx;
        emit fileSelected(idx);
        update();
    }
}

void Filmstrip::wheelEvent(QWheelEvent* event) {
    int delta = event->angleDelta().y() > 0 ? -3 : 3;
    m_scrollOffset = qBound(0, m_scrollOffset + delta,
                           qMax(0, m_paths.size() - visibleCount()));
    requestVisible();
    update();
    event->accept();
}

int Filmstrip::indexAtPos(int x) const {
    return m_scrollOffset + x / THUMB_TOTAL;
}
