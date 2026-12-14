/*
 * FORGE COMMON -- Shared infrastructure for all C forges.
 * Image output, color mapping, entity loading, artifact routing.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef FORGE_COMMON_H
#define FORGE_COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../engine.h"

/* =========================================================================
 * IMAGE OUTPUT
 * Uses stb_image_write.h for PNG output (included once in forge_common.c)
 * ========================================================================= */

/* Write an RGB image (3 bytes per pixel) to PNG */
int write_png(const char *filename, int width, int height, const unsigned char *rgb_data);

/* =========================================================================
 * COLOR UTILITIES
 * ========================================================================= */

/* HSV to RGB (all values 0.0-1.0) */
void hsv_to_rgb(double h, double s, double v, double *r, double *g, double *b);

/* Entity-derived color: golden angle hue from alpha, eps->sat, mu->val */
/* Used by: Mirror, Filament, Bloom, Fractal Escape, Sigil */
void entity_color(double alpha, double mu, double eps, double *r, double *g, double *b);

/* Canonical ARMISTICE color: hue = |alpha|*0.15, sat = 0.4 + |mu|*0.05, val = 1.0 */
/* Used by: Ores, Terra, Loom, Coils, Resonance, Roots, Elixir (the OG forges) */
void math_color(double alpha, double mu, double *r, double *g, double *b);

/* Log-normalize a density grid in place. Applies sqrt(log(d+1)/log(max+1)). */
void log_normalize(float *density, int width, int height);

/* Separable Gaussian blur, in-place on a float grid. Mode='constant'
 * with cval=0 (border samples treated as zero), kernel truncated at
 * 4σ. Used by Ananke-family forges + stellar granulation. */
void fc_gaussian_blur(float *grid, int width, int height, double sigma);

/* Apply entity color tint to a float intensity grid, output to RGB buffer */
void tint_to_rgb(
    const float *intensity, int width, int height,
    double r, double g, double b,
    unsigned char *out_rgb
);

/* ---------------------------------------------------------------------------
 * V2 NORMALIZE  (canonical Jupyter parity, added 2026-05-05)
 *
 * Match Egregore.ipynb cell 2 lines 89-96 EXACTLY:
 *     H_smooth = scipy.ndimage.gaussian_filter(H, sigma=0.7)
 *     H_log    = np.log1p(H_smooth)
 *     H_norm   = H_log / (max(H_log) + 1e-9)
 *     H_gamma  = H_norm ** 0.3
 *
 * Writes both `H_gamma` (used by the bloom layer) and `H_norm` (used for
 * the H_norm**3 core boost). Both arrays are width*height float values.
 * Caller allocates both output arrays.
 * --------------------------------------------------------------------------- */

void log_normalize_v2(const float *density, int width, int height,
                      double sigma, double gamma,
                      float *out_H_gamma, float *out_H_norm);

/* ---------------------------------------------------------------------------
 * JUPYTER PRI/SEC/VOID BLEND  (canonical Jupyter parity, added 2026-05-05)
 *
 * Two-layer blend matching Egregore.ipynb cell 2 lines 102-108:
 *     core_mask = H_norm ** 3
 *     bloom_c   = c_void * (1 - H_gamma) + c_sec * H_gamma
 *     out_c     = bloom_c * (1 - core_mask) + c_pri * core_mask
 *
 * Colors are floats in [0, 1]. Output is uint8 RGB. The H_norm**3 mask
 * means only the brightest ~1% of pixels render in PRI; everything else
 * uses the VOID-to-SEC bloom gradient. This produces the canonical
 * watercolor luminous effect of the ALCHEMICAL_VAULT renders.
 * --------------------------------------------------------------------------- */

void blend_jupyter(
    const float *H_gamma, const float *H_norm, int width, int height,
    double pri_r, double pri_g, double pri_b,
    double sec_r, double sec_g, double sec_b,
    double void_r, double void_g, double void_b,
    unsigned char *out_rgb
);

