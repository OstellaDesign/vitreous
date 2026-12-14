/*
 * armistice_utility.cpp -- the UTILITY REGISTER chassis. See header.
 *
 * ARMISTICE Protocol // CORE
 */

#include "armistice/armistice_utility.h"

#include "armistice/armistice_accessibility.h"
#include "armistice/armistice_anim.h"
#include "armistice/armistice_bootstrap.h"   // identityColors()
#include "armistice/armistice_chrome.h"
#include "armistice/armistice_persistence.h"
#include "armistice/armistice_logging.h"
#include "armistice/armistice_runtime.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_toast.h"
#include "armistice/armistice_widgets.h"   // ArmisticeDropdown (persistOption)

#include <QApplication>
#include <QAbstractSpinBox>
#include <QBoxLayout>
#include <QComboBox>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QListWidget>
#include <QScrollArea>
#include <QScreen>

#include <cmath>
#include <cstdio>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shobjidl.h>
#endif

namespace Armistice {

/* ── DropWell ───────────────────────────────────────────────────────────
 * The face of the register: a dashed, rounded well that breathes accent
 * on hover / drag-over. Pure paint -- the chassis wires the behavior. */
namespace {
class FormColumns final : public QObject {
public:
    FormColumns(QWidget* owner, std::initializer_list<QGridLayout*> grids) : QObject(owner) {
        for (auto* grid : grids) {
            m_grids.append(grid);
            UtilityLayout::configure(grid);
            if (grid->parentWidget()) grid->parentWidget()->installEventFilter(this);
            for (int i = 0; i < grid->count(); ++i)
                if (auto* widget = grid->itemAt(i)->widget()) {
                    widget->setAttribute(Qt::WA_LayoutUsesWidgetRect);
                    widget->installEventFilter(this);
                }
        }
        schedule();
    }
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
            || event->type() == QEvent::Show) schedule();
        return false;
    }
private:
    void schedule() {
        if (m_pending) return;
        m_pending = true;
        QTimer::singleShot(0, this, [this] { m_pending = false; align(); });
    }
    void align() {
        int labelWidth = UtilityLayout::LabelWidth;
        int fieldMinimum = UtilityLayout::FieldMinimum;
        for (auto grid : m_grids) {
            if (!grid) continue;
            for (int i = 0; i < grid->count(); ++i) {
                int row, column, rowSpan, columnSpan;
                grid->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
                auto* widget = grid->itemAt(i)->widget();
                if (!widget || columnSpan != 1) continue;
                widget->ensurePolished();
                if (column % 2 == 0)
                    labelWidth = qMax(labelWidth, widget->sizeHint().width());
                else if (widget->sizePolicy().horizontalPolicy() != QSizePolicy::Ignored)
                    fieldMinimum = qMax(fieldMinimum, widget->minimumSizeHint().width());
            }
        }
        labelWidth = UtilityLayout::snap(labelWidth);
        fieldMinimum = UtilityLayout::snap(fieldMinimum);
        for (auto grid : m_grids) {
            if (!grid) continue;
            for (int column = 0; column < grid->columnCount(); ++column) {
                grid->setColumnMinimumWidth(column, column % 2 ? fieldMinimum : labelWidth);
                grid->setColumnStretch(column, column % 2 ? 1 : 0);
            }
            for (int i = 0; i < grid->count(); ++i) {
                int row, column, rowSpan, columnSpan;
                grid->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
                auto* widget = grid->itemAt(i)->widget();
                if (!widget) continue;
                if (column % 2 == 0 && columnSpan == 1) {
                    widget->setFixedWidth(labelWidth);
                    if (auto* label = qobject_cast<QLabel*>(widget))
                        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
                }
                if (column % 2 == 1)
                    if (auto* label = qobject_cast<QLabel*>(widget)) {
                        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                        label->setWordWrap(true);
                    }
                if (!qobject_cast<QLabel*>(widget))
                    grid->setRowMinimumHeight(row, UtilityLayout::ControlHeight);
                // A vertical-only item alignment can cap a numeric field at
                // its size hint and centre it inside its horizontal track.
                // Fields fill the cell; fixed labels and toggles anchor left.
                grid->setAlignment(widget, Qt::Alignment{});
                if ((column % 2 == 0 && columnSpan == 1)
                    || qobject_cast<ArmisticeToggle*>(widget))
                    grid->setAlignment(widget, Qt::AlignLeft | Qt::AlignVCenter);
            }
        }
    }
    QList<QPointer<QGridLayout>> m_grids;
    bool m_pending = false;
};

void alignControlHeights(QWidget* root) {
    for (auto* widget : root->findChildren<QWidget*>()) {
        widget->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        widget->updateGeometry();
        if (widget->objectName() == QStringLiteral("utilityResultDetailsToggle")) continue;
        if (qobject_cast<ArmisticeDropdown*>(widget) || qobject_cast<::QComboBox*>(widget)
            || qobject_cast<QAbstractSpinBox*>(widget) || qobject_cast<QPushButton*>(widget)
            || (qobject_cast<QLineEdit*>(widget)
                && !qobject_cast<QAbstractSpinBox*>(widget->parentWidget())))
            widget->setMinimumHeight(UtilityLayout::ControlHeight);
    }
}

class AdaptiveColumns final : public QObject {
public:
    AdaptiveColumns(QWidget* host, QBoxLayout* layout, int breakpoint)
        : QObject(host), m_layout(layout), m_breakpoint(breakpoint) {
        host->installEventFilter(this);
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
            const bool narrow = static_cast<QWidget*>(watched)->width() < m_breakpoint;
            m_layout->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            for (auto* divider : watched->findChildren<QWidget*>(
                     QStringLiteral("utilityColumnDivider"), Qt::FindDirectChildrenOnly))
                divider->setVisible(!narrow);
        }
        return false;
    }
private:
    QBoxLayout* m_layout;
    int m_breakpoint;
};
#ifdef Q_OS_WIN
QString trustedExplorerPath()
{
    wchar_t windowsDirectory[32768] = {};
    constexpr UINT capacity = static_cast<UINT>(
        sizeof(windowsDirectory) / sizeof(windowsDirectory[0]));
    const UINT length = GetWindowsDirectoryW(
        windowsDirectory, capacity);
    if (length == 0 || length >= capacity)
        return {};

    const QString path = QDir(QString::fromWCharArray(
        windowsDirectory, static_cast<qsizetype>(length)))
                             .filePath(QStringLiteral("explorer.exe"));
    const QFileInfo info(path);
    return info.isFile() && !info.isSymLink()
        ? info.absoluteFilePath()
        : QString();
}
#endif

class DropWell : public QWidget {
public:
    DropWell(const QColor& accent, bool flat = false, QWidget* parent = nullptr)
        : QWidget(parent), m_accent(accent), m_flat(flat) {
        setFixedHeight(72);
        setCursor(Qt::PointingHandCursor);
        setAcceptDrops(false);   // the WINDOW owns drops; well is visual
    }
    void setHot(bool hot) { if (m_hot != hot) { m_hot = hot; update(); } }
    std::function<void()> onClick;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = rect().adjusted(2, 2, -2, -2);
        QColor edge = m_hot ? m_accent : Palette::OBOLUS;
        QColor fill = Expansion::VELUM();
        if (m_hot) fill = QColor(m_accent.red(), m_accent.green(),
                                 m_accent.blue(), 18);
        // Flat mode: tighter 4px corners and a thinner hairline to match the
        // 3px flat inputs/buttons; the dashed edge stays as the drop affordance.
        QPen pen(edge, m_flat ? 1.1 : 1.4, Qt::DashLine);
        pen.setDashPattern({5, 4});
        p.setPen(pen);
        p.setBrush(fill);
        const qreal rad = m_flat ? 4.0 : 10.0;
        p.drawRoundedRect(r, rad, rad);
    }
    void enterEvent(QEnterEvent*) override { setHot(true); }
    void leaveEvent(QEvent*)      override { setHot(false); }
    void mousePressEvent(QMouseEvent* ev) override {
        if (ev->button() == Qt::LeftButton && onClick) onClick();
    }

