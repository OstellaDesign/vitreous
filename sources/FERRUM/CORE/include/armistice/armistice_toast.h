/*
 * ARMISTICE TOAST -- Full toast mixin port
 * Notification overlay, keybinding overlay, theme awareness,
 * geometry persistence, standard key handler.
 * Port of armistice_toast.py ArmisticeToastMixin.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_TOAST_H
#define ARMISTICE_TOAST_H

#include <QLabel>
#include <QTimer>
#include <QPropertyAnimation>
#include <QGraphicsOpacityEffect>
#include <QMap>
#include <QSettings>
#include <QMainWindow>
#include <QPointer>

// ── Toast Label ────────────────────────────────────────────────────────

class Toast : public QLabel {
    Q_OBJECT
public:
    explicit Toast(QWidget* parent = nullptr);
    void show(const QString& message, int durationMs = 2000);
    void fadeOut();
    void updateThemeColor(const QColor& accent);

private:
    QTimer* m_hideTimer = nullptr;
    QPropertyAnimation* m_fadeIn = nullptr;
    QPropertyAnimation* m_fadeOut = nullptr;
    QGraphicsOpacityEffect* m_opacity = nullptr;
};

// ── Keybinding Overlay ─────────────────────────────────────────────────
//
// Two-column chip-flow help popup. Custom QPainter rendering: each
// binding is a rounded chip (key | description), grouped into named
// sections, split into two columns with a centered footer.
//
// Binding format (sentinels):
//   {"key", "desc"}       Regular binding chip
//   {"",    "SECTION"}    Section header (empty key, non-empty desc)
//   {"",    ""}           Unnamed section break (legacy spacer)
//   {"---", ""}           Column break (left -> right)
//   {"...", ""}           Footer break (remaining items centered below)
//
// Example:
//   {"",  "NAVIGATE"},              // section header
//   {"R", "RENDER"},                // chip
//   {"---", ""},                    // column break
//   {"",  "META"},                  // section header
//   {"Ctrl+C", "COPY"},            // chip
//   {"...", ""},                    // footer break
//   {"?",  "THIS OVERLAY"},        // footer chip
//
// Legacy QMap API is kept for back-compat; entries render as a single
// column of chips with no section headers.

class KeybindingOverlay : public QWidget {
    Q_OBJECT
public:
    using Binding = QPair<QString, QString>;

    explicit KeybindingOverlay(QWidget* parent = nullptr);
    ~KeybindingOverlay() override;

    void setBindings(const QList<Binding>& bindings);
    void setBindings(const QMap<QString, QString>& bindings);

    void toggle();

protected:
    void paintEvent(QPaintEvent*) override;
    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    void rebuild();
    void relayout();   // rebuild + reposition (called on parent resize)
    QList<Binding> m_bindings;
    QPixmap m_buffer;
};

// ── Geometry Persistence ───────────────────────────────────────────────

namespace ArmisticeGeometry {
    void save(QMainWindow* window);
    // Restore at most once. The shared chrome fills in for apps that do not
    // restore their placement during construction.
    bool restore(QMainWindow* window);
    // Apps that own their settings pass their saved bytes here (empty on
    // first use). The shared chrome then leaves storage to the app.
    bool restore(QMainWindow* window, const QByteArray& geometry);
}

// ── Standard Key Handler ───────────────────────────────────────────────
// Returns true if the key was handled. Call from keyPressEvent().
// Handles: ? (keybinding overlay), F/F11 (fullscreen), X (explicit opt-in only),
//          Esc (exit fullscreen/maximize, or double-Esc close).
bool handleStandardKeys(QMainWindow* window, QKeyEvent* event,
                        KeybindingOverlay* overlay = nullptr,
                        int* escCount = nullptr, qint64* lastEscTime = nullptr,
                        bool closeOnX = false);

// ── Computing Guard (RAII) ─────────────────────────────────────────────
// Shows CosmoGlyphSpinner + wait cursor on construction,
// stops spinner + restores cursor on destruction.
// Retain for the lifetime of an asynchronous operation. Construction never
// pumps application events; the parent may safely die before the guard.

namespace Armistice { class CosmoGlyphSpinner; }

class ComputingGuard {
public:
    ComputingGuard(QWidget* parent, const QString& message = "COMPUTING...");
    ~ComputingGuard();
    ComputingGuard(const ComputingGuard&) = delete;
    ComputingGuard& operator=(const ComputingGuard&) = delete;
private:
    QPointer<Armistice::CosmoGlyphSpinner> m_spinner;
    QPointer<QLabel> m_label;
    QPointer<QWidget> m_overlay;
};

#endif
