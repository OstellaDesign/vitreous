/*
 * ARMISTICE LAUNCHER -- Implementation
 * The phyllotactic bloom: golden-angle spiral + Cosmopoiesis distortion.
 */

#include "armistice/armistice_launcher.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_chrome.h"
#include "armistice/armistice_startup_trace.h"
#include "armistice/armistice_motion.h"
#include <QPainter>
#include <QPainterPath>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <QApplication>
#include <QIcon>
#include <QFileInfo>
#include <QFile>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <cmath>

// Identity-derived button colors -- computed in constructor from C1/C2
// Replaces hardcoded INTERPRES theme with identity-aware tints

ArmisticeLauncher::ArmisticeLauncher(
    const QString& title, const QString& subtitle,
    const QString& identityLat, const QString& launchText,
    QWidget* parent)
    : QMainWindow(parent), m_identityLat(identityLat.toUpper())
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);

    Armistice::loadBundledFonts();  // qrc Inter -> the gradient title resolves Inter (incl. Black)

    // Headless harnesses: ARMISTICE_AUTO_GRAB (contact-sheet grab),
    // ARMISTICE_AUTO_EXERCISE (interaction gauntlet), or
    // ARMISTICE_AUTO_CHAT (twins chat smoke) -- any of them skips the
    // splash and advances straight into the app so its main window can be
    // driven (the harness logic lives in armisticeFramelessSetup / the
    // twins' studio ctors). Fires once the event loop starts -- by then
    // main() has connected launched() and the derived launchAction()
    // resolves. NB: launchers that open a file/pick dialog in
    // launchAction (vitreous) are driven via direct file args instead.
    if (qEnvironmentVariableIsSet("ARMISTICE_AUTO_GRAB") ||
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_EXERCISE") ||
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_CHAT") ||
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_CHAT_SCRIPT")) {
        QTimer::singleShot(350, this, [this]() { launchAction(); });
    }

    // Identity colors: INTERPRES = FULMEN / VISCERA
    // Resolve identity colors from GRADUS
    const auto& gradus = Armistice::gradusAlchymiae();
    if (gradus.contains(m_identityLat)) {
        auto pair = gradus.value(m_identityLat);
        m_c1 = pair.first;
        m_c2 = pair.second;
    } else {
        m_c1 = Armistice::Palette::FULMEN;
        m_c2 = Armistice::Palette::VISCERA;
    }

    // Derive button colors from identity: blend STYGIAN toward C1/C2
    // This tints the buttons toward the bloom's color palette
    auto stygian = Armistice::Palette::STYGIAN;
    auto rubedo = Armistice::Palette::RUBEDO;
    m_btnRest    = Armistice::blend(stygian, m_c1, 0.15);  // 15% C1 tint
    m_btnHover   = Armistice::blend(stygian, m_c1, 0.28);  // deeper on hover
    m_orgBorder  = Armistice::blend(stygian, m_c2, 0.10);  // C2-tinted border
    m_orgHover   = Armistice::blend(stygian, m_c2, 0.12);  // C2-tinted hover border
    m_quitHover  = Armistice::blend(stygian, rubedo, 0.15);
    m_quitPressed = Armistice::blend(stygian, rubedo, 0.25);

    // Seed bloom parameters from identity string
    int asciiSum = 0;
    for (const QChar& ch : m_identityLat)
        asciiSum += ch.unicode();

    int kComplex = m_identityLat.length() + (asciiSum % 13);
    m_kPetals = (asciiSum % 7) + 3;
    m_localAlpha = F_FERRITE * (1.0 + (asciiSum % 11) / 100.0);
    m_localMu = H_DECAY * (kComplex / 10.0);
    m_localEps = DELTA_ENT * m_kPetals;
    m_localHum = OMEGA_HUM * (1.0 + (asciiSum % 5) / 50.0);

    m_baseTitleText = title;

    // Window setup
    resize(650, 420);
    setWindowFlags(Qt::FramelessWindowHint | Qt::Window);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_NoSystemBackground, false);
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor("#050404"));
    setPalette(pal);
    setFocusPolicy(Qt::StrongFocus);

    // Icon resolution. Both the launcher BLOOM widget and the app default
    // get the per-app icon (e.g. asterion.ico) — argentum is only the
    // fleet fallback when no named .ico exists. Previously the bloom
    // always showed argentum and only the post-bloom window picked up the
    // per-app icon, which made the taskbar flash silver during launch
    // and gave the impression of a stale icon. Bug bit us 2026-04-26.
    //
    // Resolution order:
    //   1. ARMISTICE_ICON env var (explicit override)
    //   2. <exe_basename>.ico in FERRUM/CORE/ico/  (named per-app match)
    //   3. argentum.ico (fleet fallback)
    {
        const QString icoDir = "C:/ARMISTICE/FERRUM/CORE/ico/";
        const QString argentumPath = icoDir + "argentum.ico";

        QString appIconPath = QString::fromUtf8(qgetenv("ARMISTICE_ICON"));
        if (appIconPath.isEmpty() || !QFile::exists(appIconPath)) {
            const QString exeName =
                QFileInfo(QCoreApplication::applicationFilePath())
                    .baseName().toLower();
            const QString namedPath = icoDir + exeName + ".ico";
            appIconPath = QFile::exists(namedPath) ? namedPath : argentumPath;
        }

        if (QFile::exists(appIconPath)) {
            QIcon icon(appIconPath);
            setWindowIcon(icon);                 // launcher widget
            if (auto* app = qApp)
                app->setWindowIcon(icon);        // app default — covers
                                                 // every window the app
                                                 // opens after the bloom
        }
    }

    // Build UI (hidden during bloom)
    buildUi(title, subtitle, launchText);

    // Hide central widget during bloom
    m_centralOpacity = new QGraphicsOpacityEffect(m_centralWidget);
    m_centralOpacity->setOpacity(0.0);
    m_centralWidget->setGraphicsEffect(m_centralOpacity);

    // One parent-owned timer per stage; hidden launchers do no decorative work.
    m_bloomTimer = new QTimer(this);
    m_bloomTimer->setObjectName(QStringLiteral("launcherBloomTimer"));
    m_bloomTimer->setInterval(35);  // 28.6 FPS
    connect(m_bloomTimer, &QTimer::timeout, this, &ArmisticeLauncher::tickBloom);
    m_fadeTimer = new QTimer(this);
    m_fadeTimer->setObjectName(QStringLiteral("launcherFadeTimer"));
    m_fadeTimer->setInterval(20);  // matches the Python entrance fade
    connect(m_fadeTimer, &QTimer::timeout, this, &ArmisticeLauncher::tickFadeIn);
    m_pulseTimer = new QTimer(this);
    m_pulseTimer->setObjectName(QStringLiteral("launcherPulseTimer"));
    m_pulseTimer->setInterval(50);
    connect(m_pulseTimer, &QTimer::timeout, this, &ArmisticeLauncher::tickPulse);

    /* FLEET DEV/VERIFY ESCAPE HATCH -- boot straight into the studio, skipping
     * the bloom splash, when launched with `--no-launcher` (or the env var
     * ARMISTICE_NO_LAUNCHER=1). launchAction() is exactly what the [1] button /
     * key fires; we defer it to the next event-loop tick so main()'s
     * launched->studio connection is live and show() has already run. Gated on
     * the flag, so the default interactive behaviour is byte-for-byte unchanged.
     * This is what lets screenshot/verify scripts grab the studio directly
     * instead of fighting the launcher->studio window handoff. */
    if (QCoreApplication::arguments().contains(QStringLiteral("--no-launcher"))
        || qEnvironmentVariableIsSet("ARMISTICE_NO_LAUNCHER")) {
        QTimer::singleShot(0, this, [this]{ launchAction(); });
    }

    Armistice::installStartupTrace(
        this, Armistice::StartupSurface::Launcher);
    if (Armistice::startupTraceEnabled()) {
        connect(this, &ArmisticeLauncher::launched, this,
                []() {
                    Armistice::markStartupPhase(
                        QStringLiteral("payload_requested"));
                },
                Qt::DirectConnection);
    }
    m_animationObserver = Armistice::observeWidgetAnimationState(
        this, [this]() { syncMotionState(); });
    syncMotionState();
}

