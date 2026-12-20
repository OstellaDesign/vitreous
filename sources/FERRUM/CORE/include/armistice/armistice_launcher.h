/*
 * ARMISTICE LAUNCHER -- Phyllotactic Bloom Splash Screen
 * ASCII particles on a golden-angle Fermat spiral, distorted by
 * the Cosmopoiesis attractor, colored by identity gradient.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef ARMISTICE_LAUNCHER_H
#define ARMISTICE_LAUNCHER_H

#include <QMainWindow>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QColor>
#include <QGraphicsOpacityEffect>
#include <memory>
#include <functional>

class QPainter;

class ArmisticeLauncher : public QMainWindow {
    Q_OBJECT
public:
    explicit ArmisticeLauncher(
        const QString& title,
        const QString& subtitle,
        const QString& identityLat = "INTERPRES",
        const QString& launchText = "[1] INITIALIZE SEQUENCE",
        QWidget* parent = nullptr
    );

    virtual void launchAction();

    /* Override to filter bloom dots by position. Return false to suppress a dot.
     * raw_x/raw_y are relative to center. openness = animation progress 0-1. */
    virtual bool bloomFilter(double raw_x, double raw_y, double openness,
                             int *r, int *g, int *b, int *alpha);

signals:
    void launched(const QString& filepath);

protected:
    // Return true after painting an app-specific bloom in place of the default particles.
    virtual bool paintCustomBloom(QPainter &painter, const QPointF &center, double openness);
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private slots:
    void tickBloom();
    void tickFadeIn();
    void tickPulse();

private:
    void buildUi(const QString& title, const QString& subtitle, const QString& launchText);
    QString gradientHtml(const QString& text) const;
    void syncMotionState();
    void finishEntrance();

    // Identity
    QString m_identityLat;
    QColor m_c1, m_c2;

    // Bloom parameters (seeded from identity)
    int m_kPetals;
    double m_localAlpha;
    double m_localMu;
    double m_localEps;
    double m_localHum;
    static constexpr double GOLDEN_ANGLE = 2.39996322972865;  // 2*pi*(1-1/phi)

    // Animation state
    QTimer* m_bloomTimer = nullptr;
    QTimer* m_fadeTimer = nullptr;
    QTimer* m_pulseTimer = nullptr;
    int m_animFrame = 0;
    static constexpr int ANIM_MAX = 80;
    bool m_animActive = true;
    double m_fadeVal = 0.0;
    double m_pulsePhase = 0.0;

    QGraphicsOpacityEffect* m_titleOpacity = nullptr;
    int m_titleAlphaKey = 256;

    // UI elements
    QWidget* m_centralWidget = nullptr;
    QLabel* m_titleLabel = nullptr;
    QPushButton* m_btnLoad = nullptr;
    QPushButton* m_btnQuit = nullptr;
    QGraphicsOpacityEffect* m_centralOpacity = nullptr;

    // Identity-derived button colors
    QColor m_btnRest;
    QColor m_btnHover;
    QColor m_orgBorder;
    QColor m_orgHover;
    QColor m_quitHover;
    QColor m_quitPressed;

    // Window placement and drag
    bool m_startupPlaced = false;
    QPoint m_dragPos;
    bool m_dragging = false;
    int m_escCount = 0;

    static constexpr const char* ANIM_CHARS = ".,*oO8#";

    // Sacred constants
    // F_FERRITE: structural form = 1/2 + 1/sqrt(e) = 1.10653...
    // (operational 1.1065 = Day-Zero, retained only for already-rendered
    //  entity coordinates per Phi_Reflection_Identity §VI).
    static constexpr double PHI_GOLDEN = 1.6180;
    static constexpr double F_FERRITE  = 1.1065;
    static constexpr double H_DECAY    = 0.6065;
    static constexpr double DELTA_ENT  = 0.011503;
    static constexpr double OMEGA_HUM  = 0.511503;

    // Detach lifecycle callbacks before other members and QWidget tear down.
    std::unique_ptr<QObject> m_animationObserver;
};

namespace Armistice {
// Runs a single-launch studio. The caller retains its launcher and any
// special argument handling. The factory transfers the top-level window.
int runApp(ArmisticeLauncher& launcher, std::function<QMainWindow*(const QString&)> factory);
}

#endif
