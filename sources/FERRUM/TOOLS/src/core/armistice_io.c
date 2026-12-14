/*
 * ARMISTICE I/O -- Implementation
 * Uses stb_image for reading (already in vendor/).
 *
 * AUTHOR: Star Seeker
 */

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "armistice_io.h"
#include "atomic_file.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/time.h>
#include <unistd.h>
#endif

/* stb_image for reading */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#include <stb_image.h>

/* Note: stb_image_write is already compiled in forge_common.c.
 * We use it here via extern declaration. */
extern unsigned char *stbi_write_png_to_mem(const unsigned char *, int, int,
                                            int, int, int *);

/* =========================================================================
 * INTERNAL: checked arithmetic and durable-replacement helpers
 * ========================================================================= */

static int size_multiply(size_t left, size_t right, size_t *result) {
    if (!result || (right != 0 && left > SIZE_MAX / right)) return 0;
    *result = left * right;
    return 1;
}

static int io_file_size(FILE *fp, uint64_t *size) {
    if (!fp || !size) return 0;
#ifdef _WIN32
    {
        struct _stat64 st;
        int fd = _fileno(fp);
        if (fd < 0 || _fstat64(fd, &st) != 0 || st.st_size < 0
            || (st.st_mode & _S_IFREG) == 0) return 0;
        *size = (uint64_t)st.st_size;
    }
#else
    {
        struct stat st;
        int fd = fileno(fp);
        if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < 0
            || !S_ISREG(st.st_mode)) return 0;
        *size = (uint64_t)st.st_size;
    }
#endif
    return 1;
}

/* ═══════════════════════════════════════════════════════════════════════
 * PNG / IMAGE I/O
 * ═══════════════════════════════════════════════════════════════════════ */

float *image_load_gray(const char *path, int *w, int *h) {
    size_t pixels;
    int channels;
    if (!path || !*path || !w || !h) return NULL;
    *w = 0;
    *h = 0;
    unsigned char *raw = stbi_load(path, w, h, &channels, 1);  /* force 1 channel */
    if (!raw) return NULL;

    if (*w <= 0 || *h <= 0
        || !size_multiply((size_t)*w, (size_t)*h, &pixels)
        || pixels > SIZE_MAX / sizeof(float)) {
        stbi_image_free(raw);
        *w = 0;
        *h = 0;
        return NULL;
    }
    float *out = (float *)malloc(pixels * sizeof(float));
    if (!out) {
        stbi_image_free(raw);
        *w = 0;
        *h = 0;
        return NULL;
    }

    for (size_t i = 0; i < pixels; i++)
        out[i] = raw[i] / 255.0f;

    stbi_image_free(raw);
    return out;
}

float *image_load_rgb(const char *path, int *w, int *h) {
    size_t pixels;
    size_t samples;
    int channels;
    if (!path || !*path || !w || !h) return NULL;
    *w = 0;
    *h = 0;
    unsigned char *raw = stbi_load(path, w, h, &channels, 3);  /* force 3 channels */
    if (!raw) return NULL;

    if (*w <= 0 || *h <= 0
        || !size_multiply((size_t)*w, (size_t)*h, &pixels)
        || !size_multiply(pixels, 3u, &samples)
        || samples > SIZE_MAX / sizeof(float)) {
        stbi_image_free(raw);
        *w = 0;
        *h = 0;
        return NULL;
    }
    float *out = (float *)malloc(samples * sizeof(float));
    if (!out) {
        stbi_image_free(raw);
        *w = 0;
        *h = 0;
        return NULL;
    }

    for (size_t i = 0; i < samples; i++)
        out[i] = raw[i] / 255.0f;

    stbi_image_free(raw);
    return out;
}

