/*
 * ARMISTICE BITMAP FONT -- Embedded 8x12 monospace renderer
 * Egregore-style card frame system for forge renders.
 * No external files, no freetype, no system fonts.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef ARMISTICE_FONT_H
#define ARMISTICE_FONT_H

/* ---------------------------------------------------------------------------
 * FONT METRICS
 * --------------------------------------------------------------------------- */

#define FONT_GLYPH_W   8
#define FONT_GLYPH_H   12
#define FONT_FIRST_CH   32   /* space */
#define FONT_LAST_CH    126  /* tilde */
#define FONT_NUM_GLYPHS (FONT_LAST_CH - FONT_FIRST_CH + 1)

/* ---------------------------------------------------------------------------
 * ARMISTICE HUD PALETTE
 * --------------------------------------------------------------------------- */

/* SERAPH -- dark background for card body */
#define HUD_SERAPH_R   17
#define HUD_SERAPH_G   12
#define HUD_SERAPH_B   17

/* STYGIAN -- void black for viewport background */
#define HUD_STYGIAN_R   5
#define HUD_STYGIAN_G   4
#define HUD_STYGIAN_B   4

/* GOLD -- entity names, separators, accents */
#define HUD_GOLD_R    230
#define HUD_GOLD_G    194
#define HUD_GOLD_B     90

/* DIM / CINIS -- secondary labels, watermark */
#define HUD_DIM_R     120
#define HUD_DIM_G     113
#define HUD_DIM_B     120

/* ASPHODEL -- data values in footer */
#define HUD_ASPHODEL_R 209
#define HUD_ASPHODEL_G 196
#define HUD_ASPHODEL_B 209

/* WHITE -- title text */
#define HUD_WHITE_R   255
#define HUD_WHITE_G   255
#define HUD_WHITE_B   255

/* ARGENT -- coordinate readout text (legacy) */
#define HUD_TEXT_R    216
#define HUD_TEXT_G    221
#define HUD_TEXT_B    230

#define HUD_PAD       24   /* px from edge */

/* ---------------------------------------------------------------------------
 * TEXT RENDERING -- base (1x scale)
 * --------------------------------------------------------------------------- */

/* Draw a single character at (x, y) with color + opacity [0.0-1.0] */
void font_draw_char(unsigned char *rgb, int img_w, int img_h,
                    int x, int y, char ch,
                    unsigned char r, unsigned char g, unsigned char b,
                    float opacity);

/* Draw a null-terminated string at (x, y) */
void font_draw_string(unsigned char *rgb, int img_w, int img_h,
                      int x, int y, const char *text,
                      unsigned char r, unsigned char g, unsigned char b,
                      float opacity);

/* Measure string width in pixels */
int font_string_width(const char *text);

/* Draw string right-aligned from right edge */
void font_draw_string_right(unsigned char *rgb, int img_w, int img_h,
                            int right_margin, int y, const char *text,
                            unsigned char r, unsigned char g, unsigned char b,
                            float opacity);

/* ---------------------------------------------------------------------------
 * TEXT RENDERING -- scaled (NxN nearest-neighbor upscale)
 * --------------------------------------------------------------------------- */

/* Draw a single character scaled NxN */
void font_draw_char_scaled(unsigned char *rgb, int img_w, int img_h,
                           int x, int y, char ch,
                           unsigned char r, unsigned char g, unsigned char b,
                           float opacity, int scale);

/* Draw a null-terminated string scaled NxN */
void font_draw_string_scaled(unsigned char *rgb, int img_w, int img_h,
                             int x, int y, const char *text,
                             unsigned char r, unsigned char g, unsigned char b,
                             float opacity, int scale);

/* Measure string width at given scale */
int font_string_width_scaled(const char *text, int scale);

/* Draw string right-aligned at given scale */
void font_draw_string_right_scaled(unsigned char *rgb, int img_w, int img_h,
                                   int right_margin, int y, const char *text,
                                   unsigned char r, unsigned char g, unsigned char b,
                                   float opacity, int scale);

/* ---------------------------------------------------------------------------
 * EGREGORE CARD -- Extended metadata struct
 *
 * Carries all metadata for the full card layout:
 * header (eyebrow + title + subtitle), bordered viewport, 3-column footer.
 * --------------------------------------------------------------------------- */

typedef struct {
    /* Required -- entity identity */
    const char *entity_name;
    double alpha, mu, eps;
    const char *forge_name;      /* short: "MIRROR"          */

    /* Extended -- card metadata */
    const char *forge_display;   /* full: "MIRROR FORGE"     */
    int iterations;              /* e.g. 500000. 0 to skip   */
    int resolution;              /* e.g. 2048. 0 to skip     */
    double render_time_sec;      /* wall time. 0.0 to skip   */
    const char *regime;          /* NULL to skip              */
    double lambda1;              /* NAN to skip               */
} HudCardInfo;

/* ---------------------------------------------------------------------------
 * EGREGORE CARD FRAME -- write_png_card
 *
 * Full Egregore-style card composition:
 *   [EYEBROW]     {NAME} // {FORGE}                     (1x DIM)
 *   [TITLE]       ENTITY NAME                           (5x WHITE)
 *   [SUBTITLE]    CLASS: FORGE DISPLAY NAME              (3x GOLD)
 *   [VIEWPORT]    bordered render image                  (2px GOLD border)
 *   [SEPARATOR]   gold line                              (50% opacity)
 *   [FOOTER]      3-column: Physics | Render | Forge     (2x labels/values)
 *   [WATERMARK]   ARMISTICE v1.0 // C                    (1x DIM 20%)
 * --------------------------------------------------------------------------- */

/* CHROME TOGGLE — the single source of truth for forge-output chrome.
 * Returns 1 if chrome is enabled, 0 (the DEFAULT) for bare. Chrome is
 * OPT-IN via FORGE_CHROME=1; legacy FORGE_BARE=1 forces bare (and wins).
 * Every forge routes output through write_png_card (directly or via
 * write_png_with_hud), so gating there makes BARE the fleet-wide default. */
int forge_chrome_on(void);

int write_png_card(
    const char *output_path,
    unsigned char *render_rgb, int render_w, int render_h,
    const HudCardInfo *info
);

/* ---------------------------------------------------------------------------
 * LEGACY CARD FRAME -- write_png_with_hud (backward compat)
 *
 * Thin wrapper around write_png_card(). Builds HudCardInfo from args.
 * Forges that haven't migrated to the full struct API still work.
 * --------------------------------------------------------------------------- */

int write_png_with_hud(
    const char *output_path,
    unsigned char *render_rgb, int render_w, int render_h,
    const char *entity_name,
    double alpha, double mu, double eps,
    const char *forge_name,
    const char *regime,       /* NULL to skip */
    double lambda1            /* NAN to skip */
);

/* ---------------------------------------------------------------------------
 * LEGACY HUD OVERLAY (backward compat -- thin wrapper)
 *
 * Stamps text directly onto the render buffer (old behavior).
 * Forges migrating to Egregore cards should use write_png_with_hud instead.
 * --------------------------------------------------------------------------- */

void hud_overlay(
    unsigned char *rgb, int width, int height,
    const char *entity_name,
    double alpha, double mu, double eps,
    const char *forge_name,
    const char *regime,
    double lambda1
);

#endif /* ARMISTICE_FONT_H */
