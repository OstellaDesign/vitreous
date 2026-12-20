/*
 * ARMISTICE BOOTSTRAP -- Implementation
 * Full GRADUS_ALCHYMIAE map (72 identities) + SHA256 hash diviner.
 * Exact parity with armistice_bootstrap.py _FALLBACK_GRADUS.
 *
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_startup_trace.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_persistence.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <cmath>

// ── FLEET-WIDE QRC FORCE-LINK ─────────────────────────────────────────────
// armistice_core embeds the Translexicon tablet (see FERRUM/core/CMakeLists.txt)
// so every onefile exe carries the corpus. But MSVC's linker strips TUs from
// static libraries that have no referenced symbols — so in apps that never call
// Translexicon::parse() (e.g. genesis, pleroma, numinosum) the generated
// qrc_armistice_core.cpp gets DCE'd and the easter egg vanishes.
//
// This global static initializer forces `qInitResources_armistice_core` to be
// externally referenced from bootstrap.cpp. Every app in the fleet links
// bootstrap via gradusAlchymiae()/hashDiviner()/etc., so bootstrap.cpp is
// always pulled in, and the external reference here keeps the qrc TU alive.
// The initializer runs once at process start; the Qt runtime no-ops duplicate
// Q_INIT_RESOURCE calls.
namespace {
    struct ArmisticeCoreResourceInit {
        ArmisticeCoreResourceInit() {
            Armistice::markStartupPhase(QStringLiteral("resources_begin"));
            Q_INIT_RESOURCE(armistice_core);
            Armistice::markStartupPhase(QStringLiteral("resources_ready"));
        }
    };
    static ArmisticeCoreResourceInit s_armisticeCoreResourceInit;

    /* ── FLEET-WIDE ANTI-FLICKER ATTRIBUTES ──
     * QCoreApplication::setAttribute must be called BEFORE the QApplication
     * constructor runs. We piggyback on the same static-initializer trick the
     * QRC force-link uses above: bootstrap.cpp is force-linked into every fleet
     * app (gradusAlchymiae / hashDiviner / etc. are universally referenced),
     * so this initializer runs as part of process startup before main().
     *
     * AA_DontCreateNativeWidgetSiblings — when a window mixes a native child
     *   (e.g. QWebEngineView's compositor surface) with non-native siblings,
     *   the boundary between the two becomes a DWM seam that flashes during
     *   resize/animation. Forcing siblings to stay non-native eliminates the
     *   seam at the cost of "pure-Qt" rendering for those siblings -- which
     *   is what we want anyway.
     *
     * AA_CompressHighFrequencyEvents — coalesces queued paint/mouse-move/
     *   wheel events. During the spinner's 60-Hz update loop or window
     *   minimize/maximize anim, multiple pending paint events on the same
     *   widget collapse to one -- the visible win is fewer half-painted
     *   intermediate frames.
     *
     * Both are conservative: no GL/ANGLE switch, no rendering-pipeline
     * change, just behavior tweaks that fix the canonical flicker classes
     * without regression risk on weird GPUs. */
    struct ArmisticeAntiFlickerInit {
        ArmisticeAntiFlickerInit() {
            QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings, true);
            QCoreApplication::setAttribute(Qt::AA_CompressHighFrequencyEvents, true);
        }
    };
    static ArmisticeAntiFlickerInit s_armisticeAntiFlickerInit;
}

namespace Armistice {

void configureWebEngineGraphics() {
    /* QWebEngine Widgets imports Chromium's GPU-composited image into Qt's
     * scene graph. On Windows, Chromium's DirectComposition presentation can
     * race the QWidget backing-store commit when an adjacent Qt control
     * repaints (most visibly on hover). Keep GPU/ANGLE/WebGL rendering, but
     * present the finished browser frame through the same redirected desktop
     * path as the surrounding QWidget tree.
     *
     * Do not restore the old zero-copy/blocklist/rasterization overrides here:
     * Chromium already selects acceleration from live driver capability, and
     * those overrides recreate the independent flip-surface path this policy
     * deliberately avoids. */
    QByteArray flags = QByteArrayLiteral(
        "--disable-direct-composition --force-color-profile=srgb");
    if (qgetenv("ARMISTICE_WEBENGINE_SOFTWARE_TEST")
            == QByteArrayLiteral("1"))
        flags.append(QByteArrayLiteral(" --disable-gpu"));
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags);

