/*
 * FC_GIF -- GIF89a + LZW animated writer.
 *
 * Implements the GIF89a spec (Logical Screen Descriptor + Global Color
 * Table + per-frame Graphic Control Extension + Image Descriptor + LZW
 * pixel data). Looping handled via the standard NETSCAPE2.0 application
 * extension.
 *
 * LZW: variable-length codes 9..12 bits; clear code (256) and end code
 * (257) are reserved per the spec; string table grows from code 258 up to
 * 4095, then a clear is emitted and the table resets. Output is packed
 * into sub-blocks of up to 255 bytes, terminated by a 0-length block.
 *
 * AUTHOR: Star Seeker
 */
#include "fc_gif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LZW_INIT_CODE_SIZE 8         /* 256-color palette → root code size 8 */
#define LZW_CLEAR_CODE     256
#define LZW_END_CODE       257
#define LZW_FIRST_FREE     258
#define LZW_MAX_CODE       4095      /* 12-bit cap */
#define LZW_HASH_SIZE      5003      /* prime > 4096 — keeps probe chains short */

struct FcGif {
    FILE *fp;
    int   width;
    int   height;
    int   delay_cs;

    /* LZW bit-buffer state (carries across calls so packing is contiguous). */
    unsigned int bit_buf;
    int          bit_count;

    /* Sub-block packer state — GIF wraps LZW bytes in 1..255-byte chunks. */
    unsigned char block[256];
    int           block_len;
};

/* ── small endian helpers ──────────────────────────────────────────────── */
static void put_u16le(FILE *fp, unsigned int v) {
    fputc(v & 0xFF, fp);
    fputc((v >> 8) & 0xFF, fp);
}

/* ── sub-block packing ────────────────────────────────────────────────── */
static void block_flush(FcGif *g) {
    if (g->block_len <= 0) return;
    fputc(g->block_len, g->fp);
    fwrite(g->block, 1, g->block_len, g->fp);
    g->block_len = 0;
}
static void block_put_byte(FcGif *g, unsigned char b) {
    if (g->block_len >= 255) block_flush(g);
    g->block[g->block_len++] = b;
}

/* ── bit packing into sub-blocks ──────────────────────────────────────── */
static void bits_write(FcGif *g, unsigned int code, int nbits) {
    g->bit_buf |= (code & ((1u << nbits) - 1u)) << g->bit_count;
    g->bit_count += nbits;
    while (g->bit_count >= 8) {
        block_put_byte(g, (unsigned char)(g->bit_buf & 0xFF));
        g->bit_buf >>= 8;
        g->bit_count -= 8;
    }
}
static void bits_flush(FcGif *g) {
    if (g->bit_count > 0) {
        block_put_byte(g, (unsigned char)(g->bit_buf & 0xFF));
        g->bit_buf = 0;
        g->bit_count = 0;
    }
}

/* ── LZW dictionary (open-addressing hash) ────────────────────────────── */
typedef struct {
    /* Each entry: 32-bit key = (prefix_code << 8) | next_byte, value = code. */
    unsigned int key[LZW_HASH_SIZE];
    int          val[LZW_HASH_SIZE];
} LzwDict;

static void lzw_dict_clear(LzwDict *d) {
    for (int i = 0; i < LZW_HASH_SIZE; ++i) {
        d->key[i] = 0xFFFFFFFFu;   /* sentinel: empty slot */
        d->val[i] = -1;
    }
}
/* Look up (prefix, next). Returns code or -1 if not present.
 * On miss, slot[hash] is the empty slot to fill. */
static int lzw_dict_lookup(LzwDict *d, unsigned int prefix, unsigned int nb,
                            int *out_slot) {
    unsigned int k = (prefix << 8) | nb;
    int hash = (int)(((k * 2654435761u) >> 16) % LZW_HASH_SIZE);
    while (d->key[hash] != 0xFFFFFFFFu) {
        if (d->key[hash] == k) { *out_slot = hash; return d->val[hash]; }
        ++hash;
        if (hash >= LZW_HASH_SIZE) hash = 0;
    }
    *out_slot = hash;
    return -1;
}
static void lzw_dict_insert(LzwDict *d, int slot, unsigned int prefix,
                             unsigned int nb, int code) {
    d->key[slot] = (prefix << 8) | nb;
    d->val[slot] = code;
}

