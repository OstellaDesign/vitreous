#include "model_canvas.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextStream>

#include <cmath>

// Inspect the exact colors submitted by the production model loader without
// showing a QOpenGLWidget or relying on virtual-machine graphics.
struct VitreousModelProbe {
    static const MeshData& mesh(const ModelCanvas& canvas) {
        return canvas.m_mesh;
    }
};

namespace {

int verifyObjMaterials(QTextStream& out, QTextStream& error)
{
    auto require = [&error](bool condition, const QString& message) {
        if (!condition)
            error << "OBJ_MATERIAL_VERIFY FAIL: " << message << Qt::endl;
        return condition;
    };
    auto writeFixture = [](const QString& path, const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
               file.write(bytes) == bytes.size();
    };
    QTemporaryDir temp(QStringLiteral("vitreous_obj_material_test_XXXXXX"));
    if (!require(temp.isValid(), QStringLiteral("temporary directory")))
        return 2;
    const QDir root(QFileInfo(temp.path()).absoluteFilePath());
    const QString unrelatedDirectory = root.filePath(QStringLiteral("unrelated"));
    if (!require(QDir().mkpath(unrelatedDirectory),
                 QStringLiteral("unrelated working directory")))
        return 2;
    struct RestoreDirectory {
        QString previous = QDir::currentPath();
        ~RestoreDirectory() { QDir::setCurrent(previous); }
    } restoreDirectory;
    if (!require(QDir::setCurrent(unrelatedDirectory),
                 QStringLiteral("switch working directory")))
        return 2;

    const QByteArray material =
        "newmtl first\nKd 0.125 0.5 0.875\n"
        "newmtl second\nKd 0.75 0.25 0.0625\n";
    const QByteArray wrongMaterial =
        "newmtl first\nKd 1 0 0\n"
        "newmtl second\nKd 1 0 0\n";
    const QByteArray geometry =
        "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 1 1 0\n"
        "usemtl first\nf 1 2 3\nusemtl second\nf 2 4 3\n";

    for (bool unicode : {false, true}) {
        const QString label = unicode ? QStringLiteral("Unicode")
                                      : QStringLiteral("ASCII");
        const QString directoryName = unicode
            ? QStringLiteral("models_") + QChar(0x03c6)
            : QStringLiteral("models");
        const QDir modelDirectory(root.filePath(directoryName));
        const QString materialName = unicode
            ? QStringLiteral("palette_") + QChar(0x96ea) + QStringLiteral(".mtl")
            : QStringLiteral("palette.mtl");
        const QString modelName = unicode
            ? QStringLiteral("model_") + QChar(0x03b1) + QStringLiteral(".obj")
            : QStringLiteral("model.obj");
        const QString modelPath = modelDirectory.filePath(modelName);
        const QString materialPath = modelDirectory.filePath(materialName);
        const QByteArray object = QByteArray("mtllib ") +
            materialName.toUtf8() + '\n' + geometry;
        if (!require(QDir().mkpath(modelDirectory.absolutePath()) &&
                         writeFixture(modelPath, object) &&
                         writeFixture(materialPath, material) &&
                         writeFixture(QDir(unrelatedDirectory).filePath(materialName),
                                      wrongMaterial),
                     label + QStringLiteral(" fixtures")))
            return 2;

        ModelCanvas canvas;
        if (!require(canvas.loadMesh(modelPath), label + QStringLiteral(": ") +
                         canvas.lastError()))
            return 2;
        const MeshData& mesh = VitreousModelProbe::mesh(canvas);
        if (!require(mesh.vertexCount == 6 && mesh.faceCount == 2 &&
                         mesh.colors.size() == mesh.vertices.size(),
                     label + QStringLiteral(" geometry/color cardinality")))
            return 2;
        const float expected[2][3] = {{0.125f, 0.5f, 0.875f},
                                     {0.75f, 0.25f, 0.0625f}};
        for (int vertex = 0; vertex < 6; ++vertex) {
            for (int component = 0; component < 3; ++component) {
                if (!require(std::abs(mesh.colors[vertex * 3 + component] -
                                      expected[vertex / 3][component]) < 1e-6f,
                             label + QStringLiteral(" adjacent MTL diffuse color")))
                    return 2;
            }
        }
        if (!require(canvas.lastDiagnostic().isEmpty(),
                     label + QStringLiteral(" unexpected parser warning: ") +
                         canvas.lastDiagnostic()))
            return 2;

        // Keep the conflicting cwd library present. Removing the actual
        // adjacent library must leave geometry usable with ARGENT fallback,
        // never quietly import the cwd file's red material.
        const std::vector<float> originalVertices = mesh.vertices;
        if (!require(QFile::remove(materialPath) && canvas.loadMesh(modelPath),
                     label + QStringLiteral(" missing MTL must preserve geometry")))
            return 2;
        const MeshData& missing = VitreousModelProbe::mesh(canvas);
        if (!require(missing.vertexCount == 6 && missing.faceCount == 2 &&
                         missing.vertices == originalVertices &&
                         missing.colors.empty() &&
                         canvas.lastDiagnostic().contains(materialName) &&
                         canvas.lastDiagnostic().contains(QStringLiteral("could not be opened")),
                     label + QStringLiteral(" missing MTL fallback/diagnostic")))
            return 2;
    }
    out << "OBJ_MATERIAL_VERIFY PASS: adjacent diffuse colors from unrelated cwd; "
           "Unicode OBJ/MTL; missing-library ARGENT fallback"
        << Qt::endl;
    return 0;
}

}  // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    QTextStream out(stdout);
    QTextStream error(stderr);

    if (arguments.size() == 2 &&
        arguments[1] == QStringLiteral("--obj-materials"))
        return verifyObjMaterials(out, error);

    const bool longPathMode = arguments.size() == 3 &&
        arguments[2] == QStringLiteral("--long");
    if (arguments.size() != 2 && !longPathMode) {
        error << "UNICODE_MODEL_VERIFY FAIL: expected STL fixture [--long]"
              << Qt::endl;
        return 64;
    }

    const QString source = QFileInfo(arguments[1])
                               .absoluteFilePath();
    QTemporaryDir temp(QStringLiteral("vitreous_model_test_XXXXXX"));
    if (!temp.isValid()) {
        error << "UNICODE_MODEL_VERIFY FAIL: temporary directory" << Qt::endl;
        return 2;
    }

    QString destinationDir = temp.path();
    const QString unicodeName = QStringLiteral("model_") + QChar(0x03c6) +
        QStringLiteral(".stl");
    if (longPathMode) {
        int segmentNumber = 0;
        while (QDir(destinationDir).filePath(unicodeName).size() <= 280) {
            destinationDir = QDir(destinationDir).filePath(
                QStringLiteral("segment_%1_0123456789abcdef0123456789abcdef")
                    .arg(segmentNumber++, 2, 10, QLatin1Char('0')));
        }
        if (!QDir().mkpath(destinationDir)) {
            error << "UNICODE_LONG_MODEL_VERIFY FAIL: long directory creation"
                  << Qt::endl;
            return 2;
        }
    }

    const QString unicodePath = QDir(destinationDir).filePath(unicodeName);