    /* Required by QtWebEngine and intentionally independent of the Windows
     * presentation choice above. Must also precede QApplication. */
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts, true);
}

// ── GRADUS ALCHYMIAE ────────────────────────────────────────────────────
// 72 identities, exact hex values from armistice_bootstrap.py _FALLBACK_GRADUS.
// Grouped: Canon (24) + Integrated (7) + Argent (3) + Dark (24) + Special (8) + Abyss (6)

const QMap<QString, QPair<QColor, QColor>>& gradusAlchymiae() {
    static const QMap<QString, QPair<QColor, QColor>> G = {
        // ── Canon Identities (integrated gradients) ──
        {"ARCHITECTUS",   {QColor("#7E5AE6"), QColor("#E67E5A")}},
        {"INTERPRES",     {QColor("#5A7EE6"), QColor("#E65A7E")}},
        {"CUSTOS",        {QColor("#5AE67E"), QColor("#E67E5A")}},
        {"CATALYSIS",     {QColor("#FF1106"), QColor("#7EE65A")}},
        {"SOLUTOR",       {QColor("#7E5AE6"), QColor("#5A7EE6")}},
        {"LUCERNA",       {QColor("#3F2D73"), QColor("#7E5AE6")}},
        {"NOVATOR",       {QColor("#E67E5A"), QColor("#7EE65A")}},
        {"REGNATOR",      {QColor("#E6C25A"), QColor("#5AE67E")}},
        {"AEGIS",         {QColor("#E65A7E"), QColor("#E67E5A")}},
        {"JUDEX",         {QColor("#2D3F73"), QColor("#5A7EE6")}},
        {"AETERNUS",      {QColor("#333333"), QColor("#7E5AE6")}},
        {"REFORMATOR",    {QColor("#5AE67E"), QColor("#7EE65A")}},
        {"PHOENIX",       {QColor("#5AE67E"), QColor("#E65A7E")}},
        {"RETICULUM",     {QColor("#5AE67E"), QColor("#7E5AE6")}},
        {"TABULA",        {QColor("#5AE67E"), QColor("#5A7EE6")}},
        {"PROVOCATOR",    {QColor("#7EE65A"), QColor("#E65A7E")}},
        {"ALCHYMISTA",    {QColor("#7EE65A"), QColor("#7E5AE6")}},
        {"MOTOR PRIMUS",  {QColor("#7EE65A"), QColor("#5A7EE6")}},
        {"PRAEFECTUS",    {QColor("#E67E5A"), QColor("#5A7EE6")}},
        {"DEVOTUS",       {QColor("#E65A7E"), QColor("#7E5AE6")}},
        {"CURATOR",       {QColor("#7E5AE6"), QColor("#E6C25A")}},
        {"CALCINATOR",    {QColor("#7EE65A"), QColor("#E67E5A")}},
        {"CHRYSOPOEIA",   {QColor("#7EE65A"), QColor("#E6C25A")}},
        // ── Integrated (Kinetic + Gold pairs) ──
        {"VIRIDITAS",     {QColor("#5AE67E"), QColor("#E6C25A")}},
        {"AURIFEX",       {QColor("#E67E5A"), QColor("#E6C25A")}},
        {"CORDIS",        {QColor("#E65A7E"), QColor("#E6C25A")}},
        {"ILLUMINATOR",   {QColor("#5A7EE6"), QColor("#E6C25A")}},
        {"MYSTICUS",      {QColor("#5A7EE6"), QColor("#7E5AE6")}},
        // ── Argent Identities (silver-based) ──
        {"ARGENTUM",      {QColor("#D8DDE6"), QColor("#464B50")}},
        {"PRISMA",        {QColor("#D8DDE6"), QColor("#5A7EE6")}},
        {"MERCURIUS",     {QColor("#D8DDE6"), QColor("#7E5AE6")}},
        {"FERRUM",        {QColor("#D8DDE6"), QColor("#FF1106")}},
        {"SILENTIUM",     {QColor("#D8DDE6"), QColor("#050404")}},
        {"PALLOR",        {QColor("#D8DDE6"), QColor("#787178")}},
        // ── Dark Identities (shadow gradients -- C2 uses themed darks) ──
        {"SIMULACRUM",    {QColor("#E67E5A"), QColor("#16161D")}},  // EIGENGRAU
        {"DISSOCIATIO",   {QColor("#5A7EE6"), QColor("#050404")}},  // STYGIAN
        {"INERTIA",       {QColor("#5AE67E"), QColor("#16161D")}},  // EIGENGRAU
        {"TERRA USTA",    {QColor("#7EE65A"), QColor("#110C11")}},  // SERAPH
        {"NIHIL",         {QColor("#5A7EE6"), QColor("#16161D")}},  // EIGENGRAU
        {"ABYSSUS",       {QColor("#3F2D73"), QColor("#050404")}},  // STYGIAN
        {"VASTATOR",      {QColor("#7EE65A"), QColor("#16161D")}},  // EIGENGRAU
        {"IDOLUM",        {QColor("#E6C25A"), QColor("#110C11")}},  // SERAPH
        {"COMBUSTUS",     {QColor("#E67E5A"), QColor("#110C11")}},  // SERAPH
        {"PROFUNDUM",     {QColor("#2D3F73"), QColor("#050404")}},  // STYGIAN
        {"ENTROPIA",      {QColor("#110C11"), QColor("#050404")}},  // SERAPH/STYGIAN
        {"PARASITUS",     {QColor("#7EE65A"), QColor("#16161D")}},  // EIGENGRAU
        {"EXCRESCENTIA",  {QColor("#E65A7E"), QColor("#110C11")}},  // SERAPH
        {"FERITAS",       {QColor("#5AE67E"), QColor("#050404")}},  // STYGIAN
        {"DISRUPTIO",     {QColor("#5A7EE6"), QColor("#16161D")}},  // EIGENGRAU
        {"CORROSIO",      {QColor("#E65A7E"), QColor("#16161D")}},  // EIGENGRAU
        {"DELETOR",       {QColor("#7EE65A"), QColor("#050404")}},  // STYGIAN
        {"EFFLUXIO",      {QColor("#7EE65A"), QColor("#16161D")}},  // EIGENGRAU
        {"FUSIO CRITICA", {QColor("#E67E5A"), QColor("#110C11")}},  // SERAPH
        {"VICTIMA",       {QColor("#E65A7E"), QColor("#050404")}},  // STYGIAN
        {"DRACO",         {QColor("#E6C25A"), QColor("#050404")}},  // STYGIAN
        {"PUTREDO",       {QColor("#5AE67E"), QColor("#050404")}},  // STYGIAN
        {"CALX",          {QColor("#7EE65A"), QColor("#110C11")}},  // SERAPH
        {"PLUMBUM",       {QColor("#7EE65A"), QColor("#050404")}},  // STYGIAN
        {"SCORIA",        {QColor("#E67E5A"), QColor("#16161D")}},  // EIGENGRAU
        {"ANGOR",         {QColor("#E65A7E"), QColor("#110C11")}},  // SERAPH
        {"OBSCURANS",     {QColor("#5A7EE6"), QColor("#110C11")}},  // SERAPH
        {"DEMENTIA",      {QColor("#5A7EE6"), QColor("#16161D")}},  // EIGENGRAU
        // ── Lumen Identities (FCFDBF-based) ──
        {"AURORA",        {QColor("#FCFDBF"), QColor("#E6C25A")}},
        {"SOLARIS",       {QColor("#FCFDBF"), QColor("#5AE67E")}},
        {"NUMINOSUM",     {QColor("#FCFDBF"), QColor("#7E5AE6")}},
        {"PHOSPHOR",      {QColor("#FCFDBF"), QColor("#5A7EE6")}},
        {"ECLIPSIS",      {QColor("#FCFDBF"), QColor("#050404")}},
        {"CREPUSCULUM",   {QColor("#FCFDBF"), QColor("#110C11")}},
        // ── Abyss Identities (COCYTUS-based) ──
        {"GELATIO",       {QColor("#06051A"), QColor("#050404")}},
        {"SUBMERSIO",     {QColor("#06051A"), QColor("#3F2D73")}},
        // ── Septem Metalla Closure (added 2026-05-04) ──
        {"STANNUM",       {QColor("#D8DDE6"), QColor("#5AE67E")}},  // Jupiter / tin
        {"CUPRUM",        {QColor("#E67E5A"), QColor("#5AE67E")}},  // Venus / copper
    };
    return G;
}

