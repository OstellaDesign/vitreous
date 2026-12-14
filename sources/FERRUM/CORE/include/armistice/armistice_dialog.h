/*
 * ARMISTICE DIALOG -- frameless themed replacement for QMessageBox.
 *
 * Provides a modal dialog with the same chrome treatment as ArmisticeWindow
 * subclasses: title bar, palette-driven stylesheet, identity-colored accent
 * button, alchemical symbol prefix. Also provides drop-in convenience
 * functions for the common QMessageBox use cases.
 *
 * Usage:
 *
 *   // Drop-in replacements for QMessageBox:
 *   bool ok  = Armistice::question(this, "Confirm", "Delete 606 files?");
 *   Armistice::info(this, "Done", "Batch complete: 606 rendered.");
 *   Armistice::warning(this, "Failed", "Could not open codex.");
 *
 *   // Full control:
 *   ArmisticeDialog dlg(this, "Batch Export");
 *   dlg.setText("Render 606 entities x 47 forges = 28,482 outputs?");
 *   dlg.addButton("OK",     ArmisticeDialog::Accept, true);   // primary
 *   dlg.addButton("CANCEL", ArmisticeDialog::Reject);
 *   if (dlg.exec() == QDialog::Accepted) { ... }
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_DIALOG_H
#define ARMISTICE_DIALOG_H

#include <QDialog>
#include <QString>
#include <QColor>
#include <QVector>
#include <QPixmap>
#include <QPoint>

class QLabel;
class QVBoxLayout;
class QHBoxLayout;
class QPushButton;

class ArmisticeDialog : public QDialog {
    Q_OBJECT
public:
    enum Role { Accept, Reject, Neutral };
    enum Kind { Question, Info, Warning, Error };

    // Generic ctor -- build title/body/buttons manually.
    explicit ArmisticeDialog(QWidget* parent,
                             const QString& title,
                             const QString& identityLat = QString(),
                             Kind kind = Question);
    ~ArmisticeDialog() override;

    // Set the body text. Accepts rich HTML.
    void setText(const QString& html);

    // Add a button to the right-aligned button strip.
    // If primary=true, the button gets the identity accent color.
    QPushButton* addButton(const QString& label, Role role, bool primary = false);

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void setupUi();
    QString glyphForKind() const;
    QColor  accentForKind() const;

    Kind                m_kind;
    QString             m_identityLat;
    QString             m_title;
    QColor              m_accent;
    QLabel*             m_textLabel = nullptr;
    QWidget*            m_buttonStrip = nullptr;
    QHBoxLayout*        m_buttonLayout = nullptr;
    QVector<QPushButton*> m_primaryBtns;

    // Cached grain pixmap -- regenerated on width change.
    QPixmap             m_grainCache;
    int                 m_grainCacheW = 0;   // logical-px width tracked separately
                                             // since QPixmap::width() is device-px
                                             // on HiDPI and the compare would miss

    // Drag support (frameless dialog)
    QPoint m_dragPos;
    bool   m_dragging = false;
};

namespace Armistice {

// One fleet-wide contract for actions that destroy user data. Reversible
// operations may proceed without a modal; destructive and irreversible
// operations require an explicit confirmation whose safe action owns Enter.
enum class DestructiveActionSeverity {
    Reversible,
    Destructive,
    Irreversible
};

struct DestructiveActionRequest {
    QString title;
    QString target;
    QString consequence;
    QString actionLabel;
    QString identityLat;
    DestructiveActionSeverity severity = DestructiveActionSeverity::Irreversible;
};

// ── Convenience drop-ins for QMessageBox ────────────────────────────
//
// Each returns identically to the corresponding QMessageBox call:
//   question() -> true on Accept, false on Reject
//   info() / warning() / error() -> void (single OK button)

bool question(QWidget* parent, const QString& title, const QString& text,
              const QString& identityLat = QString());

// Returns true only after explicit acceptance. Empty target/consequence data
// fails closed. The Reversible severity is the deliberate no-dialog path.
bool confirmDestructiveAction(QWidget* parent,
                              const DestructiveActionRequest& request);
void info(QWidget* parent, const QString& title, const QString& text,
          const QString& identityLat = QString());
void warning(QWidget* parent, const QString& title, const QString& text,
             const QString& identityLat = QString());
void error(QWidget* parent, const QString& title, const QString& text,
           const QString& identityLat = QString());

}  // namespace Armistice

#endif  // ARMISTICE_DIALOG_H
