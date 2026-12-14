/*
 * ARMISTICE FONT SYSTEM -- TrueType + bitmap fallback
 * Egregore-style card frame system for forge renders.
 *
 * Primary: stb_truetype.h for Consolas/Arial Bold rendering
 * Fallback: embedded 8x12 bitmap font (hand-tuned monospace)
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#include "font.h"
#include "forge_common.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

/* =========================================================================
 * STB TRUETYPE -- TrueType font rendering
 * ========================================================================= */

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

/* =========================================================================
 * TTF FONT STATE -- lazy-initialized on first use
 * ========================================================================= */

typedef struct {
    unsigned char *data;       /* raw TTF file data */
    stbtt_fontinfo info;       /* parsed font info */
    int loaded;                /* 1 if successfully loaded */
} TtfFont;

static TtfFont ttf_mono  = {0};  /* Consolas -- monospace data/labels */
static TtfFont ttf_title = {0};  /* Arial Bold -- titles */
static int ttf_init_done = 0;

/* Font paths (Windows) */
#define TTF_MONO_PATH  "C:/Windows/Fonts/consola.ttf"
#define TTF_TITLE_PATH "C:/Windows/Fonts/arialbd.ttf"

static int load_ttf(TtfFont *font, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    font->data = (unsigned char *)malloc(sz);
    if (!font->data) { fclose(f); return 0; }

    fread(font->data, 1, sz, f);
    fclose(f);

    if (!stbtt_InitFont(&font->info, font->data,
                        stbtt_GetFontOffsetForIndex(font->data, 0))) {
        free(font->data);
        font->data = NULL;
        return 0;
    }

    font->loaded = 1;
    return 1;
}

static void ttf_ensure_init(void) {
    if (ttf_init_done) return;
    ttf_init_done = 1;

    if (!load_ttf(&ttf_mono, TTF_MONO_PATH)) {
        /* Try alternate paths */
        load_ttf(&ttf_mono, "C:\\Windows\\Fonts\\consola.ttf");
    }
    if (!load_ttf(&ttf_title, TTF_TITLE_PATH)) {
        load_ttf(&ttf_title, "C:\\Windows\\Fonts\\arialbd.ttf");
    }
}

/* =========================================================================
 * TTF TEXT RENDERING
 *
 * Renders antialiased TrueType text onto an RGB buffer.
 * pixel_height: desired height in pixels (not point size)
 * ========================================================================= */

static void ttf_draw_string_internal(
    unsigned char *rgb, int img_w, int img_h,
    int x, int y, const char *text,
    unsigned char cr, unsigned char cg, unsigned char cb,
    float opacity, float pixel_height,
    TtfFont *font)
{
    if (!font || !font->loaded) return;

    float scale = stbtt_ScaleForPixelHeight(&font->info, pixel_height);
    int ascent, descent, line_gap;
    stbtt_GetFontVMetrics(&font->info, &ascent, &descent, &line_gap);
    int baseline = (int)(ascent * scale);

    float xpos = (float)x;

    while (*text) {
        int ch = (unsigned char)*text;
        int advance, lsb;
        int x0, y0, x1, y1;
        int bw, bh, xoff, yoff;
        unsigned char *bitmap;

        stbtt_GetCodepointHMetrics(&font->info, ch, &advance, &lsb);
        stbtt_GetCodepointBitmapBox(&font->info, ch, scale, scale, &x0, &y0, &x1, &y1);

        bw = x1 - x0;
        bh = y1 - y0;

        if (bw > 0 && bh > 0) {
            bitmap = stbtt_GetCodepointBitmap(&font->info, scale, scale, ch, &bw, &bh, &xoff, &yoff);
            if (bitmap) {
                int gx = (int)(xpos + x0);
                int gy = y + baseline + y0;
                int by, bx;

                for (by = 0; by < bh; by++) {
                    int py = gy + by;
                    if (py < 0 || py >= img_h) continue;
                    for (bx = 0; bx < bw; bx++) {
                        int px = gx + bx;
                        if (px < 0 || px >= img_w) continue;

                        unsigned char alpha = bitmap[by * bw + bx];
                        if (alpha == 0) continue;

                        float a = (alpha / 255.0f) * opacity;
                        float inv = 1.0f - a;
                        int off = (py * img_w + px) * 3;

                        rgb[off + 0] = (unsigned char)(cr * a + rgb[off + 0] * inv);
                        rgb[off + 1] = (unsigned char)(cg * a + rgb[off + 1] * inv);
                        rgb[off + 2] = (unsigned char)(cb * a + rgb[off + 2] * inv);
                    }
                }
                stbtt_FreeBitmap(bitmap, NULL);
            }
        }

        xpos += advance * scale;

        /* Kerning */
        if (*(text + 1)) {
            int kern = stbtt_GetCodepointKernAdvance(&font->info, ch, (unsigned char)*(text + 1));
            xpos += kern * scale;
        }

        text++;
    }
}

/* Measure TTF string width in pixels */
static int ttf_string_width(const char *text, float pixel_height, TtfFont *font) {
    if (!font || !font->loaded) return (int)(strlen(text) * pixel_height * 0.6f);

    float scale = stbtt_ScaleForPixelHeight(&font->info, pixel_height);
    float w = 0;
    while (*text) {
        int advance, lsb;
        stbtt_GetCodepointHMetrics(&font->info, (unsigned char)*text, &advance, &lsb);
        w += advance * scale;
        if (*(text + 1)) {
            int kern = stbtt_GetCodepointKernAdvance(&font->info, (unsigned char)*text, (unsigned char)*(text + 1));
            w += kern * scale;
        }
        text++;
    }
    return (int)(w + 0.5f);
}