// ── Identity Resolution ─────────────────────────────────────────────────

QString resolveIdentityLat(const QString& fallback) {
    QByteArray env = qgetenv("ARMISTICE_IDENTITY");
    if (!env.isEmpty())
        return QString::fromUtf8(env).toUpper();
    return fallback.toUpper();
}

QPair<QColor, QColor> identityColors(const QString& identityLat) {
    const auto& G = gradusAlchymiae();
    auto it = G.find(identityLat.toUpper());
    if (it != G.end())
        return it.value();
    return {QColor("#5A7EE6"), QColor("#E65A7E")};
}

// ── Hash Diviner ────────────────────────────────────────────────────────

Coordinates hashDiviner(const QString& essence) {
    QByteArray hash = QCryptographicHash::hash(
        essence.toUtf8(), QCryptographicHash::Sha256).toHex();

    /* SHA256 toHex() always produces valid hex; the check is cheap
       defence against future refactors that might feed this function
       a non-hex string by mistake (e.g. a truncated cache). Each
       parse is checked independently so a malformed nibble can't
       silently pass through a stale `ok`. */
    bool okA = false, okM = false, okE = false;
    const double raw_a = hash.mid(0, 4).toUInt(&okA, 16) / 65535.0;
    const double raw_m = hash.mid(4, 4).toUInt(&okM, 16) / 65535.0;
    const double raw_e = hash.mid(8, 4).toUInt(&okE, 16) / 65535.0;
    if (!(okA && okM && okE)) {
        qWarning("hashDiviner: malformed hex from SHA256('%s') — using zero coords",
                 qUtf8Printable(essence));
        return {0.0, Sacred::F_FERRITE, Sacred::DELTA_ENT};
    }

    const double alpha = ((raw_a * Sacred::ETA_SAT * Sacred::F_FERRITE / Sacred::H_DECAY)
                          * (1 + Sacred::DELTA_ENT) * 10) - 5.0;
    const double mu    = (raw_m * 15.0) * Sacred::PHI_EULER + Sacred::F_FERRITE;
    const double eps   = std::max(Sacred::DELTA_ENT, raw_e * 2.0);

    return {alpha, mu, eps};
}