/* ---------------------------------------------------------------------------
 * V2 FULL PIPELINE  (one-call canonical Egregore render)
 *
 * Convenience: cosmo_streams_probe_lens -> cosmo_density_streams ->
 * log_normalize_v2 -> blend_jupyter. Caller provides all three palette
 * colors (PRI / SEC / VOID) and gets back an RGB buffer.
 *
 * Default-quality params match the Jupyter notebook canon:
 *   n_streams=200000  (CPU-feasible; Jupyter uses 1M on GPU)
 *   n_points=50  sigma=0.7  gamma=0.3
 * --------------------------------------------------------------------------- */

int render_egregore_canonical(
    double alpha, double mu, double eps, double v,
    int n_streams, int n_points,
    int width, int height,
    double sigma, double gamma,
    double pri_r, double pri_g, double pri_b,
    double sec_r, double sec_g, double sec_b,
    double void_r, double void_g, double void_b,
    unsigned int seed,
    unsigned char *out_rgb
);

/* =========================================================================
 * DENSITY RENDERING (shared by most forges)
 * ========================================================================= */

/* Full pipeline: cosmo_density -> log_normalize -> tint -> write_png */
int render_density_forge(
    const char *output_path,
    double alpha, double mu, double eps,
    int n_iter, int width, int height, double scale,
    int n_warmup
);

/* =========================================================================
 * ENTITY / CODEX
 * ========================================================================= */

typedef struct {
    char name[256];
    char tag[64];
    double alpha;
    double mu;
    double eps;
    double zoom;
} Entity;

typedef struct {
    Entity *entities;
    int count;
    int capacity;
} Codex;

/* Load a Translexicon-format .txt file into a Codex */
Codex *codex_load(const char *path);

/* Free a loaded codex */
void codex_free(Codex *codex);

/* Find entity by name — exact match first, then substring fallback */
/* Returns index or -1 if not found */
int codex_find(const Codex *codex, const char *search);

/* Find entity by exact name (case-insensitive, no substring) */
/* Returns index or -1 if not found */
int codex_find_exact(const Codex *codex, const char *name);

/* Sanitize a name for filesystem use (alphanumeric + underscore + Greek) */
void sanitize_name(const char *input, char *output, int max_len);

/* =========================================================================
 * ARTIFACT PATH ROUTING
 * ========================================================================= */

/* Build a CANON MATERIA artifact path for a single entity render.
 *
 * Layout:  {root}/CODEX/ARTIFACTS/CANON/MATERIA/FORGE/{forge_name}/{prefix}_{safe}.png
 *
 * If root is NULL/empty, resolve ARMISTICE_ROOT, executable ancestors, then
 * validated local fallback. Invalid explicit roots fail with an empty output.
 * If forge_prefix is NULL or empty, the file is named "{safe_name}.png" (no prefix).
 * The forge subdirectory is created if it does not already exist.
 *
 * NOTE: legacy callers that passed the pre-reorg path layout via this name
 * will get the new layout transparently. */
int fc_armistice_root(char *output, size_t capacity);

void artifact_path(
    const char *armistice_root,
    const char *forge_name,
    const char *entity_name,
    char *output, int max_len
);

/* Same as artifact_path() but takes an explicit forge_prefix for the filename
 * (e.g. "AURORA" -> AURORA_BACTERIA.png). Use this from forge mains/TUI so
 * outputs match the existing prefixed convention. */
void materia_path(
    const char *armistice_root,
    const char *forge_name,
    const char *forge_prefix,
    const char *entity_name,
    char *output, int max_len
);

/* =========================================================================
 * RASTER PRIMITIVES -- shared 2D drawing helpers used by multi-panel forges
 * ========================================================================= */

/* Single pixel write (no blend). Bounds-checked. */
void fc_put_px(unsigned char *rgb, int W, int H, int x, int y,
               unsigned char r, unsigned char g, unsigned char b);

/* Single pixel alpha-blend (alpha in [0, 1]). Bounds-checked. */
void fc_put_px_blend(unsigned char *rgb, int W, int H, int x, int y,
                     unsigned char r, unsigned char g, unsigned char b,
                     float alpha);