int image_save_gray_png(const char *path, const float *data, int w, int h) {
    size_t pixels;
    unsigned char *encoded = NULL;
    char *temporary = NULL;
    FILE *fp = NULL;
    int encoded_size = 0;
    int result = 0;
    /* Match the RGB writer's filter-sum and 512 MiB encoder limits. */
    if (!path || !*path || !data || w <= 0 || h <= 0
        || w > INT_MAX / 128 || h > (512 * 1024 * 1024) / (w + 1)
        || !size_multiply((size_t)w, (size_t)h, &pixels)) return 0;
    unsigned char *bytes = (unsigned char *)malloc(pixels);
    if (!bytes) return 0;
    for (size_t i = 0; i < pixels; i++) {
        float v = data[i];
        if (!isfinite(v) || v < 0) v = 0;
        if (v > 1) v = 1;
        bytes[i] = (unsigned char)(v * 255.0f);
    }
    /* Same one-component encoder/stride and float conversion as before. */
    encoded = stbi_write_png_to_mem(bytes, w, w, h, 1, &encoded_size);
    free(bytes);
    if (!encoded || encoded_size <= 0) goto cleanup;
    if (!io_open_unique_temp(path, &temporary, &fp)) goto cleanup;
    if (!io_write_exact(fp, encoded, (size_t)encoded_size)) goto cleanup;
    if (!io_commit_atomic_file(&fp, temporary, path)) goto cleanup;
    result = 1;

cleanup:
    if (fp) fclose(fp);
    if (!result) io_remove_temp(temporary);
    free(temporary);
    free(encoded);  /* forge_common's stb encoder uses its default malloc/free */
    return result;
}

/* ═══════════════════════════════════════════════════════════════════════
 * CSV I/O
 * ═══════════════════════════════════════════════════════════════════════ */

CsvWriter csv_open(const char *path, const char *header) {
    CsvWriter w = {0};
    if (!path || !*path) return w;
    w.fp = fopen(path, "w");
    w.sep = ',';
    if (w.fp && header) {
        if (fprintf(w.fp, "%s\n", header) < 0) {
            fclose(w.fp);
            w.fp = NULL;
            return w;
        }
        /* Count columns from header */
        w.n_cols = 1;
        for (const char *p = header; *p; p++)
            if (*p == w.sep) w.n_cols++;
    }
    return w;
}

void csv_write_row_doubles(CsvWriter *w, const double *vals, int n) {
    if (!w || !w->fp || !vals || n < 0) return;
    for (int i = 0; i < n; i++) {
        if (i > 0) fputc(w->sep, w->fp);
        fprintf(w->fp, "%.6f", vals[i]);
    }
    fputc('\n', w->fp);
}

void csv_write_row_mixed(CsvWriter *w, const char *fmt, ...) {
    if (!w || !w->fp || !fmt) return;
    va_list args;
    va_start(args, fmt);
    vfprintf(w->fp, fmt, args);
    va_end(args);
    fputc('\n', w->fp);
}

void csv_close(CsvWriter *w) {
    if (w && w->fp) { fclose(w->fp); w->fp = NULL; }
}

/* CSV Reader */
#define CSV_READER_MAX_FIELDS 256

CsvReader csv_reader_open(const char *path) {
    CsvReader r = {0};
    if (!path || !*path) return r;
    r.fp = fopen(path, "r");
    r.sep = ',';
    r.buf_size = 4096;
    r.line_buf = (char *)malloc(r.buf_size);
    r.fields = (char **)malloc(CSV_READER_MAX_FIELDS * sizeof(char *));
    if (!r.fp || !r.line_buf || !r.fields) {
        csv_reader_close(&r);
    }
    return r;
}

