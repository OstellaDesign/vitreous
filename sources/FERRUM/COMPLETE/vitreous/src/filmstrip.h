/*
 * FILMSTRIP -- Thumbnail navigation strip
 * Bottom-docked strip showing neighboring files with the current
 * file highlighted. Arrow keys scroll, click selects.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef FILMSTRIP_H
#define FILMSTRIP_H

#include <QWidget>
#include <QPixmap>
#include <QImage>
#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QMap>
#include <QStringList>
#include <functional>

struct VitreousFilmstripProbe;

// ── Background thumbnail loader ──
class ThumbLoader : public QThread {
    Q_OBJECT
public:
    ThumbLoader(QObject* parent = nullptr);
    ~ThumbLoader() override;
    quint64 requestThumbs(const QStringList& paths, int thumbSize);
    quint64 abort();
    void shutdown();

signals:
    void thumbReady(const QString& path, const QImage& thumb, quint64 generation);

protected:
    void run() override;

private:
    friend struct VitreousFilmstripProbe;
    using Decoder = std::function<QImage(const QString&, int)>;
    bool cancelled(quint64 generation);

    QStringList m_pendingPaths;
    int m_pendingSize = 80;
    quint64 m_generation = 0;
    bool m_hasRequest = false;
    bool m_stopping = false;
    Decoder m_decoder;
    QMutex m_mutex;
    QWaitCondition m_requests;
};

// ── Filmstrip widget ──
class Filmstrip : public QWidget {
    Q_OBJECT
public:
    explicit Filmstrip(QWidget* parent = nullptr);
    ~Filmstrip();

    void setPlaylist(const QStringList& paths, int currentIndex);
    void setCurrentIndex(int index);
    int currentIndex() const { return m_currentIndex; }
    bool isActive() const { return m_visible; }
    void toggle();

signals:
    void fileSelected(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private slots:
    void onThumbReady(const QString& path, const QImage& thumb, quint64 generation);

private:
    friend struct VitreousFilmstripProbe;
    int indexAtPos(int x) const;
    int visibleCount() const;
    void ensureCurrentVisible();

    QStringList m_paths;
    QMap<QString, QPixmap> m_thumbCache;
    ThumbLoader* m_loader = nullptr;
    quint64 m_requestGeneration = 0;
    int m_currentIndex = 0;
    int m_scrollOffset = 0;
    bool m_visible = false;

    static constexpr int STRIP_HEIGHT = 90;
    static constexpr int THUMB_SIZE = 70;
    static constexpr int THUMB_PAD = 4;
    static constexpr int THUMB_TOTAL = THUMB_SIZE + THUMB_PAD;
};

#endif