void ArmisticeLauncher::buildUi(const QString& title, const QString& subtitle,
                                 const QString& launchText) {
    using namespace Armistice;

    // -- Global stylesheet -- identity-derived button colors --
    auto or_c = m_orgBorder;
    auto oh_c = m_orgHover;

    // Global stylesheet -- only labels. Buttons are styled per-widget.
    setStyleSheet(QString(
        "QLabel {"
        "  font-family: 'JetBrains Mono', 'Consolas', monospace;"
        "  color: %1;"
        "}")
        .arg(toHex(Theme::TEXT))
    );

    m_centralWidget = new QWidget(this);
    setCentralWidget(m_centralWidget);

    auto* layout = new QVBoxLayout(m_centralWidget);
    layout->setContentsMargins(60, 40, 60, 40);  // EXACT Python values
    layout->setSpacing(15);

    layout->addStretch();

    // Title (gradient HTML) -- matches Python: 20px bold, 2px letter-spacing
    m_titleLabel = new QLabel(this);
    m_titleLabel->setObjectName(QStringLiteral("launcherTitleLabel"));
    m_titleLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel->setTextFormat(Qt::RichText);
    m_titleLabel->setText(gradientHtml(title));
    m_titleLabel->setStyleSheet("background: transparent;");
    layout->addWidget(m_titleLabel);

    // Subtitle (the gradus identity line) -- DIM, 11px, 1px tracking, now BOLD
    // in Inter to give the identity below the title more presence.
    auto* sub = new QLabel(
        QString("<div style='color: %1; font-size: 11px; letter-spacing: 1px; "
                "font-weight: 700; font-family: Inter, \"Segoe UI\", sans-serif;'>%2</div>")
            .arg(toHex(Theme::DIM), subtitle),
        this);
    sub->setAlignment(Qt::AlignCenter);
    sub->setTextFormat(Qt::RichText);
    sub->setStyleSheet("background: transparent;");
    layout->addWidget(sub);

    // Divider -- matches Python: 1px height, BORDER background
    layout->addSpacing(5);
    auto* divider = new QFrame(this);
    divider->setFixedHeight(1);
    divider->setStyleSheet(QString("background-color: %1;").arg(toHex(Theme::BORDER)));
    layout->addWidget(divider);
    layout->addSpacing(10);

    // Status -- matches Python: two lines, 12px, centered
    auto* status = new QLabel(
        QString("SYSTEM STATUS: <span style='color:%1;'>ONLINE</span><br>"
                "DAEMON: <span style='color:%2;'>IDLE</span>")
            .arg(toHex(Palette::VENENUM), toHex(m_c2)),
        this);
    status->setAlignment(Qt::AlignCenter);
    status->setTextFormat(Qt::RichText);
    status->setStyleSheet("font-size: 12px; line-height: 1.5; background: transparent;");
    layout->addWidget(status);
    layout->addSpacing(20);

    // Launch button -- canonical brushed metal, retaining compact launcher type.
    m_btnLoad = new QPushButton(launchText, this);
    m_btnLoad->setStyleSheet(buttonCss(m_c1) + QStringLiteral(
        "QPushButton {"
        "  padding: 12px 16px;"
        "  min-height: 0px;"
        "  font-family: 'Inter Demi', 'Inter', sans-serif;"
        "  font-size: 11px; font-weight: 700;"
        "  letter-spacing: 2px;"
        "  text-transform: uppercase;"
        "}"));
    connect(m_btnLoad, &QPushButton::clicked, this, &ArmisticeLauncher::launchAction);
    layout->addWidget(m_btnLoad);

    // Quit button -- small DIM text, no border at rest, RUBEDO stroke on hover
    m_btnQuit = new QPushButton("[Q] TERMINATE SESSION", this);
    m_btnQuit->setStyleSheet(QString(
        "QPushButton {"
        "  color: %1;"
        "  background-color: transparent;"
        "  border: 1px solid transparent;"
        "  border-left: 2px solid transparent;"
        "  border-radius: 3px;"
        "  padding: 6px 16px;"
        "  font-family: 'Inter Demi', 'Inter', sans-serif;"
        "  font-size: 9px; font-weight: 700;"
        "  letter-spacing: 2px;"
        "  text-transform: uppercase;"
        "}"
        "QPushButton:hover {"
        "  color: %2;"
        "  border: 1px solid rgba(255,17,6,60);"
        "  border-left: 2px solid rgba(255,17,6,90);"
        "}"
        "QPushButton:pressed {"
        "  border: 1px solid rgba(255,17,6,120);"
        "  border-top: 1px solid rgba(0,0,0,77);"
        "}")
        .arg(toHex(Theme::DIM), toHex(Theme::TEXT))
    );
    connect(m_btnQuit, &QPushButton::clicked, this, &QMainWindow::close);
    layout->addWidget(m_btnQuit);

    // No hand cursor during bloom -- set after fade completes

    layout->addStretch();

    // Footer -- matches Python: DIM, 10px
    auto* foot = new QLabel(
        QString("<span style='color:%1;'>PID %2 :: READY</span>")
            .arg(toHex(Theme::DIM))
            .arg(QApplication::applicationPid()),
        this);
    foot->setAlignment(Qt::AlignCenter);
    foot->setTextFormat(Qt::RichText);
    foot->setStyleSheet("font-size: 10px; background: transparent;");
    layout->addWidget(foot);
}

