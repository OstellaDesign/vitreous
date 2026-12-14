#ifndef VITREOUS_HELP_PANEL_H
#define VITREOUS_HELP_PANEL_H

#include <QPointer>
#include <QWidget>

class QFrame;
class QGridLayout;
class QKeyEvent;
class QLabel;
class QPushButton;
class QScrollArea;

class HelpPanel : public QWidget {
    Q_OBJECT
public:
    enum class Context { Image, Document, Model, Text, Other };
    explicit HelpPanel(QWidget* parent = nullptr);
    void setContext(Context context);
    void showHelp();
    void dismiss();
signals:
    void dismissed();
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
private:
    bool handleHelpKey(QKeyEvent* event);
    void alignToParent();
    void layoutCard();
    QFrame* m_card = nullptr;
    QLabel* m_context = nullptr;
    QPushButton* m_close = nullptr;
    QScrollArea* m_scroll = nullptr;
    QGridLayout* m_columns = nullptr;
    QWidget* m_rightColumn = nullptr;
    QPointer<QWidget> m_previousFocus;
};
#endif
