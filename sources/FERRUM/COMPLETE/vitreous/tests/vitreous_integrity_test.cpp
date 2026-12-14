/* VITREOUS INTEGRITY TEST -- bridges, persistence, temp ownership, formats. */

#include "embedded_bridge_loader.h"
#include "external_link_policy.h"
#include "format_registry.h"
#include "gs_temp_lifecycle.h"
#include "ratings.h"
#include "text_preview.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTextStream>

#include <windows.h>

#include <algorithm>
#include <initializer_list>
#include <limits>

namespace {

QTextStream out(stdout);
QTextStream err(stderr);
QSet<QString> cleanupFiles;
QSet<QString> cleanupDirectories;

bool require(bool condition, const QString& message)
{
    if (condition) return true;
    err << "FAIL: " << message << Qt::endl;
    return false;
}

bool testBridgeCacheRootContract()
{
    const bool wasSet = qEnvironmentVariableIsSet(
        "VITREOUS_BRIDGE_CACHE_ROOT");
    const QByteArray previous = qgetenv("VITREOUS_BRIDGE_CACHE_ROOT");
    qputenv("VITREOUS_BRIDGE_CACHE_ROOT", QByteArrayLiteral("relative/cache"));
    const auto rejected = VitreousBridge::extractBundle(
        {{201, "pdf_bridge.dll"}});
    if (wasSet)
        qputenv("VITREOUS_BRIDGE_CACHE_ROOT", previous);
    else
        qunsetenv("VITREOUS_BRIDGE_CACHE_ROOT");

    const bool ok = require(
        !rejected && rejected.error.contains(QStringLiteral("absolute path")),
        QStringLiteral("bridge cache root accepted a relative override"));
    if (ok) out << "PASS: bridge cache root contract" << Qt::endl;
    return ok;
}

bool testBundle(const QString& label,
                std::initializer_list<VitreousBridge::EmbeddedResource> resources,
                const char* bridgeName,
                std::initializer_list<const char*> requiredExports,
                bool exerciseRepair = false)
{
    auto bundle = VitreousBridge::extractBundle(resources);
    if (!require(bool(bundle), label + QStringLiteral(": ") + bundle.error))
        return false;

    const QString normalized = QDir::fromNativeSeparators(bundle.directory);
    const QRegularExpression addressed(
        QStringLiteral("/bridges/v1/[0-9a-f]{64}$"));
    if (!require(addressed.match(normalized).hasMatch(),
                 label + QStringLiteral(": bundle path is not v1/SHA-256 addressed")))
        return false;

    for (const QString& path : bundle.files) {
        cleanupFiles.insert(path);
        cleanupDirectories.insert(QFileInfo(path).absolutePath());
    }

    const QString bridgePath = bundle.path(bridgeName);
    if (!require(!bridgePath.isEmpty() && QFileInfo::exists(bridgePath),
                 label + QStringLiteral(": bridge file missing")))
        return false;

    // A bridge may load against System32 on a development PC even when its
    // delivery is incomplete. Require the actual app-local runtime files.
    for (const char* runtime : {"msvcp140.dll", "vcruntime140.dll",
                                "vcruntime140_1.dll"}) {
        const QString runtimePath = bundle.path(runtime);
        if (!require(!runtimePath.isEmpty() && QFileInfo(runtimePath).size() > 0,
                     label + QStringLiteral(": missing embedded runtime ") +
                         QString::fromLatin1(runtime)))
            return false;
        if (exerciseRepair) {
            QFile original(runtimePath);
            if (!require(original.open(QIODevice::ReadOnly),
                         label + QStringLiteral(": runtime read failed")))
                return false;
            const QByteArray pristine = original.readAll();
            original.close();
            if (!require(QFile::remove(runtimePath),
                         label + QStringLiteral(": runtime removal fixture failed")))
                return false;
            const auto repairedBundle = VitreousBridge::extractBundle(resources);
            QFile repaired(runtimePath);
            if (!require(bool(repairedBundle) &&
                             repairedBundle.directory == bundle.directory &&
                             repaired.open(QIODevice::ReadOnly) &&
                             repaired.readAll() == pristine,
                         label + QStringLiteral(": runtime was not exactly restored")))
                return false;
        }
    }

    if (exerciseRepair) {
        QFile originalFile(bridgePath);
        if (!require(originalFile.open(QIODevice::ReadOnly),
                     label + QStringLiteral(": could not read pristine bridge")))
            return false;
        const QByteArray pristine = originalFile.readAll();
        originalFile.close();

        QFile corrupt(bridgePath);
        if (!require(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate),
                     label + QStringLiteral(": could not stage stale cache fixture")))
            return false;
        if (!require(corrupt.write("stale", 5) == 5,
                     label + QStringLiteral(": stale cache fixture write failed")))
            return false;
        corrupt.close();

        bundle = VitreousBridge::extractBundle(resources);
        if (!require(bool(bundle),
                     label + QStringLiteral(": repair failed: ") + bundle.error))
            return false;
        QFile repaired(bundle.path(bridgeName));
        if (!require(repaired.open(QIODevice::ReadOnly) &&
                         repaired.readAll() == pristine,
                     label + QStringLiteral(": stale bridge was not exactly repaired")))
            return false;
    }