#ifdef Q_OS_WIN
    if (longPathMode &&
        (unicodePath.size() <= 260 || unicodePath.startsWith("\\\\?\\"))) {
        error << "UNICODE_LONG_MODEL_VERIFY FAIL: fixture is not an "
                 "unprefixed >260-character path"
              << Qt::endl;
        return 2;
    }
#endif
    if (!QFile::copy(source, unicodePath)) {
        error << (longPathMode ? "UNICODE_LONG_MODEL_VERIFY FAIL: "
                              : "UNICODE_MODEL_VERIFY FAIL: ")
              << "fixture copy" << Qt::endl;
        return 2;
    }

    ModelCanvas canvas;
    if (!canvas.loadMesh(unicodePath)) {
        error << (longPathMode ? "UNICODE_LONG_MODEL_VERIFY FAIL: "
                              : "UNICODE_MODEL_VERIFY FAIL: ")
              << canvas.lastError()
              << Qt::endl;
        return 2;
    }

    out << (longPathMode ? "UNICODE_LONG_MODEL_VERIFY PASS: "
                        : "UNICODE_MODEL_VERIFY PASS: ")
        << "STL path_chars=" << unicodePath.size() << " vertices="
        << canvas.vertexCount() << " faces=" << canvas.faceCount()
        << Qt::endl;
    return 0;
}
