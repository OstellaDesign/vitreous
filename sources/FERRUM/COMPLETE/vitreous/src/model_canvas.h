/*
 * MODEL CANVAS -- OpenGL 3D mesh viewer
 * Fixed-function GL pipeline matching Python vitreous.py ModelCanvas.
 * Supports OBJ and STL via single-header loaders.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef MODEL_CANVAS_H
#define MODEL_CANVAS_H

#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <vector>
#include <QString>

struct MeshData {
    std::vector<float> vertices;   // x,y,z interleaved
    std::vector<float> normals;    // nx,ny,nz interleaved
    std::vector<unsigned int> indices;
    std::vector<float> colors;     // r,g,b interleaved (optional)
    int vertexCount = 0;
    int faceCount = 0;
};

class ModelCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    explicit ModelCanvas(QWidget* parent = nullptr);

    // Call before attaching a model view to a raster window. This checks
    // desktop fixed-function rendering and framebuffer support offscreen.
    static bool graphicsAvailable(QString* diagnostic = nullptr);

    bool loadMesh(const QString& path);
    void resetCamera();
    void toggleWireframe();
    void toggleGrid();
    bool isWireframe() const { return m_wireframe; }
    int vertexCount() const { return m_mesh.vertexCount; }
    int faceCount() const { return m_mesh.faceCount; }
    QString lastError() const { return m_lastError; }
    QString lastDiagnostic() const { return m_lastDiagnostic; }
    bool graphicsReady() const { return m_graphicsReady; }

signals:
    void graphicsInitializationFailed(const QString& diagnostic);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    friend struct VitreousModelProbe;

    void drawGrid();
    static MeshData loadOBJ(const QString& path, QString* diagnostic);
    static MeshData loadSTL(const QString& path, QString* diagnostic);

    MeshData m_mesh;
    QString m_lastError;
    QString m_lastDiagnostic;
    bool m_wireframe = false;
    bool m_showGrid = true;
    bool m_graphicsReady = false;

    // Camera
    float m_rotX = -25.0f;
    float m_rotY = 45.0f;
    float m_panX = 0.0f;
    float m_panY = 0.0f;
    float m_zoom = 2.5f;
    QPoint m_lastMousePos;
    Qt::MouseButton m_mouseButton = Qt::NoButton;
};

#endif