    QString loadError;
    HMODULE module = static_cast<HMODULE>(
        VitreousBridge::loadLibrarySecure(bundle.path(bridgeName), &loadError));
    if (!require(module != nullptr,
                 label + QStringLiteral(": ") + loadError))
        return false;

    bool ok = true;
    for (const char* exportName : requiredExports) {
        ok = require(GetProcAddress(module, exportName) != nullptr,
                     label + QStringLiteral(": missing export ") +
                         QString::fromLatin1(exportName)) && ok;
    }
    FreeLibrary(module);
    if (ok) out << "PASS: " << label << Qt::endl;
    return ok;
}

bool testRatingsReceipts()
{
    QTemporaryDir temp;
    if (!require(temp.isValid(), QStringLiteral("ratings: temporary directory failed")))
        return false;

    const QString firstDir = QDir(temp.path()).filePath(QStringLiteral("first"));
    const QString secondDir = QDir(temp.path()).filePath(QStringLiteral("second"));
    QDir().mkpath(firstDir);
    QDir().mkpath(secondDir);
    const QString firstAsset = QDir(firstDir).filePath(QStringLiteral("one.png"));
    const QString secondAsset = QDir(secondDir).filePath(QStringLiteral("two.png"));

    Ratings ratings;
    if (!require(bool(ratings.loadForDirectory(firstAsset)),
                 QStringLiteral("ratings: first directory load failed")))
        return false;
    ratings.setRating(QStringLiteral("one.png"), 4);
    if (!require(bool(ratings.loadForDirectory(secondAsset)),
                 QStringLiteral("ratings: directory transition did not save dirty state")))
        return false;

    QFile firstJson(QDir(firstDir).filePath(QStringLiteral(".vitreous_ratings.json")));
    if (!require(firstJson.open(QIODevice::ReadOnly),
                 QStringLiteral("ratings: persisted sidecar missing")))
        return false;
    const QJsonObject firstObject = QJsonDocument::fromJson(firstJson.readAll()).object();
    if (!require(firstObject.value(QStringLiteral("one.png")).toInt() == 4,
                 QStringLiteral("ratings: persisted value mismatch")))
        return false;

    ratings.setRating(QStringLiteral("two.png"), 5);
    const auto saveReceipt = ratings.save();
    if (!require(bool(saveReceipt),
                 QStringLiteral("ratings: save receipt failed: ") + saveReceipt.error))
        return false;
    if (!require(bool(ratings.save()),
                 QStringLiteral("ratings: clean no-op receipt was not successful")))
        return false;

    const QString failureDir = QDir(temp.path()).filePath(QStringLiteral("failure"));
    QDir().mkpath(failureDir);
    const QString failureSidecar =
        QDir(failureDir).filePath(QStringLiteral(".vitreous_ratings.json"));
    Ratings failingRatings;
    if (!require(bool(failingRatings.loadForDirectory(
                         QDir(failureDir).filePath(QStringLiteral("blocked.png")))),
                 QStringLiteral("ratings: failure fixture load failed")))
        return false;
    failingRatings.setRating(QStringLiteral("blocked.png"), 3);
    QDir().mkpath(failureSidecar);
    const auto failureReceipt = failingRatings.save();
    if (!require(!failureReceipt && !failureReceipt.error.isEmpty(),
                 QStringLiteral("ratings: write failure did not return an error receipt")))
        return false;
    if (!require(QDir().rmdir(failureSidecar),
                 QStringLiteral("ratings: could not release failure fixture")))
        return false;
    if (!require(bool(failingRatings.save()),
                 QStringLiteral("ratings: failed save did not retain its pending delta")))
        return false;

    out << "PASS: ratings receipts" << Qt::endl;
    return true;
}

