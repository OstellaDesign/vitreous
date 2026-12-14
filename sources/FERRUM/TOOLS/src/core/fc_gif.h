/*
 * FC_GIF -- minimal GIF89a animated writer (LZW-compressed).
 *
 * Designed for ARMISTICE forges that want to emit a `.gif` instead of (or
 * alongside) a `.png`. Uses 8-bit indexed pixels + a caller-supplied
 * 256-entry palette. Frames are written one at a time; the file is closed
 * with the GIF trailer. Loops indefinitely.
 *
 * Usage:
 *   FcGif *g = fc_gif_open("out.gif", 512, 512, 256_RGB_triples, 4);
 *   for (frame in frames) fc_gif_write_frame(g, indexed_pixels_512x512);
 *   fc_gif_close(g);
 *
 * AUTHOR: Star Seeker
 */
#ifndef FC_GIF_H
#define FC_GIF_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FcGif FcGif;

/* Open a GIF file for writing. `palette_rgb` is exactly 256 * 3 bytes
 * (RGB triples). `delay_cs` is the per-frame delay in centiseconds
 * (e.g. 4 = 25 fps, 33 = ~30 fps). Returns NULL on failure. */
FcGif *fc_gif_open(const char *path, int width, int height,
                   const unsigned char *palette_rgb, int delay_cs);

/* Write one frame. `indexed` must point to width*height bytes, each in
 * [0..255] indexing into the palette set at open. */
int fc_gif_write_frame(FcGif *g, const unsigned char *indexed);

/* Finish writing and close. */
int fc_gif_close(FcGif *g);

/* ── Helper: nearest-color quantization ──────────────────────────────────
 * Map a width*height RGB buffer to indexed pixels using the supplied
 * 256-color palette (Euclidean distance in RGB space). Caller pre-allocates
 * indexed_out with width*height bytes. */
void fc_gif_quantize(const unsigned char *rgb, int width, int height,
                     const unsigned char *palette_rgb,
                     unsigned char *indexed_out);

#ifdef __cplusplus
}
#endif

#endif /* FC_GIF_H */