private:
    QColor m_accent;
    bool   m_hot  = false;
    bool   m_flat = false;
};

/* Single-shot job thread: runs the subclass's execute() and posts the
 * result back. Plain QThread::create keeps the chassis dependency-free
 * (no QtConcurrent module). */
QString humanBytes(qint64 n) {
    double v = (double)n;
    const char* u[] = {"B", "KB", "MB", "GB", "TB"};
    int i = 0;
    while (v >= 1024.0 && i < 4) { v /= 1024.0; ++i; }
    return QString::number(v, 'f', (i == 0) ? 0 : 1) + " " + u[i];
}

/* Fixed-size painted "still-working" spinner. A font glyph (○◐●◑) falls back to
   a proportional font and changes advance width per frame, which jitters the
   status row -- this paints instead, so its bounding box is constant: no bounce.
   Self-animating: spins only while visible (idle when hidden/minimised). */
class HeartbeatSpinner : public QWidget {
public:
    explicit HeartbeatSpinner(const QColor& color, QWidget* parent = nullptr)
        : QWidget(parent), m_color(color) {
        setFixedSize(14, 14);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        m_timer = new QTimer(this);
        m_timer->setInterval(90);
        connect(m_timer, &QTimer::timeout, this,
                [this]() { m_head = (m_head + 1) % N; update(); });
    }
protected:
    void showEvent(QShowEvent*) override { m_timer->start(); }
    void hideEvent(QHideEvent*) override { m_timer->stop(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double cx = width() / 2.0, cy = height() / 2.0;
        const double R  = width() / 2.0 - 2.0;
        constexpr double TAU = 6.283185307179586;
        for (int i = 0; i < N; ++i) {
            const int rel  = (m_head - i + N) % N;             // 0 = bright head
            const double op = 0.16 + 0.84 * (1.0 - rel / double(N));
            QColor col = m_color; col.setAlphaF(op);
            p.setPen(Qt::NoPen); p.setBrush(col);
            const double a = TAU * i / N - TAU / 4.0;           // head at 12 o'clock
            p.drawEllipse(QPointF(cx + R * std::cos(a), cy + R * std::sin(a)), 1.5, 1.5);
        }
    }
private:
    static constexpr int N = 8;
    QColor  m_color;
    int     m_head  = 0;
    QTimer* m_timer = nullptr;
};

// ── Windows taskbar progress + attention-flash (Qt6 dropped QtWinExtras) ──
// Degrades to no-ops off Windows or if the taskbar COM object is unavailable.
#ifdef Q_OS_WIN
ITaskbarList3* tbList() {
    static ITaskbarList3* tb = []() -> ITaskbarList3* {
        ITaskbarList3* t = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr,
                                       CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&t))) && t)
            t->HrInit();
        return t;
    }();
    return tb;
}
// pct: 0..100 = the green fill · -1 = indeterminate pulse · -2 = clear
void taskbarProgress(WId wid, int pct) {
    ITaskbarList3* t = tbList(); if (!t) return;
    HWND h = reinterpret_cast<HWND>(wid);
    if (pct <= -2)    t->SetProgressState(h, TBPF_NOPROGRESS);
    else if (pct < 0) t->SetProgressState(h, TBPF_INDETERMINATE);
    else { t->SetProgressState(h, TBPF_NORMAL);
           t->SetProgressValue(h, (ULONGLONG)qBound(0, pct, 100), 100); }
}
void flashAttention(WId wid) {
    FLASHWINFO fi; ZeroMemory(&fi, sizeof(fi)); fi.cbSize = sizeof(fi);
    fi.hwnd = reinterpret_cast<HWND>(wid);
    fi.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;   // pulse the taskbar until focused
    fi.uCount = 3;
    FlashWindowEx(&fi);
}
#else
void taskbarProgress(WId, int) {}
void flashAttention(WId) {}
#endif

QString canonicalExistingPath(const QString& raw) {
    const QFileInfo info(raw);
    if (!info.exists()) return {};
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty()
        ? QString()
        : QDir::cleanPath(QDir::fromNativeSeparators(canonical));
}

QString canonicalProspectivePath(const QString& raw) {
    const QFileInfo info(raw);
    if (info.exists()) return canonicalExistingPath(raw);
    const QString parent = canonicalExistingPath(info.absolutePath());
    if (parent.isEmpty() || info.fileName().isEmpty()) return {};
    return QDir::cleanPath(QDir(parent).filePath(info.fileName()));
}

bool pathWithin(const QString& root, const QString& candidate,
                bool allowRoot = true) {
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    if (QString::compare(root, candidate, cs) == 0) return allowRoot;
    const QString prefix = root.endsWith('/') ? root : root + '/';
    return candidate.startsWith(prefix, cs);
}
}  // namespace

void UtilityLayout::configure(QLayout* layout, int spacing) {
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
}

void UtilityLayout::alignFormColumns(QWidget* owner, std::initializer_list<QGridLayout*> grids) {
    new FormColumns(owner, grids);
}

/* ── Construction ─────────────────────────────────────────────────── */

