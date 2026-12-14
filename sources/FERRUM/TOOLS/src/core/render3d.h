/*
 * RENDER3D -- Software 3D Rendering Pipeline
 * Perspective projection, z-buffer, surface shading.
 * Replaces matplotlib's 3D surface plotting for Terra, Mesh, etc.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef RENDER3D_H
#define RENDER3D_H

/* =========================================================================
 * VECTOR / MATRIX TYPES
 * ========================================================================= */

typedef struct { double x, y, z; } Vec3;
typedef struct { double x, y; } Vec2;
typedef struct { double m[4][4]; } Mat4;

/* =========================================================================
 * CAMERA
 * ========================================================================= */

typedef struct {
    Vec3 eye;           /* Camera position */
    Vec3 target;        /* Look-at point */
    Vec3 up;            /* Up vector */
    double fov;         /* Field of view in degrees */
    double near, far;   /* Clip planes */
    int width, height;  /* Viewport size */
} Camera;

/* Create a camera with standard Terra-forge view (elev=45, azim=45) */
Camera camera_terra(int width, int height);

/* Create a camera with arbitrary elevation/azimuth (degrees) */
Camera camera_orbit(int width, int height, double elev, double azim, double distance);

/* =========================================================================
 * FRAMEBUFFER (color + depth)
 * ========================================================================= */

typedef struct {
    unsigned char *color;   /* RGB, width * height * 3 */
    float *depth;           /* Z-buffer, width * height */
    int width, height;
} Framebuffer;

Framebuffer *fb_create(int width, int height);
void fb_clear(Framebuffer *fb, unsigned char r, unsigned char g, unsigned char b);
void fb_free(Framebuffer *fb);

/* =========================================================================
 * SURFACE RENDERING
 *
 * Renders a heightmap (2D grid of float values) as a 3D surface.
 * This is the C equivalent of matplotlib's ax.plot_surface().
 *
 * heightmap: 2D float array (rows * cols)
 * colormap:  maps height values to RGB (see colormap functions below)
 * ========================================================================= */

/* Colormap callback: maps a normalized value [0,1] to RGB [0,255] */
typedef void (*ColormapFn)(double val, unsigned char *r, unsigned char *g, unsigned char *b);

/* Render a heightmap surface into the framebuffer */
void render_surface(
    Framebuffer *fb,
    const Camera *cam,
    const float *heightmap, int rows, int cols,
    double x_scale, double y_scale, double z_scale,
    ColormapFn colormap
);

/* =========================================================================
 * LINE RENDERING (3D -> 2D projected)
 *
 * For line-based forges (Loom, Waveform, Phase plots)
 * ========================================================================= */

/* Draw a 3D line projected through the camera */
void render_line_3d(
    Framebuffer *fb,
    const Camera *cam,
    Vec3 p0, Vec3 p1,
    unsigned char r, unsigned char g, unsigned char b,
    float opacity
);

/* =========================================================================
 * COLORMAPS
 * ========================================================================= */

/* Terra: black -> tint -> white (3-stop gradient) */
void colormap_terra(double val, double tint_r, double tint_g, double tint_b,
                    unsigned char *r, unsigned char *g, unsigned char *b);

/* Jet-like: blue -> cyan -> green -> yellow -> red */
void colormap_jet(double val, unsigned char *r, unsigned char *g, unsigned char *b);

/* Grayscale */
void colormap_gray(double val, unsigned char *r, unsigned char *g, unsigned char *b);

/* Gold-on-void: black -> gold -> white */
void colormap_gold(double val, unsigned char *r, unsigned char *g, unsigned char *b);

/* =========================================================================
 * PROJECTION UTILITIES
 * ========================================================================= */

/* Build view matrix (look-at) */
Mat4 mat4_lookat(Vec3 eye, Vec3 target, Vec3 up);

/* Build perspective projection matrix */
Mat4 mat4_perspective(double fov_deg, double aspect, double near, double far);

/* Multiply two 4x4 matrices */
Mat4 mat4_mul(Mat4 a, Mat4 b);

/* Project a 3D point to 2D screen coordinates. Returns 0 if behind camera. */
int project_point(const Camera *cam, Vec3 world, Vec2 *screen, float *depth);

#endif /* RENDER3D_H */
