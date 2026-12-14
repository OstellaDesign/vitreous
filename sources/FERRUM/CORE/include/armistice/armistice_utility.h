/*
 * armistice_utility.h -- the UTILITY REGISTER chassis.
 *
 * The fleet's second body plan: 7zip-class single-purpose utilities.
 * Derived from the studio look but stripped to barebones sleekness --
 * compact frameless window, NO launcher ritual (instant open), no
 * sidebar. One column: title bar / drop well / options strip / action
 * row / progress + status / summary. Every utility is a thin subclass
 * (~300 lines); the chassis owns drag-drop, the job thread, progress,
 * cancellation, toasts, and the ARMISTICE_AUTO_JOB headless hook (the
 * utility-class sibling of AUTO_CHAT: env in, verdict file out), so
 * functional smokes come free with every port.
 *
 * Subclass contract:
 *   - construct with (appName, identityLat, dropHint)
 *   - build options into optionsHost()
 *   - override execute(paths, progress) -- runs OFF the GUI thread;
 *     poll isCancelled(), report via progress(pct, line)
 *   - optionally override acceptsPath() to veto drops
 *
 * ARMISTICE Protocol // CORE
 * AUTHOR: Star Seeker
 */

#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>

#include <atomic>
#include <functional>
#include <initializer_list>

class QLabel;
class QProgressBar;
class QPushButton;
class QVBoxLayout;
class QBoxLayout;
class QScrollArea;
class QThread;
class QTimer;
class QListWidget;
class QListWidgetItem;
class QGridLayout;
class QLayout;

/* Global-namespace fleet chrome (see armistice_chrome.h / _toast.h). */
class ArmisticeTitleBar;
class Toast;

namespace Armistice {

/* UTILIS uses logical pixels: a 4px unit, 8px control gutters and 16px
 * section/outer spacing. Related label/field forms share column tracks;
 * never size each section's label rail independently. */
namespace UtilityLayout {
inline constexpr int Unit = 4;
inline constexpr int Gap = 2 * Unit;
inline constexpr int Section = 4 * Unit;
inline constexpr int ControlHeight = 10 * Unit;
inline constexpr int LabelWidth = 30 * Unit;
inline constexpr int FieldMinimum = 20 * Unit;
inline constexpr int snap(int value) { return ((value + Unit - 1) / Unit) * Unit; }
void configure(QLayout* layout, int spacing = Gap);
void alignFormColumns(QWidget* owner, std::initializer_list<QGridLayout*> grids);
}

class ArmisticeDropdown;   // fwd: the fleet's themed selector (used by persistOption)

/* Result handed back from execute(). `summary` is the human line shown
 * under the well and written to the AUTO_JOB verdict; `outputPath`
 * (optional) names an actual published artifact and becomes a click-to-reveal
 * link for either outcome, including a partially completed batch. */
struct UtilityResult {
    bool    ok = false;
    QString summary;
    QString outputPath;
    QString detail;     // optional verbose log (e.g. a failed process's stderr),
                        // surfaced behind a "details" disclosure under the summary.
};

class ArmisticeUtilityWindow : public QMainWindow {
    Q_OBJECT
public:
    /* flat: opt into UTILIS FLAT MODE — a reduced, non-dimensional chrome.
       The GRADUS identity color is dropped for argent monochrome (title bar
       glyphs, accent cascade), buttons become strokes-only outlines, and the
       well loses its accent glow. Semantic color (go/stop/warn) is then the
       subclass's to place. Default false = the classic identity chrome. */
    ArmisticeUtilityWindow(const QString& appName,
                           const QString& identityLat,
                           const QString& dropHint,
                           bool flat = false,
                           QWidget* parent = nullptr);
    ~ArmisticeUtilityWindow() override;

protected:
    /* ── Subclass surface ──────────────────────────────────────────── */

    using ProgressFn = std::function<void(int pct, const QString& line)>;

    /* Called on the GUI thread immediately before the job thread spins
     * up: snapshot option-widget state into plain members here, because
     * execute() must not touch widgets. */
    virtual void willStartJob() {}

    /* Called on the GUI thread after willStartJob() snapshots options and
     * before busy state/thread creation. Return false to cancel safely. */
    virtual bool confirmStartJob(const QStringList& paths) {
        Q_UNUSED(paths);
        return true;
    }

