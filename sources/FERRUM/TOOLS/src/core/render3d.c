/*
 * RENDER3D -- Software 3D Rendering Pipeline
 * Perspective projection, z-buffer, scanline triangle rasterization.
 * Replaces matplotlib's 3D surface plotting for Terra, Mesh, etc.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 *
 * Pure C99. No dependencies except math.h and stdlib.h.
 */

#include "render3d.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>

/* =========================================================================
 * INTERNAL HELPERS
 * ========================================================================= */

static inline double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int mini(int a, int b) { return a < b ? a : b; }
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline double mind(double a, double b) { return a < b ? a : b; }
static inline double maxd(double a, double b) { return a > b ? a : b; }

static inline Vec3 vec3_sub(Vec3 a, Vec3 b) {
    Vec3 r = { a.x - b.x, a.y - b.y, a.z - b.z };
    return r;
}

static inline Vec3 vec3_add(Vec3 a, Vec3 b) {
    Vec3 r = { a.x + b.x, a.y + b.y, a.z + b.z };
    return r;
}

static inline Vec3 vec3_scale(Vec3 v, double s) {
    Vec3 r = { v.x * s, v.y * s, v.z * s };
    return r;
}

static inline double vec3_dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline Vec3 vec3_cross(Vec3 a, Vec3 b) {
    Vec3 r = {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
    return r;
}

static inline double vec3_len(Vec3 v) {
    return sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

static inline Vec3 vec3_normalize(Vec3 v) {
    double l = vec3_len(v);
    if (l < 1e-12) {
        Vec3 z = {0, 0, 0};
        return z;
    }
    return vec3_scale(v, 1.0 / l);
}

/* Degrees to radians */
static inline double deg2rad(double d) {
    return d * (3.14159265358979323846 / 180.0);
}

/* Linear interpolation */
static inline double lerp(double a, double b, double t) {
    return a + (b - a) * t;
}

static inline unsigned char lerp_byte(unsigned char a, unsigned char b, double t) {
    return (unsigned char)(a + (b - a) * t + 0.5);
}

/* =========================================================================
 * MATRIX MATH
 * ========================================================================= */

static Mat4 mat4_identity(void) {
    Mat4 m;
    memset(&m, 0, sizeof(Mat4));
    m.m[0][0] = m.m[1][1] = m.m[2][2] = m.m[3][3] = 1.0;
    return m;
}

Mat4 mat4_lookat(Vec3 eye, Vec3 target, Vec3 up) {
    Vec3 f = vec3_normalize(vec3_sub(target, eye));  /* forward */
    Vec3 r = vec3_normalize(vec3_cross(f, up));       /* right */
    Vec3 u = vec3_cross(r, f);                        /* true up */

    Mat4 m = mat4_identity();
    m.m[0][0] = r.x;   m.m[0][1] = r.y;   m.m[0][2] = r.z;
    m.m[1][0] = u.x;   m.m[1][1] = u.y;   m.m[1][2] = u.z;
    m.m[2][0] = -f.x;  m.m[2][1] = -f.y;  m.m[2][2] = -f.z;

    m.m[0][3] = -vec3_dot(r, eye);
    m.m[1][3] = -vec3_dot(u, eye);
    m.m[2][3] =  vec3_dot(f, eye);

    return m;
}

Mat4 mat4_perspective(double fov_deg, double aspect, double near, double far) {
    Mat4 m;
    memset(&m, 0, sizeof(Mat4));

    double f = 1.0 / tan(deg2rad(fov_deg) * 0.5);
    double range_inv = 1.0 / (near - far);

    m.m[0][0] = f / aspect;
    m.m[1][1] = f;
    m.m[2][2] = (near + far) * range_inv;
    m.m[2][3] = 2.0 * near * far * range_inv;
    m.m[3][2] = -1.0;

    return m;
}

Mat4 mat4_mul(Mat4 a, Mat4 b) {
    Mat4 r;
    int i, j, k;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            double sum = 0.0;
            for (k = 0; k < 4; k++) {
                sum += a.m[i][k] * b.m[k][j];
            }
            r.m[i][j] = sum;
        }
    }
    return r;
}

