/*
 * armistice/card/character_card.cpp -- Character Card V2/V3 read+write impl.
 *
 * No third-party deps. PNG chunk walking (read + splice on write) +
 * Base64 (Qt) + JSON (Qt) + a 30-line table-driven CRC32 (zlib spec).
 *
 * The READER lifts the existing Simulacra parse logic (originally written
 * for SIMULACRA's character_card_io.cpp); the WRITER is new, paying the
 * V2-export debt deferred from that commit.
 *
 * ARMISTICE Protocol // CORE
 * AUTHOR: Star Seeker
 */

#include "armistice/card/character_card.h"

#include "armistice/armistice_logging.h"

#include <QBuffer>
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QtEndian>

namespace armistice::card {

namespace {

/* PNG signature: 137 80 78 71 13 10 26 10. */
constexpr unsigned char kPngSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};

/* Table-driven CRC32 per zlib spec / RFC 1952. Used by the writer when
 * splicing a tEXt chunk -- PNG chunk integrity is mandatory and Pillow
 * (and many other readers) silently reject chunks with bad CRCs. */
quint32 crc32(const uchar* data, size_t len) {
    static quint32 table[256];
    static bool inited = false;
    if (!inited) {
        for (int i = 0; i < 256; ++i) {
            quint32 c = (quint32)i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        inited = true;
    }
    quint32 c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

/* Walk PNG chunks without copying every metadata value.  Only the two card
 * payload keywords are retained; unrelated PNG text remains inert diagnostic
 * metadata.  This keeps a many-chunk card from multiplying the whole input in
 * memory before the preferred payload is even selected. */
struct TextScan {
    QByteArray ccv3;
    QByteArray chara;
    QStringList keywords;
    QString error;
    int textChunkCount = 0;
};

TextScan scanPngTextChunks(const QByteArray& data) {
    TextScan out;
    if (data.size() < 8 || memcmp(data.constData(), kPngSig, 8) != 0)
        return out;
    /* ALL chunk bounds math is 64-bit qsizetype. A hostile tEXt length field
       (quint32, up to ~4.29e9) narrowed to int overflowed `dataStart + (int)len`
       into a NEGATIVE offset, which slipped past the `> data.size()` guard and
       drove a ~2 GB out-of-bounds read on import of an untrusted card PNG.
       Promoting len to qsizetype keeps the comparison honest -- oversized chunks
       are now rejected. (QA-swarm critical, character_card OOB.) */
    qsizetype p = 8;
    while (p + 8 <= data.size()) {
        const quint32 len = qFromBigEndian<quint32>(
            reinterpret_cast<const uchar*>(data.constData() + p));
        const QByteArray type(data.constData() + p + 4, 4);
        const qsizetype dataStart = p + 8;
        const qsizetype dataEnd   = dataStart + static_cast<qsizetype>(len);
        if (dataEnd + 4 > data.size()) break;     // chunk + CRC must fit
        if (type == "tEXt") {
            if (++out.textChunkCount > kMaxCharacterCardTextChunks) {
                out.error = QStringLiteral(
                    "Character Card contains more than %1 text chunks")
                    .arg(kMaxCharacterCardTextChunks);
                return out;
            }
            const char* base = data.constData() + dataStart;
            const qsizetype sz = static_cast<qsizetype>(len);
            qsizetype sep = 0;
            while (sep < sz && base[sep] != '\0') ++sep;
            if (sep < sz) {
                const QByteArray keyword(base, qMin<qsizetype>(sep, 79));
                if (out.keywords.size() < 32)
                    out.keywords.append(QString::fromLatin1(keyword));

                const qsizetype valueBytes = sz - sep - 1;
                if (keyword == "ccv3" || keyword == "chara") {
                    if (valueBytes > kMaxCharacterCardEncodedBytes) {
                        out.error = QStringLiteral(
                            "Character Card %1 metadata exceeds the %2 MiB encoded limit")
                            .arg(QString::fromLatin1(keyword))
                            .arg(kMaxCharacterCardEncodedBytes / (1024 * 1024));
                        return out;
                    }
                    QByteArray& destination = keyword == "ccv3"
                        ? out.ccv3 : out.chara;
                    /* First occurrence wins. Duplicate payload chunks do not
                       cause another attacker-sized copy. */
                    if (destination.isEmpty())
                        destination = QByteArray(base + sep + 1, valueBytes);
                }
            }
        } else if (type == "IEND") {
            break;
        }
        p = dataEnd + 4;     // skip CRC
    }
    return out;
}

/* Locate the JSON `data` object from either a ccv3/chara wrapper or a
 * legacy top-level layout (TavernAI v1). */
QJsonObject locateDataObject(const QJsonDocument& doc, QString* specOut) {
    if (!doc.isObject()) return QJsonObject();
    QJsonObject root = doc.object();
    if (specOut) {
        *specOut = root.value("spec_version").toString(
            root.value("spec").toString());
    }
    QJsonValue dv = root.value("data");
    if (dv.isObject()) return dv.toObject();
    return root;     // legacy top-level
}

QString joinSections(const QStringList& parts,
                     const QString& sep = QStringLiteral("\n\n")) {
    QStringList real;
    for (const QString& s : parts) {
        const QString t = s.trimmed();
        if (!t.isEmpty()) real.append(t);
    }
    return real.join(sep);
}

/* Find the byte offset of the FIRST IDAT chunk header in a PNG buffer,
 * counting from byte 0. Returns -1 if not found / malformed. */
int findIdatOffset(const QByteArray& png) {
    if (png.size() < 8) return -1;
    if (memcmp(png.constData(), kPngSig, 8) != 0) return -1;
    int p = 8;
    while (p + 8 <= png.size()) {
        const quint32 len = qFromBigEndian<quint32>(
            reinterpret_cast<const uchar*>(png.constData() + p));
        const QByteArray type(png.constData() + p + 4, 4);
        if (type == "IDAT") return p;
        const int next = p + 8 + (int)len + 4;
        if (next <= p) return -1;     // overflow guard
        p = next;
    }
    return -1;
}

/* Build a tEXt chunk byte sequence (length + type + keyword + 0 + value
 * + CRC). Returns the assembled chunk ready to splice into a PNG. */
QByteArray buildTextChunk(const QByteArray& keyword,
                          const QByteArray& value) {
    QByteArray data;
    data.append(keyword);
    data.append('\0');
    data.append(value);

    QByteArray chunk;
    chunk.reserve(12 + data.size());

    // Length (BE)
    quint32 len = (quint32)data.size();
    uchar lenBytes[4];
    qToBigEndian<quint32>(len, lenBytes);
    chunk.append(reinterpret_cast<const char*>(lenBytes), 4);

    // Type
    chunk.append("tEXt", 4);

    // Data
    chunk.append(data);

    // CRC over type+data
    QByteArray crcInput;
    crcInput.append("tEXt", 4);
    crcInput.append(data);
    quint32 crc = crc32(reinterpret_cast<const uchar*>(crcInput.constData()),
                        (size_t)crcInput.size());
    uchar crcBytes[4];
    qToBigEndian<quint32>(crc, crcBytes);
    chunk.append(reinterpret_cast<const char*>(crcBytes), 4);

    return chunk;
}

}  // namespace

// ── Reader ─────────────────────────────────────────────────────────────

CardImport readCharacterCard(const QString& pngPath) {
    CardImport result;

    QFile f(pngPath);
    if (!f.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("Cannot open '%1'").arg(pngPath);
        return result;
    }
    const qint64 openedSize = f.size();
    if (openedSize < 0 || openedSize > kMaxCharacterCardPngBytes) {
        result.error = QStringLiteral(
            "Character Card PNG exceeds the %1 MiB input limit")
            .arg(kMaxCharacterCardPngBytes / (1024 * 1024));
        return result;
    }
    /* Read one byte beyond the covenant so growth after the size check still
       fails closed instead of converting into an unbounded readAll(). */
    const QByteArray bytes = f.read(kMaxCharacterCardPngBytes + 1);
    f.close();

    if (bytes.size() > kMaxCharacterCardPngBytes) {
        result.error = QStringLiteral(
            "Character Card PNG grew beyond the %1 MiB input limit")
            .arg(kMaxCharacterCardPngBytes / (1024 * 1024));
        return result;
    }

    if (bytes.size() < 8 || memcmp(bytes.constData(), kPngSig, 8) != 0) {
        result.error = QStringLiteral("Not a PNG file (signature mismatch)");
        return result;
    }

    const TextScan scan = scanPngTextChunks(bytes);
    if (!scan.error.isEmpty()) {
        result.error = scan.error;
        return result;
    }
    if (scan.textChunkCount == 0) {
        result.error = QStringLiteral(
            "PNG has no tEXt metadata. Character cards embed their JSON "
            "in a tEXt chunk with keyword 'chara' or 'ccv3'.");
        return result;
    }

    /* Prefer ccv3, fall back to chara. */
    QByteArray b64;
    QString    pickedKeyword;
    if (!scan.ccv3.isEmpty()) {
        b64 = scan.ccv3;
        pickedKeyword = QStringLiteral("ccv3");
    } else if (!scan.chara.isEmpty()) {
        b64 = scan.chara;
        pickedKeyword = QStringLiteral("chara");
    }
    if (b64.isEmpty()) {
        result.error = QStringLiteral(
            "PNG metadata has no 'chara' or 'ccv3' tEXt chunk. "
            "Found chunks: %1").arg(scan.keywords.join(", "));
        return result;
    }

    QByteArray jsonBytes = QByteArray::fromBase64(b64,
        QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
    if (jsonBytes.isEmpty()) {
        jsonBytes = QByteArray::fromBase64(b64, QByteArray::Base64UrlEncoding);
    }
    if (jsonBytes.isEmpty()) {
        result.error = QStringLiteral(
            "Card metadata (%1) is not valid Base64 or decodes to empty.")
            .arg(pickedKeyword);
        return result;
    }

    QJsonParseError je;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &je);
    if (je.error != QJsonParseError::NoError) {
        result.error = QStringLiteral("Card JSON parse error: %1")
            .arg(je.errorString());
        return result;
    }

    QString specVersion;
    QJsonObject jdata = locateDataObject(doc, &specVersion);
    if (jdata.isEmpty()) {
        result.error = QStringLiteral("Card has no fields (empty data object)");
        return result;
    }

    CardData out;
    out.specVersion = specVersion;

    out.name = jdata.value("name").toString().trimmed();
    if (out.name.isEmpty()) {
        out.name = QFileInfo(pngPath).baseName();
    }

    /* Build composite systemPrompt from V2's split fields. */
    const QString descr      = jdata.value("description").toString().trimmed();
    const QString persona    = jdata.value("personality").toString().trimmed();
    const QString scenario   = jdata.value("scenario").toString().trimmed();
    const QString sysPrompt  = jdata.value("system_prompt").toString().trimmed();
    const QString postHist   = jdata.value("post_history_instructions").toString().trimmed();
    const QString mesExample = jdata.value("mes_example").toString().trimmed();

    QStringList sections;
    if (!sysPrompt.isEmpty())  sections << sysPrompt;
    if (!descr.isEmpty())      sections << QStringLiteral("DESCRIPTION:\n") + descr;
    if (!persona.isEmpty())    sections << QStringLiteral("PERSONALITY:\n") + persona;
    if (!scenario.isEmpty())   sections << QStringLiteral("SCENARIO:\n") + scenario;
    if (!mesExample.isEmpty()) sections << QStringLiteral("EXAMPLE DIALOGUE:\n") + mesExample;
    if (!postHist.isEmpty())   sections << QStringLiteral("POST-HISTORY INSTRUCTIONS:\n") + postHist;
    out.systemPrompt = joinSections(sections);

    out.greeting = jdata.value("first_mes").toString().trimmed();

    /* character_book.entries -> LoreEntry vector. Some cards put the
     * book inside extensions; check common alt locations. */
    QJsonObject book = jdata.value("character_book").toObject();
    if (book.isEmpty()) {
        const QJsonObject ext = jdata.value("extensions").toObject();
        if (ext.contains("world_book"))     book = ext.value("world_book").toObject();
        else if (ext.contains("lorebook"))  book = ext.value("lorebook").toObject();
    }
    const QJsonArray bookEntries = book.value("entries").toArray();
    for (const QJsonValue& v : bookEntries) {
        if (!v.isObject()) continue;
        const QJsonObject e = v.toObject();
        LoreEntry le;
        le.name    = e.value("name").toString().trimmed();
        if (le.name.isEmpty()) le.name = e.value("comment").toString().trimmed();
        le.content = e.value("content").toString();
        le.enabled = e.value("enabled").toBool(true);
        // V2 spec: "constant" means always-on; some cards use "always".
        le.always  = e.value("constant").toBool(e.value("always").toBool(false));
        const QJsonArray keys = e.value("keys").toArray();
        for (const QJsonValue& k : keys) {
            const QString s = k.toString().trimmed();
            if (!s.isEmpty()) le.keywords.append(s);
        }
        if (le.name.isEmpty() && le.content.isEmpty()) continue;
        out.loreEntries.append(std::move(le));
    }

    /* Card-level metadata. */
    out.creator      = jdata.value("creator").toString();
    out.characterVer = jdata.value("character_version").toString();
    {
        const QJsonArray tags = jdata.value("tags").toArray();
        for (const QJsonValue& t : tags) {
            const QString s = t.toString().trimmed();
            if (!s.isEmpty()) out.tags.append(s);
        }
    }

    LOG_INFO("card: read %s (spec=%s, %d lore entries)",
             qPrintable(out.name), qPrintable(specVersion),
             out.loreEntries.size());

    result.ok   = true;
    result.data = std::move(out);
    return result;
}

// ── Writer ─────────────────────────────────────────────────────────────

CardWriteResult writeCharacterCard(const QString& pngPath,
                                   const CardData& data,
                                   const QImage& portrait,
                                   const CardWriteOptions& opts) {
    CardWriteResult result;

    if (portrait.isNull()) {
        result.error = QStringLiteral("portrait QImage is null");
        return result;
    }

    /* Build the V2 JSON payload. We emit V2 schema for broadest
     * compatibility -- V3 is stricter and rejected by older readers.
     *
     * systemPrompt -> system_prompt (NOT description). The reader's
     * composite-prompt assembly treats system_prompt as the unprefixed
     * lead section while description gets a "DESCRIPTION:" header
     * prepended. Writing to system_prompt makes the read side reproduce
     * the same string we wrote -- round-trip clean. The downside is
     * that some ST-era readers expect description to be non-empty for
     * their persona-card grid preview; we leave description blank and
     * accept that trade since round-trip integrity matters more than
     * thumbnail UX in third-party readers. */
    QJsonObject jdata;
    jdata["name"]                    = data.name;
    jdata["description"]             = QString();
    jdata["personality"]             = QString();
    jdata["scenario"]                = QString();
    jdata["first_mes"]               = data.greeting;
    jdata["mes_example"]             = QString();
    jdata["system_prompt"]           = data.systemPrompt;
    jdata["post_history_instructions"] = QString();
    jdata["alternate_greetings"]     = QJsonArray();
    jdata["creator"]                 = opts.creator;
    jdata["character_version"]       = opts.characterVer;
    jdata["creator_notes"]           = opts.creatorNotes;

    QJsonArray tagsArr;
    for (const QString& t : data.tags) {
        if (!t.trimmed().isEmpty()) tagsArr.append(t.trimmed());
    }
    jdata["tags"] = tagsArr;

    /* character_book / lorebook. Empty entries -> omit the key entirely
     * (matches what most cards in the wild ship). */
    if (!data.loreEntries.isEmpty()) {
        QJsonArray entries;
        for (int i = 0; i < data.loreEntries.size(); ++i) {
            const LoreEntry& e = data.loreEntries[i];
            QJsonObject eo;
            eo["name"]     = e.name;
            eo["content"]  = e.content;
            eo["enabled"]  = e.enabled;
            eo["constant"] = e.always;
            eo["insertion_order"] = i;
            QJsonArray keys;
            for (const QString& k : e.keywords) {
                const QString s = k.trimmed();
                if (!s.isEmpty()) keys.append(s);
            }
            eo["keys"] = keys;
            // V2 spec also wants secondary_keys + position; default sane.
            eo["secondary_keys"] = QJsonArray();
            eo["position"]       = QStringLiteral("before_char");
            entries.append(eo);
        }
        QJsonObject book;
        book["entries"] = entries;
        book["name"]    = QStringLiteral("character_book");
        jdata["character_book"] = book;
    }

    QJsonObject root;
    root["spec"]         = QStringLiteral("chara_card_v2");
    root["spec_version"] = QStringLiteral("2.0");
    root["data"]         = jdata;

    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    const QByteArray b64  = json.toBase64();

    /* Encode portrait to a PNG byte buffer. We then splice our tEXt
     * chunk in just before the first IDAT. Why not use Qt's QImageWriter
     * to write tEXt directly: QImageWriter::setText writes a tEXt chunk
     * but ALSO compresses it as zTXt on some Qt versions, depending on
     * length, which V2-card readers don't all handle. Splicing manually
     * gives us deterministic tEXt. */
    QByteArray pngBuf;
    {
        QBuffer buf(&pngBuf);
        buf.open(QIODevice::WriteOnly);
        QImage image = portrait;
        // V2 cards live in RGBA32 typically; QImage saves whatever it has.
        // If the source is 16-bit per channel or paletted, convert to a
        // safe 32-bit format so saved PNG is broadly readable.
        if (image.format() != QImage::Format_RGBA8888 &&
            image.format() != QImage::Format_RGB32 &&
            image.format() != QImage::Format_ARGB32) {
            image = image.convertToFormat(QImage::Format_ARGB32);
        }
        if (!image.save(&buf, "PNG", opts.pngCompression)) {
            result.error = QStringLiteral("QImage::save(PNG) failed");
            return result;
        }
    }

    const int idatOff = findIdatOffset(pngBuf);
    if (idatOff < 0) {
        result.error = QStringLiteral(
            "encoded PNG has no IDAT chunk -- corrupted by Qt encoder");
        return result;
    }

    const QByteArray textChunk = buildTextChunk(QByteArrayLiteral("chara"), b64);

    QByteArray finalPng;
    finalPng.reserve(pngBuf.size() + textChunk.size());
    finalPng.append(pngBuf.constData(), idatOff);     // header + chunks before IDAT
    finalPng.append(textChunk);                       // our spliced tEXt
    finalPng.append(pngBuf.constData() + idatOff,
                    pngBuf.size() - idatOff);          // IDAT...IEND

    /* QSaveFile stages beside the target and replaces it only after the
     * complete finalized PNG has been written and committed. */
    QSaveFile f(pngPath);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) {
        result.error = QStringLiteral("cannot open atomic card destination %1: %2")
            .arg(pngPath, f.errorString());
        return result;
    }
    if (f.write(finalPng) != finalPng.size()) {
        result.error = QStringLiteral("short write to atomic card destination %1: %2")
            .arg(pngPath, f.errorString());
        f.cancelWriting();
        return result;
    }
    if (!f.commit()) {
        result.error = QStringLiteral("atomic card commit failed for %1: %2")
            .arg(pngPath, f.errorString());
        return result;
    }

    LOG_INFO("card: wrote %s (%d lore entries, %d bytes)",
             qPrintable(pngPath), data.loreEntries.size(),
             (int)finalPng.size());

    result.ok         = true;
    result.outputPath = pngPath;
    return result;
}

}  // namespace armistice::card