    /* The work. Runs on the job thread -- no widget access. Report
     * through `progress` (thread-safe), poll isCancelled() in loops. */
    virtual UtilityResult execute(const QStringList& paths,
                                  const ProgressFn& progress) = 0;

    /* Veto paths at drop/browse time (e.g. MIOSIS wants only .pdf). */
    virtual bool acceptsPath(const QString& path) const;

    /* One-line caption for the current queue, shown inside the well.
     * Default: "N ITEMS · X.X MB". */
    virtual QString describeQueue(const QStringList& paths) const;

    /* Host layout for the options strip (between well and action row). */
    QVBoxLayout* optionsHost() const { return m_optionsLay; }

    /* Action button label ("COMPRESS", "BURN", "STAMP"...). */
    void setActionLabel(const QString& label);

    /* Make a selector STICKY: restore its index from QSettings on startup and
     * persist every change, keyed per-app + per-`key`. Call from a subclass ctor
     * after building the dropdown. (Only for safe-to-remember choices like a
     * compression mode -- never destructive target checkboxes.) */
    void persistOption(ArmisticeDropdown* box, const QString& key);

    /* Allow directories in the well (browse gains a folder mode; drops
     * of dirs pass). Default: files only. */
    void setAcceptsDirectories(bool on) { m_acceptDirs = on; }

    /* Utilities that act on a FIXED target set (incinerator) rather
     * than dropped files: hides the well's empty-queue hint and lets
     * the job start with an empty queue. */
    void setRequiresQueue(bool on) { m_requiresQueue = on; }

    /* Drop the drop-well entirely (and its queue list). For flat-mode
     * utilities that don't take file input at all (e.g. FAMULUS, a control
     * panel) and want to supply their own thin sub-header in optionsHost()
     * instead of the well. Call from the subclass ctor. */
    void setWellVisible(bool on);

    /* File input is independent of queue requirements: dashboards disable
     * the browse action and drops, while fixed-target cleaners retain both. */
    void setFileInputEnabled(bool on);
    void setOptionsExpanding(bool on);

    /* Two panes at desktop width, one vertical flow in a narrow window. */
    QBoxLayout* adaptiveColumns(QWidget* host, int breakpoint = 760);

    /* True when the chassis is in flat mode (subclasses branch their own
     * widget styling on it — e.g. flatButtonCss vs buttonCss). */
    bool isFlat() const { return m_flat; }

    /* True only after the AUTO_JOB harness contract has been validated:
     * dedicated temp root, matching nonce file, confined inputs/verdict.
     * Subclasses must gate every test-only mode/confirmation bypass on this
     * value, never on raw environment-variable presence. */
    bool isAutoJob() const { return m_autoJob; }

    const QStringList& queuedPaths() const { return m_queue; }
    void clearQueue();
    void enqueuePaths(const QStringList& paths);

    /* Start a derived, explicitly configured job without routing through the
     * queue/action-button gate. Intended for narrow CLI startup profiles; the
     * normal confirmation, busy, cancellation, and worker lifecycle still
     * apply. */
    void startExplicitJob(const QStringList& paths) { startJob(paths); }

    /* ── OUTPUT LOCATION (sticky + browse) ─────────────────────────────
     * For utilities that WRITE files. Call setHasOutputDir(true) in the
     * subclass ctor: the chassis shows an OUTPUT row (target · BROWSE… ·
     * reset), persists the chosen folder per app (QSettings), and defaults
     * to "beside source". Route every output write through outPathFor() /
     * outDirFor() so the chosen folder is honored (empty = beside source). */
    void setHasOutputDir(bool on);
    QString outputDir() const { return m_outputDir; }   // empty = beside source
    /* Directory to write into for a given source file: the chosen output
     * folder (created if missing) when set, else the source's own folder. */
    QString outDirFor(const QString& sourcePath) const;
    /* Full output path = outDirFor(sourcePath) / fileName. */
    QString outPathFor(const QString& sourcePath, const QString& fileName) const;

    bool isCancelled() const { return m_cancel.load(); }
    QColor accent() const { return m_accent; }

    /* Toast passthrough for subclass niceties. */
    void toast(const QString& msg, int ms = 2200);

