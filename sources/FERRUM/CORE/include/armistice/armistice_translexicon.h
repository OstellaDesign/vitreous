/*
 * ARMISTICE TRANSLEXICON -- Entity corpus loader and alchemical tablet codec.
 *
 * Canonical C++ port of armistice_bootstrap.py:
 *   - tablet_encode / tablet_decode  (alchemical cipher)
 *   - translexicon_resolve / load / parse  (606-entity corpus)
 *
 * Every C++ app that reads the Translexicon should use this API instead of
 * parsing Translexicon.txt inline -- it handles tablet decoding, source
 * resolution, and the canonical [TYPE] NAME / #define ALPHA|MU|EPS|ZOOM
 * grammar in one place.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_TRANSLEXICON_H
#define ARMISTICE_TRANSLEXICON_H

#include <QString>
#include <QList>
#include <QMap>

namespace Armistice { namespace Translexicon {

// Single Translexicon entry. Matches the Python tuple schema
// {name, type, liber, alpha, mu, eps, zoom}.
struct Entry {
    QString name;     // canonical uppercase
    QString type;     // tag inside [brackets], e.g. "REGIME.MORPHOLOGY" or "HASH"
    QString liber;    // roman numeral, e.g. "I", "VII", "XI" (may be empty)
    double  alpha = 0.0;
    double  mu    = 0.0;
    double  eps   = 0.0;
    double  zoom  = 10.0;
};

// ── ALCHEMICAL CIPHER (tablet codec) ─────────────────────────────────────
// Base64 <-> Unicode alchemical symbols U+1F701..U+1F741.
// Round-trip exact with Python's tablet_encode / tablet_decode.

QString tabletDecode(const QString& tabletText);  // alchemy -> plaintext
QString tabletEncode(const QString& plaintext);   // plaintext -> alchemy JSON array

// ── SOURCE RESOLUTION ────────────────────────────────────────────────────
// Inside the corpus selected by Paths: CODEX/Translexicon.txt,
// CODEX/Theorem/Translexicon.txt, then CODEX/Translexicon.tablet.
// Otherwise use the embedded tablet. An invalid explicit ARMISTICE_ROOT
// never falls back to another disk corpus. Empty only if the resource is absent.
QString resolvePath();

// Load the raw canonical text (already tablet-decoded if source is .tablet).
// Pass an explicit path to override resolution.
QString load(const QString& overridePath = QString());

// Parse raw corpus text into Entry list. If text is empty, calls load().
QList<Entry> parse(const QString& text = QString());

// Convenience: return entries keyed by name for O(1) lookup.
QMap<QString, Entry> parseMap(const QString& text = QString());

// Cached file variant; useful for alternate corpora without changing resolution.
// One bounded map is retained, keyed by path, millisecond mtime and byte size.
QMap<QString, Entry> parseFileMap(const QString& path);

// Editors replacing a file while preserving its size/timestamp can explicitly
// invalidate the cache. No full-corpus hash is performed on each lookup.
void invalidateMapCache();

}}  // namespace Armistice::Translexicon

#endif
