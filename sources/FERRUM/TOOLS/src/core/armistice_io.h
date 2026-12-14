/*
 * ARMISTICE I/O -- Data input/output primitives
 * PNG loading, CSV read/write, JSON helpers, binary cube I/O.
 * Pure C. Uses stb_image for PNG reading.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_IO_H
#define ARMISTICE_IO_H

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * PNG / IMAGE I/O
 * ═══════════════════════════════════════════════════════════════════════ */

/* Load PNG/JPG/BMP to grayscale float array [0,1]. Caller frees with free().
 * Returns NULL on failure. Width/height written to *w, *h. */
float *image_load_gray(const char *path, int *w, int *h);

/* Load PNG/JPG/BMP to RGB float array [0,1], interleaved (r,g,b,r,g,b,...).
 * Total size = w * h * 3 floats. Caller frees. */
float *image_load_rgb(const char *path, int *w, int *h);

/* Write grayscale float array to PNG. Values [0,1] mapped to [0,255]. */
int image_save_gray_png(const char *path, const float *data, int w, int h);

/* ═══════════════════════════════════════════════════════════════════════
 * CSV I/O
 * ═══════════════════════════════════════════════════════════════════════ */

/* CSV writer: open, write header, write rows, close */
typedef struct {
    FILE *fp;
    int n_cols;
    char sep;
} CsvWriter;

CsvWriter csv_open(const char *path, const char *header);
void csv_write_row_doubles(CsvWriter *w, const double *vals, int n);
void csv_write_row_mixed(CsvWriter *w, const char *fmt, ...);
void csv_close(CsvWriter *w);

/* CSV reader: simple line-by-line with field splitting */
typedef struct {
    FILE *fp;
    char *line_buf;
    size_t buf_size;
    char **fields;
    int n_fields;
    char sep;
} CsvReader;

CsvReader csv_reader_open(const char *path);
int csv_reader_next(CsvReader *r);      /* returns 0 at EOF */
const char *csv_field(CsvReader *r, int col);
double csv_field_double(CsvReader *r, int col);
void csv_reader_close(CsvReader *r);

/* ═══════════════════════════════════════════════════════════════════════
 * BINARY CUBE I/O (for parameter space sweeps)
 * ═══════════════════════════════════════════════════════════════════════ */

/* 3D data cube: nx * ny * nz doubles.
 * Header: magic(4) + nx(4) + ny(4) + nz(4) + lo_x(8) + hi_x(8) +
 *         lo_y(8) + hi_y(8) + lo_z(8) + hi_z(8) = 64 bytes */

typedef struct {
    double *data;        /* nx * ny * nz doubles */
    int nx, ny, nz;
    double lo_x, hi_x;
    double lo_y, hi_y;
    double lo_z, hi_z;
} DataCube;

DataCube cube_alloc(int nx, int ny, int nz,
                    double lo_x, double hi_x,
                    double lo_y, double hi_y,
                    double lo_z, double hi_z);
void cube_free(DataCube *c);

/* Index into cube: c->data[iz * ny * nx + iy * nx + ix] */
static inline double cube_get(const DataCube *c, int ix, int iy, int iz) {
    return c->data[iz * c->ny * c->nx + iy * c->nx + ix];
}
static inline void cube_set(DataCube *c, int ix, int iy, int iz, double val) {
    c->data[iz * c->ny * c->nx + iy * c->nx + ix] = val;
}

int cube_save(const DataCube *c, const char *path);
DataCube cube_load(const char *path);

/* ═══════════════════════════════════════════════════════════════════════
 * UTILITY
 * ═══════════════════════════════════════════════════════════════════════ */

/* Ensure a directory exists (recursive mkdir) */
void ensure_dir(const char *path);

/* Timer (wall clock, milliseconds) */
double timer_ms(void);

#ifdef __cplusplus
}
#endif

#endif /* ARMISTICE_IO_H */