ArmisticeUtilityWindow::ArmisticeUtilityWindow(const QString& appName,
                                               const QString& identityLat,
                                               const QString& dropHint,
                                               bool flat,
                                               QWidget* parent)
    : QMainWindow(parent),
      m_appName(appName), m_identityLat(identityLat), m_dropHint(dropHint),
      m_flat(flat) {

    applyApplicationIcon(this);
    setWindowTitle(QStringLiteral("%1 // ARMISTICE UTILITY").arg(appName));
    applyWindowPreset(this, WindowPreset::Compact);
    setMinimumSize(440, 320);
    resize(560, 480);
    setAcceptDrops(true);
    armisticeFramelessSetup(this);
    setStatusBar(nullptr);

    // Flat mode drops the GRADUS identity for argent — and since the well,
    // progress bar, spinner, queue list and action button all read m_accent,
    // this one line cascades the monochrome look across the whole chassis.
    m_accent = m_flat ? Palette::ARGENT : identityColors(m_identityLat).first;

    auto* container = new QWidget;
    setCentralWidget(container);
    container->setStyleSheet(
        QStringLiteral("background-color: %1;").arg(toHex(Palette::STYGIAN)));
    auto* root = new QVBoxLayout(container);
    m_rootLayout = root;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_titleBar = new ArmisticeTitleBar(this, m_appName, m_identityLat, m_flat);
    root->addWidget(m_titleBar);
    connect(m_titleBar, &ArmisticeTitleBar::minimizeClicked, this,
            [this]() { ArmisticeAnim::minimize(this); });
    connect(m_titleBar, &ArmisticeTitleBar::maximizeClicked, this, [this]() {
        if (isMaximized()) ArmisticeAnim::unmaximize(this);
        else               ArmisticeAnim::maximize(this);
    });
    connect(m_titleBar, &ArmisticeTitleBar::closeClicked, this, [this]() {
        /* FLICKER FIX: while a job runs the close is vetoed in closeEvent.
           Running the close FADE in that case dims the window then snaps it
           back when the veto fires = the flicker. So when busy, route straight
           to close() (no fade) and let closeEvent do the cancel-and-defer; the
           real animated close happens in onJobFinished once the worker stops. */
        if (m_busy.load()) { close(); return; }
        ArmisticeAnim::closeFade(this);
    });

    auto* bodyHost = new QWidget;
    auto* body = new QVBoxLayout(bodyHost);
    m_bodyLayout = body;
    bodyHost->installEventFilter(this);
    body->setContentsMargins(UtilityLayout::Section, UtilityLayout::Section,
                             UtilityLayout::Section, UtilityLayout::Gap);
    body->setSpacing(UtilityLayout::Section);
    body->setSizeConstraint(QLayout::SetMinimumSize);
    auto* bodyScroll = new QScrollArea;
    m_bodyScroll = bodyScroll;
    bodyScroll->setObjectName(QStringLiteral("utilityWorkflowScroll"));
    bodyScroll->setWidgetResizable(true);
    bodyScroll->setFrameShape(QFrame::NoFrame);
    bodyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    bodyScroll->setStyleSheet(QStringLiteral("QScrollArea {background:transparent;border:none;}") + scrollBarCss());
    bodyScroll->setWidget(bodyHost);
    root->addWidget(bodyScroll, 1);

    /* The well. */
    auto* well = new DropWell(m_accent, m_flat);
    well->setObjectName(QStringLiteral("utilityInputWell"));
    m_well = well;
    well->onClick = [this]() { onBrowse(); };
    {
        auto* wl = new QVBoxLayout(well);
        wl->setContentsMargins(12, 12, 12, 12);
        wl->addStretch(1);
        m_wellHint = new QLabel(m_dropHint);
        m_wellHint->setWordWrap(true);
        m_wellHint->setAlignment(Qt::AlignCenter);
        m_wellHint->setStyleSheet(QStringLiteral(
            "QLabel { color: %1; font-family: %2; font-size: 12px; "
            "letter-spacing: 2px; background: transparent; border: none; }")
            .arg(toHex(Palette::CINIS)).arg(Fonts::MONO_CHAIN));
        wl->addWidget(m_wellHint);
        m_wellCount = new QLabel;
        m_wellCount->setAlignment(Qt::AlignCenter);
        m_wellCount->setStyleSheet(QStringLiteral(
            "QLabel { color: %1; font-family: %2; font-size: 11px; "
            "background: transparent; border: none; }")
            .arg(toHex(m_accent)).arg(Fonts::MONO_CHAIN));
        m_wellCount->setVisible(false);
        wl->addWidget(m_wellCount);
        wl->addStretch(1);
    }
    body->addWidget(well);

    /* Queue list (single-item removal): appears under the well when non-empty;
       click a row to drop just that one item. (DEL still clears the whole queue.) */
    m_queueList = new QListWidget;
    m_queueList->setObjectName(QStringLiteral("utilityInputQueue"));
    m_queueList->setVisible(false);
    m_queueList->setMaximumHeight(108);
    m_queueList->setFrameShape(QFrame::NoFrame);
    m_queueList->setSelectionMode(QAbstractItemView::NoSelection);
    m_queueList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_queueList->setCursor(Qt::PointingHandCursor);
    m_queueList->setToolTip(QStringLiteral("Click an item to remove it from the queue"));
    m_queueList->setStyleSheet(QStringLiteral(
        "QListWidget { background: transparent; border: none; color: %1; "
        "font-family: %2; font-size: 11px; } "
        "QListWidget::item { padding: 2px 4px; border-radius: 3px; } "
        "QListWidget::item:hover { color: %3; }")
        .arg(toHex(Palette::CINIS)).arg(Fonts::MONO_CHAIN).arg(toHex(m_accent)));
    connect(m_queueList, &QListWidget::itemClicked, this,
            &ArmisticeUtilityWindow::onQueueItemClicked);
    body->addWidget(m_queueList);

    /* Options strip (subclass fills). */
    auto* optionsBox = new QWidget;
    optionsBox->setStyleSheet("background: transparent;");
    m_optionsLay = new QVBoxLayout(optionsBox);
    UtilityLayout::configure(m_optionsLay);
    body->addWidget(optionsBox);

    /* OUTPUT-location row (hidden unless the subclass calls setHasOutputDir).
     * A sticky, browsable destination: tag · target · reset · BROWSE…;
     * default "beside source". */
    m_outputRow = new QWidget;
    m_outputRow->setStyleSheet("background: transparent;");
    {
        auto* ol = new QHBoxLayout(m_outputRow);
        ol->setContentsMargins(0, 0, 0, 0);
        ol->setSpacing(8);
        auto* tag = new QLabel(QStringLiteral("OUTPUT"));
        tag->setFixedWidth(UtilityLayout::LabelWidth);
        m_outputLabel = new QLabel;
        m_outputLabel->setObjectName(QStringLiteral("utilityOutputDestination"));
        tag->setStyleSheet(QStringLiteral(
            "QLabel { color: %1; font-family: %2; font-size: 10px; "
            "letter-spacing: 1px; background: transparent; }")
            .arg(toHex(Palette::OBOLUS)).arg(Fonts::MONO_CHAIN));
        ol->addWidget(tag);
        m_outputLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_outputLabel->setStyleSheet(QStringLiteral(
            "QLabel { color: %1; font-family: %2; font-size: 11px; "
            "background: transparent; }")
            .arg(toHex(Palette::CINIS)).arg(Fonts::MONO_CHAIN));
        ol->addWidget(m_outputLabel, 1);
        m_outputReset = new QPushButton(QStringLiteral("✕"));   // ✕
        m_outputReset->setCursor(Qt::PointingHandCursor);
        m_outputReset->setToolTip(QStringLiteral("Reset to beside-source"));
        m_outputReset->setStyleSheet(ghostButtonCss(m_accent)
            + QStringLiteral("QPushButton { text-align: center; }"));
        connect(m_outputReset, &QPushButton::clicked, this, [this] {
            m_outputDir.clear();
            auto settings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                               QSettings::defaultFormat());
            if (settings) settings->remove(QStringLiteral("outputDir"));
            refreshOutputRow();
        });
        ol->addWidget(m_outputReset);
        m_outputBrowse = new QPushButton(QStringLiteral("CHOOSE FOLDER"));
        m_outputBrowse->setObjectName(QStringLiteral("utilityChooseFolder"));
        m_outputBrowse->setAccessibleName(QStringLiteral("Choose output folder"));
        m_outputBrowse->setCursor(Qt::PointingHandCursor);
        m_outputBrowse->setStyleSheet(ghostButtonCss(m_accent)
            + QStringLiteral("QPushButton { text-align: center; }"));
        connect(m_outputBrowse, &QPushButton::clicked, this,
                &ArmisticeUtilityWindow::onChooseOutputDir);
        ol->addWidget(m_outputBrowse);
    }
    m_outputRow->setVisible(false);

    // Keep the primary action and job feedback visible while options scroll.
    auto* footerHost = new QWidget;
    m_footerHost = footerHost;
    footerHost->installEventFilter(this);
    footerHost->setObjectName(QStringLiteral("utilityActionFooter"));
    auto* footer = new QVBoxLayout(footerHost);
    footer->setContentsMargins(UtilityLayout::Section, UtilityLayout::Gap,
                               UtilityLayout::Section, UtilityLayout::Section);
    footer->setSpacing(UtilityLayout::Gap);
    root->addWidget(footerHost);
    footer->addWidget(m_outputRow);
    /* Action row: ghost BROWSE + accent ACTION. */
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_browseBtn = new QPushButton(QStringLiteral("ADD FILES"));
    m_browseBtn->setFixedWidth(UtilityLayout::LabelWidth);
    m_browseBtn->setObjectName(QStringLiteral("utilityAddFiles"));
    m_browseBtn->setAccessibleName(QStringLiteral("Add input files or folders"));
    m_browseBtn->setCursor(Qt::PointingHandCursor);
    m_browseBtn->setStyleSheet(ghostButtonCss(m_accent)
        + QStringLiteral("QPushButton { text-align: center; }"));
    m_browseBtn->setMinimumHeight(34);
    connect(m_browseBtn, &QPushButton::clicked, this,
            &ArmisticeUtilityWindow::onBrowse);
    row->addWidget(m_browseBtn);
    m_action = new QPushButton(QStringLiteral("RUN"));
    m_action->setObjectName(QStringLiteral("utilityPrimaryAction"));
    m_action->setCursor(Qt::PointingHandCursor);
    m_action->setStyleSheet(m_flat ? flatButtonCss(m_accent) : buttonCss(m_accent));
    m_action->setMinimumHeight(34);
    connect(m_action, &QPushButton::clicked, this,
            &ArmisticeUtilityWindow::onActionClicked);
    row->addWidget(m_action, 1);
    footer->addLayout(row);

    /* Progress + status. Hidden until a job runs. */
    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(6);
    m_progress->setStyleSheet(QStringLiteral(
        "QProgressBar { background: %1; border: none; border-radius: 3px; }"
        "QProgressBar::chunk { background: %2; border-radius: 3px; }")
        .arg(toHex(Palette::OBOLUS)).arg(toHex(m_accent)));
    m_progress->setVisible(false);
    footer->addWidget(m_progress);

    m_statusLine = new QLabel;
    m_statusLine->setStyleSheet(QStringLiteral(
        "QLabel { color: %1; font-family: %2; font-size: 11px; "
        "background: transparent; border: none; }")
        .arg(toHex(Palette::CINIS)).arg(Fonts::MONO_CHAIN));
    m_statusLine->setVisible(false);

    /* Status row: a fixed-size painted spinner (HeartbeatSpinner -- no font-glyph
       advance jitter, so the row never bounces) + the message·clock label. The
       spinner self-animates while visible. */
    m_spinner = new HeartbeatSpinner(m_accent, this);
    m_spinner->setVisible(false);
    auto* statusRow = new QHBoxLayout;
    statusRow->setContentsMargins(0, 0, 0, 0);
    statusRow->setSpacing(8);
    statusRow->addWidget(m_spinner, 0, Qt::AlignVCenter);
    statusRow->addWidget(m_statusLine, 1);
    footer->addLayout(statusRow);

    /* Heartbeat: ticks the elapsed clock + latest message into m_statusLine while
       a job runs (see onHeartbeat); the painted spinner carries the motion.
       Started/stopped by setBusy(). */
    m_heartbeat = new QTimer(this);
    m_heartbeat->setInterval(250);
    connect(m_heartbeat, &QTimer::timeout, this,
            &ArmisticeUtilityWindow::onHeartbeat);

    /* Summary line: result of the last job; clickable when there is an
     * output path (reveals in Explorer). */
    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("utilityResultSummary"));
    m_summary->setTextFormat(Qt::RichText);
    m_summary->setWordWrap(true);
    m_summary->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_summary->setOpenExternalLinks(false);
    m_summary->setStyleSheet(QStringLiteral(
        "QLabel { color: %1; font-family: %2; font-size: 11px; "
        "background: transparent; border: none; }")
        .arg(toHex(Palette::CINIS)).arg(Fonts::MONO_CHAIN));
    connect(m_summary, &QLabel::linkActivated, this, [this](const QString& link) {
        /* The only actionable link is the published path from this result.
           User-controlled summaries and filenames are never link targets. */
        const QUrl outputUrl = QUrl::fromLocalFile(m_lastResult.outputPath);
        if (m_lastResult.outputPath.isEmpty()
            || QUrl(link) != outputUrl || !QFileInfo::exists(outputUrl.toLocalFile()))
            return;
#ifdef Q_OS_WIN
        const QString explorer = trustedExplorerPath();
        if (explorer.isEmpty()) {
            qWarning("ARMISTICE utility could not resolve trusted explorer.exe");
            return;
        }
        if (!QProcess::startDetached(
                explorer,
                { QStringLiteral("/select,%1")
                      .arg(QDir::toNativeSeparators(outputUrl.toLocalFile())) })) {
            qWarning("ARMISTICE utility could not launch explorer.exe");
        }
#else
        Q_UNUSED(link);
#endif
    });
    m_summary->setVisible(false);
    footer->addWidget(m_summary);

    /* Failure-detail disclosure: a "▸ details" toggle revealing a verbose log
       (e.g. a failed process's stderr). Both hidden until a job sets result.detail. */
    m_detailToggle = new QPushButton(QStringLiteral("Show details"));
    m_detailToggle->setObjectName(QStringLiteral("utilityResultDetailsToggle"));
    m_detailToggle->setCursor(Qt::PointingHandCursor);
    m_detailToggle->setFlat(true);
    m_detailToggle->setStyleSheet(QStringLiteral(
        "QPushButton { color: %1; font-family: %2; font-size: 11px; letter-spacing: 1px; "
        "background: transparent; border: none; text-align: left; padding: 0; } "
        "QPushButton:hover { color: %3; }")
        .arg(toHex(Palette::OBOLUS)).arg(Fonts::MONO_CHAIN).arg(toHex(m_accent)));
    m_detailToggle->setVisible(false);
    connect(m_detailToggle, &QPushButton::clicked, this,
            &ArmisticeUtilityWindow::onToggleDetail);
    footer->addWidget(m_detailToggle, 0, Qt::AlignLeft);

    m_detailBox = new QLabel;
    m_detailBox->setObjectName(QStringLiteral("utilityResultDetails"));
    m_detailBox->setTextFormat(Qt::PlainText);
    m_detailBox->setWordWrap(true);
    m_detailBox->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_detailBox->setMaximumHeight(140);
    m_detailBox->setStyleSheet(QStringLiteral(
        "QLabel { color: %1; font-family: %2; font-size: 10px; background: rgba(0,0,0,0.25); "
        "border: 1px solid %3; border-radius: 4px; padding: 6px; }")
        .arg(toHex(Palette::CINIS)).arg(Fonts::MONO_CHAIN).arg(toHex(Palette::OBOLUS)));
    m_detailBox->setVisible(false);
    footer->addWidget(m_detailBox);

    m_toast = new Toast(this);
    m_toast->updateThemeColor(m_accent);

    /* QCoreApplication::exit() can bypass closeEvent entirely (the fleet
       interaction harness deliberately exercises that path).  A utility job
       calls the derived execute() implementation, so letting application
       teardown start before it stops would destroy derived members first.
       aboutToQuit is emitted while the complete derived object is still
       alive; a direct connection makes this the terminal ownership barrier
       for every exit path, not only window close. */
    connect(qApp, &QCoreApplication::aboutToQuit, this,
            &ArmisticeUtilityWindow::drainJob, Qt::DirectConnection);

    installAutoJobHook();

    /* Restore last window geometry (position + size). */
    auto geometrySettings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                              QSettings::defaultFormat());
    const QByteArray geo = geometrySettings
        ? geometrySettings->value(QStringLiteral("geometry")).toByteArray() : QByteArray();
    m_startupFit = ArmisticeGeometry::restore(this, geo) ? StartupFit::Remembered : StartupFit::Centered;
    if (!geometrySettings || geometrySettings->value(QStringLiteral("compactLayoutVersion")).toInt() < 2)
        resize(qMin(width(), 560), height());
    setOptionsExpanding(false);
    scheduleWorkflowFit();
    QTimer::singleShot(0, this, [this, optionsBox] {
        alignControlHeights(optionsBox);
        alignControlHeights(m_footerHost);
        scheduleWorkflowFit();
    });

    /* Passive review only: seed the visible queue and unfold optional UI for
       the existing screenshot harness. No action/job is dispatched and no
       option or output preference is changed. */
    if (qEnvironmentVariableIsSet("ARMISTICE_AUTO_GRAB") && !m_autoJob) {
        QTimer::singleShot(0, this, [this]() {
            const QString input = qEnvironmentVariable("ARMISTICE_AUTO_GRAB_INPUT");
            if (!input.isEmpty() && m_fileInputEnabled)
                enqueuePaths(input.split(QChar('|'), Qt::SkipEmptyParts));
            if (qEnvironmentVariable("ARMISTICE_AUTO_GRAB_EXPAND") == QStringLiteral("1"))
                for (auto* disclosure : findChildren<ArmisticeDisclosure*>())
                    disclosure->setExpanded(true);
        });
    }
}

