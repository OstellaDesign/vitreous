/* ARMISTICE STARTUP TRACE -- implementation. */

#include "armistice/armistice_startup_trace.h"

#include "armistice/armistice_persistence.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QPointer>
#include <QRegularExpression>
#include <QVector>
#include <QWidget>

#include <algorithm>
#include <chrono>

#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif

namespace {

constexpr auto kTraceSchema = "armistice.startup_trace/1";

qint64 wallClock100ns() noexcept
{
#ifdef Q_OS_WIN
    FILETIME value{};
    GetSystemTimePreciseAsFileTime(&value);
    return static_cast<qint64>(
        (static_cast<quint64>(value.dwHighDateTime) << 32)
        | static_cast<quint64>(value.dwLowDateTime));
#else
    using HundredNanoseconds = std::chrono::duration<qint64, std::ratio<1, 10000000>>;
    return std::chrono::duration_cast<HundredNanoseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
#endif
}

// This translation unit is pulled into every product by the calls in shared
// launcher/chrome.  Its timestamp is therefore captured during linked-core
// initialization, before main(), without constructing any Qt object.
const qint64 kLinkedCore100ns = wallClock100ns();

qint64 processStart100ns() noexcept
{
#ifdef Q_OS_WIN
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return static_cast<qint64>(
            (static_cast<quint64>(created.dwHighDateTime) << 32)
            | static_cast<quint64>(created.dwLowDateTime));
    }
#endif
    return kLinkedCore100ns;
}

bool validPhaseName(const QString& phase)
{
    static const QRegularExpression pattern(
        QStringLiteral("^[a-z][a-z0-9_]{0,63}$"));
    return pattern.match(phase).hasMatch();
}

// The resource constructor runs before QApplication. Keep timestamps here
// until the first application phase can safely resolve and write the receipt.
QMap<QString, qint64>& earlyPhases() {
    static QMap<QString, qint64> phases;
    return phases;
}

class StartupTraceState {
public:
    StartupTraceState()
        : m_path(qEnvironmentVariable("ARMISTICE_STARTUP_TRACE").trimmed())
        , m_receipt(qEnvironmentVariable("ARMISTICE_EXERCISE_RECEIPT").trimmed())
        , m_processStart100ns(processStart100ns())
    {
        if (m_receipt.isEmpty()) {
            m_receipt = QFileInfo(QCoreApplication::applicationFilePath())
                            .completeBaseName()
                            .toUpper();
        }
        m_phases = earlyPhases();
        m_phases.insert(QStringLiteral("linked_core"), kLinkedCore100ns);
    }

    void mark(const QString& phase)
    {
        if (!validPhaseName(phase)) {
            qWarning("startup trace rejected invalid phase: %s",
                     qUtf8Printable(phase));
            return;
        }

        QMutexLocker locker(&m_mutex);
        if (m_phases.contains(phase)) return;
        m_phases.insert(phase, wallClock100ns());
        writeLocked();
    }

private:
    void writeLocked()
    {
        if (m_path.isEmpty()) return;

        QJsonObject phases;
        QVector<QPair<QString, qint64>> ordered;
        ordered.reserve(m_phases.size());
        for (auto it = m_phases.cbegin(); it != m_phases.cend(); ++it) {
            const qint64 elapsed100ns = std::max<qint64>(
                0, it.value() - m_processStart100ns);
            QJsonObject phase;
            // Windows FILETIME is wider than JSON's exact integer range; keep
            // raw clock values as decimal strings and durations as numbers.
            phase.insert(QStringLiteral("at_100ns"),
                         QString::number(it.value()));
            phase.insert(QStringLiteral("from_process_start_ms"),
                         static_cast<double>(elapsed100ns) / 10000.0);
            phases.insert(it.key(), phase);
            ordered.append({it.key(), it.value()});
        }
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto& left, const auto& right) {
                      if (left.second != right.second)
                          return left.second < right.second;
                      return left.first < right.first;
                  });

        QJsonArray phaseOrder;
        for (const auto& item : ordered) phaseOrder.append(item.first);

        QJsonObject root;
        root.insert(QStringLiteral("schema"), QString::fromLatin1(kTraceSchema));
        root.insert(QStringLiteral("receipt"), m_receipt);
        root.insert(QStringLiteral("pid"),
                    static_cast<qint64>(QCoreApplication::applicationPid()));