bool testRatingsConcurrentMerge()
{
    QTemporaryDir temp;
    if (!require(temp.isValid(),
                 QStringLiteral("ratings merge: temporary directory failed")))
        return false;

    const QString xAsset = QDir(temp.path()).filePath(QStringLiteral("x.png"));
    const QString yAsset = QDir(temp.path()).filePath(QStringLiteral("y.png"));

    Ratings first;
    Ratings second;
    if (!require(bool(first.loadForDirectory(xAsset))
                     && bool(second.loadForDirectory(yAsset)),
                 QStringLiteral("ratings merge: initial snapshots failed")))
        return false;

    first.setRating(QStringLiteral("x.png"), 4);
    second.setRating(QStringLiteral("y.png"), 5);
    if (!require(bool(first.save()) && bool(second.save()),
                 QStringLiteral("ratings merge: disjoint saves failed")))
        return false;

    Ratings observer;
    if (!require(bool(observer.loadForDirectory(xAsset))
                     && observer.getRating(QStringLiteral("x.png")) == 4
                     && observer.getRating(QStringLiteral("y.png")) == 5,
                 QStringLiteral("ratings merge: later writer erased a disjoint update")))
        return false;

    Ratings clearer;
    Ratings updater;
    if (!require(bool(clearer.loadForDirectory(xAsset))
                     && bool(updater.loadForDirectory(yAsset)),
                 QStringLiteral("ratings merge: tombstone snapshots failed")))
        return false;
    clearer.setRating(QStringLiteral("x.png"), 0);
    updater.setRating(QStringLiteral("y.png"), 3);
    if (!require(bool(clearer.save()) && bool(updater.save()),
                 QStringLiteral("ratings merge: tombstone saves failed")))
        return false;

    if (!require(bool(observer.loadForDirectory(xAsset))
                     && observer.getRating(QStringLiteral("x.png")) == 0
                     && observer.getRating(QStringLiteral("y.png")) == 3,
                 QStringLiteral("ratings merge: stale writer resurrected a tombstone")))
        return false;

    out << "PASS: ratings multi-instance delta merge" << Qt::endl;
    return true;
}

bool testRatingsLockContention()
{
    QTemporaryDir temp;
    if (!require(temp.isValid(),
                 QStringLiteral("ratings lock: temporary directory failed")))
        return false;

    const QString asset = QDir(temp.path()).filePath(QStringLiteral("locked.png"));
    const QString sidecar =
        QDir(temp.path()).filePath(QStringLiteral(".vitreous_ratings.json"));

    Ratings ratings;
    if (!require(bool(ratings.loadForDirectory(asset)),
                 QStringLiteral("ratings lock: initial snapshot failed")))
        return false;
    ratings.setRating(QStringLiteral("locked.png"), 2);

    QLockFile blocker(sidecar + QStringLiteral(".lock"));
    blocker.setStaleLockTime(30000);
    if (!require(blocker.tryLock(0),
                 QStringLiteral("ratings lock: contention fixture failed")))
        return false;

    const auto blockedReceipt = ratings.save();
    blocker.unlock();
    if (!require(!blockedReceipt && !blockedReceipt.error.isEmpty(),
                 QStringLiteral("ratings lock: concurrent writer was ignored")))
        return false;
    if (!require(bool(ratings.save()),
                 QStringLiteral("ratings lock: pending delta was lost after contention")))
        return false;

    Ratings observer;
    if (!require(bool(observer.loadForDirectory(asset))
                     && observer.getRating(QStringLiteral("locked.png")) == 2,
                 QStringLiteral("ratings lock: retry did not publish pending delta")))
        return false;

    out << "PASS: ratings lock contention and retry" << Qt::endl;
    return true;
}