/* Transform a point by a 4x4 matrix, performing perspective divide.
 * Returns the w component (negative = behind camera). */
static double mat4_transform_point(const Mat4 *mvp, Vec3 p, Vec3 *out) {
    double x = mvp->m[0][0]*p.x + mvp->m[0][1]*p.y + mvp->m[0][2]*p.z + mvp->m[0][3];
    double y = mvp->m[1][0]*p.x + mvp->m[1][1]*p.y + mvp->m[1][2]*p.z + mvp->m[1][3];
    double z = mvp->m[2][0]*p.x + mvp->m[2][1]*p.y + mvp->m[2][2]*p.z + mvp->m[2][3];
    double w = mvp->m[3][0]*p.x + mvp->m[3][1]*p.y + mvp->m[3][2]*p.z + mvp->m[3][3];

    out->x = x;
    out->y = y;
    out->z = z;
    return w;
}

int project_point(const Camera *cam, Vec3 world, Vec2 *screen, float *depth) {
    Mat4 view = mat4_lookat(cam->eye, cam->target, cam->up);
    double aspect = (double)cam->width / (double)cam->height;
    Mat4 proj = mat4_perspective(cam->fov, aspect, cam->near, cam->far);
    Mat4 mvp = mat4_mul(proj, view);

    Vec3 clip;
    double w = mat4_transform_point(&mvp, world, &clip);

    /* Behind camera */
    if (w < 1e-6) return 0;

    double inv_w = 1.0 / w;
    double ndc_x = clip.x * inv_w;
    double ndc_y = clip.y * inv_w;
    double ndc_z = clip.z * inv_w;

    /* NDC [-1,1] -> screen coords */
    screen->x = (ndc_x * 0.5 + 0.5) * cam->width;
    screen->y = (1.0 - (ndc_y * 0.5 + 0.5)) * cam->height;  /* Y flipped */
    *depth = (float)((ndc_z + 1.0) * 0.5);  /* [0,1] depth */

    return 1;
}

/* =========================================================================
 * CAMERA
 * ========================================================================= */

Camera camera_orbit(int width, int height, double elev, double azim, double distance) {
    Camera cam;
    double e = deg2rad(elev);
    double a = deg2rad(azim);

    /* Spherical to Cartesian (Y-up convention) */
    cam.eye.x = distance * cos(e) * cos(a);
    cam.eye.y = distance * sin(e);
    cam.eye.z = distance * cos(e) * sin(a);

    cam.target.x = 0.0;
    cam.target.y = 0.0;
    cam.target.z = 0.0;

    cam.up.x = 0.0;
    cam.up.y = 1.0;
    cam.up.z = 0.0;

    cam.fov = 45.0;
    cam.near = 0.1;
    cam.far = 100.0;
    cam.width = width;
    cam.height = height;

    return cam;
}

Camera camera_terra(int width, int height) {
    /* Standard Terra view: elev=45, azim=45, distance=3.5 */
    return camera_orbit(width, height, 45.0, 45.0, 3.5);
}

/* =========================================================================
 * FRAMEBUFFER
 * ========================================================================= */

Framebuffer *fb_create(int width, int height) {
    Framebuffer *fb = (Framebuffer *)malloc(sizeof(Framebuffer));
    if (!fb) return NULL;

    fb->width = width;
    fb->height = height;
    fb->color = (unsigned char *)malloc((size_t)width * height * 3);
    fb->depth = (float *)malloc((size_t)width * height * sizeof(float));

    if (!fb->color || !fb->depth) {
        free(fb->color);
        free(fb->depth);
        free(fb);
        return NULL;
    }

    /* Clear to ARMISTICE void #050404 */
    fb_clear(fb, 0x05, 0x04, 0x04);
    return fb;
}

