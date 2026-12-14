/*
 * ORTHUS GIF PLAYER -- Implementation
 * Threaded frame decoding + ring buffer playback.
 */

#include "gif_player.h"
#include <QImageReader>

// ═══════════════════════════════════════════════════════════════════════
//  DECODER THREAD
// ═══════════════════════════════════════════════════════════════════════

OrthusDecoder::OrthusDecoder(const QString& path, QObject* parent)
    : QThread(parent), m_path(path)
{
}

void OrthusDecoder::abort() {
    m_abort.store(true, std::memory_order_release);
}

void OrthusDecoder::run() {
    QImageReader reader(m_path);
    if (!reader.canRead()) {
        emit decodingFinished(0);
        return;
    }

    int index = 0;
    while (reader.canRead() &&
           !m_abort.load(std::memory_order_acquire)) {
        QImage frame = reader.read();
        if (frame.isNull()) break;
        if (m_abort.load(std::memory_order_acquire)) break;

        // Frame duration: from metadata, 100ms fallback for zero/missing
        int duration = reader.nextImageDelay();
        if (duration <= 0) duration = 100;

        emit frameDecoded(index, frame, duration);
        index++;
    }

    emit decodingFinished(index);
}

// ═══════════════════════════════════════════════════════════════════════
//  PLAYER
// ═══════════════════════════════════════════════════════════════════════

OrthusPlayer::OrthusPlayer(QObject* parent)
    : QObject(parent)
{
    m_playTimer = new QTimer(this);
    connect(m_playTimer, &QTimer::timeout, this, &OrthusPlayer::tick);
}

OrthusPlayer::~OrthusPlayer() {
    stop();

    // A plugin read may legitimately outlast stop()'s interactive two-second
    // budget. Destruction has no such escape hatch: every tracked QThread is
    // aborted and joined before QObject begins deleting children.
    const auto decoders = m_decoders.values();
    for (OrthusDecoder* decoder : decoders) {
        if (decoder) decoder->abort();
    }
    for (OrthusDecoder* decoder : decoders) {
        if (!decoder) continue;
        decoder->wait();
        m_decoders.remove(decoder);
        decoder->setParent(nullptr);
        delete decoder;
    }
}

void OrthusPlayer::load(const QString& path, quint64 generation) {
    stop();

    m_generation = generation;
    m_buffer.clear();
    m_index = 0;
    m_totalFrames = 0;
    m_complete = false;
    m_playing = false;

    // Start decoder thread
    OrthusDecoder* decoder = new OrthusDecoder(path, this);
    m_decoders.insert(decoder);
    m_decoder = decoder;
    connect(decoder, &OrthusDecoder::frameDecoded, this,
            [this, generation](int index, const QImage& image,
                               int durationMs) {
        // disconnect() cannot retract a queued meta-call that was already
        // posted. The captured generation makes that late delivery inert.
        if (generation != m_generation) return;
        onFrameDecoded(index, image, durationMs);
    }, Qt::QueuedConnection);
    connect(decoder, &OrthusDecoder::decodingFinished, this,
            [this, generation](int totalFrames) {
        if (generation != m_generation) return;
        onDecodingFinished(totalFrames);
    }, Qt::QueuedConnection);
    connect(decoder, &QThread::finished, this, [this, decoder]() {
        if (m_decoder == decoder) m_decoder = nullptr;
        m_decoders.remove(decoder);
        decoder->deleteLater();
    });
    decoder->start();
}

void OrthusPlayer::stop() {
    m_playTimer->stop();
    m_playing = false;
    // Invalidate first: queued decoder callbacks can be delivered while or
    // after stop() waits for the thread, even after disconnect().
    m_generation = 0;

    if (m_decoder) {
        OrthusDecoder* decoder = m_decoder;
        m_decoder = nullptr;
        decoder->abort();
        // Keep ownership in m_decoders if a slow image-plugin read does not
        // return within the interactive budget. Generation guards make its
        // already-queued signals inert; the finished handler retires it later,
        // and the destructor performs an unbounded join if necessary.
        decoder->wait(2000);
    }

    m_buffer.clear();
    m_index = 0;
    m_complete = false;
}

void OrthusPlayer::onFrameDecoded(int index, const QImage& image, int durationMs) {
    QMutexLocker lock(&m_mutex);

    OrthusFrame frame;
    frame.pixmap = QPixmap::fromImage(image);
    frame.durationMs = durationMs;
    m_buffer.push_back(std::move(frame));

    // Start playback as soon as we have 2+ frames
    if (!m_playing && m_buffer.size() >= 2) {
        m_playing = true;
        m_index = 0;
        emit frameReady(m_buffer[0].pixmap, m_generation);
        m_playTimer->start(m_buffer[0].durationMs);
    }

    // Status update every 10 frames (matches Python line 943)
    if (index % 10 == 0)
        emit statusChanged(static_cast<int>(m_buffer.size()), m_totalFrames,
                           m_complete, m_generation);
}

void OrthusPlayer::onDecodingFinished(int totalFrames) {
    m_totalFrames = totalFrames;
    m_complete = true;
    m_decoder = nullptr;
    emit statusChanged(static_cast<int>(m_buffer.size()), m_totalFrames, true,
                       m_generation);
}

void OrthusPlayer::tick() {
    QMutexLocker lock(&m_mutex);

    if (m_buffer.empty()) return;

    // Advance to next frame, wrapping
    m_index = (m_index + 1) % static_cast<int>(m_buffer.size());

    const auto& frame = m_buffer[m_index];
    emit frameReady(frame.pixmap, m_generation);

    // Set timer for THIS frame's duration (variable timing)
    m_playTimer->setInterval(frame.durationMs);
}