/* Bresenham line, 1px wide. */
void fc_draw_line(unsigned char *rgb, int W, int H,
                  int x0, int y0, int x1, int y1,
                  unsigned char r, unsigned char g, unsigned char b);

/* Filled axis-aligned rectangle. */
void fc_fill_rect(unsigned char *rgb, int W, int H,
                  int x0, int y0, int x1, int y1,
                  unsigned char r, unsigned char g, unsigned char b);

/* Hollow rectangle (1px stroke). */
void fc_stroke_rect(unsigned char *rgb, int W, int H,
                    int x0, int y0, int x1, int y1,
                    unsigned char r, unsigned char g, unsigned char b);

/* Filled circular dot, radius `rad` px. */
void fc_draw_dot(unsigned char *rgb, int W, int H, int cx, int cy, int rad,
                 unsigned char r, unsigned char g, unsigned char b);

/* Draw a V-shaped arrowhead at (tip_x, tip_y), pointing along (dir_x, dir_y).
 * `length` is the barb length in pixels. The direction vector does not need
 * to be normalized (it will be normalized internally). Two 1px-wide lines
 * angled ±25 degrees from the reverse direction form the head. */
void fc_draw_arrow(unsigned char *rgb, int W, int H,
                   int tip_x, int tip_y,
                   double dir_x, double dir_y,
                   int length,
                   unsigned char r, unsigned char g, unsigned char b);

/* =========================================================================
 * PANEL CHROME -- multi-panel matplotlib-style layout primitives
 *
 * A Panel is a viewport rectangle inside the main canvas with a title bar
 * and an inner plot area surrounded by tick label margins. Use this from
 * any forge that wants per-panel labels + axes (FLOW, AURA, WAVEFORM, etc).
 * ========================================================================= */

typedef struct {
    int x, y, w, h;            /* outer panel rect */
    int plot_x, plot_y;        /* inner plot area top-left */
    int plot_w, plot_h;        /* inner plot area dimensions */
} Panel;

/* Initialize panel with default margins:
 *   top 50px (title), bottom 60px (x-axis), left 80px (y-axis), right 30px. */
void fc_panel_init(Panel *p, int x, int y, int w, int h);

/* Draw panel border + plot-area border + scale-2 GOLD title at top. */
void fc_panel_chrome(unsigned char *rgb, int W, int H, const Panel *p,
                     const char *title);

/* Draw N x-axis tick marks + scale-1 numeric labels.
 * x_min/x_max are data-space bounds. n_ticks should be 2..10. */
void fc_panel_xticks(unsigned char *rgb, int W, int H, const Panel *p,
                     double x_min, double x_max, int n_ticks);

/* Draw N y-axis tick marks + scale-1 numeric labels (high y at top).
 * Pass y_min > y_max to flip the axis (e.g. for sorted-list-by-rank). */
void fc_panel_yticks(unsigned char *rgb, int W, int H, const Panel *p,
                     double y_min, double y_max, int n_ticks);

/* Convenience: convert data-space (dx, dy) to pixel (px, py) inside the
 * panel's plot area. Y is flipped (high data y -> low pixel y). */
void fc_panel_data_to_px(const Panel *p,
                         double dx, double dy,
                         double x_min, double x_max,
                         double y_min, double y_max,
                         int *out_px, int *out_py);

/* =========================================================================
 * ATLAS COMPILATION -- PERIODIC_TABLE_EGREGORE aesthetic
 *
 * Assembles a directory of forge renders into a single gold-titled atlas
 * PNG with per-cell corner-chip labels drawn at native resolution (crisp
 * text even on 3840x3840 atlases).
 *
 * Layout:
 *   ┌──────────────────────────────────────┐
 *   │ {TITLE}                              │  scale-4 gold
 *   │ {N} ENTITIES // {CORPUS} // v1.0     │  scale-2 dim
 *   │ ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━   │  gold rule
 *   │ ┌──┐ ┌──┐ ┌──┐ ┌──┐ ...              │  auto-fit grid
 *   │ │⌠N│ │⌠N│ │⌠N│ │⌠N│                  │  corner chips
 *   │ └──┘ └──┘ └──┘ └──┘                   │
 *   │ ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━   │
 *   │ {footer stats}                        │  scale-2 gold
 *   └──────────────────────────────────────┘
 * ========================================================================= */

