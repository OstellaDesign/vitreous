/*
 * ORTHUS GIF PLAYER -- Ring-Buffer Threaded Animation
 * Improved C++ port of vitreous.py Orthus system.
 *
 * Python: two QTimers fighting (playback + loader), PIL sequential seek.
 * C++: QThread decode-ahead into lock-free ring buffer, single playback timer.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef GIF_PLAYER_H
#define GIF_PLAYER_H

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QPixmap>
#include <QMutex>
#include <QImage>
#include <QString>
#include <QSet>
#include <atomic>
#include <deque>
#include <QSemaphore>

// ── Frame data ──
struct OrthusFrame {
    QPixmap pixmap;
    int durationMs = 100;
};

// ── Decode Thread -- fills the ring buffer ──
class OrthusDecoder : public QThread {
    Q_OBJECT
public:
    explicit OrthusDecoder(const QString& path, QObject* parent = nullptr);
    void abort();
    void consumed() { m_available.release(); }
    bool streaming() const { return m_streaming.load(); }

signals:
    void frameDecoded(int index, QImage image, int durationMs);
    void decodingFinished(int totalFrames);

protected:
    void run() override;

private:
    QString m_path;
    std::atomic_bool m_abort{false};
    std::atomic_bool m_streaming{false};
    QSemaphore m_available;
};

// ── Player -- manages playback from ring buffer ──
class OrthusPlayer : public QObject {
    Q_OBJECT
public:
    explicit OrthusPlayer(QObject* parent = nullptr);
    ~OrthusPlayer();

    // `generation` is the owning Vitreous artifact generation. It is carried
    // through every queued decoder callback and emitted frame so a frame from
    // a stopped decoder can never be mistaken for the current artifact.
    void load(const QString& path, quint64 generation);
    void stop();
    bool isActive() const { return m_playing; }
    bool isLoading() const { return m_decoder != nullptr; }
    int frameCount() const { return static_cast<int>(m_buffer.size()); }
    int currentIndex() const { return m_index; }

signals:
    void frameReady(const QPixmap& pixmap, quint64 generation);
    void statusChanged(int loaded, int total, bool complete,
                       quint64 generation);

private slots:
    void onFrameDecoded(int index, const QImage& image, int durationMs);
    void onDecodingFinished(int totalFrames);
    void tick();

private:
    std::deque<OrthusFrame> m_buffer;
    OrthusDecoder* m_decoder = nullptr;
    // Includes the active decoder and any aborted decoder whose current
    // image-plugin read has not returned yet. No QThread may become an
    // untracked child: the destructor joins this complete set.
    QSet<OrthusDecoder*> m_decoders;
    QTimer* m_playTimer = nullptr;
    int m_index = 0;
    int m_totalFrames = 0;
    bool m_playing = false;
    bool m_complete = false;
    quint64 m_generation = 0;
    QMutex m_mutex;
};

#endif
