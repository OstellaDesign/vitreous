#ifndef VITREOUS_WORKSPACE_H
#define VITREOUS_WORKSPACE_H

#include <QMainWindow>
#include <QStringList>

class ArmisticeTitleBar;
class QTabWidget;
class VitreousWindow;

// The workspace owns window chrome; every tab retains its complete renderer.
class VitreousWorkspace : public QMainWindow {
    Q_OBJECT
public:
    explicit VitreousWorkspace(QWidget* parent = nullptr);
    ~VitreousWorkspace() override;

    void openFiles(const QStringList& paths);
    void openFileDialog();
    void activateWorkspace();

    int documentCount() const;
    VitreousWindow* documentAt(int index) const;
    VitreousWindow* currentDocument() const;
    void setCurrentDocument(int index);
    void closeDocument(int index);

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif

private:
    static QString pathIdentity(const QString& path);
    int indexOfPath(const QString& path) const;
    void updateDocument(VitreousWindow* document);
    void updateActiveDocument();
    void toggleExpanded();
    void cycleDocument(int direction);
    bool shortcutsBlocked() const;
    bool acceptWorkspaceRequest();
    void focusActiveDocument();

    QWidget* m_body = nullptr;
    ArmisticeTitleBar* m_titleBar = nullptr;
    QTabWidget* m_tabs = nullptr;
    QWidget* m_welcome = nullptr;
    QStringList m_pendingOpenFiles;
    bool m_openingFiles = false;
    bool m_closingWindow = false;
    bool m_shuttingDown = false;
};

#endif
