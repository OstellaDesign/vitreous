/*
 * armistice/card/character_card.h -- Character Card V2 (and V3) read+write.
 *
 * Shared infrastructure for any FERRUM app that needs to round-trip the
 * de facto chub.ai / SillyTavern persona format. Two consumers today:
 *
 *   - Simulacra (CONSUMER) -- import community cards as souls. Calls
 *     readCharacterCard() then adapts the returned CardData onto its own
 *     simulacra::SoulCard + simulacra::Lorebook types via a thin shim
 *     in simulacra/src/character_card_io.cpp.
 *
 *   - Overseer (PRODUCER, in flight) -- the soul-forge tool. Calls
 *     writeCharacterCard() to land freshly-minted personas as V2 PNGs
 *     that drop straight into either a SillyTavern characters/ folder
 *     or Simulacra's import path.
 *
 * The schemas live in core (not in either app) precisely because both
 * apps need them and neither should depend on the other. armistice::card
 * stays a pure-data island -- no Qt object types, no app-internal
 * state -- so it composes anywhere.
 *
 * V2 spec: https://github.com/malfoyslastname/character-card-spec-v2
 * V3 spec: https://github.com/kwaroran/character-card-spec-v3
 *
 * V3 cards typically retain V2-compatible metadata; the reader prefers
 * the "ccv3" tEXt chunk when present, falls back to "chara". The writer
 * emits "chara" only -- broadest compatibility.
 *
 * ARMISTICE Protocol // CORE
 * AUTHOR: Star Seeker
 */

#pragma once

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

namespace armistice::card {

/* Import budgets are part of the shared format contract.  Consumers must not
 * grow their own weaker outer limits around this parser. */
inline constexpr qint64 kMaxCharacterCardPngBytes = 64LL * 1024 * 1024;
inline constexpr qsizetype kMaxCharacterCardEncodedBytes = 8LL * 1024 * 1024;
inline constexpr int kMaxCharacterCardTextChunks = 256;

/* One world-info / lorebook entry. Schema mirrors V2's character_book
 * entries with slightly normalized fields (we use "always" instead of
 * V2's "constant"; the reader handles both). */
struct LoreEntry {
    QString     name;
    QStringList keywords;
    QString     content;
    bool        enabled = true;
    bool        always  = false;
};

/* The universal V2/V3 card content. Apps adapt this to/from their own
 * internal soul/character types. Field semantics:
 *   name           -- character display name
 *   systemPrompt   -- composite system prompt (description + personality
 *                     + scenario + system_prompt + mes_example merged
 *                     into labeled sections by the reader; the writer
 *                     ships the whole blob in V2's system_prompt slot)
 *   greeting       -- first_mes
 *   tags           -- free-form labels
 *   creator        -- card authoring identity
 *   characterVer   -- card author's version string ("1.0", "2.5", etc.)
 *   specVersion    -- "2.0", "3.0", or "" if a legacy/TavernAI v1 card
 *   loreEntries    -- character_book.entries
 *
 * Empty-string defaults for everything mean a freshly-default-constructed
 * CardData is a valid (if blank) card. */
struct CardData {
    QString               name;
    QString               systemPrompt;
    QString               greeting;
    QStringList           tags;
    QString               creator;
    QString               characterVer;
    QString               specVersion;        // detected on read; ignored on write (we always emit V2)
    QVector<LoreEntry>    loreEntries;
};

/* Result of readCharacterCard. */
struct CardImport {
    bool      ok = false;
    QString   error;
    CardData  data;
};

/* Optional knobs for the writer. Defaults are sensible; populate fields
 * to override the in-PNG metadata. */
struct CardWriteOptions {
    QString creator       = QStringLiteral("ARMISTICE");
    QString characterVer  = QStringLiteral("1.0");
    QString creatorNotes;
    /* Image quality for PNG IDAT compression. 0..9, 9=smallest.
     * QImage default of -1 picks Qt's preferred (currently 6). */
    int     pngCompression = -1;
};

/* Result of writeCharacterCard. */
struct CardWriteResult {
    bool    ok = false;
    QString error;
    QString outputPath;       // populated on success; same as input path
};

// ── Read ───────────────────────────────────────────────────────────────

/* Parse a Character Card V2/V3 PNG at `pngPath`. Walks tEXt chunks,
 * prefers keyword "ccv3" then "chara", base64-decodes, parses JSON,
 * locates the .data object (or treats top-level fields as legacy v1),
 * and assembles a CardData.
 *
 * The composite systemPrompt is built by concatenating the V2 fields
 * system_prompt / description / personality / scenario / mes_example /
 * post_history_instructions in that order, each prefixed by a section
 * header (DESCRIPTION:, PERSONALITY:, etc.) when non-empty. Apps that
 * want the raw fields can re-parse the JSON themselves, but the
 * composite is what the soul-prose model wants to see. */
CardImport readCharacterCard(const QString& pngPath);

// ── Write ──────────────────────────────────────────────────────────────

/* Write a Character Card V2 PNG at `pngPath` using `portrait` as the
 * image and `data` as the embedded metadata. Pipeline:
 *   1. Encode portrait to PNG buffer via QImage::save
 *   2. Walk the PNG chunks looking for the IDAT boundary
 *   3. Splice a tEXt chunk (keyword "chara", value = base64(JSON)) just
 *      before IDAT
 *   4. Compute CRC32 for the spliced chunk
 *   5. Write the resulting buffer to disk
 *
 * The portrait IS the visible image of the card. If you don't have one,
 * pass a placeholder QImage (any resolution >= 32x32 works; SillyTavern
 * defaults to 400x600 portrait orientation, which we follow). */
CardWriteResult writeCharacterCard(const QString& pngPath,
                                   const CardData& data,
                                   const QImage& portrait,
                                   const CardWriteOptions& opts = {});

}  // namespace armistice::card
