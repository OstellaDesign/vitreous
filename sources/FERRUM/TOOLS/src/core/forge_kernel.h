/*
 * FORGE KERNEL -- shared kernel-output types for in-process forge embedding.
 *
 * Each C forge has a `<name>_kernel(...)` function that produces a natural
 * output (segment list, density grid, point cloud, etc.) without touching
 * PNG I/O. The standalone forge .exes use the kernel + write_png; Egregore
 * embeds the kernel directly into its FORGE viewport pillar and renders
 * via OpenGL.
 *
 * AUTHOR: Star Seeker
 */

#ifndef FORGE_KERNEL_H
#define FORGE_KERNEL_H

#ifdef __cplusplus
extern "C" {
#endif

/* ── 2D segment kernel output ────────────────────────────────────────────
 * Forges that produce line segments in a [-1, 1] normalized box (crystal,
 * mesh, filament, etc.). Each segment carries its growth generation so
 * Egregore can lift to 3D by mapping gen → z. */
typedef struct {
    float x0, y0, x1, y1;
    float intensity;
    int   gen;
} ForgeSegment2D;

typedef struct {
    ForgeSegment2D *segments;     /* caller-allocated buffer */
    int             max_segments; /* capacity */
    int             count;         /* set by kernel — number of segments produced */
    int             max_gen_used; /* set by kernel — deepest generation reached */
} ForgeSegmentOutput;

/* ── 3D polyhedron kernel output ────────────────────────────────────────
 * Forges that produce a faceted polyhedron (crystal habit, etc.) — built
 * for the crystal forge rework: prismatic / bipyramidal solids with
 * arbitrary-length faces. Caller provides max-sized vertex + face
 * arrays; the kernel fills them and reports the actual counts.
 *
 * Face encoding: faces are packed contiguously as
 *   [v0, v1, v2, ..., v(n-1)]
 * The starts[] array holds the offset into faces[] for face i; the
 * lengths[] array holds the number of vertices in face i. So face i's
 * vertex indices are faces[starts[i] .. starts[i] + lengths[i]). */
typedef struct {
    float *vertices;      /* caller-allocated, layout: x0,y0,z0, x1,y1,z1, ... */
    int    max_vertices;
    int    num_vertices;

    int   *faces;         /* caller-allocated, flat vertex-index array */
    int    max_face_indices;
    int    num_face_indices;

    int   *face_starts;   /* caller-allocated, offset into faces[] per face */
    int   *face_lengths;  /* caller-allocated, vertex count per face */
    int    max_faces;
    int    num_faces;

    float *face_normals;  /* caller-allocated, x,y,z per face (unit-length) */
} ForgePolyhedronOutput;

/* ── Forge kernel signatures (declared per-forge as ports land) ──────────
 * Each forge .c that has been ported to dual-mode (standalone + embed)
 * declares its kernel here. Egregore / Hermes includes this header. */
void crystal_kernel(double alpha, double mu, double eps, ForgeSegmentOutput *out);
void crystal_polyhedron_kernel(double alpha, double mu, double eps,
                               ForgePolyhedronOutput *out);

#ifdef __cplusplus
}
#endif

#endif /* FORGE_KERNEL_H */