QString ArmisticeLauncher::gradientHtml(const QString& text, double alpha) const {
    // Matches Python: font-size: 20px, font-weight: bold, letter-spacing: 2px
    QString html;
    int len = text.length();
    for (int i = 0; i < len; ++i) {
        QChar ch = text[i];
        if (ch == ' ') { html += " "; continue; }
        double ratio = (len > 1) ? static_cast<double>(i) / (len - 1) : 0.0;
        int r = static_cast<int>(m_c1.red()   * (1 - ratio) + m_c2.red()   * ratio);
        int g = static_cast<int>(m_c1.green() * (1 - ratio) + m_c2.green() * ratio);
        int b = static_cast<int>(m_c1.blue()  * (1 - ratio) + m_c2.blue()  * ratio);
        html += QString("<span style='color: rgba(%1,%2,%3,%4);'>%5</span>")
                    .arg(r).arg(g).arg(b).arg(alpha).arg(ch);
    }
    // Title stays bold (700) in Inter (qrc-bundled via loadBundledFonts).
    return QString("<div style='font-size: 20px; font-weight: 700; letter-spacing: 2px; "
                   "font-family: Inter, \"Segoe UI\", sans-serif;'>%1</div>")
            .arg(html);
}

// ── Bloom Animation ────────────────────────────────────────────────────