ArmisticeUtilityWindow::~ArmisticeUtilityWindow() {
    /* Join UNBOUNDED, not wait(8000): a timed-out wait abandons a live
       worker that then writes m_lastResult + invokeMethods `this` on a
       freed object (the QA-swarm UAF). The closeEvent veto below makes
       this path rare (only a hard app-quit while busy), so blocking
       teardown briefly is the correct trade vs. a use-after-free. */
    drainJob();
}

void ArmisticeUtilityWindow::drainJob() {
    m_cancel.store(true);

    /* Hold a guarded local while waiting.  The finished/deleteLater events
       cannot run on the GUI thread during this direct call, but QPointer also
       keeps later destructor calls safe if normal completion already reaped
       the QThread object. */
    const QPointer<QThread> thread = m_jobThread;
    if (thread && thread != QThread::currentThread())
        thread->wait();
}

/* ── Subclass defaults ────────────────────────────────────────────── */

bool ArmisticeUtilityWindow::acceptsPath(const QString&) const { return true; }

QString ArmisticeUtilityWindow::describeQueue(const QStringList& paths) const {
    qint64 bytes = 0;
    for (const QString& p : paths) {
        QFileInfo fi(p);
        if (fi.isFile()) bytes += fi.size();
    }
    if (bytes > 0)
        return QStringLiteral("%1 ITEM%2 · %3")
            .arg(paths.size()).arg(paths.size() == 1 ? "" : "S")
            .arg(humanBytes(bytes));
    return QStringLiteral("%1 ITEM%2")
        .arg(paths.size()).arg(paths.size() == 1 ? "" : "S");
}