void fb_clear(Framebuffer *fb, unsigned char r, unsigned char g, unsigned char b) {
    int i, n;
    if (!fb) return;

    n = fb->width * fb->height;

    /* Fill color buffer */
    for (i = 0; i < n; i++) {
        fb->color[i * 3 + 0] = r;
        fb->color[i * 3 + 1] = g;
        fb->color[i * 3 + 2] = b;
    }

    /* Fill depth buffer with far plane */
    for (i = 0; i < n; i++) {
        fb->depth[i] = FLT_MAX;
    }
}

void fb_free(Framebuffer *fb) {
    if (!fb) return;
    free(fb->color);
    free(fb->depth);
    free(fb);
}

/* =========================================================================
 * COLORMAPS
 * ========================================================================= */

/* 3-stop gradient: black -> mid -> white */
static void colormap_3stop(double val, double mr, double mg, double mb,
                           unsigned char *r, unsigned char *g, unsigned char *b) {
    val = clampd(val, 0.0, 1.0);

    if (val < 0.5) {
        /* black -> mid */
        double t = val * 2.0;
        *r = (unsigned char)(mr * 255.0 * t + 0.5);
        *g = (unsigned char)(mg * 255.0 * t + 0.5);
        *b = (unsigned char)(mb * 255.0 * t + 0.5);
    } else {
        /* mid -> white */
        double t = (val - 0.5) * 2.0;
        *r = (unsigned char)(lerp(mr * 255.0, 255.0, t) + 0.5);
        *g = (unsigned char)(lerp(mg * 255.0, 255.0, t) + 0.5);
        *b = (unsigned char)(lerp(mb * 255.0, 255.0, t) + 0.5);
    }
}

void colormap_terra(double val, double tint_r, double tint_g, double tint_b,
                    unsigned char *r, unsigned char *g, unsigned char *b) {
    colormap_3stop(val, tint_r, tint_g, tint_b, r, g, b);
}

void colormap_jet(double val, unsigned char *r, unsigned char *g, unsigned char *b) {
    val = clampd(val, 0.0, 1.0);

    /* 5-stop: blue(0) -> cyan(0.25) -> green(0.5) -> yellow(0.75) -> red(1.0) */
    if (val < 0.25) {
        double t = val / 0.25;
        *r = 0;
        *g = (unsigned char)(255.0 * t + 0.5);
        *b = 255;
    } else if (val < 0.5) {
        double t = (val - 0.25) / 0.25;
        *r = 0;
        *g = 255;
        *b = (unsigned char)(255.0 * (1.0 - t) + 0.5);
    } else if (val < 0.75) {
        double t = (val - 0.5) / 0.25;
        *r = (unsigned char)(255.0 * t + 0.5);
        *g = 255;
        *b = 0;
    } else {
        double t = (val - 0.75) / 0.25;
        *r = 255;
        *g = (unsigned char)(255.0 * (1.0 - t) + 0.5);
        *b = 0;
    }
}

void colormap_gray(double val, unsigned char *r, unsigned char *g, unsigned char *b) {
    val = clampd(val, 0.0, 1.0);
    unsigned char v = (unsigned char)(val * 255.0 + 0.5);
    *r = v;
    *g = v;
    *b = v;
}

void colormap_gold(double val, unsigned char *r, unsigned char *g, unsigned char *b) {
    /* black -> #E6C25A -> white */
    colormap_3stop(val, 0xE6 / 255.0, 0xC2 / 255.0, 0x5A / 255.0, r, g, b);
}

/* =========================================================================
 * INTERNAL: Cached MVP for batch rendering
 *
 * project_point() recomputes view+proj each call -- too slow for surfaces.
 * We cache the combined MVP once per render pass.
 * ========================================================================= */

typedef struct {
    Mat4 mvp;
    int width, height;
} ProjectionCtx;

static ProjectionCtx make_proj_ctx(const Camera *cam) {
    ProjectionCtx ctx;
    double aspect = (double)cam->width / (double)cam->height;
    Mat4 view = mat4_lookat(cam->eye, cam->target, cam->up);
    Mat4 proj = mat4_perspective(cam->fov, aspect, cam->near, cam->far);
    ctx.mvp = mat4_mul(proj, view);
    ctx.width = cam->width;
    ctx.height = cam->height;
    return ctx;
}