void ArmisticeLauncher::finishEntrance() {
    const bool changed = m_animActive || m_fadeVal < 1.0 || m_titleAlphaKey != 256;
    m_animFrame = ANIM_MAX;
    m_animActive = false;
    m_fadeVal = 1.0;
    m_centralOpacity->setOpacity(1.0);
    // A finished entrance no longer needs an offscreen composition pass.
    m_centralOpacity->setEnabled(false);
    if (m_btnLoad) m_btnLoad->setCursor(Qt::PointingHandCursor);
    if (m_btnQuit) m_btnQuit->setCursor(Qt::PointingHandCursor);
    if (m_titleLabel && m_titleAlphaKey != 256) {
        m_titleLabel->setText(gradientHtml(m_baseTitleText));
        m_titleAlphaKey = 256;
    }
    if (changed) update();
}

void ArmisticeLauncher::syncMotionState() {
    if (!m_bloomTimer || !m_fadeTimer || !m_pulseTimer || !m_centralOpacity)
        return;
    if (Armistice::prefersReducedMotion()) {
        m_bloomTimer->stop();
        m_fadeTimer->stop();
        m_pulseTimer->stop();
        finishEntrance();
        return;
    }
    const bool allowed = Armistice::widgetAnimationAllowed(this);
    const auto run = [](QTimer* timer, bool active) {
        if (!active) timer->stop();
        else if (!timer->isActive()) timer->start();
    };
    run(m_bloomTimer, allowed && m_animActive);
    run(m_fadeTimer, allowed && !m_animActive && m_fadeVal < 1.0);
    run(m_pulseTimer, allowed && !m_animActive && m_fadeVal >= 1.0);
}