int csv_reader_next(CsvReader *r) {
    char *newline;
    char *p;
    if (!r || !r->fp || !r->line_buf || !r->fields
        || r->buf_size < 2u || r->buf_size > (size_t)INT_MAX
        || !fgets(r->line_buf, (int)r->buf_size, r->fp))
        return 0;

    /* Reject rather than split an overlong logical record across calls. */
    newline = strchr(r->line_buf, '\n');
    if (!newline && !feof(r->fp)) {
        int ch;
        while ((ch = fgetc(r->fp)) != '\n' && ch != EOF) { }
        r->n_fields = 0;
        return 0;
    }
    if (newline) *newline = '\0';
    newline = strchr(r->line_buf, '\r');
    if (newline) *newline = '\0';

    /* Split by separator */
    r->n_fields = 0;
    p = r->line_buf;
    r->fields[r->n_fields++] = p;
    while (*p) {
        if (*p == r->sep) {
            if (r->n_fields >= CSV_READER_MAX_FIELDS) {
                r->n_fields = 0;
                return 0;
            }
            *p = '\0';
            r->fields[r->n_fields++] = p + 1;
        }
        p++;
    }
    return 1;
}

const char *csv_field(CsvReader *r, int col) {
    if (!r || !r->fields || col < 0 || col >= r->n_fields) return "";
    return r->fields[col];
}

double csv_field_double(CsvReader *r, int col) {
    const char *s = csv_field(r, col);
    return atof(s);
}

void csv_reader_close(CsvReader *r) {
    if (!r) return;
    if (r->fp) fclose(r->fp);
    free(r->line_buf);
    free(r->fields);
    memset(r, 0, sizeof(*r));
}

/* ═══════════════════════════════════════════════════════════════════════
 * BINARY CUBE I/O
 * ═══════════════════════════════════════════════════════════════════════ */

#define CUBE_MAGIC UINT32_C(0x43554245)  /* legacy numeric signature */
#define CUBE_HEADER_SIZE 64u
#define CUBE_MAX_DATA_BYTES ((size_t)1024u * 1024u * 1024u)

static void put_u32_le(unsigned char *dst, uint32_t value) {
    dst[0] = (unsigned char)(value & 0xffu);
    dst[1] = (unsigned char)((value >> 8) & 0xffu);
    dst[2] = (unsigned char)((value >> 16) & 0xffu);
    dst[3] = (unsigned char)((value >> 24) & 0xffu);
}

static uint32_t get_u32_le(const unsigned char *src) {
    return (uint32_t)src[0]
         | ((uint32_t)src[1] << 8)
         | ((uint32_t)src[2] << 16)
         | ((uint32_t)src[3] << 24);
}

static void put_u64_le(unsigned char *dst, uint64_t value) {
    for (unsigned int i = 0; i < 8u; ++i) {
        dst[i] = (unsigned char)((value >> (i * 8u)) & UINT64_C(0xff));
    }
}

static uint64_t get_u64_le(const unsigned char *src) {
    uint64_t value = 0;
    for (unsigned int i = 0; i < 8u; ++i) {
        value |= (uint64_t)src[i] << (i * 8u);
    }
    return value;
}

static void put_f64_le(unsigned char *dst, double value) {
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    put_u64_le(dst, bits);
}