/* ── LZW encode one frame's pixels ────────────────────────────────────── */
static void lzw_encode(FcGif *g, const unsigned char *pixels, int npx) {
    /* Per GIF89a: emit min code size byte before the LZW data. */
    fputc(LZW_INIT_CODE_SIZE, g->fp);

    LzwDict dict;
    lzw_dict_clear(&dict);

    int code_size = LZW_INIT_CODE_SIZE + 1;   /* 9 bits to start */
    int next_code = LZW_FIRST_FREE;

    /* Emit clear code first to reset decoder state. */
    bits_write(g, LZW_CLEAR_CODE, code_size);

    if (npx <= 0) {
        bits_write(g, LZW_END_CODE, code_size);
        bits_flush(g);
        block_flush(g);
        fputc(0x00, g->fp);   /* terminating empty sub-block */
        return;
    }

    int prefix = pixels[0];

    for (int i = 1; i < npx; ++i) {
        unsigned int nb = pixels[i];
        int slot;
        int code = lzw_dict_lookup(&dict, prefix, nb, &slot);
        if (code >= 0) {
            prefix = code;
        } else {
            bits_write(g, prefix, code_size);
            if (next_code < LZW_MAX_CODE) {
                lzw_dict_insert(&dict, slot, prefix, nb, next_code);
                ++next_code;
                /* Decoder bumps code size on overflow boundary; encoder
                 * must match: when next_code crosses 2^code_size, widen. */
                if (next_code == (1 << code_size) && code_size < 12) {
                    ++code_size;
                }
            } else {
                /* Table full — clear and restart (matches reference encoders). */
                bits_write(g, LZW_CLEAR_CODE, code_size);
                lzw_dict_clear(&dict);
                code_size = LZW_INIT_CODE_SIZE + 1;
                next_code = LZW_FIRST_FREE;
            }
            prefix = (int)nb;
        }
    }

    bits_write(g, prefix, code_size);
    bits_write(g, LZW_END_CODE, code_size);
    bits_flush(g);
    block_flush(g);
    fputc(0x00, g->fp);   /* sub-block stream terminator */
}

/* ── Public API ────────────────────────────────────────────────────────── */

FcGif *fc_gif_open(const char *path, int width, int height,
                   const unsigned char *palette_rgb, int delay_cs) {
    if (!path || width <= 0 || height <= 0 || !palette_rgb) return NULL;
    FILE *fp = fopen(path, "wb");
    if (!fp) return NULL;
    FcGif *g = (FcGif *)calloc(1, sizeof(FcGif));
    if (!g) { fclose(fp); return NULL; }
    g->fp = fp;
    g->width = width;
    g->height = height;
    g->delay_cs = delay_cs;

    /* Header. */
    fwrite("GIF89a", 1, 6, fp);

    /* Logical Screen Descriptor: width LE, height LE, packed (GCT
     * present, color resolution 8, 256-entry GCT), bg index, aspect 0. */
    put_u16le(fp, (unsigned int)width);
    put_u16le(fp, (unsigned int)height);
    fputc(0xF7, fp);   /* 1 GCT, 7 color res, 0 sort, 7 size→256 */
    fputc(0x00, fp);   /* background index */
    fputc(0x00, fp);   /* pixel aspect ratio */

    /* Global Color Table — 256 RGB triples. */
    fwrite(palette_rgb, 1, 256 * 3, fp);

    /* NETSCAPE2.0 application extension → loop forever. */
    fputc(0x21, fp); fputc(0xFF, fp); fputc(0x0B, fp);
    fwrite("NETSCAPE2.0", 1, 11, fp);
    fputc(0x03, fp); fputc(0x01, fp);
    put_u16le(fp, 0);   /* loop count 0 = forever */
    fputc(0x00, fp);

    return g;
}

int fc_gif_write_frame(FcGif *g, const unsigned char *indexed) {
    if (!g || !indexed) return 0;

    /* Graphic Control Extension. */
    fputc(0x21, g->fp); fputc(0xF9, g->fp); fputc(0x04, g->fp);
    fputc(0x04, g->fp);   /* disposal=1 (do-not-dispose), no transparent */
    put_u16le(g->fp, (unsigned int)g->delay_cs);
    fputc(0x00, g->fp);   /* transparent color index (unused) */
    fputc(0x00, g->fp);   /* block terminator */

    /* Image Descriptor. */
    fputc(0x2C, g->fp);
    put_u16le(g->fp, 0);
    put_u16le(g->fp, 0);
    put_u16le(g->fp, (unsigned int)g->width);
    put_u16le(g->fp, (unsigned int)g->height);
    fputc(0x00, g->fp);   /* no local CT, not interlaced */

    /* LZW-encoded pixel data. */
    lzw_encode(g, indexed, g->width * g->height);
    return 1;
}

int fc_gif_close(FcGif *g) {
    if (!g) return 0;
    fputc(0x3B, g->fp);   /* trailer */
    int rc = fclose(g->fp);
    free(g);
    return rc == 0;
}

void fc_gif_quantize(const unsigned char *rgb, int width, int height,
                     const unsigned char *palette_rgb,
                     unsigned char *indexed_out) {
    const int n = width * height;
    for (int i = 0; i < n; ++i) {
        const int r = rgb[i * 3 + 0];
        const int g = rgb[i * 3 + 1];
        const int b = rgb[i * 3 + 2];
        int best = 0;
        int best_d = 1 << 30;
        for (int p = 0; p < 256; ++p) {
            const int dr = r - palette_rgb[p * 3 + 0];
            const int dg = g - palette_rgb[p * 3 + 1];
            const int db = b - palette_rgb[p * 3 + 2];
            const int d = dr * dr + dg * dg + db * db;
            if (d < best_d) { best_d = d; best = p; }
        }
        indexed_out[i] = (unsigned char)best;
    }
}