typedef struct {
    int canvas_w;        /* 0 = auto from entity count */
    int canvas_h;        /* 0 = auto */
    int cols;            /* 0 = auto (near-square) */
    int outer_margin;    /* default 60                                 */
    int gutter;          /* default 8 (between cells)                  */
    int cell_border_px;  /* default 2 (0 = no border)                  */
    int label_chip;      /* 1 = corner chip (default), 0 = no labels   */
    int title_reserve;   /* default 130 px reserved at top             */
    int footer_reserve;  /* default 70 px reserved at bottom           */
    const char *corpus;  /* "CANON" / "APOCRYPHA" / "AUREUM"           */
    Codex *codex;        /* for color-coded borders; NULL = uniform    */
} AtlasConfig;

/* Compile an atlas from every "{prefix}_*.png" file in source_dir.
 *
 * Files are loaded via stb_image, box-filter downsampled to fit the cell,
 * then composited into the canvas. Each cell gets a corner label chip
 * (entity name) rendered at native resolution. Returns 1 on success.
 *
 * If cfg is NULL, sane defaults are used. */
int fc_atlas_compile(
    const char *source_dir,
    const char *forge_prefix,
    const char *title,
    const char *output_path,
    const AtlasConfig *cfg
);

/* Convenience wrapper for forge batch mains:
 *
 *   fc_forge_atlas(codex, "FLOW", "FLOW FORGE ATLAS");
 *
 * Auto-resolves source_dir (CANON/MATERIA/FORGE/{prefix}) and output path
 * (_ATLAS_{prefix}.png) and calls fc_atlas_compile with default config. */
int fc_forge_atlas(Codex *codex, const char *forge_prefix, const char *title);

/* =========================================================================
 * ANSI CONSOLE
 * ========================================================================= */

#define ANSI_GOLD  "\033[38;2;230;194;90m"
#define ANSI_GREEN "\033[38;2;90;230;126m"
#define ANSI_DIM   "\033[38;2;120;113;120m"
#define ANSI_RESET "\033[0m"

/* Historical builds retain the canonical default. Source candidates can
 * disable it and provide an explicit ARMISTICE_GRIMOIRE input at runtime. */
#ifndef ARMISTICE_CANONICAL_PATH_FALLBACK
#define ARMISTICE_CANONICAL_PATH_FALLBACK 1
#endif
#if ARMISTICE_CANONICAL_PATH_FALLBACK
#define DEFAULT_GRIMOIRE "C:/ARMISTICE/CODEX/Translexicon.txt"
#else
#define DEFAULT_GRIMOIRE ""
#endif
const char *fc_default_grimoire(void);

/* =========================================================================
 * INTERACTIVE TUI -- Shared command-line menu for standalone forges
 *
 * Render function signature: int render_fn(name, alpha, mu, eps, output_path)
 * Render-zoom signature:     int render_fn(name, alpha, mu, eps, zoom, output_path)
 * ========================================================================= */

typedef int (*ForgeTuiRenderFn)(const char *name, double alpha, double mu, double eps,
                                const char *output_path);
typedef int (*ForgeTuiRenderZoomFn)(const char *name, double alpha, double mu, double eps,
                                   double zoom, const char *output_path);

/* Run interactive TUI loop. Call from main() when argc < 2. */
void forge_tui(
    const char *forge_name,       /* e.g. "MIRROR FORGE" */
    const char *forge_prefix,     /* e.g. "MIRROR" (for filename) */
    ForgeTuiRenderFn render_fn,   /* render function (no zoom) */
    ForgeTuiRenderZoomFn render_zoom_fn,  /* NULL if not needed */
    int needs_zoom                /* 1 if using render_zoom_fn */
);

#endif /* FORGE_COMMON_H */
