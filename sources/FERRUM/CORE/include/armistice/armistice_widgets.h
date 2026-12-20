/*
 * ARMISTICE WIDGETS -- Shared UI components
 * Port of armistice_widgets.py: Dropdown, SectionLabel, ValueBar, Card, Sigil.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_WIDGETS_H
#define ARMISTICE_WIDGETS_H

#include <QAbstractButton>
#include <QWidget>
#include <QLabel>
#include <QFrame>
#include <QCheckBox>
#include <QFont>
#include <QKeyEvent>
#include <QPushButton>
#include <QToolButton>
#include <QLineEdit>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QProgressBar>
#include <QTimer>
#include <QColor>
#include <QVariant>
#include <QPainter>
#include <QWheelEvent>
#include <functional>
#include <memory>

class QSlider;

namespace Armistice {

// ── enhanceSlider -------------------------------------------------------
// Install bleeding-edge QoL behaviors on any QSlider:
//   - Wheel scroll: step by `step` (default 2% of range). Shift = 1/4 step
//     (fine precision). Ctrl = 4x step (coarse).
//   - Double-click: reset to `defaultValue` (in the slider's native range).
// Returns the slider for chaining.
::QSlider* enhanceSlider(::QSlider* slider, int defaultValue, int step = 0);

// ── Sidebar collapse toggle --------------------------------------------
// Animate a sidebar open/closed. First call collapses, next restores.
// The sidebar remembers its original expanded width automatically.
void toggleSidebar(QFrame* sidebar, int collapsedWidth = 0);

// ── ArmisticeChatView -------------------------------------------------
// Scrollable conversation pane with ARMISTICE chip bubbles.
//   - addSelfBubble(text)        : right-aligned, white accent right-edge
//   - addOtherBubble(text, sub?) : left-aligned, identity c1 left-edge
//   - clearBubbles()
// Identity colors come from the LAT on construction; override with
// setAccent() if an app wants something different. Max bubble width
// defaults to 620px.

class ArmisticeChatView : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeChatView(const QString& identityLat = "INTERPRES",
                                QWidget* parent = nullptr);

    void addSelfBubble(const QString& text);
    void addOtherBubble(const QString& text, const QString& subline = QString());
    void clearBubbles();

    void setAccent(const QColor& c1, const QColor& c2);
    void setMaxBubbleWidth(int px);
    /* Font applied to other-bubbles (the "speaker" in the dialogue).
       Useful for swapping between oracular serif, sans, mono, etc. */
    void setOtherFont(const QFont& font);

private:
    void scrollToBottom();

    ::QScrollArea* m_scroll  = nullptr;
    QWidget*      m_host     = nullptr;
    QVBoxLayout*  m_layout   = nullptr;
    QColor        m_c1;
    QColor        m_c2;
    int           m_maxWidth = 620;
    QFont         m_otherFont;
    bool          m_otherFontSet = false;
};

// ── ArmisticeDropdown ──────────────────────────────────────────────────
// Custom searchable dropdown (no native popup transparency).

// QComboBox wrapper with ARMISTICE chip styling. Uses Qt's native popup
// so Win11 acrylic comes for free via the modern-windows style plugin.
// Native wheel-scroll / keyboard nav / type-ahead all inherited from
// QComboBox -- no custom QoL layer needed.

class QComboBox;

class ArmisticeDropdown : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeDropdown(QWidget* parent = nullptr);

    void clear();
    void addItems(const QStringList& items);
    void addItem(const QString& text);
    void setItemData(int index, const QVariant& value, int role = Qt::UserRole);
    QString currentText() const;
    void setCurrentText(const QString& text);
    int currentIndex() const;
    void setCurrentIndex(int index);
    int count() const;
    QString itemText(int index) const;
    int findText(const QString& text) const;
    void updateAccent(const QColor& accent);