void ArmisticeUtilityWindow::setActionLabel(const QString& label) {
    if (!m_busy.load()) m_action->setText(label);
    m_actionLabel = label;
}

void ArmisticeUtilityWindow::setWellVisible(bool on) {
    // Drop the well (and its queue list) for control-panel-style flat
    // utilities that provide their own header in optionsHost() instead.
    m_wellVisible = on;
    if (m_well)      m_well->setVisible(on && m_fileInputEnabled);
    if (m_queueList) m_queueList->setVisible(on && m_fileInputEnabled && !m_queue.isEmpty());
}

void ArmisticeUtilityWindow::setFileInputEnabled(bool on) {
    m_fileInputEnabled = on;
    setAcceptDrops(on);
    if (m_browseBtn) m_browseBtn->setVisible(on);
    setWellVisible(m_wellVisible);
}

void ArmisticeUtilityWindow::setOptionsExpanding(bool on) {
    m_optionsExpanding = on;
    m_bodyLayout->setStretch(2, on ? 1 : 0);
    m_bodyLayout->setAlignment(on ? Qt::Alignment() : Qt::AlignTop);
    m_rootLayout->setStretch(1, on ? 1 : 0);
    m_rootLayout->setAlignment(on ? Qt::Alignment() : Qt::AlignTop);
    if (on) m_bodyScroll->setMaximumHeight(QWIDGETSIZE_MAX);
    scheduleWorkflowFit();
}

bool ArmisticeUtilityWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::LayoutRequest) scheduleWorkflowFit();
    return QMainWindow::eventFilter(watched, event);
}

void ArmisticeUtilityWindow::scheduleWorkflowFit() {
    if (m_fitQueued) return;
    m_fitQueued = true;
    QTimer::singleShot(0, this, [this]() {
        m_fitQueued = false;
        fitWorkflowHeight();
    });
}

void ArmisticeUtilityWindow::fitWorkflowHeight() {
    if (m_optionsExpanding || !m_bodyScroll || !m_footerHost) return;
    const int bodyWidth = qMax(1, m_bodyScroll->viewport()->width());
    const int bodyHeight = m_bodyLayout->hasHeightForWidth()
        ? m_bodyLayout->totalHeightForWidth(bodyWidth)
        : m_bodyLayout->totalSizeHint().height();
    m_bodyScroll->setMaximumHeight(qMax(0, bodyHeight));
    auto* footer = m_footerHost->layout();
    const int footerHeight = footer->hasHeightForWidth()
        ? footer->totalHeightForWidth(qMax(1, centralWidget()->width()))
        : footer->totalSizeHint().height();
    const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
    const int wanted = qBound(minimumHeight(), m_titleBar->height() + bodyHeight + footerHeight + 2,
                             qMax(minimumHeight(), available.height() - 24));
    const bool changed = wanted != m_lastFitHeight;
    m_lastFitHeight = wanted;
    const auto startupFit = m_startupFit;
    m_startupFit = StartupFit::Regular;
    if (startupFit == StartupFit::Remembered) return;

    const QString captureSize = qEnvironmentVariable("ARMISTICE_AUTO_GRAB_SIZE").trimmed().toLower();
    const bool fixedCapture = qEnvironmentVariableIsSet("ARMISTICE_AUTO_GRAB")
        && !captureSize.isEmpty() && captureSize != QStringLiteral("native");
    if (changed && !fixedCapture && !isMaximized() && !isFullScreen()) {
        const int oldHeight = height();
        resize(width(), wanted);
        if (isVisible() && startupFit == StartupFit::Centered)
            move(x(), y() + (oldHeight - height()) / 2);
        if (isVisible() && y() + wanted > available.bottom() - 12)
            move(x(), qMax(available.top() + 12, available.bottom() - wanted - 12));
    }
}

QBoxLayout* ArmisticeUtilityWindow::adaptiveColumns(QWidget* host, int breakpoint) {
    auto* layout = new QBoxLayout(QBoxLayout::LeftToRight, host);
    UtilityLayout::configure(layout, UtilityLayout::Section);
    new AdaptiveColumns(host, layout, breakpoint);
    return layout;
}

// ── OUTPUT LOCATION (sticky + browse) ──────────────────────────────────

void ArmisticeUtilityWindow::setHasOutputDir(bool on) {
    m_hasOutputDir = on;
    if (on) {
        auto settings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                           QSettings::defaultFormat());
        m_outputDir = settings ? settings->value(QStringLiteral("outputDir")).toString() : QString();
        if (!m_outputDir.isEmpty() && !QDir(m_outputDir).exists())
            m_outputDir.clear();   // stale/removed folder -> fall back to beside-source
    }
    if (m_outputRow) m_outputRow->setVisible(on);
    refreshOutputRow();
}

void ArmisticeUtilityWindow::onChooseOutputDir() {
    const QString start = m_outputDir.isEmpty()
        ? (Runtime::isPortable() ? Runtime::portableDirectory(QStringLiteral("exports"))
                                : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
        : m_outputDir;
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Output folder"), start);
    if (dir.isEmpty()) return;
    m_outputDir = dir;
    auto settings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                       QSettings::defaultFormat());
    if (settings) settings->setValue(QStringLiteral("outputDir"), dir);
    refreshOutputRow();
    toast(QStringLiteral("output → %1").arg(QDir::toNativeSeparators(dir)));
}

