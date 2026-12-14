/*
 * MODEL CANVAS -- Implementation
 * Fixed-function OpenGL, matching Python vitreous.py ModelCanvas.
 */

#include "model_canvas.h"
#include <QMouseEvent>
#include <QWheelEvent>
#include <QDir>
#include <QFileInfo>
#include <QDebug>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QSurfaceFormat>
#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <utility>

// Single-header mesh loaders
#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>

// STL reader
#include <stl_reader.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

QSurfaceFormat modelSurfaceFormat()
{
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(2, 1);
    format.setProfile(QSurfaceFormat::NoProfile);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setSamples(0);
    return format;
}

bool checkModelContext(QOpenGLContext* context, QString* diagnostic)
{
    auto fail = [diagnostic](const QString& reason) {
        if (diagnostic) *diagnostic = reason;
        return false;
    };
    if (!context || !context->isValid() ||
        QOpenGLContext::currentContext() != context) {
        return fail(QStringLiteral("A current OpenGL context is unavailable"));
    }
    const QSurfaceFormat actual = context->format();
    if (context->isOpenGLES() || actual.profile() == QSurfaceFormat::CoreProfile ||
        actual.majorVersion() < 2 ||
        (actual.majorVersion() == 2 && actual.minorVersion() < 1) ||
        ((actual.majorVersion() > 3 ||
          (actual.majorVersion() == 3 && actual.minorVersion() >= 2)) &&
         actual.profile() != QSurfaceFormat::CompatibilityProfile) ||
        (actual.majorVersion() == 3 && actual.minorVersion() == 1 &&
         !context->hasExtension(QByteArrayLiteral("GL_ARB_compatibility")))) {
        return fail(QStringLiteral(
            "Desktop OpenGL 2.1 or a compatible fixed-function context is required "
            "(received %1.%2)").arg(actual.majorVersion()).arg(actual.minorVersion()));
    }
    for (const char* entry : {"glBegin", "glMatrixMode", "glVertexPointer",
                             "glColorPointer", "glLightfv", "glMaterialfv"}) {
        if (!context->getProcAddress(entry)) {
            return fail(QStringLiteral("Required OpenGL function is unavailable: %1")
                            .arg(QString::fromLatin1(entry)));
        }
    }
    QOpenGLFunctions* functions = context->functions();
    if (!functions)
        return fail(QStringLiteral("OpenGL functions are unavailable"));
    functions->initializeOpenGLFunctions();
    if (!functions->hasOpenGLFeature(QOpenGLFunctions::Framebuffers)) {
        return fail(QStringLiteral("OpenGL framebuffer objects are unavailable"));
    }
    return true;
}

QString cleanParserDiagnostic(const std::string& value)
{
    QString result = QString::fromUtf8(value.c_str()).trimmed();
    result.replace('\r', ' ');
    result.replace('\n', ' ');
    return result.simplified();
}

void appendDiagnostic(QString* destination, const QString& value)
{
    if (!destination || value.isEmpty()) return;
    if (!destination->isEmpty()) destination->append(QStringLiteral(" | "));
    destination->append(value);
}

std::filesystem::path nativeModelPath(const QString& sourcePath)
{
#ifdef Q_OS_WIN
    // std::ifstream's filesystem-path overload is Unicode-safe on MSVC, but
    // paths beyond MAX_PATH still require the Win32 extended-length form.
    // Resolve first so relative paths never become "\\?\\relative". UNC paths
    // use the distinct \\?\UNC\server\share spelling; already-qualified device
    // paths are preserved exactly.
    QString nativePath = QDir::toNativeSeparators(
        QFileInfo(sourcePath).absoluteFilePath());
    if (!nativePath.startsWith(QStringLiteral("\\\\?\\")) &&
        !nativePath.startsWith(QStringLiteral("\\\\.\\"))) {
        if (nativePath.startsWith(QStringLiteral("\\\\"))) {
            nativePath = QStringLiteral("\\\\?\\UNC\\") + nativePath.mid(2);
        } else {
            nativePath.prepend(QStringLiteral("\\\\?\\"));
        }
    }
    return std::filesystem::path(nativePath.toStdWString());
#else
    return std::filesystem::u8path(sourcePath.toUtf8().constData());
#endif
}