signals:
    void currentTextChanged(const QString& text);
    /* Forwarded for callers that need user-commit semantics
       (`activated` only fires on user selection — not programmatic
       setCurrentIndex/Text — and `currentIndexChanged` lets you
       distinguish item-by-index without text comparison). Both were
       previously hidden behind the QComboBox internal. */
    void activated(int index);
    void currentIndexChanged(int index);

private:
    void applyStyle();

    ::QComboBox* m_combo = nullptr;
    QColor       m_accent;
};

// ── ArmisticeSectionLabel ──────────────────────────────────────────────
// Decorated section header: > DISCIPLINE

class ArmisticeSectionLabel : public QLabel {
    Q_OBJECT
public:
    explicit ArmisticeSectionLabel(const QString& text,
                                   const QString& glyph = "\u25B8",
                                   QWidget* parent = nullptr);
};

// ── ArmisticeValueBar ──────────────────────────────────────────────────
// Gradient progress bar with threshold-based color shifts.

class ArmisticeValueBar : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeValueBar(QWidget* parent = nullptr);
    void setValue(double val);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double m_value = 0.0;
};

// ── ArmisticeCard ──────────────────────────────────────────────────────
// 3D specular card with fade-in animation, hover state, accent border.

class HoverProgress;  // armistice_motion.h (we are inside namespace Armistice)

class ArmisticeCard : public QFrame {
    Q_OBJECT
public:
    explicit ArmisticeCard(const QString& title = "", int delayMs = 0,
                           QWidget* parent = nullptr);
    QLabel* addRow(const QString& label, const QString& value = "");
    QPair<ArmisticeValueBar*, ArmisticeSectionLabel*> addProgressBar(const QString& label);
    QVBoxLayout* contentLayout() { return m_contentLayout; }

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    bool         m_hovered = false;
    QVBoxLayout* m_contentLayout = nullptr;
    // Interpolated hover progress -- specular boost + accent strip blend
    // by this instead of branching on m_hovered (see armistice_motion.h).
    Armistice::HoverProgress* m_motion = nullptr;
};

// ── ArmisticeSigil ─────────────────────────────────────────────────────
// Identity sigil — Sigillum Vivus aesthetic. Concentric perturbed rings
// (twist + ripple + glitch) over a complement star polygon, all derived
// from (α, μ, ε) via Hash Diviner. Same coordinates → same sigil. Ring
// color (C1) and star color (C2) are pulled from GRADUS_ALCHYMIAE and
// guarded for WCAG-style contrast against the void bg.

// Whole-surface, single-action card chassis. Unlike ArmisticeCard (a
// decorative content container), this is a native button: pointer release,
// Space, Enter/Return, and accessibility Invoke all converge on clicked().
// Visual descendants are presentation only; the accessibility interface
// exposes one compound Button node and suppresses duplicate child narration.
class ArmisticeActionCard : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(bool keyboardFocusVisible READ keyboardFocusVisible)
public:
    explicit ArmisticeActionCard(
        const QString& accessibleName = QString(),
        const QString& accessibleDescription = QString(),
        QWidget* parent = nullptr);

    void setActionSemantics(const QString& name,
                            const QString& description = QString());
    void setActionStatus(const QString& status);

    QString actionDescription() const { return m_actionDescription; }
    QString actionStatus() const { return m_actionStatus; }
    bool isHovered() const { return m_hovered; }
    bool keyboardFocusVisible() const { return m_keyboardFocusVisible; }

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

    // Record keyboard/accessibility modality even when the card already owns
    // focus (setFocus() emits no FocusIn event in that case).
    void showKeyboardFocusIndicator();

    // Consumers override this when hover/focus provenance changes more than
    // paint state (for example, to swap a cached background stylesheet).
    virtual void interactionStateChanged();

private:
    void refreshAccessibleDescription();

    QString m_actionDescription;
    QString m_actionStatus;
    bool m_hovered = false;
    bool m_keyboardFocusVisible = false;
};