void ArmisticeUtilityWindow::refreshOutputRow() {
    if (!m_outputLabel) return;
    if (m_outputDir.isEmpty()) {
        m_outputLabel->setText(Runtime::isPortable()
            ? QStringLiteral("↳ portable exports") : QStringLiteral("↳ beside source"));
        m_outputLabel->setToolTip(QString());
        if (m_outputReset) m_outputReset->setVisible(false);
    } else {
        const QString native = QDir::toNativeSeparators(m_outputDir);
        QFontMetrics fm(m_outputLabel->font());
        m_outputLabel->setText(QStringLiteral("↳ ") +
            fm.elidedText(native, Qt::ElideMiddle, 230));
        m_outputLabel->setToolTip(native);
        if (m_outputReset) m_outputReset->setVisible(true);
    }
}

QString ArmisticeUtilityWindow::outDirFor(const QString& sourcePath) const {
    if (m_outputDir.isEmpty())
        return Runtime::isPortable() ? Runtime::portableDirectory(QStringLiteral("exports"))
                                     : QFileInfo(sourcePath).absolutePath();   // beside source
    QDir().mkpath(m_outputDir);                          // ensure chosen dir exists
    return m_outputDir;
}

QString ArmisticeUtilityWindow::outPathFor(const QString& sourcePath,
                                           const QString& fileName) const {
    const QString directory = outDirFor(sourcePath);
    return directory.isEmpty() ? QString() : QDir(directory).filePath(fileName);
}

void ArmisticeUtilityWindow::clearQueue() {
    m_queue.clear();
    refreshWell();
}

void ArmisticeUtilityWindow::enqueuePaths(const QStringList& paths) {
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (!fi.exists()) continue;
        if (fi.isDir() && !m_acceptDirs) continue;
        if (!acceptsPath(fi.absoluteFilePath())) continue;
        if (!m_queue.contains(fi.absoluteFilePath()))
            m_queue << fi.absoluteFilePath();
    }
    refreshWell();
}

void ArmisticeUtilityWindow::toast(const QString& msg, int ms) {
    m_toast->show(msg, ms);
}

/* ── Drag & drop / browse ─────────────────────────────────────────── */

void ArmisticeUtilityWindow::dragEnterEvent(QDragEnterEvent* ev) {
    if (!m_fileInputEnabled || m_busy.load() || !ev->mimeData()->hasUrls()) return;
    static_cast<DropWell*>(m_well)->setHot(true);
    ev->acceptProposedAction();
}

void ArmisticeUtilityWindow::dragLeaveEvent(QDragLeaveEvent* ev) {
    /* QA-swarm: cool the well when a drag aborts (leaves without a
       drop) — otherwise it stays accent-hot until the next hover. */
    static_cast<DropWell*>(m_well)->setHot(false);
    QMainWindow::dragLeaveEvent(ev);
}

void ArmisticeUtilityWindow::dropEvent(QDropEvent* ev) {
    static_cast<DropWell*>(m_well)->setHot(false);
    if (!m_fileInputEnabled || m_busy.load()) return;
    QStringList paths;
    for (const QUrl& u : ev->mimeData()->urls())
        if (u.isLocalFile()) paths << u.toLocalFile();
    enqueuePaths(paths);
    ev->acceptProposedAction();
}

void ArmisticeUtilityWindow::onBrowse() {
    if (!m_fileInputEnabled || m_busy.load()) return;
    QStringList picked;
    if (m_acceptDirs) {
        const QString d = QFileDialog::getExistingDirectory(
            this, QStringLiteral("%1 // SELECT FOLDER").arg(m_appName));
        if (!d.isEmpty()) picked << d;
    } else {
        picked = QFileDialog::getOpenFileNames(
            this, QStringLiteral("%1 // SELECT TARGETS").arg(m_appName));
    }
    enqueuePaths(picked);
}

void ArmisticeUtilityWindow::keyPressEvent(QKeyEvent* ev) {
    if (ev->key() == Qt::Key_Escape) {
        if (m_busy.load()) {
            m_cancel.store(true);
            Armistice::announceStatus(
                this, QStringLiteral("%1 cancellation requested").arg(m_appName));
            return;
        }
        ArmisticeAnim::closeFade(this);
        return;
    }
    if ((ev->key() == Qt::Key_Return || ev->key() == Qt::Key_Enter)
            && !m_busy.load()) {
        onActionClicked();
        return;
    }
    if (ev->key() == Qt::Key_Delete && !m_busy.load()) {
        clearQueue();
        return;
    }
    QMainWindow::keyPressEvent(ev);
}

void ArmisticeUtilityWindow::closeEvent(QCloseEvent* ev) {
    /* VETO CLOSE WHILE BUSY (QA-swarm fix): a stack-allocated window
       (every UTILIS main) closing mid-job destroys derived members
       (e.g. SIGNET's m_tag QString) while the worker thread is still
       reading them — a use-after-free even if the base-dtor wait()
       later succeeds, because derived dtors run FIRST. Instead: cancel,
       defer the close, and let onJobFinished close us once the worker
       has actually stopped touching our members. */
    if (m_busy.load()) {
        m_cancel.store(true);
        m_closeRequested = true;
        Armistice::announceStatus(
            this, QStringLiteral("%1 cancellation requested").arg(m_appName));
        m_jobMsg = QStringLiteral("cancelling — will close when the job stops...");
        if (m_statusLine) m_statusLine->setVisible(true);   // heartbeat renders m_jobMsg
        ev->ignore();
        return;
    }
    auto settings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                       QSettings::defaultFormat());
    if (settings && qEnvironmentVariable("ARMISTICE_NO_PERSIST_GEOMETRY") != QStringLiteral("1")) {
        settings->setValue(QStringLiteral("geometry"), saveGeometry());
        settings->setValue(QStringLiteral("compactLayoutVersion"), 2);
    }
    QMainWindow::closeEvent(ev);
}

/* ── Job lifecycle ────────────────────────────────────────────────── */

void ArmisticeUtilityWindow::onActionClicked() {
    if (m_busy.load()) {           // button doubles as CANCEL while busy
        /* Double-click guard (QA-swarm): a fast second click on the
           action button would otherwise cancel the job the first click
           just started. Ignore cancel intents in the first 400ms. */
        if (m_jobClock.isValid() && m_jobClock.elapsed() < 400) return;
        m_cancel.store(true);
        Armistice::announceStatus(
            this, QStringLiteral("%1 cancellation requested").arg(m_appName));
        m_jobMsg = QStringLiteral("cancelling...");   // heartbeat renders it
        return;
    }
    if (m_requiresQueue && m_queue.isEmpty()) {
        toast(QStringLiteral("Drop something in the well first."));
        return;
    }
    startJob(m_queue);
}