/* Fast projection using pre-computed MVP. Returns 0 if behind camera. */
static int project_fast(const ProjectionCtx *ctx, Vec3 world,
                        double *sx, double *sy, float *depth) {
    Vec3 clip;
    double w = mat4_transform_point(&ctx->mvp, world, &clip);

    if (w < 1e-6) return 0;

    double inv_w = 1.0 / w;
    double ndc_x = clip.x * inv_w;
    double ndc_y = clip.y * inv_w;
    double ndc_z = clip.z * inv_w;

    *sx = (ndc_x * 0.5 + 0.5) * ctx->width;
    *sy = (1.0 - (ndc_y * 0.5 + 0.5)) * ctx->height;
    *depth = (float)((ndc_z + 1.0) * 0.5);

    return 1;
}

/* =========================================================================
 * TRIANGLE RASTERIZER -- scanline with z-buffer
 *
 * Screen-space vertices with depth and per-vertex height for colormap.
 * ========================================================================= */

typedef struct {
    double sx, sy;     /* screen x, y */
    float depth;       /* interpolated z for z-buffer */
    double height;     /* normalized height for colormap lookup */
} ScreenVert;

/* Compute edge function for back-face culling (2D cross product) */
static double edge_cross_2d(const ScreenVert *a, const ScreenVert *b, const ScreenVert *c) {
    return (b->sx - a->sx) * (c->sy - a->sy) - (b->sy - a->sy) * (c->sx - a->sx);
}

/* Rasterize a single triangle with flat shading intensity */
static void rasterize_triangle(
    Framebuffer *fb,
    ScreenVert v0, ScreenVert v1, ScreenVert v2,
    double shade,    /* lighting intensity [0,1] */
    ColormapFn cmap
) {
    int w = fb->width;
    int h = fb->height;

    /* Back-face culling: skip clockwise triangles (negative area) */
    double area = edge_cross_2d(&v0, &v1, &v2);
    if (area >= -1e-6) return;  /* Degenerate or back-facing */

    double inv_area = 1.0 / area;

    /* Bounding box */
    int min_x = maxi(0, (int)floor(mind(mind(v0.sx, v1.sx), v2.sx)));
    int max_x = mini(w - 1, (int)ceil(maxd(maxd(v0.sx, v1.sx), v2.sx)));
    int min_y = maxi(0, (int)floor(mind(mind(v0.sy, v1.sy), v2.sy)));
    int max_y = mini(h - 1, (int)ceil(maxd(maxd(v0.sy, v1.sy), v2.sy)));

    /* Skip if bounding box is empty */
    if (min_x > max_x || min_y > max_y) return;

    int x, y;
    for (y = min_y; y <= max_y; y++) {
        for (x = min_x; x <= max_x; x++) {
            double px = x + 0.5;
            double py = y + 0.5;

            /* Barycentric coordinates */
            double w0 = ((v1.sx - v2.sx) * (py - v2.sy) - (v1.sy - v2.sy) * (px - v2.sx)) * inv_area;
            double w1 = ((v2.sx - v0.sx) * (py - v0.sy) - (v2.sy - v0.sy) * (px - v0.sx)) * inv_area;
            double w2 = 1.0 - w0 - w1;

            /* Inside triangle? */
            if (w0 < -1e-4 || w1 < -1e-4 || w2 < -1e-4) continue;

            /* Interpolate depth */
            float z = (float)(w0 * v0.depth + w1 * v1.depth + w2 * v2.depth);

            /* Z-buffer test */
            int idx = y * w + x;
            if (z >= fb->depth[idx]) continue;
            fb->depth[idx] = z;

            /* Interpolate height for colormap */
            double ht = w0 * v0.height + w1 * v1.height + w2 * v2.height;

            /* Get base color from colormap */
            unsigned char cr, cg, cb;
            cmap(clampd(ht, 0.0, 1.0), &cr, &cg, &cb);

            /* Apply lighting (shade * base color) */
            fb->color[idx * 3 + 0] = (unsigned char)(cr * shade + 0.5);
            fb->color[idx * 3 + 1] = (unsigned char)(cg * shade + 0.5);
            fb->color[idx * 3 + 2] = (unsigned char)(cb * shade + 0.5);
        }
    }
}