/* Public TTF draw functions used by card composition */
static void ttf_draw_mono(
    unsigned char *rgb, int img_w, int img_h,
    int x, int y, const char *text,
    unsigned char r, unsigned char g, unsigned char b,
    float opacity, float pixel_height)
{
    ttf_ensure_init();
    if (ttf_mono.loaded) {
        ttf_draw_string_internal(rgb, img_w, img_h, x, y, text, r, g, b,
                                 opacity, pixel_height, &ttf_mono);
    } else {
        /* Bitmap fallback */
        int scale = (int)(pixel_height / FONT_GLYPH_H);
        if (scale < 1) scale = 1;
        font_draw_string_scaled(rgb, img_w, img_h, x, y, text, r, g, b, opacity, scale);
    }
}

static void ttf_draw_title(
    unsigned char *rgb, int img_w, int img_h,
    int x, int y, const char *text,
    unsigned char r, unsigned char g, unsigned char b,
    float opacity, float pixel_height)
{
    ttf_ensure_init();
    if (ttf_title.loaded) {
        ttf_draw_string_internal(rgb, img_w, img_h, x, y, text, r, g, b,
                                 opacity, pixel_height, &ttf_title);
    } else {
        /* Bitmap fallback */
        int scale = (int)(pixel_height / FONT_GLYPH_H);
        if (scale < 1) scale = 1;
        font_draw_string_scaled(rgb, img_w, img_h, x, y, text, r, g, b, opacity, scale);
    }
}

static void ttf_draw_mono_right(
    unsigned char *rgb, int img_w, int img_h,
    int right_margin, int y, const char *text,
    unsigned char r, unsigned char g, unsigned char b,
    float opacity, float pixel_height)
{
    ttf_ensure_init();
    int w;
    if (ttf_mono.loaded) {
        w = ttf_string_width(text, pixel_height, &ttf_mono);
    } else {
        int scale = (int)(pixel_height / FONT_GLYPH_H);
        if (scale < 1) scale = 1;
        w = font_string_width_scaled(text, scale);
    }
    int x = img_w - right_margin - w;
    ttf_draw_mono(rgb, img_w, img_h, x, y, text, r, g, b, opacity, pixel_height);
}

/* =========================================================================
 * EMBEDDED GLYPH DATA -- 8x12 bitmap font
 *
 * 95 glyphs (space through tilde). Each glyph is 12 rows, each row
 * is 1 byte where bit 7 = leftmost pixel. Clean blocky aesthetic
 * optimized for small-size HUD readability on dark backgrounds.
 * ========================================================================= */