class ObjMaterialReader final : public tinyobj::MaterialReader {
public:
    explicit ObjMaterialReader(const QString& modelPath)
        : m_directory(QFileInfo(modelPath).absolutePath()) {}

    bool operator()(const std::string& materialName,
                    std::vector<tinyobj::material_t>* materials,
                    std::map<std::string, int>* materialMap,
                    std::string* warning, std::string* error) override
    {
        const QString name = QString::fromUtf8(materialName.c_str());
        const QString materialPath = QFileInfo(name).isAbsolute()
            ? name : m_directory.absoluteFilePath(name);
        std::ifstream input(nativeModelPath(materialPath));
        if (!input) {
            if (warning) {
                *warning += "Material file [ " + materialName +
                    " ] could not be opened relative to the OBJ directory.\n";
            }
            return false;
        }
        const size_t priorErrors = error ? error->size() : 0;
        tinyobj::LoadMtl(materialMap, materials, &input, warning, error);
        return !error || error->size() == priorErrors;
    }

private:
    QDir m_directory;
};

bool normalizeMesh(MeshData* mesh)
{
    if (!mesh || mesh->vertices.empty() || mesh->vertices.size() % 3 != 0)
        return false;
    const size_t vertexCount = mesh->vertices.size() / 3;
    if (vertexCount > static_cast<size_t>(std::numeric_limits<int>::max()))
        return false;
    if (mesh->indices.empty() || mesh->indices.size() % 3 != 0)
        return false;
    if (!mesh->normals.empty() && mesh->normals.size() != mesh->vertices.size())
        return false;

    for (float coordinate : mesh->vertices) {
        if (!std::isfinite(coordinate)) return false;
    }
    for (float normal : mesh->normals) {
        if (!std::isfinite(normal)) return false;
    }
    for (unsigned int index : mesh->indices) {
        if (static_cast<size_t>(index) >= vertexCount) return false;
    }

    mesh->vertexCount = static_cast<int>(vertexCount);
    mesh->faceCount = static_cast<int>(mesh->indices.size() / 3);
    double minX = std::numeric_limits<double>::max();
    double minY = std::numeric_limits<double>::max();
    double minZ = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = std::numeric_limits<double>::lowest();
    double maxZ = std::numeric_limits<double>::lowest();
    for (int i = 0; i < mesh->vertexCount; ++i) {
        minX = std::min(minX, double(mesh->vertices[i * 3]));
        maxX = std::max(maxX, double(mesh->vertices[i * 3]));
        minY = std::min(minY, double(mesh->vertices[i * 3 + 1]));
        maxY = std::max(maxY, double(mesh->vertices[i * 3 + 1]));
        minZ = std::min(minZ, double(mesh->vertices[i * 3 + 2]));
        maxZ = std::max(maxZ, double(mesh->vertices[i * 3 + 2]));
    }

    const double cx = (minX + maxX) / 2.0;
    const double cy = (minY + maxY) / 2.0;
    const double cz = (minZ + maxZ) / 2.0;
    const double extent = std::max({maxX - minX, maxY - minY, maxZ - minZ});
    const double scale = extent > 1e-6 ? 2.0 / extent : 1.0;
    const double floatLimit = std::numeric_limits<float>::max();
    for (int i = 0; i < mesh->vertexCount; ++i) {
        const double x = (double(mesh->vertices[i * 3]) - cx) * scale;
        const double y = (double(mesh->vertices[i * 3 + 1]) - cy) * scale;
        const double z = (double(mesh->vertices[i * 3 + 2]) - cz) * scale;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)
            || std::abs(x) > floatLimit || std::abs(y) > floatLimit
            || std::abs(z) > floatLimit) {
            return false;
        }
        mesh->vertices[i * 3] = static_cast<float>(x);
        mesh->vertices[i * 3 + 1] = static_cast<float>(y);
        mesh->vertices[i * 3 + 2] = static_cast<float>(z);
    }
    return true;
}

}  // namespace

ModelCanvas::ModelCanvas(QWidget* parent) : QOpenGLWidget(parent) {
    setFormat(modelSurfaceFormat());
    setMinimumSize(200, 200);
}