#ifdef Q_OS_WIN
        root.insert(QStringLiteral("clock"),
                    QStringLiteral("windows_filetime_100ns"));
#else
        root.insert(QStringLiteral("clock"),
                    QStringLiteral("unix_epoch_100ns"));
#endif
        root.insert(QStringLiteral("process_start_100ns"),
                    QString::number(m_processStart100ns));
        root.insert(QStringLiteral("phase_order"), phaseOrder);
        root.insert(QStringLiteral("phases"), phases);

        const auto result = Armistice::writeJsonAtomically(
            m_path, QJsonDocument(root), QJsonDocument::Compact);
        if (!result) {
            qWarning("startup trace write failed: %s",
                     qUtf8Printable(result.error));
        }
    }

    QString m_path;
    QString m_receipt;
    qint64 m_processStart100ns = 0;
    QMap<QString, qint64> m_phases;
    QMutex m_mutex;
};

StartupTraceState& traceState()
{
    static StartupTraceState state;
    return state;
}

// Some products intentionally do not use the shared frameless dashboard
// (BLOODHOUND's tray palette is the canonical example).  This opt-in app-wide
// observer captures the first painted top-level surface without requiring a
// product-local hook.  Named launcher/dashboard filters remain the stronger
// contract where those shared surfaces exist.
class FirstApplicationSurfaceFilter final : public QObject {
public:
    explicit FirstApplicationSurfaceFilter(QObject* parent)
        : QObject(parent)
    {
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* widget = qobject_cast<QWidget*>(watched);
        if (!widget || !widget->isWindow()) return false;
        if (!m_surface && event->type() == QEvent::Show) {
            m_surface = widget;
            traceState().mark(QStringLiteral("application_first_show"));
        }
        if (m_surface == widget && !m_sawPaint
            && event->type() == QEvent::Paint) {
            m_sawPaint = true;
            traceState().mark(QStringLiteral("application_first_paint"));
        }
        return false;
    }

private:
    QPointer<QWidget> m_surface;
    bool m_sawPaint = false;
};

void installApplicationStartupTrace()
{
    if (!Armistice::startupTraceEnabled()) return;
    if (auto* app = QCoreApplication::instance()) {
        app->installEventFilter(new FirstApplicationSurfaceFilter(app));
    }
}

Q_COREAPP_STARTUP_FUNCTION(installApplicationStartupTrace)

class StartupSurfaceFilter final : public QObject {
public:
    StartupSurfaceFilter(QWidget* widget, Armistice::StartupSurface surface)
        : QObject(widget)
        , m_widget(widget)
        , m_prefix(surface == Armistice::StartupSurface::Launcher
                       ? QStringLiteral("launcher")
                       : QStringLiteral("dashboard"))
    {
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched != m_widget) return false;
        if (!m_sawShow && event->type() == QEvent::Show) {
            m_sawShow = true;
            traceState().mark(m_prefix + QStringLiteral("_first_show"));
        }
        if (!m_sawPaint && event->type() == QEvent::Paint) {
            m_sawPaint = true;
            traceState().mark(m_prefix + QStringLiteral("_first_paint"));
        }
        return false;
    }

private:
    QWidget* m_widget = nullptr;
    QString m_prefix;
    bool m_sawShow = false;
    bool m_sawPaint = false;
};

}  // namespace

namespace Armistice {

bool startupTraceEnabled() noexcept
{
    static const bool enabled =
        !qEnvironmentVariable("ARMISTICE_STARTUP_TRACE").trimmed().isEmpty();
    return enabled;
}

void installStartupTrace(QWidget* widget, StartupSurface surface)
{
    if (!widget || !startupTraceEnabled()) return;
    widget->installEventFilter(new StartupSurfaceFilter(widget, surface));
}

void markStartupPhase(const QString& phase)
{
    if (!startupTraceEnabled()) return;
    if (!QCoreApplication::instance()) {
        if (validPhaseName(phase)) earlyPhases().insert(phase, wallClock100ns());
        return;
    }
    traceState().mark(phase.trimmed());
}

}  // namespace Armistice