void ArmisticeLauncher::tickBloom() {
    if (!Armistice::widgetAnimationAllowed(this) || !m_animActive) {
        syncMotionState();
        return;
    }
    m_animFrame++;
    update();
    if (m_animFrame >= ANIM_MAX) {
        m_bloomTimer->stop();
        m_animActive = false;
        syncMotionState();
    }
}

void ArmisticeLauncher::tickFadeIn() {
    if (!Armistice::widgetAnimationAllowed(this) || m_animActive || m_fadeVal >= 1.0) {
        syncMotionState();
        return;
    }
    m_fadeVal = qMin(1.0, m_fadeVal + 0.05);
    m_centralOpacity->setOpacity(m_fadeVal);
    if (m_fadeVal >= 1.0) {
        finishEntrance();
        syncMotionState();
    }
    update();
}

void ArmisticeLauncher::tickPulse() {
    if (!Armistice::widgetAnimationAllowed(this) || m_animActive || m_fadeVal < 1.0) {
        syncMotionState();
        return;
    }
    m_pulsePhase += 0.08;
    const double alpha = 0.825 + 0.175 * std::sin(m_pulsePhase);
    /* Cache quantized alpha per launcher: a process-wide alpha-only cache
       leaks the first launcher's title and identity gradient into later ones.
       The integer key bounds this instance's cache to at most 257 entries. */
    if (!m_titleLabel) return;
    const int key = qBound(0, int(alpha * 256.0), 256);
    if (key == m_titleAlphaKey) return;
    auto it = m_pulseHtmlCache.constFind(key);
    if (it == m_pulseHtmlCache.constEnd()) {
        it = m_pulseHtmlCache.insert(key, gradientHtml(m_baseTitleText, key / 256.0));
    }
    m_titleLabel->setText(it.value());
    m_titleAlphaKey = key;
}

// ── Paint ──────────────────────────────────────────────────────────────