class ArmisticeSigil : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeSigil(const QString& identity, const QColor& color = QColor(),
                            int size = 40, QWidget* parent = nullptr);

    /* IRON MODE (the utility register's livery, 2026-06-12): the
     * phyllotactic rings render desaturated — tool-steel grey with a
     * whisper of the identity hue — while the complement star carries
     * the full C1→C2 identity gradient in its stroke. Tools read as
     * forged metal wearing a colored maker's mark; instruments keep
     * the full bloom. */
    void setIronMode(bool on) { m_iron = on; update(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    struct SigilData {
        QVector<QVector<QPointF>> rings;  // unit-disk normalized
        QVector<QPointF> star;            // complement polygon
    };
    SigilData computeSigil();

    QString m_identity;
    QColor  m_color;
    int     m_size;
    bool    m_iron = false;
    SigilData m_data;

    static QMap<QString, SigilData> s_cache;
};

// ── ArmisticeProgressBar ───────────────────────────────────────────────
// Animated progress bar with cancel support. Identity-colored fill.

class ArmisticeProgressBar : public QProgressBar {
    Q_OBJECT
public:
    explicit ArmisticeProgressBar(QWidget* parent = nullptr);
    void setValue(double val);    // 0-100
    void setLabel(const QString& text);
    void setIndeterminate(bool ind);
    void setCancelable(bool c);
    double value() const { return m_value; }
    bool isIndeterminate() const { return m_indeterminate; }

signals:
    void canceled();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void syncIndeterminateAnimation();
    double  m_value = 0.0;
    QString m_label;
    bool    m_indeterminate = false;
    bool    m_cancelable = false;
    QToolButton* m_cancelButton = nullptr;
    QTimer* m_indTimer = nullptr;
    double  m_indPhase = 0.0;
    // Disconnect callbacks before derived widget fields are destroyed.
    std::unique_ptr<QObject> m_animationObserver;
};

// ── ArmisticeIdentityHeader ────────────────────────────────────────────
// Canonical brand block for the top of every app's sidebar.
// Compact restoration: centered 56px sigil, bold Cinzel app name, the
// "{LAT} / {COMMON NAME}" identity line, and a C2 diamond divider.
// This owns the complete brand block; callers must not add a second sigil
// or header divider. Long names fit the available sidebar width.
//
// Usage:  sidebar->contentLayout()->addWidget(new ArmisticeIdentityHeader("PANOPTICON", "CUSTOS"));

class ArmisticeIdentityHeader : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeIdentityHeader(const QString& appName,
                                     const QString& identityLat,
                                     QWidget* parent = nullptr);
};

// ── ArmisticeDisclosure ────────────────────────────────────────────────
// Collapsible content panel with a clickable header bar.
// Renders as: "▸ Title  ·  Subtitle" (collapsed) / "▾ Title  ·  Subtitle"
// (expanded). The body is any widget the caller hands in -- typically a
// QLabel for prose, but works with arbitrary contents (charts, tables).
//
// Usage:
//   auto* d = new ArmisticeDisclosure("Reasoning", "472 chars", accent);
//   d->setBody(new QLabel(reasoningText));
//   layout->addWidget(d);
//
// Default state is collapsed. Click the header to toggle. Both states
// persist visually via the chevron glyph (allowlist-safe ▸ / ▾).
class ArmisticeDisclosure : public QFrame {
    Q_OBJECT
public:
    explicit ArmisticeDisclosure(const QString& title,
                                 const QString& subtitle = QString(),
                                 const QColor& accent = QColor(),
                                 QWidget* parent = nullptr);

    /** Hand the body widget (takes ownership). Replaces any prior body. */
    void setBody(QWidget* body);

    /** Update the subtitle text without rebuilding. */
    void setSubtitle(const QString& subtitle);

    void setExpanded(bool expanded);
    bool isExpanded() const { return m_expanded; }

signals:
    void toggled(bool expanded);

private:
    void rebuildHeader();

    QToolButton* m_headerButton = nullptr;
    QLabel*   m_header   = nullptr;  // visual-only rich label inside the button
    QWidget*  m_bodyHost = nullptr;
    QWidget*  m_body     = nullptr;
    QString   m_title;
    QString   m_subtitle;
    QColor    m_accent;
    bool      m_expanded = false;
};