static double get_f64_le(const unsigned char *src) {
    uint64_t bits = get_u64_le(src);
    double value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static int host_is_little_endian(void) {
    const uint16_t marker = UINT16_C(1);
    return *(const unsigned char *)&marker == 1u;
}

static int cube_shape_is_valid(int nx, int ny, int nz,
                               size_t *cells, size_t *bytes) {
    size_t xy;
    size_t count;
    size_t data_bytes;
    if (!cells || !bytes || nx <= 0 || ny <= 0 || nz <= 0) return 0;
    if (!size_multiply((size_t)nx, (size_t)ny, &xy)
        || !size_multiply(xy, (size_t)nz, &count)
        || !size_multiply(count, sizeof(double), &data_bytes)
        || data_bytes > CUBE_MAX_DATA_BYTES) return 0;
    *cells = count;
    *bytes = data_bytes;
    return 1;
}

static int cube_bounds_are_valid(double lo_x, double hi_x,
                                 double lo_y, double hi_y,
                                 double lo_z, double hi_z) {
    return isfinite(lo_x) && isfinite(hi_x) && lo_x <= hi_x
        && isfinite(lo_y) && isfinite(hi_y) && lo_y <= hi_y
        && isfinite(lo_z) && isfinite(hi_z) && lo_z <= hi_z;
}

static int write_double_array_le(FILE *fp, const double *data, size_t count) {
    if (host_is_little_endian()) {
        return io_write_exact(fp, data, count * sizeof(double));
    }
    while (count > 0) {
        unsigned char buffer[8192];
        size_t chunk = count > 1024u ? 1024u : count;
        for (size_t i = 0; i < chunk; ++i) {
            put_f64_le(buffer + i * sizeof(double), data[i]);
        }
        if (!io_write_exact(fp, buffer, chunk * sizeof(double))) return 0;
        data += chunk;
        count -= chunk;
    }
    return 1;
}

static int read_double_array_le(FILE *fp, double *data, size_t count) {
    if (host_is_little_endian()) {
        return count == 0 || fread(data, sizeof(double), count, fp) == count;
    }
    while (count > 0) {
        unsigned char buffer[8192];
        size_t chunk = count > 1024u ? 1024u : count;
        if (fread(buffer, sizeof(double), chunk, fp) != chunk) return 0;
        for (size_t i = 0; i < chunk; ++i) {
            data[i] = get_f64_le(buffer + i * sizeof(double));
        }
        data += chunk;
        count -= chunk;
    }
    return 1;
}

DataCube cube_alloc(int nx, int ny, int nz,
                    double lo_x, double hi_x,
                    double lo_y, double hi_y,
                    double lo_z, double hi_z) {
    DataCube c = {0};
    size_t cells;
    size_t bytes;
    if (sizeof(double) != 8u
        || !cube_shape_is_valid(nx, ny, nz, &cells, &bytes)
        || !cube_bounds_are_valid(lo_x, hi_x, lo_y, hi_y, lo_z, hi_z)) {
        return c;
    }
    (void)bytes;
    c.nx = nx; c.ny = ny; c.nz = nz;
    c.lo_x = lo_x; c.hi_x = hi_x;
    c.lo_y = lo_y; c.hi_y = hi_y;
    c.lo_z = lo_z; c.hi_z = hi_z;
    c.data = (double *)calloc(cells, sizeof(double));
    if (!c.data) memset(&c, 0, sizeof(c));
    return c;
}

void cube_free(DataCube *c) {
    if (!c) return;
    free(c->data);
    memset(c, 0, sizeof(*c));
}

int cube_save(const DataCube *c, const char *path) {
    unsigned char header[CUBE_HEADER_SIZE];
    size_t cells;
    size_t bytes;
    char *temp_path = NULL;
    FILE *fp = NULL;
    int result = 0;

    if (sizeof(double) != 8u || !c || !path || !*path || !c->data
        || !cube_shape_is_valid(c->nx, c->ny, c->nz, &cells, &bytes)
        || !cube_bounds_are_valid(c->lo_x, c->hi_x, c->lo_y, c->hi_y,
                                  c->lo_z, c->hi_z)) return 0;
    (void)bytes;

    memset(header, 0, sizeof(header));
    put_u32_le(header, CUBE_MAGIC);
    put_u32_le(header + 4, (uint32_t)c->nx);
    put_u32_le(header + 8, (uint32_t)c->ny);
    put_u32_le(header + 12, (uint32_t)c->nz);
    put_f64_le(header + 16, c->lo_x);
    put_f64_le(header + 24, c->hi_x);
    put_f64_le(header + 32, c->lo_y);
    put_f64_le(header + 40, c->hi_y);
    put_f64_le(header + 48, c->lo_z);
    put_f64_le(header + 56, c->hi_z);

    if (!io_open_unique_temp(path, &temp_path, &fp)) goto cleanup;
    if (!io_write_exact(fp, header, sizeof(header))
        || !write_double_array_le(fp, c->data, cells)) goto cleanup;
    if (!io_commit_atomic_file(&fp, temp_path, path)) goto cleanup;
    result = 1;

cleanup:
    if (fp) fclose(fp);
    if (!result) io_remove_temp(temp_path);
    free(temp_path);
    return result;
}

DataCube cube_load(const char *path) {
    DataCube c = {0};
    unsigned char header[CUBE_HEADER_SIZE];
    uint64_t file_size;
    uint64_t expected_size;
    uint32_t raw_nx;
    uint32_t raw_ny;
    uint32_t raw_nz;
    size_t cells;
    size_t bytes;
    double lo_x;
    double hi_x;
    double lo_y;
    double hi_y;
    double lo_z;
    double hi_z;
    int ok = 0;

    if (sizeof(double) != 8u || !path || !*path) return c;
    FILE *fp = fopen(path, "rb");
    if (!fp) return c;

    if (!io_file_size(fp, &file_size) || file_size < CUBE_HEADER_SIZE
        || fread(header, 1, sizeof(header), fp) != sizeof(header)
        || get_u32_le(header) != CUBE_MAGIC) goto cleanup;

    raw_nx = get_u32_le(header + 4);
    raw_ny = get_u32_le(header + 8);
    raw_nz = get_u32_le(header + 12);
    if (raw_nx > (uint32_t)INT_MAX || raw_ny > (uint32_t)INT_MAX
        || raw_nz > (uint32_t)INT_MAX) goto cleanup;

    lo_x = get_f64_le(header + 16);
    hi_x = get_f64_le(header + 24);
    lo_y = get_f64_le(header + 32);
    hi_y = get_f64_le(header + 40);
    lo_z = get_f64_le(header + 48);
    hi_z = get_f64_le(header + 56);
    if (!cube_shape_is_valid((int)raw_nx, (int)raw_ny, (int)raw_nz,
                             &cells, &bytes)
        || !cube_bounds_are_valid(lo_x, hi_x, lo_y, hi_y, lo_z, hi_z)) {
        goto cleanup;
    }

    expected_size = (uint64_t)CUBE_HEADER_SIZE + (uint64_t)bytes;
    if (file_size != expected_size) goto cleanup;

    c.data = (double *)malloc(bytes);
    if (!c.data || !read_double_array_le(fp, c.data, cells)
        || fgetc(fp) != EOF || ferror(fp)) goto cleanup;

    c.nx = (int)raw_nx;
    c.ny = (int)raw_ny;
    c.nz = (int)raw_nz;
    c.lo_x = lo_x; c.hi_x = hi_x;
    c.lo_y = lo_y; c.hi_y = hi_y;
    c.lo_z = lo_z; c.hi_z = hi_z;
    ok = 1;

cleanup:
    fclose(fp);
    if (!ok) cube_free(&c);
    return c;
}

/* ═══════════════════════════════════════════════════════════════════════
 * UTILITY
 * ═══════════════════════════════════════════════════════════════════════ */

void ensure_dir(const char *path) {
    char tmp[512];
    size_t length;
    if (!path || !*path) return;
    length = strlen(path);
    if (length >= sizeof(tmp)) return;
    memcpy(tmp, path, length + 1u);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char separator = *p;
            *p = '\0';
#ifdef _WIN32
            _mkdir(tmp);
#else
            mkdir(tmp, 0755);
#endif
            *p = separator;
        }
    }
#ifdef _WIN32
    _mkdir(tmp);
#else
    mkdir(tmp, 0755);
#endif
}

double timer_ms(void) {
#ifdef _WIN32
    LARGE_INTEGER freq, count;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0
        || !QueryPerformanceCounter(&count)) return 0.0;
    return (double)count.QuadPart / (double)freq.QuadPart * 1000.0;
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0;
#endif
}