static const unsigned char font_glyphs[FONT_NUM_GLYPHS][FONT_GLYPH_H] = {
    /* 32 ' ' */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 33 '!' */ {0x00,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x18,0x00,0x00},
    /* 34 '"' */ {0x00,0x6C,0x6C,0x6C,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 35 '#' */ {0x00,0x24,0x24,0x7E,0x24,0x24,0x7E,0x24,0x24,0x00,0x00,0x00},
    /* 36 '$' */ {0x00,0x10,0x3C,0x50,0x50,0x3C,0x12,0x12,0x7C,0x10,0x00,0x00},
    /* 37 '%' */ {0x00,0x62,0x64,0x08,0x10,0x20,0x4C,0x8C,0x00,0x00,0x00,0x00},
    /* 38 '&' */ {0x00,0x30,0x48,0x48,0x30,0x52,0x8A,0x84,0x7A,0x00,0x00,0x00},
    /* 39 ''' */ {0x00,0x18,0x18,0x18,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 40 '(' */ {0x00,0x08,0x10,0x20,0x20,0x20,0x20,0x20,0x10,0x08,0x00,0x00},
    /* 41 ')' */ {0x00,0x20,0x10,0x08,0x08,0x08,0x08,0x08,0x10,0x20,0x00,0x00},
    /* 42 '*' */ {0x00,0x00,0x24,0x18,0x7E,0x18,0x24,0x00,0x00,0x00,0x00,0x00},
    /* 43 '+' */ {0x00,0x00,0x00,0x10,0x10,0x7C,0x10,0x10,0x00,0x00,0x00,0x00},
    /* 44 ',' */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x08,0x10,0x00},
    /* 45 '-' */ {0x00,0x00,0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 46 '.' */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00},
    /* 47 '/' */ {0x00,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x00,0x00,0x00,0x00},
    /* 48 '0' */ {0x00,0x3C,0x42,0x46,0x4A,0x52,0x62,0x42,0x3C,0x00,0x00,0x00},
    /* 49 '1' */ {0x00,0x08,0x18,0x28,0x08,0x08,0x08,0x08,0x3E,0x00,0x00,0x00},
    /* 50 '2' */ {0x00,0x3C,0x42,0x02,0x04,0x08,0x10,0x20,0x7E,0x00,0x00,0x00},
    /* 51 '3' */ {0x00,0x3C,0x42,0x02,0x1C,0x02,0x02,0x42,0x3C,0x00,0x00,0x00},
    /* 52 '4' */ {0x00,0x04,0x0C,0x14,0x24,0x44,0x7E,0x04,0x04,0x00,0x00,0x00},
    /* 53 '5' */ {0x00,0x7E,0x40,0x40,0x7C,0x02,0x02,0x42,0x3C,0x00,0x00,0x00},
    /* 54 '6' */ {0x00,0x1C,0x20,0x40,0x7C,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* 55 '7' */ {0x00,0x7E,0x02,0x04,0x08,0x10,0x10,0x10,0x10,0x00,0x00,0x00},
    /* 56 '8' */ {0x00,0x3C,0x42,0x42,0x3C,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* 57 '9' */ {0x00,0x3C,0x42,0x42,0x42,0x3E,0x02,0x04,0x38,0x00,0x00,0x00},
    /* 58 ':' */ {0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00,0x00,0x00},
    /* 59 ';' */ {0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x18,0x08,0x10,0x00,0x00},
    /* 60 '<' */ {0x00,0x00,0x04,0x08,0x10,0x20,0x10,0x08,0x04,0x00,0x00,0x00},
    /* 61 '=' */ {0x00,0x00,0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00,0x00,0x00},
    /* 62 '>' */ {0x00,0x00,0x40,0x20,0x10,0x08,0x10,0x20,0x40,0x00,0x00,0x00},
    /* 63 '?' */ {0x00,0x3C,0x42,0x02,0x04,0x08,0x08,0x00,0x08,0x08,0x00,0x00},
    /* 64 '@' */ {0x00,0x3C,0x42,0x9A,0xAA,0xAA,0x9C,0x40,0x3C,0x00,0x00,0x00},
    /* 65 'A' */ {0x00,0x18,0x24,0x42,0x42,0x7E,0x42,0x42,0x42,0x00,0x00,0x00},
    /* 66 'B' */ {0x00,0x7C,0x42,0x42,0x7C,0x42,0x42,0x42,0x7C,0x00,0x00,0x00},
    /* 67 'C' */ {0x00,0x3C,0x42,0x40,0x40,0x40,0x40,0x42,0x3C,0x00,0x00,0x00},
    /* 68 'D' */ {0x00,0x78,0x44,0x42,0x42,0x42,0x42,0x44,0x78,0x00,0x00,0x00},
    /* 69 'E' */ {0x00,0x7E,0x40,0x40,0x7C,0x40,0x40,0x40,0x7E,0x00,0x00,0x00},
    /* 70 'F' */ {0x00,0x7E,0x40,0x40,0x7C,0x40,0x40,0x40,0x40,0x00,0x00,0x00},
    /* 71 'G' */ {0x00,0x3C,0x42,0x40,0x40,0x4E,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* 72 'H' */ {0x00,0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* 73 'I' */ {0x00,0x3E,0x08,0x08,0x08,0x08,0x08,0x08,0x3E,0x00,0x00,0x00},
    /* 74 'J' */ {0x00,0x1F,0x04,0x04,0x04,0x04,0x04,0x44,0x38,0x00,0x00,0x00},
    /* 75 'K' */ {0x00,0x42,0x44,0x48,0x50,0x60,0x50,0x48,0x44,0x42,0x00,0x00},
    /* 76 'L' */ {0x00,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x7E,0x00,0x00,0x00},
    /* 77 'M' */ {0x00,0x42,0x66,0x5A,0x5A,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /* 78 'N' */ {0x00,0x42,0x62,0x52,0x4A,0x46,0x42,0x42,0x42,0x00,0x00,0x00},
    /* 79 'O' */ {0x00,0x3C,0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* 80 'P' */ {0x00,0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x40,0x00,0x00,0x00},
    /* 81 'Q' */ {0x00,0x3C,0x42,0x42,0x42,0x42,0x4A,0x44,0x3A,0x00,0x00,0x00},
    /* 82 'R' */ {0x00,0x7C,0x42,0x42,0x7C,0x48,0x44,0x42,0x42,0x00,0x00,0x00},
    /* 83 'S' */ {0x00,0x3C,0x42,0x40,0x3C,0x02,0x02,0x42,0x3C,0x00,0x00,0x00},
    /* 84 'T' */ {0x00,0x7F,0x08,0x08,0x08,0x08,0x08,0x08,0x08,0x00,0x00,0x00},
    /* 85 'U' */ {0x00,0x42,0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /* 86 'V' */ {0x00,0x42,0x42,0x42,0x42,0x24,0x24,0x18,0x18,0x00,0x00,0x00},
    /* 87 'W' */ {0x00,0x42,0x42,0x42,0x42,0x5A,0x5A,0x66,0x42,0x00,0x00,0x00},
    /* 88 'X' */ {0x00,0x42,0x42,0x24,0x18,0x18,0x24,0x42,0x42,0x00,0x00,0x00},
    /* 89 'Y' */ {0x00,0x41,0x22,0x14,0x08,0x08,0x08,0x08,0x08,0x00,0x00,0x00},
    /* 90 'Z' */ {0x00,0x7E,0x02,0x04,0x08,0x10,0x20,0x40,0x7E,0x00,0x00,0x00},
    /* 91 '[' */ {0x00,0x3C,0x20,0x20,0x20,0x20,0x20,0x20,0x3C,0x00,0x00,0x00},
    /* 92 '\' */ {0x00,0x80,0x40,0x20,0x10,0x08,0x04,0x02,0x00,0x00,0x00,0x00},
    /* 93 ']' */ {0x00,0x3C,0x04,0x04,0x04,0x04,0x04,0x04,0x3C,0x00,0x00,0x00},
    /* 94 '^' */ {0x00,0x08,0x14,0x22,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 95 '_' */ {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7F,0x00,0x00},
    /* 96 '`' */ {0x00,0x10,0x08,0x04,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    /* 97 'a' */ {0x00,0x00,0x00,0x3C,0x02,0x3E,0x42,0x42,0x3E,0x00,0x00,0x00},
    /* 98 'b' */ {0x00,0x40,0x40,0x5C,0x62,0x42,0x42,0x62,0x5C,0x00,0x00,0x00},
    /* 99 'c' */ {0x00,0x00,0x00,0x3C,0x42,0x40,0x40,0x42,0x3C,0x00,0x00,0x00},
    /*100 'd' */ {0x00,0x02,0x02,0x3A,0x46,0x42,0x42,0x46,0x3A,0x00,0x00,0x00},
    /*101 'e' */ {0x00,0x00,0x00,0x3C,0x42,0x7E,0x40,0x42,0x3C,0x00,0x00,0x00},
    /*102 'f' */ {0x00,0x0C,0x12,0x10,0x7C,0x10,0x10,0x10,0x10,0x00,0x00,0x00},
    /*103 'g' */ {0x00,0x00,0x00,0x3A,0x46,0x42,0x46,0x3A,0x02,0x3C,0x00,0x00},
    /*104 'h' */ {0x00,0x40,0x40,0x5C,0x62,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /*105 'i' */ {0x00,0x08,0x00,0x18,0x08,0x08,0x08,0x08,0x1C,0x00,0x00,0x00},
    /*106 'j' */ {0x00,0x04,0x00,0x0C,0x04,0x04,0x04,0x04,0x44,0x38,0x00,0x00},
    /*107 'k' */ {0x00,0x40,0x40,0x44,0x48,0x50,0x70,0x48,0x44,0x00,0x00,0x00},
    /*108 'l' */ {0x00,0x18,0x08,0x08,0x08,0x08,0x08,0x08,0x1C,0x00,0x00,0x00},
    /*109 'm' */ {0x00,0x00,0x00,0x76,0x49,0x49,0x49,0x49,0x49,0x00,0x00,0x00},
    /*110 'n' */ {0x00,0x00,0x00,0x5C,0x62,0x42,0x42,0x42,0x42,0x00,0x00,0x00},
    /*111 'o' */ {0x00,0x00,0x00,0x3C,0x42,0x42,0x42,0x42,0x3C,0x00,0x00,0x00},
    /*112 'p' */ {0x00,0x00,0x00,0x5C,0x62,0x42,0x62,0x5C,0x40,0x40,0x00,0x00},
    /*113 'q' */ {0x00,0x00,0x00,0x3A,0x46,0x42,0x46,0x3A,0x02,0x02,0x00,0x00},
    /*114 'r' */ {0x00,0x00,0x00,0x5C,0x62,0x40,0x40,0x40,0x40,0x00,0x00,0x00},
    /*115 's' */ {0x00,0x00,0x00,0x3E,0x40,0x3C,0x02,0x02,0x7C,0x00,0x00,0x00},
    /*116 't' */ {0x00,0x10,0x10,0x7C,0x10,0x10,0x10,0x12,0x0C,0x00,0x00,0x00},
    /*117 'u' */ {0x00,0x00,0x00,0x42,0x42,0x42,0x42,0x46,0x3A,0x00,0x00,0x00},
    /*118 'v' */ {0x00,0x00,0x00,0x42,0x42,0x42,0x24,0x24,0x18,0x00,0x00,0x00},
    /*119 'w' */ {0x00,0x00,0x00,0x41,0x49,0x49,0x49,0x49,0x36,0x00,0x00,0x00},
    /*120 'x' */ {0x00,0x00,0x00,0x42,0x24,0x18,0x18,0x24,0x42,0x00,0x00,0x00},
    /*121 'y' */ {0x00,0x00,0x00,0x42,0x42,0x42,0x46,0x3A,0x02,0x3C,0x00,0x00},
    /*122 'z' */ {0x00,0x00,0x00,0x7E,0x04,0x08,0x10,0x20,0x7E,0x00,0x00,0x00},
    /*123 '{' */ {0x00,0x0C,0x10,0x10,0x10,0x60,0x10,0x10,0x10,0x0C,0x00,0x00},
    /*124 '|' */ {0x00,0x08,0x08,0x08,0x08,0x08,0x08,0x08,0x08,0x08,0x00,0x00},
    /*125 '}' */ {0x00,0x30,0x08,0x08,0x08,0x06,0x08,0x08,0x08,0x30,0x00,0x00},
    /*126 '~' */ {0x00,0x00,0x00,0x00,0x32,0x4C,0x00,0x00,0x00,0x00,0x00,0x00},
};

/* =========================================================================
 * TEXT RENDERING -- base (1x scale)
 * ========================================================================= */

void font_draw_char(unsigned char *rgb, int img_w, int img_h,
                    int x, int y, char ch,
                    unsigned char r, unsigned char g, unsigned char b,
                    float opacity)
{
    int idx;
    int row, col;
    const unsigned char *glyph;

    if (ch < FONT_FIRST_CH || ch > FONT_LAST_CH)
        return;

    idx = (int)ch - FONT_FIRST_CH;
    glyph = font_glyphs[idx];

    for (row = 0; row < FONT_GLYPH_H; row++) {
        int py = y + row;
        unsigned char bits = glyph[row];

        if (py < 0 || py >= img_h)
            continue;

        for (col = 0; col < FONT_GLYPH_W; col++) {
            int px = x + col;
            int off;
            float inv;

            if (px < 0 || px >= img_w)
                continue;

            /* MSB = leftmost pixel */
            if (!(bits & (0x80 >> col)))
                continue;

            off = (py * img_w + px) * 3;
            inv = 1.0f - opacity;
            rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
            rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
            rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
        }
    }
}

/* BARE MODE gate — when FORGE_BARE env var is set, every text-drawing
 * primitive in this file short-circuits to a no-op. This catches the long
 * tail of forge-internal labels (panel titles, sigil glyphs, in-render text
 * like "AURORA - X" that some forges stamp on their own renders) that the
 * write_png_with_hud / fc_panel_chrome gates can't reach because the text
 * is drawn directly by the forge into the render buffer.
 *
 * Test: getenv once per call. Cheap (~50ns) compared to the rasterizer.
 */
static int font_bare_mode(void) {
    const char *s = getenv("FORGE_BARE");
    return (s && s[0] && s[0] != '0');
}

void font_draw_string(unsigned char *rgb, int img_w, int img_h,
                      int x, int y, const char *text,
                      unsigned char r, unsigned char g, unsigned char b,
                      float opacity)
{
    if (font_bare_mode()) return;
    int cx = x;
    while (*text) {
        font_draw_char(rgb, img_w, img_h, cx, y, *text, r, g, b, opacity);
        cx += FONT_GLYPH_W;
        text++;
    }
}

int font_string_width(const char *text)
{
    int len = 0;
    while (*text) {
        len++;
        text++;
    }
    return len * FONT_GLYPH_W;
}

void font_draw_string_right(unsigned char *rgb, int img_w, int img_h,
                            int right_margin, int y, const char *text,
                            unsigned char r, unsigned char g, unsigned char b,
                            float opacity)
{
    int w = font_string_width(text);
    int x = img_w - right_margin - w;
    font_draw_string(rgb, img_w, img_h, x, y, text, r, g, b, opacity);
}

/* =========================================================================
 * TEXT RENDERING -- scaled (NxN nearest-neighbor upscale)
 * ========================================================================= */

void font_draw_char_scaled(unsigned char *rgb, int img_w, int img_h,
                           int x, int y, char ch,
                           unsigned char r, unsigned char g, unsigned char b,
                           float opacity, int scale)
{
    if (font_bare_mode()) return;
    int idx;
    int row, col, sx, sy;
    const unsigned char *glyph;

    if (scale <= 1) {
        font_draw_char(rgb, img_w, img_h, x, y, ch, r, g, b, opacity);
        return;
    }

    if (ch < FONT_FIRST_CH || ch > FONT_LAST_CH)
        return;

    idx = (int)ch - FONT_FIRST_CH;
    glyph = font_glyphs[idx];

    for (row = 0; row < FONT_GLYPH_H; row++) {
        unsigned char bits = glyph[row];

        for (col = 0; col < FONT_GLYPH_W; col++) {
            /* MSB = leftmost pixel */
            if (!(bits & (0x80 >> col)))
                continue;

            /* Fill NxN block */
            for (sy = 0; sy < scale; sy++) {
                int py = y + row * scale + sy;
                if (py < 0 || py >= img_h)
                    continue;

                for (sx = 0; sx < scale; sx++) {
                    int px = x + col * scale + sx;
                    int off;
                    float inv;

                    if (px < 0 || px >= img_w)
                        continue;

                    off = (py * img_w + px) * 3;
                    inv = 1.0f - opacity;
                    rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
                    rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
                    rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
                }
            }
        }
    }
}

void font_draw_string_scaled(unsigned char *rgb, int img_w, int img_h,
                             int x, int y, const char *text,
                             unsigned char r, unsigned char g, unsigned char b,
                             float opacity, int scale)
{
    if (font_bare_mode()) return;
    int cx = x;
    int gw = FONT_GLYPH_W * scale;
    while (*text) {
        font_draw_char_scaled(rgb, img_w, img_h, cx, y, *text, r, g, b, opacity, scale);
        cx += gw;
        text++;
    }
}

int font_string_width_scaled(const char *text, int scale)
{
    int len = 0;
    while (*text) {
        len++;
        text++;
    }
    return len * FONT_GLYPH_W * scale;
}

void font_draw_string_right_scaled(unsigned char *rgb, int img_w, int img_h,
                                   int right_margin, int y, const char *text,
                                   unsigned char r, unsigned char g, unsigned char b,
                                   float opacity, int scale)
{
    int w = font_string_width_scaled(text, scale);
    int x = img_w - right_margin - w;
    font_draw_string_scaled(rgb, img_w, img_h, x, y, text, r, g, b, opacity, scale);
}

/* =========================================================================
 * INTERNAL -- draw a horizontal gold separator line with opacity blending
 * ========================================================================= */

static void draw_hline(unsigned char *rgb, int img_w, int y,
                       unsigned char r, unsigned char g, unsigned char b,
                       float opacity)
{
    float inv = 1.0f - opacity;
    int x;
    for (x = 0; x < img_w; x++) {
        int off = (y * img_w + x) * 3;
        rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
        rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
        rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
    }
}

/* =========================================================================
 * INTERNAL -- fill a rectangular region with a solid color
 * ========================================================================= */

static void fill_rect(unsigned char *rgb, int img_w,
                      int x0, int y0, int x1, int y1,
                      unsigned char r, unsigned char g, unsigned char b)
{
    int y, x;
    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            int off = (y * img_w + x) * 3;
            rgb[off + 0] = r;
            rgb[off + 1] = g;
            rgb[off + 2] = b;
        }
    }
}

/* =========================================================================
 * INTERNAL -- draw a bordered rectangle (2px gold outline)
 * ========================================================================= */

static void draw_border_rect(unsigned char *rgb, int img_w, int img_h,
                             int x0, int y0, int x1, int y1,
                             unsigned char r, unsigned char g, unsigned char b,
                             float opacity, int thickness)
{
    int t;
    for (t = 0; t < thickness; t++) {
        /* Top edge */
        if (y0 + t < img_h) {
            int x;
            for (x = x0; x < x1 && x < img_w; x++) {
                int off = ((y0 + t) * img_w + x) * 3;
                float inv = 1.0f - opacity;
                rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
                rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
                rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
            }
        }
        /* Bottom edge */
        if (y1 - 1 - t >= 0 && y1 - 1 - t < img_h) {
            int x;
            for (x = x0; x < x1 && x < img_w; x++) {
                int off = ((y1 - 1 - t) * img_w + x) * 3;
                float inv = 1.0f - opacity;
                rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
                rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
                rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
            }
        }
        /* Left edge */
        {
            int y;
            for (y = y0; y < y1 && y < img_h; y++) {
                if (x0 + t < img_w) {
                    int off = (y * img_w + x0 + t) * 3;
                    float inv = 1.0f - opacity;
                    rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
                    rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
                    rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
                }
            }
        }
        /* Right edge */
        {
            int y;
            for (y = y0; y < y1 && y < img_h; y++) {
                if (x1 - 1 - t >= 0 && x1 - 1 - t < img_w) {
                    int off = (y * img_w + x1 - 1 - t) * 3;
                    float inv = 1.0f - opacity;
                    rgb[off + 0] = (unsigned char)(r * opacity + rgb[off + 0] * inv);
                    rgb[off + 1] = (unsigned char)(g * opacity + rgb[off + 1] * inv);
                    rgb[off + 2] = (unsigned char)(b * opacity + rgb[off + 2] * inv);
                }
            }
        }
    }
}

/* =========================================================================
 * EGREGORE CARD FRAME -- write_png_card
 *
 * Full Egregore-style card composition:
 *   [EYEBROW]     {NAME} // {FORGE}                 (1x DIM)
 *   [TITLE]       ENTITY NAME                       (5x WHITE)
 *   [SUBTITLE]    CLASS: FORGE DISPLAY NAME          (3x GOLD)
 *   [VIEWPORT]    bordered render image              (2px GOLD border)
 *   [SEPARATOR]   gold line                          (50% opacity)
 *   [FOOTER]      3-column metadata grid             (2x labels/values)
 *   [WATERMARK]   ARMISTICE v1.0 // C                (1x DIM 20%)
 * ========================================================================= */

/* See font.h — bare by default; chrome opt-in via FORGE_CHROME=1.
 * Legacy FORGE_BARE=1 forces bare and wins over FORGE_CHROME. */
int forge_chrome_on(void) {
    const char *bare = getenv("FORGE_BARE");
    if (bare && bare[0] && bare[0] != '0') return 0;   /* legacy force-bare */
    const char *chrome = getenv("FORGE_CHROME");
    return (chrome && chrome[0] && chrome[0] != '0') ? 1 : 0;
}

int write_png_card(
    const char *output_path,
    unsigned char *render_rgb, int render_w, int render_h,
    const HudCardInfo *info)
{
    /* DEFAULT BARE — the card chrome (eyebrow / title / subtitle / viewport
     * frame / footer params / watermark) is opt-in. Without FORGE_CHROME the
     * raw render is written as-is. THE consolidation point: every forge (via
     * write_png_with_hud) AND direct callers like the egregore app's ARGAND
     * export inherit bare-by-default right here. */
    if (!forge_chrome_on())
        return write_png(output_path, render_w, render_h, render_rgb);

    char buf[256];

    /* -- Scale factor (base 1024px) -- */
    double scale = (double)render_w / 1024.0;
    if (scale < 0.5) scale = 0.5;

    int pad = (int)(80 * scale);
    if (pad < 16) pad = 16;

    /* -- Font scale tiers -- */
    int sc_title  = 5;   /* entity name -- big */
    int sc_sub    = 3;   /* subtitle / class line */
    int sc_label  = 2;   /* footer column headers */
    int sc_data   = 2;   /* footer data values */
    int sc_eye    = 1;   /* eyebrow + watermark */

    if (scale < 0.6) {
        sc_title = 3; sc_sub = 2; sc_label = 1; sc_data = 1;
    } else if (scale < 0.8) {
        sc_title = 4; sc_sub = 2; sc_label = 2; sc_data = 2;
    }

    /* -- Layout geometry (all relative to scale) -- */
    int eyebrow_y   = (int)(24 * scale);
    int title_y     = (int)(50 * scale);
    int title_gh    = FONT_GLYPH_H * sc_title;
    int subtitle_y  = title_y + title_gh + (int)(8 * scale);
    int subtitle_gh = FONT_GLYPH_H * sc_sub;

    /* Viewport: centered, 80% width */
    int vp_margin = (int)(100 * scale);
    if (vp_margin < 20) vp_margin = 20;
    int vp_x = vp_margin;
    int vp_y = subtitle_y + subtitle_gh + (int)(20 * scale);
    int vp_w = render_w + 2 * vp_margin;   /* card width */
    int vp_render_w = vp_w - 2 * vp_margin; /* = render_w */

    /* Scale render to fit viewport if needed */
    int vp_render_h = render_h;

    /* Viewport border adds 4px (2px each side) */
    int border_thick = (int)(2 * scale);
    if (border_thick < 1) border_thick = 1;
    int vp_outer_x = vp_x - border_thick;
    int vp_outer_y = vp_y - border_thick;
    int vp_outer_w = vp_render_w + 2 * border_thick;
    int vp_outer_h = vp_render_h + 2 * border_thick;

    /* Separator after viewport */
    int sep_y = vp_y + vp_render_h + (int)(20 * scale);

    /* Footer */
    int footer_y = sep_y + (int)(16 * scale);
    int row_h    = FONT_GLYPH_H * sc_data + (int)(6 * scale);
    int footer_h = (int)(4.5 * row_h);  /* label + 3 data rows + padding */

    /* Watermark */
    int wm_y = footer_y + (int)(footer_h) + (int)(4 * scale);

    /* -- Card dimensions -- */
    int card_w = vp_w;
    int card_h = wm_y + FONT_GLYPH_H * sc_eye + (int)(12 * scale);

    /* -- Allocate card buffer -- */
    size_t card_size = (size_t)card_w * card_h * 3;
    unsigned char *card = (unsigned char *)malloc(card_size);
    if (!card) return 0;

    /* -- Fill entire card with SERAPH -- */
    fill_rect(card, card_w, 0, 0, card_w, card_h,
              HUD_SERAPH_R, HUD_SERAPH_G, HUD_SERAPH_B);

    /* -- Font sizes in pixels (scale-dependent) -- */
    float fs_eye   = (float)(10 * scale);   /* eyebrow + watermark */
    float fs_title = (float)(50 * scale);   /* entity name - big */
    float fs_sub   = (float)(22 * scale);   /* subtitle / class */
    float fs_label = (float)(10 * scale);   /* footer column headers */
    float fs_data  = (float)(18 * scale);   /* footer data values */

    if (fs_eye < 8.0f) fs_eye = 8.0f;
    if (fs_title < 20.0f) fs_title = 20.0f;
    if (fs_sub < 12.0f) fs_sub = 12.0f;
    if (fs_data < 10.0f) fs_data = 10.0f;

    /* Recalculate layout with TTF metrics */
    title_gh = (int)fs_title;
    subtitle_y = title_y + title_gh + (int)(8 * scale);
    subtitle_gh = (int)fs_sub;
    vp_y = subtitle_y + subtitle_gh + (int)(20 * scale);

    /* Recalculate downstream positions */
    vp_outer_y = vp_y - border_thick;
    vp_outer_h = vp_render_h + 2 * border_thick;
    sep_y = vp_y + vp_render_h + (int)(20 * scale);
    footer_y = sep_y + (int)(16 * scale);
    row_h = (int)fs_data + (int)(6 * scale);
    footer_h = (int)(4.5 * row_h);
    wm_y = footer_y + (int)(footer_h) + (int)(4 * scale);
    card_h = wm_y + (int)fs_eye + (int)(12 * scale);

    /* Reallocate card with corrected height */
    free(card);
    card_size = (size_t)card_w * card_h * 3;
    card = (unsigned char *)malloc(card_size);
    if (!card) return 0;

    /* Refill with SERAPH */
    fill_rect(card, card_w, 0, 0, card_w, card_h,
              HUD_SERAPH_R, HUD_SERAPH_G, HUD_SERAPH_B);

    /* -- Eyebrow: "{NAME} // {FORGE}" tiny DIM -- */
    if (info->entity_name && info->forge_name) {
        snprintf(buf, sizeof(buf), "%s // %s", info->entity_name, info->forge_name);
        ttf_draw_mono(card, card_w, card_h,
                      pad, eyebrow_y, buf,
                      HUD_DIM_R, HUD_DIM_G, HUD_DIM_B,
                      0.60f, fs_eye);
    }

    /* -- Title: entity name, large WHITE (Arial Bold) -- */
    if (info->entity_name && info->entity_name[0]) {
        ttf_draw_title(card, card_w, card_h,
                       pad, title_y, info->entity_name,
                       HUD_WHITE_R, HUD_WHITE_G, HUD_WHITE_B,
                       0.95f, fs_title);
    }

    /* -- Subtitle: "CLASS: FORGE DISPLAY NAME" in GOLD (Consolas) -- */
    {
        const char *display = info->forge_display ? info->forge_display : info->forge_name;
        if (display && display[0]) {
            snprintf(buf, sizeof(buf), "CLASS: %s", display);
            ttf_draw_mono(card, card_w, card_h,
                          pad, subtitle_y, buf,
                          HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B,
                          0.85f, fs_sub);
        }
    }

    /* -- Viewport: paste render with border -- */
    {
        /* Fill viewport area with STYGIAN (in case render has alpha edges) */
        fill_rect(card, card_w, vp_outer_x, vp_outer_y,
                  vp_outer_x + vp_outer_w, vp_outer_y + vp_outer_h,
                  HUD_STYGIAN_R, HUD_STYGIAN_G, HUD_STYGIAN_B);

        /* Copy render pixels */
        int y;
        for (y = 0; y < vp_render_h; y++) {
            if (vp_y + y >= card_h) break;
            int dst_off = ((vp_y + y) * card_w + vp_x) * 3;
            int src_off = (y * render_w) * 3;
            int copy_w = (vp_render_w < render_w) ? vp_render_w : render_w;
            memcpy(card + dst_off, render_rgb + src_off, (size_t)copy_w * 3);
        }

        /* Gold border around viewport */
        draw_border_rect(card, card_w, card_h,
                         vp_outer_x, vp_outer_y,
                         vp_outer_x + vp_outer_w, vp_outer_y + vp_outer_h,
                         HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B,
                         0.70f, border_thick);
    }

    /* -- Separator line below viewport -- */
    if (sep_y < card_h) {
        draw_hline(card, card_w, sep_y,
                   HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B, 0.50f);
    }

    /* -- Footer: 3-column metadata grid -- */
    {
        int col1_x = pad;
        int col2_x = (int)(card_w * 0.38);
        int col3_x = (int)(card_w * 0.70);

        int label_gh = FONT_GLYPH_H * sc_label;
        int data_gh  = FONT_GLYPH_H * sc_data;
        int line_spacing = data_gh + (int)(5 * scale);

        int y0 = footer_y;

        /* -- Column 1: PHYSICS PARAMETERS -- */
        ttf_draw_mono(card, card_w, card_h,
                      col1_x, y0, "PHYSICS PARAMETERS",
                      HUD_DIM_R, HUD_DIM_G, HUD_DIM_B,
                      0.60f, fs_label);

        snprintf(buf, sizeof(buf), "a : %.4f", info->alpha);
        ttf_draw_mono(card, card_w, card_h,
                      col1_x, y0 + line_spacing, buf,
                      HUD_ASPHODEL_R, HUD_ASPHODEL_G, HUD_ASPHODEL_B,
                      0.85f, fs_data);

        snprintf(buf, sizeof(buf), "u : %.4f", info->mu);
        ttf_draw_mono(card, card_w, card_h,
                      col1_x, y0 + 2 * line_spacing, buf,
                      HUD_ASPHODEL_R, HUD_ASPHODEL_G, HUD_ASPHODEL_B,
                      0.85f, fs_data);

        snprintf(buf, sizeof(buf), "e : %.4f", info->eps);
        ttf_draw_mono(card, card_w, card_h,
                      col1_x, y0 + 3 * line_spacing, buf,
                      HUD_ASPHODEL_R, HUD_ASPHODEL_G, HUD_ASPHODEL_B,
                      0.85f, fs_data);

        /* -- Column 2: RENDER INFO -- */
        ttf_draw_mono(card, card_w, card_h,
                      col2_x, y0, "RENDER INFO",
                      HUD_DIM_R, HUD_DIM_G, HUD_DIM_B,
                      0.60f, fs_label);

        if (info->iterations > 0) {
            if (info->iterations >= 1000000)
                snprintf(buf, sizeof(buf), "ITER : %dM", info->iterations / 1000000);
            else if (info->iterations >= 1000)
                snprintf(buf, sizeof(buf), "ITER : %dK", info->iterations / 1000);
            else
                snprintf(buf, sizeof(buf), "ITER : %d", info->iterations);
            ttf_draw_mono(card, card_w, card_h,
                          col2_x, y0 + line_spacing, buf,
                          HUD_ASPHODEL_R, HUD_ASPHODEL_G, HUD_ASPHODEL_B,
                          0.85f, fs_data);
        }

        if (info->resolution > 0) {
            snprintf(buf, sizeof(buf), "RES  : %dx%d", info->resolution, info->resolution);
            ttf_draw_mono(card, card_w, card_h,
                          col2_x, y0 + 2 * line_spacing, buf,
                          HUD_ASPHODEL_R, HUD_ASPHODEL_G, HUD_ASPHODEL_B,
                          0.85f, fs_data);
        }

        if (info->render_time_sec > 0.001) {
            snprintf(buf, sizeof(buf), "TIME : %.2fs", info->render_time_sec);
            ttf_draw_mono(card, card_w, card_h,
                          col2_x, y0 + 3 * line_spacing, buf,
                          HUD_ASPHODEL_R, HUD_ASPHODEL_G, HUD_ASPHODEL_B,
                          0.85f, fs_data);
        }

        /* -- Column 3: FORGE SIGNATURE -- */
        ttf_draw_mono(card, card_w, card_h,
                      col3_x, y0, "FORGE SIGNATURE",
                      HUD_DIM_R, HUD_DIM_G, HUD_DIM_B,
                      0.60f, fs_label);

        ttf_draw_mono(card, card_w, card_h,
                      col3_x, y0 + line_spacing, "ENGINE : COSMOPOIESIS",
                      HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B,
                      0.70f, fs_data);

        if (info->forge_name && info->forge_name[0]) {
            snprintf(buf, sizeof(buf), "FORGE  : %s", info->forge_name);
            ttf_draw_mono(card, card_w, card_h,
                          col3_x, y0 + 2 * line_spacing, buf,
                          HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B,
                          0.70f, fs_data);
        }

        if (info->regime && info->regime[0]) {
            snprintf(buf, sizeof(buf), "CLASS  : %s", info->regime);
            ttf_draw_mono(card, card_w, card_h,
                          col3_x, y0 + 3 * line_spacing, buf,
                          HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B,
                          0.70f, fs_data);
        } else {
            ttf_draw_mono(card, card_w, card_h,
                          col3_x, y0 + 3 * line_spacing, "VER    : C v1.0",
                          HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B,
                          0.70f, fs_data);
        }
    }

    /* -- Watermark: bottom-right, very dim -- */
    ttf_draw_mono_right(card, card_w, card_h,
                        pad, wm_y, "ARMISTICE v1.0 // C",
                        HUD_DIM_R, HUD_DIM_G, HUD_DIM_B,
                        0.20f, fs_eye);

    /* -- Write PNG and free -- */
    int ok = write_png(output_path, card_w, card_h, card);
    free(card);
    return ok;
}

/* =========================================================================
 * LEGACY WRAPPER -- write_png_with_hud
 *
 * Builds a HudCardInfo from the old-style arguments and delegates
 * to write_png_card(). No forge code needs to change.
 * ========================================================================= */

int write_png_with_hud(
    const char *output_path,
    unsigned char *render_rgb, int render_w, int render_h,
    const char *entity_name,
    double alpha, double mu, double eps,
    const char *forge_name,
    const char *regime,
    double lambda1)
{
    /* Chrome gating now lives in write_png_card (bare by default; chrome
     * opt-in via FORGE_CHROME). This wrapper just builds the legacy
     * HudCardInfo and delegates — the gate fires inside the card writer. */
    HudCardInfo info;
    memset(&info, 0, sizeof(info));
    info.entity_name   = entity_name;
    info.alpha         = alpha;
    info.mu            = mu;
    info.eps           = eps;
    info.forge_name    = forge_name;
    info.forge_display = forge_name;  /* same as short name in legacy mode */
    info.iterations    = 0;
    info.resolution    = render_w;
    info.render_time_sec = 0.0;
    info.regime        = regime;
    info.lambda1       = lambda1;
    return write_png_card(output_path, render_rgb, render_w, render_h, &info);
}

/* =========================================================================
 * LEGACY HUD OVERLAY (backward compat)
 *
 * Stamps tiny corner text directly onto the render buffer.
 * Kept so existing forge code that hasn't migrated still compiles.
 * ========================================================================= */

void hud_overlay(
    unsigned char *rgb, int width, int height,
    const char *entity_name,
    double alpha, double mu, double eps,
    const char *forge_name,
    const char *regime,
    double lambda1)
{
    /* Chrome opt-in — skip the corner stamps unless chrome is enabled
     * (bare by default; FORGE_CHROME=1 to draw). Shared gate via forge_chrome_on. */
    if (!forge_chrome_on()) return;
    char buf[256];
    int pad = HUD_PAD;
    int y_top = pad;
    int y_bot_line1 = height - pad - FONT_GLYPH_H * 2 - 4;
    int y_bot_line2 = height - pad - FONT_GLYPH_H;

    /* -- Top-left: entity name (GOLD, 80%) -- */
    if (entity_name && entity_name[0]) {
        font_draw_string(rgb, width, height,
                         pad, y_top, entity_name,
                         HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B, 0.80f);
    }

    /* -- Top-right: forge name // C (DIM, 60%) -- */
    if (forge_name && forge_name[0]) {
        snprintf(buf, sizeof(buf), "%s // C", forge_name);
        font_draw_string_right(rgb, width, height,
                               pad, y_top, buf,
                               HUD_DIM_R, HUD_DIM_G, HUD_DIM_B, 0.60f);
    }

    /* -- Bottom-left line 1: coordinates (ARGENT, 70%) -- */
    snprintf(buf, sizeof(buf), "a=%.4g  m=%.4g  e=%.4g", alpha, mu, eps);
    font_draw_string(rgb, width, height,
                     pad, y_bot_line1, buf,
                     HUD_TEXT_R, HUD_TEXT_G, HUD_TEXT_B, 0.70f);

    /* -- Bottom-left line 2: Lyapunov (ARGENT, 70%) -- */
    if (!isnan(lambda1)) {
        snprintf(buf, sizeof(buf), "lam1=%.4f", lambda1);
        font_draw_string(rgb, width, height,
                         pad, y_bot_line2, buf,
                         HUD_TEXT_R, HUD_TEXT_G, HUD_TEXT_B, 0.70f);
    }

    /* -- Bottom-right line 1: regime (GOLD, 60%) -- */
    if (regime && regime[0]) {
        font_draw_string_right(rgb, width, height,
                               pad, y_bot_line1, regime,
                               HUD_GOLD_R, HUD_GOLD_G, HUD_GOLD_B, 0.60f);
    }

    /* -- Bottom-right line 2: watermark (DIM, 30%) -- */
    font_draw_string_right(rgb, width, height,
                           pad, y_bot_line2, "ARMISTICE v1.0",
                           HUD_DIM_R, HUD_DIM_G, HUD_DIM_B, 0.30f);
}