bool ModelCanvas::graphicsAvailable(QString* diagnostic)
{
    if (diagnostic) diagnostic->clear();
    if (qEnvironmentVariable("VITREOUS_DISABLE_3D") == QStringLiteral("1")) {
        if (diagnostic)
            *diagnostic = QStringLiteral("3D display is disabled by VITREOUS_DISABLE_3D=1");
        return false;
    }

    QOpenGLContext* previousContext = QOpenGLContext::currentContext();
    QSurface* previousSurface = previousContext ? previousContext->surface() : nullptr;
    if (previousContext && !previousSurface) {
        if (diagnostic)
            *diagnostic = QStringLiteral("The current OpenGL context has no restorable surface");
        return false;
    }

    QOpenGLContext probe;
    QOffscreenSurface surface;
    QString reason;
    const bool available = [&]() {
        probe.setFormat(modelSurfaceFormat());
        if (!probe.create() || !probe.isValid()) {
            reason = QStringLiteral("A desktop OpenGL context could not be created");
            return false;
        }
        surface.setFormat(probe.format());
        surface.setScreen(probe.screen());
        surface.create();
        if (!surface.isValid() || !probe.makeCurrent(&surface)) {
            reason = QStringLiteral("An offscreen OpenGL surface could not be made current");
            return false;
        }
        if (!checkModelContext(&probe, &reason)) return false;

        // Qt's widget composition requires an FBO even for fixed-function
        // meshes. Check the feature before construction: a context can be
        // valid while exposing no framebuffer objects at all.
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        format.setSamples(0);
        QOpenGLFramebufferObject framebuffer(QSize(8, 8), format);
        if (!framebuffer.isValid() || !framebuffer.bind()) {
            reason = QStringLiteral("The OpenGL framebuffer could not be created or bound");
            return false;
        }
        framebuffer.release();
        return true;
    }(); // Destroy probe-owned framebuffer resources before restoring context.

    if (QOpenGLContext::currentContext() == &probe) probe.doneCurrent();
    if (previousContext && !previousContext->makeCurrent(previousSurface)) {
        if (diagnostic)
            *diagnostic = QStringLiteral("The previous OpenGL context could not be restored");
        return false;
    }
    if (diagnostic) *diagnostic = reason;
    return available;
}

// ── Mesh Loading ──────────────────────────────────────────────────────