void ArmisticeLauncher::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    double w = width() - 1.0, h = height() - 1.0;
    QPainterPath path;
    path.addRoundedRect(0.0, 0.0, w, h, 3.0, 3.0);

    // Background
    painter.fillPath(path, Armistice::Theme::BG_VOID);

    // Top gradient border (after bloom)
    if (!m_animActive) {
        painter.save();
        painter.setClipPath(path);
        QLinearGradient grad(0, 0, width(), 0);
        grad.setColorAt(0.0, m_c1);
        grad.setColorAt(1.0, m_c2);
        painter.setOpacity(m_fadeVal);
        painter.fillRect(1, 1, width() - 2, 1, QBrush(grad));  // 1px -- matches Python
        painter.restore();
    }

    // Border
    painter.setPen(QPen(Armistice::Theme::BORDER, 1));
    painter.drawPath(path);

    // ── BLOOM ──
    if (m_animActive) {
        double cx = width() / 2.0;
        double cy = height() / 2.0;
        double scaleFactor = 5.0;
        const double openness = std::min(1.0, m_animFrame / 50.0);

        painter.save();
        const bool customBloom = paintCustomBloom(painter, QPointF(cx, cy), openness);
        painter.restore();

        const int numDots = customBloom ? 0 : static_cast<int>(std::pow(m_animFrame, 1.8) * 0.8);
        painter.setFont(QFont("Consolas", 10));
        double S_base = F_FERRITE / H_DECAY;

        for (int i = 1; i < numDots; ++i) {
            double S_index = S_base * (1.0 + DELTA_ENT * std::log10(i + 1.0));
            double r_base = scaleFactor * std::sqrt(static_cast<double>(i)) * (S_index / S_base);
            double theta = i * GOLDEN_ANGLE;
            double bleed = 0.35 * std::sin(m_kPetals * theta);
            double r_flower = r_base * (1.0 + bleed);

            double base_x = r_flower * std::cos(theta);
            double base_y = r_flower * std::sin(theta);

            double c_x = std::sin(m_localAlpha * base_y)
                       + m_localMu * std::cos(m_localAlpha * base_x)
                       + m_localEps * std::sin(base_x * base_y);
            double c_y = std::sin(m_localAlpha * base_x)
                       - m_localMu * std::cos(m_localAlpha * base_y)
                       + m_localEps * std::cos(base_x * base_y);

            double raw_x = base_x + c_x * m_localAlpha;
            double raw_y = base_y + c_y * m_localAlpha;
            double x = cx + raw_x;
            double y = cy + raw_y;

            double dist = std::sqrt(raw_x * raw_x + raw_y * raw_y);
            int alpha = qMax(0, qMin(255, static_cast<int>(255 - dist * 2.2)));
            if (alpha <= 0) continue;

            double mix = (std::sin(i * m_localHum) + 1.0) / 2.0;
            int r = static_cast<int>(m_c1.red()   * mix + m_c2.red()   * (1.0 - mix));
            int g = static_cast<int>(m_c1.green() * mix + m_c2.green() * (1.0 - mix));
            int b = static_cast<int>(m_c1.blue()  * mix + m_c2.blue()  * (1.0 - mix));

            /* Custom bloom filter -- subclasses can mask/recolor dots */
            if (!bloomFilter(raw_x, raw_y, openness, &r, &g, &b, &alpha))
                continue;
            if (alpha <= 0) continue;

            int charIdx = (i + static_cast<int>(m_localEps * 100)) % 7;
            QChar ch = QChar(ANIM_CHARS[charIdx]);

            painter.setPen(QColor(r, g, b, alpha));
            painter.drawText(QPointF(x, y), QString(ch));
        }

        // Typewriter identity label -- light weight, tracked out
        if (m_animFrame > 20) {
            QString msg = QString(":: %1 ::").arg(m_identityLat);
            int progress = qMax(0, qMin(msg.length(), (m_animFrame - 20) / 2));
            QString visible = msg.left(progress);

            QFont idFont;
            idFont.setFamily("Inter");
            idFont.setStyleName("Book SC Alt");
            idFont.setPointSize(10);
            idFont.setLetterSpacing(QFont::AbsoluteSpacing, 4.0);
            painter.setFont(idFont);
            painter.setPen(Armistice::Theme::DIM);

            QFontMetrics fm(idFont);
            int tw = fm.horizontalAdvance(msg);
            int tx = (width() - tw) / 2;
            int ty = height() - 40;
            painter.drawText(tx, ty, visible);
        }
    }
}

// ── Bloom Filter (virtual -- override for custom bloom shapes) ─────────

bool ArmisticeLauncher::bloomFilter(double, double, double, int*, int*, int*, int*) {
    return true;  /* default: draw all dots */
}

bool ArmisticeLauncher::paintCustomBloom(QPainter &, const QPointF &, double) {
    return false;
}

void ArmisticeLauncher::showEvent(QShowEvent* event) {
    if (!m_startupPlaced) {
        m_startupPlaced = true;
        armisticePlaceStartupWindow(this);
    }
    QMainWindow::showEvent(event);
}

// ── Input ──────────────────────────────────────────────────────────────

void ArmisticeLauncher::launchAction() {
    // Default: emit launched and close. Apps that need a file picker
    // (e.g. Vitreous) should subclass and override this method.
    emit launched(QString());
    close();
}

void ArmisticeLauncher::keyPressEvent(QKeyEvent* event) {
    int key = event->key();
    if (key == Qt::Key_1 || key == Qt::Key_Return || key == Qt::Key_Enter) {
        launchAction();
        return;
    }
    if (key == Qt::Key_Q || key == Qt::Key_X) {
        close();
        return;
    }
    if (key == Qt::Key_Escape) {
        m_escCount++;
        if (m_escCount >= 2) close();
        else QTimer::singleShot(500, this, [this]() { m_escCount = 0; });
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void ArmisticeLauncher::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_dragPos = event->globalPosition().toPoint() - frameGeometry().topLeft();
    }
}

void ArmisticeLauncher::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - m_dragPos);
    }
}