/* =========================================================================
 * SURFACE RENDERING
 * ========================================================================= */

void render_surface(
    Framebuffer *fb,
    const Camera *cam,
    const float *heightmap, int rows, int cols,
    double x_scale, double y_scale, double z_scale,
    ColormapFn colormap
) {
    if (!fb || !cam || !heightmap || rows < 2 || cols < 2) return;

    ProjectionCtx ctx = make_proj_ctx(cam);

    /* Find min/max height for normalization */
    int total = rows * cols;
    float h_min = heightmap[0], h_max = heightmap[0];
    int k;
    for (k = 1; k < total; k++) {
        if (heightmap[k] < h_min) h_min = heightmap[k];
        if (heightmap[k] > h_max) h_max = heightmap[k];
    }
    float h_range = h_max - h_min;
    if (h_range < 1e-10f) h_range = 1.0f;
    float inv_range = 1.0f / h_range;

    /* Center the grid around origin */
    double cx = (cols - 1) * x_scale * 0.5;
    double cy = (rows - 1) * y_scale * 0.5;

    /* Directional light from upper-left.
     * For unshaded mode (matplotlib shade=False), set ambient=1.0 to disable lighting.
     * Currently: unshaded (matching Terra forge default). */
    Vec3 light_dir = vec3_normalize((Vec3){-1.0, 1.0, 0.5});
    double ambient = 1.0;  /* 1.0 = no shading (color from colormap only) */

    /* Pre-project all vertices */
    int nv = rows * cols;
    double *scr_x = (double *)malloc(nv * sizeof(double));
    double *scr_y = (double *)malloc(nv * sizeof(double));
    float  *scr_z = (float  *)malloc(nv * sizeof(float));
    double *norm_h = (double *)malloc(nv * sizeof(double));
    char   *valid = (char   *)calloc(nv, 1);

    if (!scr_x || !scr_y || !scr_z || !norm_h || !valid) goto cleanup;

    int r, c;
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++) {
            int vi = r * cols + c;
            float hv = heightmap[vi];
            Vec3 world = {
                c * x_scale - cx,
                (hv - h_min) * z_scale * inv_range,  /* height mapped to [0, z_scale] */
                r * y_scale - cy
            };
            norm_h[vi] = (double)(hv - h_min) * inv_range;
            valid[vi] = (char)project_fast(&ctx, world, &scr_x[vi], &scr_y[vi], &scr_z[vi]);
        }
    }

    /* Rasterize quads as triangle pairs */
    for (r = 0; r < rows - 1; r++) {
        for (c = 0; c < cols - 1; c++) {
            int i00 = r * cols + c;
            int i10 = (r + 1) * cols + c;
            int i11 = (r + 1) * cols + (c + 1);
            int i01 = r * cols + (c + 1);

            /* Skip if any vertex is behind camera */
            if (!valid[i00] || !valid[i10] || !valid[i11] || !valid[i01]) continue;

            /* Compute face normal for lighting (from world-space triangle edges) */
            float h00 = heightmap[i00], h10 = heightmap[i10];
            float h11 = heightmap[i11], h01 = heightmap[i01];

            /* World positions for normal computation */
            Vec3 w00 = { c * x_scale - cx,       (h00 - h_min) * z_scale * inv_range, r * y_scale - cy };
            Vec3 w10 = { c * x_scale - cx,       (h10 - h_min) * z_scale * inv_range, (r+1) * y_scale - cy };
            Vec3 w11 = { (c+1) * x_scale - cx,   (h11 - h_min) * z_scale * inv_range, (r+1) * y_scale - cy };
            Vec3 w01 = { (c+1) * x_scale - cx,   (h01 - h_min) * z_scale * inv_range, r * y_scale - cy };

            /* Triangle 1: (00, 10, 11) */
            {
                Vec3 e1 = vec3_sub(w10, w00);
                Vec3 e2 = vec3_sub(w11, w00);
                Vec3 n = vec3_normalize(vec3_cross(e1, e2));
                double ndotl = vec3_dot(n, light_dir);
                double shade = clampd(ambient + (1.0 - ambient) * maxd(ndotl, 0.0), 0.0, 1.0);

                ScreenVert sv0 = { scr_x[i00], scr_y[i00], scr_z[i00], norm_h[i00] };
                ScreenVert sv1 = { scr_x[i10], scr_y[i10], scr_z[i10], norm_h[i10] };
                ScreenVert sv2 = { scr_x[i11], scr_y[i11], scr_z[i11], norm_h[i11] };

                rasterize_triangle(fb, sv0, sv1, sv2, shade, colormap);
            }

            /* Triangle 2: (00, 11, 01) */
            {
                Vec3 e1 = vec3_sub(w11, w00);
                Vec3 e2 = vec3_sub(w01, w00);
                Vec3 n = vec3_normalize(vec3_cross(e1, e2));
                double ndotl = vec3_dot(n, light_dir);
                double shade = clampd(ambient + (1.0 - ambient) * maxd(ndotl, 0.0), 0.0, 1.0);

                ScreenVert sv0 = { scr_x[i00], scr_y[i00], scr_z[i00], norm_h[i00] };
                ScreenVert sv1 = { scr_x[i11], scr_y[i11], scr_z[i11], norm_h[i11] };
                ScreenVert sv2 = { scr_x[i01], scr_y[i01], scr_z[i01], norm_h[i01] };

                rasterize_triangle(fb, sv0, sv1, sv2, shade, colormap);
            }
        }
    }