MeshData ModelCanvas::loadOBJ(const QString& path, QString* diagnostic) {
    MeshData mesh;
    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string warn, err;

    std::ifstream input(nativeModelPath(path));
    if (!input) {
        appendDiagnostic(diagnostic, QStringLiteral("OBJ file could not be opened"));
        return mesh;
    }
    ObjMaterialReader materialReader(path);
    bool ok = tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err,
                               &input, &materialReader, true);
    const QString warningText = cleanParserDiagnostic(warn);
    const QString errorText = cleanParserDiagnostic(err);
    if (!warningText.isEmpty()) {
        appendDiagnostic(diagnostic,
            QStringLiteral("OBJ warning: %1").arg(warningText));
    }
    if (!errorText.isEmpty()) {
        appendDiagnostic(diagnostic,
            QStringLiteral("OBJ parser: %1").arg(errorText));
    }
    if (!ok) return mesh;

    // QA-swarm fix (high): tinyobjloader's fixIndex() does no upper-bound check,
    // so a malformed face line can yield an index past attrib.vertices/normals.
    // Validate against the actual element counts before the unchecked operator[].
    const size_t vertCount = attrib.vertices.size() / 3;
    const size_t normCount = attrib.normals.size() / 3;
    size_t rejectedFaces = 0;
    size_t invalidMaterialColors = 0;
    bool hasMaterialColors = false;
    for (const auto& shape : shapes) {
        size_t indexOffset = 0;
        for (size_t face = 0;
             face < shape.mesh.num_face_vertices.size(); ++face) {
            const size_t faceVertices = shape.mesh.num_face_vertices[face];
            bool validTriangle = faceVertices == 3 &&
                indexOffset + faceVertices <= shape.mesh.indices.size();
            if (validTriangle) {
                for (size_t vertex = 0; vertex < faceVertices; ++vertex) {
                    const auto& index = shape.mesh.indices[indexOffset + vertex];
                    if (index.vertex_index < 0 ||
                        static_cast<size_t>(index.vertex_index) >= vertCount) {
                        validTriangle = false;
                        break;
                    }
                }
            }

            if (!validTriangle) {
                ++rejectedFaces;
                indexOffset += faceVertices;
                continue;
            }

            // Kd is the material's diffuse RGB. The existing GL color array
            // accepts one color per expanded vertex; unassigned faces keep
            // the same ARGENT fallback as a model with no material library.
            float faceColor[] = {0.847f, 0.867f, 0.902f};
            const int materialId = face < shape.mesh.material_ids.size()
                ? shape.mesh.material_ids[face] : -1;
            if (materialId >= 0 &&
                static_cast<size_t>(materialId) < materials.size()) {
                const auto& material = materials[materialId];
                if (std::isfinite(material.diffuse[0]) &&
                    std::isfinite(material.diffuse[1]) &&
                    std::isfinite(material.diffuse[2])) {
                    for (int component = 0; component < 3; ++component) {
                        faceColor[component] = std::clamp(
                            static_cast<float>(material.diffuse[component]),
                            0.0f, 1.0f);
                    }
                    hasMaterialColors = true;
                } else {
                    ++invalidMaterialColors;
                }
            }

            for (size_t vertex = 0; vertex < faceVertices; ++vertex) {
                const auto& index = shape.mesh.indices[indexOffset + vertex];
                mesh.vertices.push_back(attrib.vertices[3 * index.vertex_index + 0]);
                mesh.vertices.push_back(attrib.vertices[3 * index.vertex_index + 1]);
                mesh.vertices.push_back(attrib.vertices[3 * index.vertex_index + 2]);

                if (index.normal_index >= 0 &&
                    static_cast<size_t>(index.normal_index) < normCount) {
                    mesh.normals.push_back(attrib.normals[3 * index.normal_index + 0]);
                    mesh.normals.push_back(attrib.normals[3 * index.normal_index + 1]);
                    mesh.normals.push_back(attrib.normals[3 * index.normal_index + 2]);
                } else {
                    mesh.normals.push_back(0.0f);
                    mesh.normals.push_back(1.0f);
                    mesh.normals.push_back(0.0f);
                }
                mesh.indices.push_back(
                    static_cast<unsigned int>(mesh.indices.size()));
                mesh.colors.insert(mesh.colors.end(), faceColor, faceColor + 3);
            }
            ++mesh.faceCount;
            indexOffset += faceVertices;
        }
    }
    if (!hasMaterialColors) mesh.colors.clear();
    if (invalidMaterialColors > 0) {
        appendDiagnostic(diagnostic,
            QStringLiteral("OBJ ignored %1 non-finite material color(s)")
                .arg(invalidMaterialColors));
    }
    if (rejectedFaces > 0) {
        appendDiagnostic(diagnostic,
            QStringLiteral("OBJ skipped %1 malformed or non-triangular face(s)")
                .arg(rejectedFaces));
    }
    if (!normalizeMesh(&mesh)) {
        mesh = MeshData{};
        appendDiagnostic(diagnostic,
            QStringLiteral("OBJ contains invalid or non-finite geometry"));
    }

    return mesh;
}

MeshData ModelCanvas::loadSTL(const QString& path, QString* diagnostic) {
    MeshData mesh;
    try {
        stl_reader::StlMesh<float, unsigned int> stl(nativeModelPath(path));
        const auto triangleCount = stl.num_tris();
        if (triangleCount >
            static_cast<decltype(triangleCount)>(
                std::numeric_limits<int>::max() / 3)) {
            appendDiagnostic(diagnostic,
                QStringLiteral("STL triangle count exceeds the supported limit"));
            return mesh;
        }
        const int numTris = static_cast<int>(triangleCount);
        mesh.faceCount = numTris;

        for (int i = 0; i < numTris; i++) {
            const float* n = stl.tri_normal(i);
            for (int v = 0; v < 3; v++) {
                const float* c = stl.tri_corner_coords(i, v);
                mesh.vertices.push_back(c[0]);
                mesh.vertices.push_back(c[1]);
                mesh.vertices.push_back(c[2]);
                mesh.normals.push_back(n[0]);
                mesh.normals.push_back(n[1]);
                mesh.normals.push_back(n[2]);
                mesh.indices.push_back(static_cast<unsigned int>(mesh.indices.size()));
            }
        }
        if (!normalizeMesh(&mesh)) {
            mesh = MeshData{};
            appendDiagnostic(diagnostic,
                QStringLiteral("STL contains invalid or non-finite geometry"));
        }
    } catch (const std::exception& exception) {
        appendDiagnostic(diagnostic,
            QStringLiteral("STL parser: %1")
                .arg(cleanParserDiagnostic(exception.what())));
    } catch (...) {
        appendDiagnostic(diagnostic,
            QStringLiteral("STL parser raised an unknown error"));
    }
    return mesh;
}