bool testTextPreviewBounds()
{
    QTemporaryDir temp;
    if (!require(temp.isValid(),
                 QStringLiteral("text preview: temporary directory failed")))
        return false;

    const QString millionLinePath =
        QDir(temp.path()).filePath(QStringLiteral("million_lines.txt"));
    QFile millionLineFile(millionLinePath);
    if (!require(millionLineFile.open(QIODevice::WriteOnly)
                     && millionLineFile.write(QByteArray(1000000, '\n')) == 1000000,
                 QStringLiteral("text preview: million-line fixture write failed")))
        return false;
    millionLineFile.close();

    const auto millionLinePreview =
        VitreousTextPreview::load(millionLinePath);
    if (!require(bool(millionLinePreview)
                     && millionLinePreview.truncated
                     && millionLinePreview.lines.size()
                            <= VitreousTextPreview::kMaxLines
                     && millionLinePreview.lines.last().contains(
                            QStringLiteral("PREVIEW TRUNCATED")),
                 QStringLiteral("text preview: line-count cap was not visible")))
        return false;

    const QString extremeLinePath =
        QDir(temp.path()).filePath(QStringLiteral("extreme_line.txt"));
    QFile extremeLineFile(extremeLinePath);
    if (!require(extremeLineFile.open(QIODevice::WriteOnly)
                     && extremeLineFile.write(QByteArray(65536, 'X')) == 65536
                     && extremeLineFile.resize(10000000),
                 QStringLiteral("text preview: extreme-line fixture write failed")))
        return false;
    extremeLineFile.close();

    const auto extremeLinePreview =
        VitreousTextPreview::load(extremeLinePath);
    bool allLinesBounded = true;
    for (const QString& line : extremeLinePreview.lines) {
        allLinesBounded = allLinesBounded
            && line.size() <= VitreousTextPreview::kMaxLineCodeUnits;
    }
    if (!require(bool(extremeLinePreview)
                     && extremeLinePreview.truncated
                     && extremeLinePreview.sourceBytesRead
                            <= VitreousTextPreview::kMaxSourceBytes
                     && allLinesBounded,
                 QStringLiteral("text preview: byte/line-width cap failed")))
        return false;

    const QSize hostileSize = VitreousTextPreview::boundedCanvasSize(
        (std::numeric_limits<qint64>::max)(),
        (std::numeric_limits<qint64>::max)(),
        (std::numeric_limits<qint64>::max)());
    const qint64 hostilePixels =
        qint64(hostileSize.width()) * qint64(hostileSize.height());
    if (!require(hostileSize.width() <= VitreousTextPreview::kMaxCanvasWidth
                     && hostileSize.height()
                            <= VitreousTextPreview::kMaxCanvasHeight
                     && hostilePixels <= VitreousTextPreview::kMaxCanvasPixels,
                 QStringLiteral("text preview: saturating canvas bound failed")))
        return false;

    QStringList tooManyVisibleLines;
    for (int i = 0; i < VitreousTextPreview::kMaxLines; ++i)
        tooManyVisibleLines.append(QStringLiteral("line"));
    const QStringList fitted = VitreousTextPreview::fitLinesToCanvas(
        tooManyVisibleLines, 100, VitreousTextPreview::kMinCanvasHeight);
    if (!require(fitted.size() < tooManyVisibleLines.size()
                     && fitted.last().contains(QStringLiteral("PREVIEW TRUNCATED")),
                 QStringLiteral("text preview: canvas clipping hid truncation notice")))
        return false;

    out << "PASS: bounded text preview" << Qt::endl;
    return true;
}