// ── Grand Codex Enumeration ─────────────────────────────────────────────
//
// Canonical naming rule (enforced at the macrocosm tier where prose
// and coordinate docs coexist):
//
//   <Name>.txt              -- prose / human-readable narrative
//   <Name>_Coordinates.txt  -- machine-readable #define ALPHA/MU/EPS
//                              data that codex_load consumes
//
// Microcosms ship as a single <Name>.txt per subdir (no prose
// counterpart, so no ambiguity), and we pick that directly.
//
// Past bug this delineation prevents: a .txt in the wrong format
// (narrative prose) loads zero entities with no error, so apps
// silently show an empty pillar.

QList<CodexSource> grandCodexSources() {
    QList<CodexSource> out;

    const QString codex     = Paths::codexRoot();
    const QString macroRoot = Paths::macrocosmRoot();
    const QString microRoot = Paths::microcosmRoot();
    if (codex.isEmpty() || macroRoot.isEmpty() || microRoot.isEmpty()) return out;

    // CANON -- Translexicon is pinned at the CODEX root; every entry
    // already follows the #define convention, so no _Coordinates suffix
    // is needed (and the filename has been stable for the project's life).
    const QString canon = codex + "/Translexicon.txt";
    if (QFileInfo::exists(canon)) out.append({canon, "CANON"});

    // Macrocosms -- look for <PILLAR>/<Name>_Coordinates.txt under the
    // macrocosm root. `casedBase` is the on-disk title-case basename
    // for each (matches the prose sibling's filename style); pillar
    // tag is the uppercase canonical form.
    struct Macro { const char* pillar; const char* casedBase; };
    for (const auto m : {
            Macro{"APOCRYPHA",   "Apocrypha"},
            Macro{"AUREUM",      "Aureum"},
            Macro{"APOPHATICON", "APOPHATICON"}}) {
        const QString p = QString("%1/%2/%3_Coordinates.txt")
                              .arg(macroRoot,
                                   QString::fromUtf8(m.pillar),
                                   QString::fromUtf8(m.casedBase));
        if (QFileInfo::exists(p)) out.append({p, QString::fromUtf8(m.pillar)});
    }

    // Microcosms -- each subdir is documented to ship ONE <Name>.txt at
    // its root, but a few have accumulated README.txt + Coordinates.txt
    // sidecars. Prefer a file whose basename matches the subdir name
    // (the canonical convention) before falling back to the
    // alphabetically-first .txt. Stable, readme-tolerant, no surprises.
    QDir microDir(microRoot);
    if (microDir.exists()) {
        const auto subs = microDir.entryInfoList(
            QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo& sd : subs) {
            QDir inner(sd.absoluteFilePath());
            const auto txts = inner.entryInfoList(
                QStringList() << "*.txt", QDir::Files, QDir::Name);
            if (txts.isEmpty()) continue;
            QFileInfo chosen;
            for (const QFileInfo& tf : txts) {
                if (tf.completeBaseName().compare(
                        sd.fileName(), Qt::CaseInsensitive) == 0) {
                    chosen = tf;
                    break;
                }
            }
            if (!chosen.isFile()) chosen = txts.first();
            out.append({chosen.absoluteFilePath(),
                        "MICROCOSM:" + sd.fileName()});
        }
    }

    return out;
}