bool ModelCanvas::loadMesh(const QString& path) {
    m_lastError.clear();
    m_lastDiagnostic.clear();
    // A failed replacement must not leave a formerly loaded model available
    // for repaint under the failed filename. The incoming mesh is staged
    // below and committed only on success; the visible state is cleared now.
    m_mesh = MeshData{};
    update();

    const QFileInfo fileInfo(path);
    if (!fileInfo.exists() || !fileInfo.isFile()) {
        m_lastError = QStringLiteral("MODEL FILE NOT FOUND: %1")
            .arg(fileInfo.fileName().isEmpty() ? path : fileInfo.fileName());
        return false;
    }

    const QString ext = fileInfo.suffix().toLower();
    MeshData loaded;

    if (ext == "obj") loaded = loadOBJ(path, &m_lastDiagnostic);
    else if (ext == "stl") loaded = loadSTL(path, &m_lastDiagnostic);
    else {
        m_lastError = QStringLiteral(
            "UNSUPPORTED 3D FORMAT .%1 // USE OBJ OR STL").arg(ext);
        return false;
    }

    if (loaded.vertexCount == 0 || loaded.faceCount == 0) {
        m_lastError = m_lastDiagnostic.isEmpty()
            ? QStringLiteral("%1 CONTAINS NO RENDERABLE TRIANGLES")
                  .arg(ext.toUpper())
            : m_lastDiagnostic;
        return false;
    }

    m_mesh = std::move(loaded);
    resetCamera();
    update();
    return true;
}

void ModelCanvas::resetCamera() {
    m_rotX = -25.0f; m_rotY = 45.0f;
    m_panX = 0.0f; m_panY = 0.0f;
    m_zoom = 2.5f;
    update();
}

void ModelCanvas::toggleWireframe() { m_wireframe = !m_wireframe; update(); }
void ModelCanvas::toggleGrid() { m_showGrid = !m_showGrid; update(); }

// ── OpenGL ────────────────────────────────────────────────────────────

void ModelCanvas::initializeGL() {
    m_graphicsReady = false;
    QString diagnostic;
    if (!checkModelContext(context(), &diagnostic)) {
        qWarning().noquote() << "Vitreous 3D initialization unavailable:" << diagnostic;
        emit graphicsInitializationFailed(diagnostic);
        return;
    }
    initializeOpenGLFunctions();
    m_graphicsReady = true;
    glClearColor(0.02f, 0.016f, 0.016f, 1.0f);  // near STYGIAN
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHT1);
    glEnable(GL_COLOR_MATERIAL);
    glShadeModel(GL_SMOOTH);

    // Light 0: front-right key
    float light0_pos[] = {1.0f, 2.0f, 1.5f, 0.0f};
    float light0_dif[] = {0.8f, 0.8f, 0.8f, 1.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, light0_pos);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, light0_dif);

    // Light 1: back-left fill
    float light1_pos[] = {-1.0f, -0.5f, -1.0f, 0.0f};
    float light1_dif[] = {0.3f, 0.3f, 0.35f, 1.0f};
    glLightfv(GL_LIGHT1, GL_POSITION, light1_pos);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, light1_dif);

    // Material
    float mat_spec[] = {0.3f, 0.3f, 0.3f, 1.0f};
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, mat_spec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 30.0f);
}