bool testExternalLinkPolicy()
{
    int dispatchCount = 0;
    QUrl dispatched;
    const auto successDispatcher = [&](const QUrl& url) {
        ++dispatchCount;
        dispatched = url;
        return true;
    };

    const auto https = VitreousExternalLinks::open(
        QStringLiteral("https://example.com/document"), successDispatcher);
    if (!require(bool(https) && dispatchCount == 1
                     && dispatched.scheme() == QStringLiteral("https"),
                 QStringLiteral("external links: HTTPS was not dispatched")))
        return false;

    const QStringList rejectedUris = {
        QStringLiteral("file:///C:/Windows/System32/calc.exe"),
        QStringLiteral("custom-handler:payload"),
        QStringLiteral("javascript:alert(1)"),
        QStringLiteral("relative/path"),
    };
    for (const QString& uri : rejectedUris) {
        const auto rejected =
            VitreousExternalLinks::open(uri, successDispatcher);
        if (!require(rejected.status == VitreousExternalLinks::Status::Rejected
                         && dispatchCount == 1,
                     QStringLiteral("external links: unsafe URI reached dispatcher: ")
                         + uri))
            return false;
    }

    const auto failed = VitreousExternalLinks::open(
        QStringLiteral("http://example.com"),
        [](const QUrl&) { return false; });
    if (!require(failed.status == VitreousExternalLinks::Status::LaunchFailed
                     && !failed.error.isEmpty(),
                 QStringLiteral("external links: dispatcher failure was hidden")))
        return false;

    out << "PASS: external link scheme and launch policy" << Qt::endl;
    return true;
}

QSet<QString> extensionsAdvertisedBy(const QString& filter)
{
    QSet<QString> extensions;
    const QRegularExpression pattern(
        QStringLiteral("\\*\\.([A-Za-z0-9]+)"));
    auto matches = pattern.globalMatch(filter);
    while (matches.hasNext())
        extensions.insert(matches.next().captured(1).toLower());
    return extensions;
}

bool testFormatRegistryTruth()
{
    const QSet<QString> expectedModels = {
        QStringLiteral("obj"), QStringLiteral("stl")
    };
    const QSet<QString> formerFalseClaims = {
        QStringLiteral("ply"), QStringLiteral("gltf"),
        QStringLiteral("glb"), QStringLiteral("fbx"),
        QStringLiteral("3ds"), QStringLiteral("dae"),
        QStringLiteral("3mf"), QStringLiteral("amf"),
        QStringLiteral("off"), QStringLiteral("x3d")
    };

    bool ok = true;
    ok = require(Formats::modelExtensions() == expectedModels,
                 QStringLiteral("format registry: model extension set drifted")) && ok;
    for (const QString& extension : expectedModels) {
        ok = require(Formats::classify(extension) == Formats::Kind::MODEL_3D &&
                         Formats::isSupported(extension),
                     QStringLiteral("format registry: supported model not classified: ") +
                         extension) && ok;
    }
    for (const QString& extension : formerFalseClaims) {
        ok = require(Formats::classify(extension) == Formats::Kind::UNKNOWN &&
                         !Formats::isSupported(extension),
                     QStringLiteral("format registry: unimplemented model advertised: ") +
                         extension) && ok;
    }

    const QStringList filters = Formats::allFilters();
    QString modelFilter;
    for (const QString& filter : filters) {
        if (filter.startsWith(QStringLiteral("3D Models ("))) {
            modelFilter = filter;
            break;
        }
    }
    ok = require(!modelFilter.isEmpty(),
                 QStringLiteral("format registry: 3D model filter missing")) && ok;
    ok = require(extensionsAdvertisedBy(modelFilter) == expectedModels,
                 QStringLiteral("format registry: 3D model filter is not OBJ/STL exact")) && ok;

    const QSet<QString> allSupported = filters.isEmpty()
        ? QSet<QString>{}
        : extensionsAdvertisedBy(filters.first());
    QSet<QString> missingModels = expectedModels;
    missingModels.subtract(allSupported);
    ok = require(missingModels.isEmpty(),
                 QStringLiteral("format registry: All Supported omits OBJ or STL")) && ok;
    QSet<QString> falseClaimsPresent = formerFalseClaims;
    falseClaimsPresent.intersect(allSupported);
    ok = require(falseClaimsPresent.isEmpty(),
                 QStringLiteral("format registry: All Supported contains false 3D claims")) && ok;

    if (ok) out << "PASS: format registry model truth" << Qt::endl;
    return ok;
}