void ArmisticeUtilityWindow::startJob(const QStringList& paths) {
    if (m_busy.load() || m_jobThread) return;   // no double-start (QA-swarm)
    willStartJob();                // GUI-thread option snapshot
    if (!confirmStartJob(paths)) {
        Armistice::announceStatus(
            this, QStringLiteral("%1 cancelled; no changes made").arg(m_appName));
        return;
    }
    m_cancel.store(false);
    m_busy.store(true);
    m_jobClock.restart();
    setBusy(true);
    Armistice::announceStatus(
        this, QStringLiteral("%1 started").arg(m_appName));

    ProgressFn progress = [this](int pct, const QString& line) {
        QMetaObject::invokeMethod(this, "onJobProgress", Qt::QueuedConnection,
                                  Q_ARG(int, pct), Q_ARG(QString, line));
    };

    m_jobThread = QThread::create([this, paths, progress]() {
        UtilityResult r;
        try {
            r = execute(paths, progress);
        } catch (const std::exception& e) {
            r.ok = false;
            r.summary = QStringLiteral("exception: %1").arg(e.what());
        } catch (...) {
            r.ok = false;
            r.summary = QStringLiteral("unknown exception");
        }
        m_lastResult = r;
        QMetaObject::invokeMethod(this, "onJobFinished", Qt::QueuedConnection);
    });
    m_jobThread->setParent(this);
    connect(m_jobThread, &QThread::finished, m_jobThread,
            &QObject::deleteLater);
    m_jobThread->start();
}

void ArmisticeUtilityWindow::onJobProgress(int pct, const QString& line) {
    if (pct >= 0) {
        m_progress->setRange(0, 100);
        m_progress->setValue(qBound(0, pct, 100));
    } else {
        m_progress->setRange(0, 0);   // indeterminate
    }
    m_lastPct = pct;
    taskbarProgress(winId(), pct);          // mirror onto the taskbar icon
    if (!line.isEmpty()) m_jobMsg = line;   // the heartbeat renders it (with spinner+clock)
}

void ArmisticeUtilityWindow::onHeartbeat() {
    /* The painted spinner (m_spinner) carries the motion; this just keeps the
       latest message + an elapsed mm:ss clock ticking, so a long single
       operation never reads as stalled. No font glyph here, and mm:ss is
       fixed-width -> the row can't bounce. (\xC2\xB7 = the · separator.) */
    const qint64 ms = m_jobClock.isValid() ? m_jobClock.elapsed() : 0;
    auto mmss = [](qint64 s) {
        return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
    };
    const QString msg = m_jobMsg.isEmpty() ? QStringLiteral("working") : m_jobMsg;
    QString line = QStringLiteral("%1   \xC2\xB7   %2").arg(msg, mmss(ms / 1000));
    // ETA: once there's a real % and enough elapsed for the estimate to settle.
    if (m_lastPct >= 2 && m_lastPct < 100 && ms > 1500) {
        const qint64 etaMs = (qint64)((ms / (double)m_lastPct) * (100 - m_lastPct));
        line += QStringLiteral("   \xC2\xB7   ~%1 left").arg(mmss(etaMs / 1000));
    }
    m_statusLine->setText(line);
}

void ArmisticeUtilityWindow::onJobFinished() {
    m_jobThread = nullptr;
    m_busy.store(false);
    setBusy(false);

    const UtilityResult r = m_lastResult;
    QString summary = QStringLiteral("%1 %2")
        .arg(r.ok ? QStringLiteral("[+]") : QStringLiteral("[!]"),
             r.summary.toHtmlEscaped());
    if (!r.outputPath.isEmpty()) {
        const QString outputUrl = QUrl::fromLocalFile(r.outputPath)
                                      .toString(QUrl::FullyEncoded).toHtmlEscaped();
        summary += QStringLiteral("   <a href=\"%1\" style=\"color:%2;\">REVEAL</a>")
                       .arg(outputUrl, toHex(m_accent));
    }
    m_summary->setText(summary);
    if (r.ok) {
        toast(QStringLiteral("Done."));
        Armistice::announceStatus(
            this, QStringLiteral("%1 completed").arg(m_appName));
        clearQueue();
    } else {
        toast(QStringLiteral("Failed — see summary."), 3000);
        if (m_cancel.load()) {
            Armistice::announceStatus(
                this, QStringLiteral("%1 canceled").arg(m_appName));
        } else {
            Armistice::announceStatus(
                this, QStringLiteral("%1 failed. See summary").arg(m_appName),
                Armistice::AnnouncementPoliteness::Assertive);
        }
    }
    m_summary->setVisible(true);

    /* Verbose log (e.g. a failed process's stderr) behind a "details" toggle. */
    if (m_detailToggle) {
        m_detailText = r.detail.trimmed();
        const bool has = !m_detailText.isEmpty();
        m_detailToggle->setVisible(has);
        if (has) m_detailToggle->setText(QStringLiteral("\xE2\x96\xB8 details"));   // ▸
        if (m_detailBox) m_detailBox->setVisible(false);
    }

    /* Finished while you were tabbed away? Pulse the taskbar so you notice. */
    if (!isActiveWindow()) flashAttention(winId());

    /* AUTO_JOB: verdict file + quit, mirroring the AUTO_CHAT contract. */
    if (m_autoJob) {
        bool verdictWritten = false;
        if (!m_autoJobOut.isEmpty()) {
            QByteArray verdict =
                (r.ok ? QStringLiteral("OK %1\n").arg(r.summary)
                      : QStringLiteral("ERROR %1\n").arg(r.summary)).toUtf8();
            if (!r.outputPath.isEmpty())
                verdict.append(("OUTPUT " + r.outputPath + "\n").toUtf8());
            const AtomicWriteResult receipt =
                writeFileAtomically(m_autoJobOut, verdict);
            verdictWritten = receipt.ok;
            if (!receipt) {
                qCritical("AUTO_JOB verdict write failed for '%s': %s",
                          qUtf8Printable(m_autoJobOut),
                          qUtf8Printable(receipt.error));
            }
        }
        const int exitCode = verdictWritten ? 0 : 74;
        QTimer::singleShot(150, qApp, [exitCode]() {
            QCoreApplication::exit(exitCode);
        });
    }

    /* A close requested mid-job (vetoed in closeEvent) is now safe: the
       worker has stopped, no member is in flight. */
    if (m_closeRequested) {
        m_closeRequested = false;
        ArmisticeAnim::closeFade(this);   // deferred close: now safe + animated (worker stopped)
    }
}

void ArmisticeUtilityWindow::setBusy(bool busy) {
    m_action->setText(busy ? QStringLiteral("CANCEL  (ESC)") : m_actionLabel);
    m_browseBtn->setEnabled(!busy);
    if (m_outputBrowse) m_outputBrowse->setEnabled(!busy);
    if (m_outputReset)  m_outputReset->setEnabled(!busy);
    m_progress->setVisible(busy);
    if (busy) {
        m_progress->setValue(0);
        m_statusLine->setText(QString());
        m_summary->setVisible(false);
        if (m_detailToggle) m_detailToggle->setVisible(false);
        if (m_detailBox)    m_detailBox->setVisible(false);
        m_jobMsg.clear();
        m_lastPct = -1;
        m_heartbeat->start();
        onHeartbeat();                  // paint the clock immediately (no 250ms blank)
        taskbarProgress(winId(), -1);   // indeterminate until the first real %
    } else {
        m_heartbeat->stop();
        taskbarProgress(winId(), -2);   // clear the taskbar fill
    }
    m_spinner->setVisible(busy);     // self-animates on show
    m_statusLine->setVisible(busy);
    if (m_queueList) m_queueList->setEnabled(!busy);   // no editing the queue mid-job
}

void ArmisticeUtilityWindow::refreshWell() {
    const bool has = !m_queue.isEmpty();
    m_well->setFixedHeight(has ? 64 : 72);
    m_wellCount->setVisible(has);
    if (has) m_wellCount->setText(describeQueue(m_queue));
    m_wellHint->setText(has
        ? QStringLiteral("DROP MORE · DEL CLEARS · ENTER RUNS")
        : m_dropHint);
    if (m_queueList) {
        m_queueList->clear();
        for (const QString& p : m_queue) {
            auto* it = new QListWidgetItem(
                QStringLiteral("\xE2\x9C\x95  ") + QFileInfo(p).fileName());   // ✕  name
            it->setToolTip(p);
            it->setData(Qt::UserRole, p);
            m_queueList->addItem(it);
        }
        const int visibleRows = qMin(4, static_cast<int>(m_queue.size()));
        const int rowHeight = qMax(22, m_queueList->sizeHintForRow(0));
        m_queueList->setFixedHeight(visibleRows * rowHeight + 4);
        m_queueList->setVisible(has && m_wellVisible && m_fileInputEnabled);
    }
}