void ModelCanvas::resizeGL(int w, int h) {
    if (!m_graphicsReady || !context() || !context()->isValid() ||
        QOpenGLContext::currentContext() != context()) return;
    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    float aspect = static_cast<float>(w) / std::max(h, 1);
    float fov = 45.0f;
    float zNear = 0.1f, zFar = 100.0f;
    float fTop = zNear * tanf(fov * 0.5f * static_cast<float>(M_PI) / 180.0f);
    float fRight = fTop * aspect;
    glFrustum(-fRight, fRight, -fTop, fTop, zNear, zFar);
    glMatrixMode(GL_MODELVIEW);
}

void ModelCanvas::paintGL() {
    if (!m_graphicsReady || !context() || !context()->isValid() ||
        QOpenGLContext::currentContext() != context()) return;
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glLoadIdentity();

    // Camera
    glTranslatef(m_panX, m_panY, -m_zoom);
    glRotatef(m_rotX, 1.0f, 0.0f, 0.0f);
    glRotatef(m_rotY, 0.0f, 1.0f, 0.0f);

    // Grid
    if (m_showGrid) drawGrid();

    // Mesh
    if (m_mesh.vertexCount > 0) {
        glPolygonMode(GL_FRONT_AND_BACK, m_wireframe ? GL_LINE : GL_FILL);

        // Default color: ARGENT silver
        glColor3f(0.847f, 0.867f, 0.902f);

        glEnableClientState(GL_VERTEX_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, m_mesh.vertices.data());

        if (!m_mesh.normals.empty()) {
            glEnableClientState(GL_NORMAL_ARRAY);
            glNormalPointer(GL_FLOAT, 0, m_mesh.normals.data());
        }

        if (!m_mesh.colors.empty()) {
            glEnableClientState(GL_COLOR_ARRAY);
            glColorPointer(3, GL_FLOAT, 0, m_mesh.colors.data());
        }

        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(m_mesh.indices.size()),
                       GL_UNSIGNED_INT, m_mesh.indices.data());

        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_NORMAL_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);

        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }
}

void ModelCanvas::drawGrid() {
    glDisable(GL_LIGHTING);
    glBegin(GL_LINES);
    // 10x10 grid at y = -1
    glColor3f(0.15f, 0.15f, 0.18f);
    for (int i = -5; i <= 5; i++) {
        float f = static_cast<float>(i) * 0.4f;
        glVertex3f(f, -1.0f, -2.0f); glVertex3f(f, -1.0f, 2.0f);
        glVertex3f(-2.0f, -1.0f, f); glVertex3f(2.0f, -1.0f, f);
    }
    // Axis indicators at origin
    glColor3f(0.8f, 0.2f, 0.2f); glVertex3f(0,0,0); glVertex3f(0.3f,0,0);  // X = red
    glColor3f(0.2f, 0.8f, 0.2f); glVertex3f(0,0,0); glVertex3f(0,0.3f,0);  // Y = green
    glColor3f(0.2f, 0.2f, 0.8f); glVertex3f(0,0,0); glVertex3f(0,0,0.3f);  // Z = blue
    glEnd();
    glEnable(GL_LIGHTING);
}

// ── Mouse Controls ────────────────────────────────────────────────────

void ModelCanvas::mousePressEvent(QMouseEvent* event) {
    m_lastMousePos = event->pos();
    m_mouseButton = event->button();
}

void ModelCanvas::mouseMoveEvent(QMouseEvent* event) {
    int dx = event->pos().x() - m_lastMousePos.x();
    int dy = event->pos().y() - m_lastMousePos.y();

    if (m_mouseButton == Qt::LeftButton) {
        m_rotY += dx * 0.5f;
        m_rotX += dy * 0.5f;
    } else if (m_mouseButton == Qt::RightButton || m_mouseButton == Qt::MiddleButton) {
        m_panX += dx * 0.005f * m_zoom;
        m_panY -= dy * 0.005f * m_zoom;
    }

    m_lastMousePos = event->pos();
    update();
}

void ModelCanvas::wheelEvent(QWheelEvent* event) {
    m_zoom -= event->angleDelta().y() * 0.003f;
    if (m_zoom < 0.1f) m_zoom = 0.1f;
    update();
    event->accept();
}