bool testGsTempLifecycle()
{
    QTemporaryDir temp;
    if (!require(temp.isValid(),
                 QStringLiteral("GS temp lifecycle: temporary directory failed")))
        return false;

    auto createOwned = [&temp](QString* path) {
        QTemporaryFile file(VitreousGsTemp::processOwnedTemplate(temp.path()));
        file.setAutoRemove(false);
        if (!file.open() || file.write("pdf", 3) != 3) return false;
        *path = file.fileName();
        file.close();
        return true;
    };

    QString livePath;
    QString reusedPath;
    QString deadPath;
    if (!require(createOwned(&livePath) && createOwned(&reusedPath) &&
                     createOwned(&deadPath),
                 QStringLiteral("GS temp lifecycle: owned fixtures failed")))
        return false;

    const QRegularExpression ownedName(
        QStringLiteral(
            R"(^vitreous_ps_p([1-9][0-9]*)_t([0-9a-f]{16})_[A-Za-z0-9]{6}\.pdf$)"),
        QRegularExpression::CaseInsensitiveOption);

    auto renameCapture = [&](QString* path, int capture,
                             const QString& replacement) {
        const QString name = QFileInfo(*path).fileName();
        const QRegularExpressionMatch match = ownedName.match(name);
        if (!match.hasMatch()) return false;
        QString altered = name;
        altered.replace(match.capturedStart(capture),
                        match.capturedLength(capture), replacement);
        const QString destination = QDir(temp.path()).filePath(altered);
        if (!QFile::rename(*path, destination)) return false;
        *path = destination;
        return true;
    };

    const QRegularExpressionMatch liveMatch =
        ownedName.match(QFileInfo(livePath).fileName());
    if (!require(liveMatch.hasMatch(),
                 QStringLiteral("GS temp lifecycle: owned filename malformed")))
        return false;
    const QString actualToken = liveMatch.captured(2);
    // Zero is a deliberate conservative sentinel in production (a live PID
    // with an unqueryable creation time is preserved), so PID-reuse coverage
    // must use a different nonzero token.
    const QString differentToken = actualToken == QString(16, QLatin1Char('1'))
        ? QString(16, QLatin1Char('2'))
        : QString(16, QLatin1Char('1'));
    if (!require(renameCapture(&reusedPath, 2, differentToken),
                 QStringLiteral("GS temp lifecycle: PID-reuse fixture failed")))
        return false;
    if (!require(renameCapture(&deadPath, 1, QStringLiteral("4294967294")),
                 QStringLiteral("GS temp lifecycle: dead-PID fixture failed")))
        return false;

    const QString recentLegacy =
        QDir(temp.path()).filePath(QStringLiteral("vitreous_ps_recent.pdf"));
    const QString agedLegacy =
        QDir(temp.path()).filePath(QStringLiteral("vitreous_ps_convert.pdf"));
    const QString unrelated =
        QDir(temp.path()).filePath(QStringLiteral("unrelated.pdf"));
    for (const QString& path : {recentLegacy, agedLegacy, unrelated}) {
        QFile file(path);
        if (!require(file.open(QIODevice::WriteOnly) && file.write("pdf", 3) == 3,
                     QStringLiteral("GS temp lifecycle: legacy fixture failed")))
            return false;
        file.close();
    }

    QFile aged(agedLegacy);
    if (!require(aged.open(QIODevice::ReadWrite) &&
                     aged.setFileTime(QDateTime::currentDateTimeUtc().addDays(-8),
                                      QFileDevice::FileModificationTime),
                 QStringLiteral("GS temp lifecycle: could not age legacy fixture")))
        return false;
    aged.close();

    const VitreousGsTemp::ScavengeResult result =
        VitreousGsTemp::scavengeOrphans(temp.path());
    out << "GS TEMP RESULT: removed=" << result.removed
        << " live=" << result.preservedLive
        << " unknown=" << result.preservedUnknown
        << " recent_legacy=" << result.preservedRecentLegacy
        << " failures=" << result.failures
        << " | live_exists=" << QFileInfo::exists(livePath)
        << " reused_exists=" << QFileInfo::exists(reusedPath)
        << " dead_exists=" << QFileInfo::exists(deadPath)
        << " aged_exists=" << QFileInfo::exists(agedLegacy)
        << Qt::endl;
    bool ok = true;
    ok = require(result.removed == 3,
                 QStringLiteral("GS temp lifecycle: expected three reclaimed files")) && ok;
    ok = require(result.preservedLive == 1 && result.preservedUnknown == 0,
                 QStringLiteral("GS temp lifecycle: live ownership result mismatch")) && ok;
    ok = require(result.preservedRecentLegacy == 1 && result.failures == 0,
                 QStringLiteral("GS temp lifecycle: legacy policy result mismatch")) && ok;
    ok = require(QFileInfo::exists(livePath) && QFileInfo::exists(recentLegacy) &&
                     QFileInfo::exists(unrelated),
                 QStringLiteral("GS temp lifecycle: protected fixture was deleted")) && ok;
    ok = require(!QFileInfo::exists(reusedPath) && !QFileInfo::exists(deadPath) &&
                     !QFileInfo::exists(agedLegacy),
                 QStringLiteral("GS temp lifecycle: orphan fixture survived")) && ok;

    if (ok) out << "PASS: GS temp ownership and scavenging" << Qt::endl;
    return ok;
}