cleanup:
    free(scr_x);
    free(scr_y);
    free(scr_z);
    free(norm_h);
    free(valid);
}

/* =========================================================================
 * LINE RENDERING (DDA with depth test + alpha blend)
 * ========================================================================= */

void render_line_3d(
    Framebuffer *fb,
    const Camera *cam,
    Vec3 p0, Vec3 p1,
    unsigned char r, unsigned char g, unsigned char b,
    float opacity
) {
    if (!fb || !cam) return;

    ProjectionCtx ctx = make_proj_ctx(cam);

    double sx0, sy0, sx1, sy1;
    float z0, z1;

    if (!project_fast(&ctx, p0, &sx0, &sy0, &z0)) return;
    if (!project_fast(&ctx, p1, &sx1, &sy1, &z1)) return;

    /* DDA line rasterization */
    double dx = sx1 - sx0;
    double dy = sy1 - sy0;
    double dz = z1 - z0;

    int steps = (int)(maxd(fabs(dx), fabs(dy)) + 0.5);
    if (steps < 1) steps = 1;

    double x_inc = dx / steps;
    double y_inc = dy / steps;
    double z_inc = dz / steps;

    double cx = sx0;
    double cy = sy0;
    double cz = z0;

    int i;
    for (i = 0; i <= steps; i++) {
        int px = (int)(cx + 0.5);
        int py = (int)(cy + 0.5);

        if (px >= 0 && px < fb->width && py >= 0 && py < fb->height) {
            int idx = py * fb->width + px;
            float depth = (float)cz;

            if (depth < fb->depth[idx]) {
                fb->depth[idx] = depth;

                if (opacity >= 1.0f) {
                    fb->color[idx * 3 + 0] = r;
                    fb->color[idx * 3 + 1] = g;
                    fb->color[idx * 3 + 2] = b;
                } else {
                    /* Alpha blend: out = src * alpha + dst * (1 - alpha) */
                    double a = (double)opacity;
                    double inv_a = 1.0 - a;
                    fb->color[idx * 3 + 0] = (unsigned char)(r * a + fb->color[idx * 3 + 0] * inv_a + 0.5);
                    fb->color[idx * 3 + 1] = (unsigned char)(g * a + fb->color[idx * 3 + 1] * inv_a + 0.5);
                    fb->color[idx * 3 + 2] = (unsigned char)(b * a + fb->color[idx * 3 + 2] * inv_a + 0.5);
                }
            }
        }

        cx += x_inc;
        cy += y_inc;
        cz += z_inc;
    }
}
