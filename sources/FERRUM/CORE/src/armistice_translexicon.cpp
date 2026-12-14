/*
 * ARMISTICE TRANSLEXICON -- Implementation.
 * Canonical C++ port of tablet codec + corpus loader from armistice_bootstrap.py.
 *
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_translexicon.h"
#include "armistice/armistice_paths.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QStringList>
#include <QTextStream>
#include <QVector>
#include <cmath>

// Resource registration helper. Must live at global scope (Q_INIT_RESOURCE
// expands to `extern int qInitResources_<name>(); ...()` which won't pick up
// the C-linkage symbol from inside a namespace). Called lazily from load().
// Safe to call repeatedly: the Qt runtime no-ops duplicate registrations.
static inline void initArmisticeCoreResources() {
    Q_INIT_RESOURCE(armistice_core);
}

namespace Armistice { namespace Translexicon {

// ── Cipher tables ────────────────────────────────────────────────────────
//
// 65 characters in each alphabet (A-Z a-z 0-9 + / =). Must stay in lockstep
// with Python _B64_CHARS / _ALCH_CHARS. U+1F741 ('alchemical stop') is the
// padding symbol.
static const char* kB64Chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

// Returns the 65-entry alchemy alphabet; lazily built (needs QString runtime).
static const QVector<uint>& alchChars() {
    static QVector<uint> chars = []() {
        QVector<uint> v; v.reserve(65);
        // U+1F701 through U+1F741 inclusive -> 65 codepoints
        for (uint cp = 0x1F701; cp <= 0x1F741; ++cp) v.append(cp);
        return v;
    }();
    return chars;
}

static const QMap<uint, QChar>& alchToB64() {
    static QMap<uint, QChar> m = []() {
        QMap<uint, QChar> r;
        const auto& alch = alchChars();
        for (int i = 0; i < 65 && i < alch.size(); ++i)
            r.insert(alch[i], QChar::fromLatin1(kB64Chars[i]));
        return r;
    }();
    return m;
}

static const QMap<char, uint>& b64ToAlch() {
    static QMap<char, uint> m = []() {
        QMap<char, uint> r;
        const auto& alch = alchChars();
        for (int i = 0; i < 65 && i < alch.size(); ++i) r.insert(kB64Chars[i], alch[i]);
        return r;
    }();
    return m;
}

// ── tabletDecode ─────────────────────────────────────────────────────────
QString tabletDecode(const QString& tabletText) {
    const auto& trans = alchToB64();
    QString b64;
    b64.reserve(tabletText.size());
    // Iterate as codepoints (some chars are surrogate pairs).
    auto it = tabletText.begin();
    while (it != tabletText.end()) {
        uint cp;
        if (it->isHighSurrogate() && (it + 1) != tabletText.end()
            && (it + 1)->isLowSurrogate()) {
            cp = QChar::surrogateToUcs4(it->unicode(), (it + 1)->unicode());
            it += 2;
        } else {
            cp = it->unicode();
            ++it;
        }
        auto hit = trans.constFind(cp);
        if (hit != trans.constEnd()) b64.append(hit.value());
    }
    // Strip any non-base64 fragments and normalize padding.
    // NB: QString('=').repeated(n) is a Qt6 trap -- QString(char) resolves
    // to QString(qsizetype) giving n null chars, not n '=' chars. Use the
    // explicit (size, fillChar) ctor.
    static const QRegularExpression kNonB64(QStringLiteral("[^A-Za-z0-9+/=]"));
    b64.remove(kNonB64);
    while (b64.endsWith('=')) b64.chop(1);
    int pad = (4 - (b64.size() % 4)) % 4;
    if (pad > 0) b64.append(QString(pad, QLatin1Char('=')));
    QByteArray raw = QByteArray::fromBase64(b64.toLatin1(), QByteArray::Base64Encoding);
    return QString::fromUtf8(raw);
}

// ── tabletEncode ─────────────────────────────────────────────────────────
// IMPORTANT: work in *codepoint* counts throughout. Alchemy symbols are
// above the BMP (U+1F701..U+1F741), so each one is a UTF-16 surrogate
// pair (2 code units). QString::size() reports code units -- if we split
// rows or square-pad on code-unit counts, the row boundaries land mid-
// surrogate and decode silently drops the orphaned halves. Python has no
// such issue because str operates on codepoints by default.
QString tabletEncode(const QString& plaintext) {
    QByteArray b64 = plaintext.toUtf8().toBase64();
    const auto& trans = b64ToAlch();

    // Build the codepoint sequence (one codepoint per b64 char).
    std::vector<uint> cps;
    cps.reserve(b64.size() + 32);
    for (char c : b64) {
        auto hit = trans.constFind(c);
        if (hit != trans.constEnd()) cps.push_back(hit.value());
    }

    // Square-pad in codepoint units with U+1F741 (the 'stop' symbol
    // that corresponds to base64 '=' in the alphabet).
    const int n = static_cast<int>(cps.size());
    const int side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n))));
    const int total = side * side;
    cps.resize(std::max(n, total), 0x1F741u);

    // Emit as JSON array of quoted rows, `side` codepoints per row.
    QString out;
    out.reserve(total * 3 + side * 4);
    out.append(QStringLiteral("[\n"));
    for (int i = 0; i < total; i += side) {
        out.append(QStringLiteral("  \""));
        const int end = std::min(total, i + side);
        for (int j = i; j < end; ++j) {
            const char32_t cp = static_cast<char32_t>(cps[j]);
            out.append(QString::fromUcs4(&cp, 1));
        }
        out.append(QLatin1Char('"'));
        if (i + side < total) out.append(QLatin1Char(','));
        out.append(QLatin1Char('\n'));
    }
    out.append(QLatin1Char(']'));
    return out;
}

// ── resolvePath ──────────────────────────────────────────────────────────
// Disk sources belong only to the corpus selected by the shared resolver.
// An invalid explicit ARMISTICE_ROOT never selects another disk corpus;
// the embedded tablet remains available to standalone applications.
QString resolvePath() {
#if defined(ARMISTICE_PUBLIC_SAMPLE) && ARMISTICE_PUBLIC_SAMPLE
    initArmisticeCoreResources();
    const QString sample = QStringLiteral(":/armistice/translexicon_sample.txt");
    return QFileInfo::exists(sample) ? sample : QString();
#else
    const QString codex = Paths::codexRoot();
    if (!codex.isEmpty()) {
        const QDir directory(codex);
        const QStringList candidates = {
            directory.filePath(QStringLiteral("Translexicon.txt")),
            directory.filePath(QStringLiteral("Theorem/Translexicon.txt")),
            directory.filePath(QStringLiteral("Translexicon.tablet")),
        };
        for (const QString& path : candidates) {
            if (QFileInfo(path).isFile()) return path;
        }
    }
    // Onefile fallback: the embedded tablet shipped inside armistice_core.
    // Stamped fresh at build time by ANIMA/WORKBENCH/tablet_stamp.py; decoded
    // transparently below because load() detects the .tablet suffix.
    initArmisticeCoreResources();
    const QString qrcPath = QStringLiteral(":/armistice/Translexicon.tablet");
    if (QFileInfo::exists(qrcPath)) return qrcPath;
    return QString();
#endif
}

// ── load ─────────────────────────────────────────────────────────────────
QString load(const QString& overridePath) {
    // Null = no arg (auto-resolve). Explicit empty = no file (return empty).
    // Same null-vs-empty convention as parse().
    initArmisticeCoreResources();
    const QString path = overridePath.isNull() ? resolvePath() : overridePath;
    if (path.isEmpty()) return QString();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return QString();
    const QByteArray bytes = f.readAll();
    // Strip UTF-8 BOM if present.
    QString text;
    if (bytes.startsWith("\xEF\xBB\xBF"))
        text = QString::fromUtf8(bytes.mid(3));
    else
        text = QString::fromUtf8(bytes);
    if (path.endsWith(".tablet", Qt::CaseInsensitive)) {
        return tabletDecode(text);
    }
    return text;
}

// ── parse ────────────────────────────────────────────────────────────────
QList<Entry> parse(const QString& textIn) {
    // Null QString (the default-arg case) -> auto-load from disk.
    // Explicit empty string -> parse "" -> return empty list.
    const QString text = textIn.isNull() ? load() : textIn;
    QList<Entry> out;
    if (text.isEmpty()) return out;

    static const QRegularExpression kNameRe(
        QStringLiteral("^//\\s*\\[([^\\]]+)\\]\\s+(.+)$"));
    static const QRegularExpression kParamRe(
        QStringLiteral("^#define\\s+(ALPHA|MU|EPS|ZOOM)\\s+([-\\d.]+)"));
    static const QRegularExpression kLiberRe(
        QStringLiteral("LIBER\\s+([IVX]+)[:\\s]"), QRegularExpression::CaseInsensitiveOption);

    Entry curr;
    bool currValid = false;
    QString currentLiber;

    const QStringList lines = text.split('\n');
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();

        auto libM = kLiberRe.match(line);
        if (libM.hasMatch()) currentLiber = libM.captured(1);

        auto nameM = kNameRe.match(line);
        if (nameM.hasMatch()) {
            if (currValid) out.append(curr);
            curr = Entry();
            curr.type = nameM.captured(1).trimmed();
            curr.name = nameM.captured(2).trimmed();
            curr.liber = currentLiber;
            currValid = true;
            continue;
        }

        auto paramM = kParamRe.match(line);
        if (paramM.hasMatch() && currValid) {
            const QString key = paramM.captured(1);
            const double v = paramM.captured(2).toDouble();
            if      (key == "ALPHA") curr.alpha = v;
            else if (key == "MU")    curr.mu    = v;
            else if (key == "EPS")   curr.eps   = v;
            else if (key == "ZOOM")  curr.zoom  = v;
        }
    }
    if (currValid) out.append(curr);
    return out;
}

static void buildMap(const QList<Entry>& entries, QMap<QString, Entry>& out) {
    for (const Entry& e : entries) {
        if (out.contains(e.name)) {
            qWarning("Translexicon: duplicate name '%s' — later entry overrides earlier",
                     qUtf8Printable(e.name));
        }
        out.insert(e.name, e);
    }
}

namespace {
struct ParsedMapCache {
    QMutex mutex;
    QString path;
    qint64 modifiedMs = 0;
    qint64 size = -1;
    bool valid = false;
    QMap<QString, Entry> entries;
};

ParsedMapCache& mapCache() {
    static ParsedMapCache cache;
    return cache;
}
} // namespace

void invalidateMapCache() {
    auto& cache = mapCache();
    QMutexLocker lock(&cache.mutex);
    cache.valid = false;
    cache.entries.clear();
}

QMap<QString, Entry> parseFileMap(const QString& path) {
    if (path.isEmpty()) return {};
    auto& cache = mapCache();
    QMutexLocker lock(&cache.mutex);
    const QFileInfo info(path);
    const qint64 modifiedMs = info.lastModified().toMSecsSinceEpoch();
    const qint64 size = info.size();
    if (cache.valid && path == cache.path && modifiedMs == cache.modifiedMs
        && size == cache.size) {
        return cache.entries;
    }

    const QString text = load(path);
    // A failed explicit read must not become parse(null)'s canonical fallback,
    // or a cached failure that conceals a later successful permission retry.
    if (text.isNull()) return {};
    QMap<QString, Entry> entries;
    buildMap(parse(text), entries);
    cache.path = path;
    cache.modifiedMs = modifiedMs;
    cache.size = size;
    cache.entries = entries;
    cache.valid = true;
    return entries;
}

QMap<QString, Entry> parseMap(const QString& text) {
    // Explicit text still bypasses the bounded file cache.
    if (text.isNull()) return parseFileMap(resolvePath());

    QMap<QString, Entry> m;
    buildMap(parse(text), m);
    return m;
}

}}  // namespace Armistice::Translexicon