void ArmisticeUtilityWindow::onQueueItemClicked(QListWidgetItem* it) {
    if (!it || m_busy.load()) return;
    m_queue.removeAll(it->data(Qt::UserRole).toString());
    refreshWell();
}

void ArmisticeUtilityWindow::onToggleDetail() {
    if (!m_detailBox) return;
    const bool show = !m_detailBox->isVisible();
    if (show) {
        QStringList lines = m_detailText.split(QChar('\n'));
        if (lines.size() > 24) lines = lines.mid(lines.size() - 24);   // tail of a long log
        m_detailBox->setText(lines.join(QChar('\n')));
    }
    m_detailBox->setVisible(show);
    m_detailToggle->setText(show ? QStringLiteral("Hide details") : QStringLiteral("Show details"));
}

void ArmisticeUtilityWindow::persistOption(ArmisticeDropdown* box, const QString& key) {
    if (!box) return;
    const QString skey = QStringLiteral("opt_") + key;
    auto settings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                       QSettings::defaultFormat());
    if (!settings) return;
    const int declaredDefault = box->currentIndex();
    bool converted = false;
    const int saved = settings->value(skey).toInt(&converted);
    if (converted && saved >= 0 && saved < box->count()) {
        box->setCurrentIndex(saved);
    } else if (settings->contains(skey)) {
        /* Stale/corrupt indices must not leave QComboBox at -1 or let each
           consumer invent a different fallback.  Preserve the app-declared
           current selection and normalize the durable value once. */
        settings->setValue(skey, declaredDefault);
    }
    connect(box, &ArmisticeDropdown::currentIndexChanged, this, [this, skey](int idx) {
        auto settings = Runtime::settings(QStringLiteral("Armistice"), m_appName,
                                           QSettings::defaultFormat());
        if (settings) settings->setValue(skey, idx);
    });
}

/* ── ARMISTICE_AUTO_JOB (headless functional smoke) ───────────────────
 * Production binaries retain this integration seam, so variable presence
 * alone is never authority to mutate a path. A valid run requires a dedicated
 * armistice_auto_job_* directory under TEMP, a >=32-character nonce matching
 * its .armistice_auto_job_token marker, one or more existing inputs confined
 * to that root, and a confined verdict path. Test-only mode overrides and
 * confirmation bypasses are additionally gated on isAutoJob(). */
void ArmisticeUtilityWindow::installAutoJobHook() {
    if (!qEnvironmentVariableIsSet("ARMISTICE_AUTO_JOB")) return;

    const QString spec = qEnvironmentVariable("ARMISTICE_AUTO_JOB");
    const QString requestedRoot = qEnvironmentVariable("ARMISTICE_AUTO_JOB_ROOT");
    const QString suppliedToken = qEnvironmentVariable("ARMISTICE_AUTO_JOB_TOKEN").trimmed();
    const QString requestedOut = qEnvironmentVariable("ARMISTICE_AUTO_JOB_OUT");

    const QString root = canonicalExistingPath(requestedRoot);
    const QString tempRoot = canonicalExistingPath(
        QStandardPaths::writableLocation(QStandardPaths::TempLocation));
    QString safeOut;
    QString error;

    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        error = QStringLiteral("AUTO_JOB root is missing or not a real directory");
    } else if (tempRoot.isEmpty() || !pathWithin(tempRoot, root, false)) {
        error = QStringLiteral("AUTO_JOB root must be a dedicated child of the system temp directory");
    } else if (!QFileInfo(root).fileName().startsWith(
                   QStringLiteral("armistice_auto_job_"), Qt::CaseInsensitive)) {
        error = QStringLiteral("AUTO_JOB root name must begin with armistice_auto_job_");
    } else {
        const QString candidateOut = canonicalProspectivePath(requestedOut);
        if (candidateOut.isEmpty() || !pathWithin(root, candidateOut))
            error = QStringLiteral("AUTO_JOB verdict path escapes the harness root");
        else
            safeOut = candidateOut;
    }

    const QString markerPath = root.isEmpty()
        ? QString()
        : QDir(root).filePath(QStringLiteral(".armistice_auto_job_token"));
    if (error.isEmpty()) {
        const QString markerCanonical = canonicalExistingPath(markerPath);
        QFile marker(markerPath);
        if (suppliedToken.size() < 32 || markerCanonical.isEmpty()
            || !pathWithin(root, markerCanonical)
            || !marker.open(QIODevice::ReadOnly)
            || QString::fromUtf8(marker.readAll()).trimmed() != suppliedToken) {
            error = QStringLiteral("AUTO_JOB nonce is missing or does not match its root marker");
        }
    }

    QStringList paths;
    if (error.isEmpty()) {
        for (const QString& raw : spec.split(';', Qt::SkipEmptyParts)) {
            const QString trimmed = raw.trimmed();
            const QString canonical = canonicalExistingPath(trimmed);
            if (canonical.isEmpty() || !pathWithin(root, canonical)) {
                error = QStringLiteral("AUTO_JOB input escapes the harness root: %1")
                            .arg(trimmed);
                break;
            }
            paths << canonical;
        }
        if (paths.isEmpty() && error.isEmpty())
            error = QStringLiteral("AUTO_JOB requires at least one confined input");
    }

    if (!error.isEmpty()) {
        const QByteArray verdict = QStringLiteral("ERROR %1\n").arg(error).toUtf8();
        bool receiptOk = safeOut.isEmpty();
        if (!safeOut.isEmpty()) {
            const AtomicWriteResult receipt = writeFileAtomically(safeOut, verdict);
            receiptOk = receipt.ok;
            if (!receipt) {
                qCritical("AUTO_JOB rejection verdict write failed: %s",
                          qUtf8Printable(receipt.error));
            }
        }
        std::fprintf(stderr, "ARMISTICE AUTO_JOB rejected: %s\n",
                     error.toUtf8().constData());
        const int exitCode = receiptOk ? 64 : 74;
        QTimer::singleShot(100, qApp, [exitCode]() {
            QCoreApplication::exit(exitCode);
        });
        return;
    }

    m_autoJob = true;
    m_autoJobRoot = root;
    m_autoJobOut = safeOut;
    /* Prevent a sticky user-selected output directory from carrying a test
     * artifact outside the confined harness root. */
    m_outputDir = root;

    QTimer::singleShot(600, this, [this, paths]() {
        enqueuePaths(paths);
        if (m_requiresQueue && m_queue.isEmpty()) {
            bool receiptOk = false;
            if (!m_autoJobOut.isEmpty()) {
                const AtomicWriteResult receipt = writeFileAtomically(
                    m_autoJobOut,
                    QByteArrayLiteral("ERROR no valid inputs reached the queue\n"));
                receiptOk = receipt.ok;
                if (!receipt) {
                    qCritical("AUTO_JOB empty-queue verdict write failed: %s",
                              qUtf8Printable(receipt.error));
                }
            }
            const int exitCode = receiptOk ? 1 : 74;
            QTimer::singleShot(100, qApp, [exitCode]() {
                QCoreApplication::exit(exitCode);
            });
            return;
        }
        startJob(m_queue);
    });
}

}  // namespace Armistice