// ── ArmisticeToggle ────────────────────────────────────────────────────
// On-brand on/off switch. A pill track with a sliding knob: OFF is Luna ☽
// (silver, ARGENT), ON is Sol ☉ (gold, OPHANIM) — Solve et Coagula in
// miniature, the lunar silver fixed into the solar gold. The metals are FIXED
// (not the app accent) so the switch always reads silver → gold; the knob
// warms across that as it slides (short OutCubic), and the inactive glyph
// sits faint at the far end as a hint of the other state. The `accent` only
// tints the keyboard-focus ring. Drop-in checkable control: emits toggled(bool).
//
// Usage:
//   auto* sw = new ArmisticeToggle(accent);   // accent = focus-ring tint only
//   sw->setCheckedSilent(true);               // init without emitting
//   connect(sw, &ArmisticeToggle::toggled, this, [](bool on){ ... });
class ArmisticeToggle : public QCheckBox {
    Q_OBJECT
    Q_PROPERTY(qreal knobPos READ knobPos WRITE setKnobPos)
public:
    explicit ArmisticeToggle(const QColor& accent = QColor(), QWidget* parent = nullptr);

    void setChecked(bool on);          // animates + emits toggled() if changed
    void setCheckedSilent(bool on);    // set state (snaps, no animation/signal)
    void setAccent(const QColor& accent);

    /* UTILIS flat mode: drop the Sol ☉ / Luna ☽ gold glyphs for a plain argent
       circular knob — dim (off) sliding to bright silver (on) in a hairline
       pill. Monochrome, matches the flat chassis. Default off keeps Sol/Luna. */
    void setFlat(bool on) { m_flat = on; update(); }

    qreal knobPos() const { return m_knobPos; }
    void  setKnobPos(qreal p) { m_knobPos = p; update(); }

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void animateToChecked(bool checked);

    qreal  m_knobPos  = 0.0;            // 0 = off (Luna, left), 1 = on (Sol, right)
    QColor m_accent;
    bool   m_flat     = false;         // flat mode: argent knob, no Sol/Luna glyphs
    QPropertyAnimation* m_anim = nullptr;
};

/* Single labeled slider with live value readout. Fixed-point internal
 * (int slider value / 10^decimals = real). */
class ParamSlider : public QWidget {
    Q_OBJECT
public:
    void setAccent(const QColor &accent);
    ParamSlider(const QString &label, double value,
                double minV, double maxV, int decimals = 4,
                QWidget *parent = nullptr);

    double value() const;
    void   resetToDefault();

signals:
    void changed();

private slots:
    void onSliderChanged(int v);

private:
    QSlider *m_slider = nullptr;
    QLabel  *m_value  = nullptr;
    int      m_default = 0;
    int      m_decimals = 4;
    double   m_scale = 10000.0;
};

// For mapped parameters the studio owns the conversion (e.g. asinh or
// a preset-dependent range). Retain the supplied slider and its signals.
struct SliderRow {
    static QWidget* readout(QSlider* slider, QLabel* value, int valueWidth,
                            QLabel* label = nullptr, bool fixedWidth = false);
    static QWidget* editable(QSlider* slider, QLabel* label, QLineEdit* input,
                             bool compact = false);
    static QSlider* labeled(QVBoxLayout* target, const QString& name, int maximum);
};

// ── ArmisticeStatusBar ────────────────────────────────────────────────
// Minimal status strip: left text + right coordinates/dims.

class ArmisticeStatusBar : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeStatusBar(QWidget* parent = nullptr);
    void setStatus(const QString& text);
    void setRight(const QString& text);
    static void setPhaseColor(QLabel* label, const QColor& color,
                              int weight = 700, double tracking = 2.0);

private:
    QLabel* m_leftLbl = nullptr;
    QLabel* m_rightLbl = nullptr;
};

}  // namespace Armistice

#endif