    /* ── QWidget plumbing ──────────────────────────────────────────── */
    void dragEnterEvent(QDragEnterEvent* ev) override;
    void dragLeaveEvent(QDragLeaveEvent* ev) override;
    void dropEvent(QDropEvent* ev) override;
    void keyPressEvent(QKeyEvent* ev) override;
    void closeEvent(QCloseEvent* ev) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onActionClicked();
    void onBrowse();
    void onChooseOutputDir();
    void onJobProgress(int pct, const QString& line);
    void onJobFinished();
    void onHeartbeat();              // animate the "still working" spinner + clock
    void onQueueItemClicked(QListWidgetItem* it);   // click a queued item to remove it
    void onToggleDetail();          // show/hide the failure-detail log
    void drainJob();                // terminal join before application teardown

private:
    void startJob(const QStringList& paths);
    void setBusy(bool busy);
    void refreshWell();
    void refreshOutputRow();
    void installAutoJobHook();
    void scheduleWorkflowFit();
    void fitWorkflowHeight();

    QString           m_appName;
    QString           m_identityLat;
    QString           m_dropHint;
    QString           m_actionLabel = QStringLiteral("RUN");
    QColor            m_accent;
    bool              m_acceptDirs    = false;
    bool              m_requiresQueue = true;
    bool              m_flat          = false;   // UTILIS flat mode
    bool              m_fileInputEnabled = true;
    bool              m_wellVisible = true;
    bool              m_optionsExpanding = false;
    bool              m_fitQueued = false;
    int               m_lastFitHeight = -1;
    enum class StartupFit { Regular, Centered, Remembered };
    StartupFit        m_startupFit = StartupFit::Regular;

    QStringList       m_queue;

    ArmisticeTitleBar* m_titleBar   = nullptr;
    QWidget*           m_well       = nullptr;
    QLabel*            m_wellHint   = nullptr;
    QLabel*            m_wellCount  = nullptr;
    QVBoxLayout*       m_optionsLay = nullptr;
    QVBoxLayout*       m_bodyLayout = nullptr;
    QVBoxLayout*       m_rootLayout = nullptr;
    QScrollArea*      m_bodyScroll = nullptr;
    QWidget*          m_footerHost = nullptr;
    QPushButton*       m_action     = nullptr;
    QPushButton*       m_browseBtn  = nullptr;

    /* OUTPUT LOCATION row (shown only when setHasOutputDir(true)). */
    bool         m_hasOutputDir = false;
    QString      m_outputDir;                  // empty = beside source (sticky)
    QWidget*     m_outputRow    = nullptr;
    QLabel*      m_outputLabel  = nullptr;
    QPushButton* m_outputBrowse = nullptr;
    QPushButton* m_outputReset  = nullptr;

    QProgressBar*      m_progress   = nullptr;
    QLabel*            m_statusLine = nullptr;
    QLabel*            m_summary    = nullptr;
    Toast*             m_toast      = nullptr;

    /* Live "still-working" heartbeat: a chassis timer animates a spinner +
       elapsed clock into m_statusLine while a job runs, so there is always
       visible motion even when the job emits no fresh progress message
       (so a long single operation never reads as "stalled"). The job's own
       message is parked in m_jobMsg and rendered by the heartbeat. */
    QWidget*           m_spinner    = nullptr;   // fixed-size painted heartbeat spinner
    QTimer*            m_heartbeat  = nullptr;
    QString            m_jobMsg;     // latest progress line (rendered by heartbeat)
    int                m_lastPct    = -1;        // latest job %, for the ETA estimate

    /* Queue list: click-to-remove rows under the well (single-item removal). */
    QListWidget*       m_queueList    = nullptr;

    /* Failure-detail disclosure: a verbose log (e.g. process stderr) behind a toggle. */
    QPushButton*       m_detailToggle = nullptr;
    QLabel*            m_detailBox    = nullptr;
    QString            m_detailText;

    QPointer<QThread>  m_jobThread;
    std::atomic<bool>  m_cancel{false};
    std::atomic<bool>  m_busy{false};
    bool               m_closeRequested = false;
    QElapsedTimer      m_jobClock;   // double-click cancel guard
    UtilityResult      m_lastResult;

    /* AUTO_JOB harness state */
    bool    m_autoJob = false;
    QString m_autoJobOut;
    QString m_autoJobRoot;
};

}  // namespace Armistice