void cleanupBridgeFixtures()
{
    for (const QString& path : cleanupFiles) QFile::remove(path);

    QStringList directories(cleanupDirectories.begin(), cleanupDirectories.end());
    std::sort(directories.begin(), directories.end(),
              [](const QString& a, const QString& b) {
                  return a.size() > b.size();
              });
    for (const QString& directory : directories) QDir().rmdir(directory);

    if (!directories.isEmpty()) {
        QDir hashDir(directories.first());
        hashDir.cdUp();
        const QString versionDir = hashDir.absolutePath();
        hashDir.cdUp();
        const QString bridgesDir = hashDir.absolutePath();
        QDir().rmdir(versionDir);
        QDir().rmdir(bridgesDir);
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Armistice"));
    QCoreApplication::setApplicationName(QStringLiteral("VitreousIntegrityTest"));

    bool ok = true;
    ok = testBridgeCacheRootContract() && ok;
    ok = testBundle(QStringLiteral("PDF bridge"), {{201, "pdf_bridge.dll"}},
                    "pdf_bridge.dll",
                    {"pdf_open", "pdf_close", "pdf_page_count",
                     "pdf_render_page", "pdf_free_pixels"}) && ok;
    ok = testBundle(QStringLiteral("Ghostscript bridge"),
                    {{202, "gs_bridge.dll"}, {203, "gsdll64.dll"}},
                    "gs_bridge.dll", {"gs_ps_to_pdf"}) && ok;
    ok = testBundle(QStringLiteral("Ghostscript runtime"),
                    {{202, "gs_bridge.dll"}, {203, "gsdll64.dll"}},
                    "gsdll64.dll",
                    {"gsapi_new_instance", "gsapi_delete_instance",
                     "gsapi_init_with_args", "gsapi_exit"}) && ok;
    ok = testBundle(QStringLiteral("RAW bridge"), {{204, "raw_bridge.dll"}},
                    "raw_bridge.dll", {"raw_decode", "raw_free_pixels"}, true) && ok;
    ok = testBundle(QStringLiteral("AVIF bridge"), {{205, "avif_bridge.dll"}},
                    "avif_bridge.dll", {"avif_decode", "avif_free_pixels"}) && ok;
    ok = require(!FindResourceW(nullptr, MAKEINTRESOURCEW(206), RT_RCDATA),
                 QStringLiteral("The retired HEIF bridge resource is embedded")) && ok;
    ok = testBundle(QStringLiteral("DjVu bridge"),
                    {{207, "djvu_bridge.dll"}, {209, "djvulibre.dll"}},
                    "djvu_bridge.dll",
                    {"djvu_open", "djvu_close", "djvu_page_count",
                     "djvu_render_page", "djvu_free_pixels"}) && ok;
    ok = testBundle(QStringLiteral("JXL bridge"), {{208, "jxl_bridge.dll"}},
                    "jxl_bridge.dll", {"jxl_decode", "jxl_free_pixels"}) && ok;
    ok = testRatingsReceipts() && ok;
    ok = testRatingsConcurrentMerge() && ok;
    ok = testRatingsLockContention() && ok;
    ok = testTextPreviewBounds() && ok;
    ok = testExternalLinkPolicy() && ok;
    ok = testGsTempLifecycle() && ok;
    ok = testFormatRegistryTruth() && ok;

    cleanupBridgeFixtures();
    out << (ok ? "ALL VITREOUS INTEGRITY TESTS PASSED"
               : "VITREOUS INTEGRITY TESTS FAILED")
        << Qt::endl;
    return ok ? 0 : 1;
}