bool compileGrandCodex(const QString& outPath) {
    const QString header = QString(
        "// GRAND CODEX -- auto-compiled by Armistice::compileGrandCodex.\n"
        "// CANON + MACROCOSM {APOCRYPHA, AUREUM, APOPHATICON} + MICROCOSMS.\n"
        "// Consumed by forge.exe so any entity in any pillar is runnable.\n\n");
    QByteArray compiled = header.toUtf8();

    for (const auto& src : grandCodexSources()) {
        QFile in(src.path);
        if (!in.open(QIODevice::ReadOnly)) continue;
        // Section banner so hand-auditing the compiled file stays sane.
        const QString banner = QString(
            "\n// --- %1  [%2] ---------------------------------\n\n")
            .arg(src.pillar, QFileInfo(src.path).fileName());
        compiled.append(banner.toUtf8());
        QByteArray body = in.readAll();
        /* Guarantee a trailing newline before the next section banner.
           Without this, a source file lacking a final '\n' splices
           directly into the next "// --- " line and breaks downstream
           parsers that key on banner-at-line-start. */
        if (!body.isEmpty() && !body.endsWith('\n')) body.append('\n');
        compiled.append(body);
    }

    return writeFileAtomically(outPath, compiled).ok;
}

}  // namespace Armistice
