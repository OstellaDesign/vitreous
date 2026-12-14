/*
 * CODEX BINARY -- Implementation.
 * Memory-mapped binary codex for microsecond entity loading.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "codex_binary.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <fcntl.h>
  #include <io.h>
#else
  #include <sys/mman.h>
  #include <fcntl.h>
  #include <unistd.h>
#endif

/* =========================================================================
 * INTERNAL: Memory-mapping handle (stored after Codex in allocation)
 * ========================================================================= */

typedef struct {
    Codex codex;            /* public-facing codex struct                  */
#ifdef _WIN32
    HANDLE h_file;          /* file handle                                 */
    HANDLE h_mapping;       /* file mapping handle                         */
#else
    int    fd;              /* file descriptor                             */
#endif
    size_t map_size;        /* mapped region size                          */
    void  *map_base;        /* base pointer of mapped region               */
} MappedCodex;

/* =========================================================================
 * INTERNAL: format and durable-replacement helpers
 * ========================================================================= */

static int codex_layout_is_compatible(void)
{
    return sizeof(BinaryEntity) == sizeof(Entity)
        && offsetof(BinaryEntity, name)  == offsetof(Entity, name)
        && offsetof(BinaryEntity, tag)   == offsetof(Entity, tag)
        && offsetof(BinaryEntity, alpha) == offsetof(Entity, alpha)
        && offsetof(BinaryEntity, mu)    == offsetof(Entity, mu)
        && offsetof(BinaryEntity, eps)   == offsetof(Entity, eps)
        && offsetof(BinaryEntity, zoom)  == offsetof(Entity, zoom);
}

static int paths_name_same_target(const char *left, const char *right)
{
#ifdef _WIN32
    DWORD left_size;
    DWORD right_size;
    char *left_full;
    char *right_full;
    int same;

    if (_stricmp(left, right) == 0) return 1;
    left_size = GetFullPathNameA(left, 0, NULL, NULL);
    right_size = GetFullPathNameA(right, 0, NULL, NULL);
    if (left_size == 0 || right_size == 0) return 0;
    left_full = (char *)malloc(left_size);
    right_full = (char *)malloc(right_size);
    if (!left_full || !right_full) {
        free(left_full);
        free(right_full);
        return 0;
    }
    if (GetFullPathNameA(left, left_size, left_full, NULL) == 0
        || GetFullPathNameA(right, right_size, right_full, NULL) == 0) {
        free(left_full);
        free(right_full);
        return 0;
    }
    same = _stricmp(left_full, right_full) == 0;
    free(left_full);
    free(right_full);
    return same;
#else
    struct stat left_stat;
    struct stat right_stat;
    if (strcmp(left, right) == 0) return 1;
    return stat(left, &left_stat) == 0 && stat(right, &right_stat) == 0
        && left_stat.st_dev == right_stat.st_dev
        && left_stat.st_ino == right_stat.st_ino;
#endif
}

static int bounded_text_is_valid(const char *text, size_t capacity,
                                 int require_nonempty)
{
    const unsigned char *end;
    const unsigned char *p;

    if (!text || capacity == 0) return 0;
    end = (const unsigned char *)memchr(text, '\0', capacity);
    if (!end || (require_nonempty && end == (const unsigned char *)text)) {
        return 0;
    }

    for (p = (const unsigned char *)text; p < end; ++p) {
        if (*p < 0x20u || *p == 0x7fu) return 0;
    }
    for (p = end + 1; p < (const unsigned char *)text + capacity; ++p) {
        if (*p != 0) return 0;
    }
    return 1;
}

static int binary_entity_is_valid(const BinaryEntity *entity)
{
    return entity
        && bounded_text_is_valid(entity->name, sizeof(entity->name), 1)
        && bounded_text_is_valid(entity->tag, sizeof(entity->tag), 0)
        && isfinite(entity->alpha)
        && isfinite(entity->mu)
        && isfinite(entity->eps)
        && isfinite(entity->zoom);
}

static int write_exact(FILE *fp, const void *data, size_t size)
{
    return size == 0 || (fp && data && fwrite(data, 1, size, fp) == size);
}

#ifdef _WIN32
static volatile LONG g_codex_temp_sequence = 0;
#else
static unsigned long g_codex_temp_sequence = 0;
#endif

static int open_unique_temp(const char *target, char **out_path, FILE **out_fp)
{
    size_t target_len;
    size_t capacity;
    char *path;
    unsigned int attempt;

    if (!target || !*target || !out_path || !out_fp) return 0;
    *out_path = NULL;
    *out_fp = NULL;

    target_len = strlen(target);
    if (target_len > SIZE_MAX - 80u) return 0;
    capacity = target_len + 80u;
    path = (char *)malloc(capacity);
    if (!path) return 0;

    for (attempt = 0; attempt < 128u; ++attempt) {
#ifdef _WIN32
        unsigned long sequence =
            (unsigned long)InterlockedIncrement(&g_codex_temp_sequence);
        HANDLE handle;
        int fd;
        FILE *fp;
        int written = _snprintf_s(path, capacity, _TRUNCATE,
                                  "%s.tmp.%lu.%lu", target,
                                  (unsigned long)GetCurrentProcessId(), sequence);
        if (written < 0 || (size_t)written >= capacity) break;

        handle = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, NULL);
        if (handle == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
                continue;
            }
            break;
        }

        fd = _open_osfhandle((intptr_t)handle, _O_BINARY | _O_WRONLY);
        if (fd < 0) {
            CloseHandle(handle);
            DeleteFileA(path);
            break;
        }
        fp = _fdopen(fd, "wb");
        if (!fp) {
            _close(fd);
            DeleteFileA(path);
            break;
        }
#else
        unsigned long sequence = ++g_codex_temp_sequence;
        int fd;
        FILE *fp;
        int written = snprintf(path, capacity, "%s.tmp.%ld.%lu", target,
                               (long)getpid(), sequence);
        if (written < 0 || (size_t)written >= capacity) break;

        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            break;
        }
        fp = fdopen(fd, "wb");
        if (!fp) {
            close(fd);
            unlink(path);
            break;
        }
#endif
        *out_path = path;
        *out_fp = fp;
        return 1;
    }

    free(path);
    return 0;
}

static void remove_temp(const char *path)
{
    if (!path) return;
#ifdef _WIN32
    DeleteFileA(path);
#else
    unlink(path);
#endif
}

#ifndef _WIN32
static int sync_parent_directory(const char *target)
{
    char *directory;
    char *slash;
    size_t length;
    int fd;
    int ok;

    length = strlen(target);
    directory = (char *)malloc(length + 1u);
    if (!directory) return 0;
    memcpy(directory, target, length + 1u);
    slash = strrchr(directory, '/');
    if (slash) {
        if (slash == directory) slash[1] = '\0';
        else *slash = '\0';
    } else {
        directory[0] = '.';
        directory[1] = '\0';
    }

#ifdef O_DIRECTORY
    fd = open(directory, O_RDONLY | O_DIRECTORY);
#else
    fd = open(directory, O_RDONLY);
#endif
    free(directory);
    if (fd < 0) return 0;
    ok = fsync(fd) == 0;
    close(fd);
    return ok;
}
#endif

static int commit_atomic_file(FILE **fp, const char *temp_path,
                              const char *target_path)
{
    int ok = 1;
    int fd;

    if (!fp || !*fp || !temp_path || !target_path) return 0;
    if (fflush(*fp) != 0) ok = 0;
    fd =
#ifdef _WIN32
        _fileno(*fp);
    if (ok && (fd < 0 || _commit(fd) != 0)) ok = 0;
#else
        fileno(*fp);
    if (ok && (fd < 0 || fsync(fd) != 0)) ok = 0;
#endif
    if (fclose(*fp) != 0) ok = 0;
    *fp = NULL;

    if (!ok) {
        remove_temp(temp_path);
        return 0;
    }

#ifdef _WIN32
    if (!MoveFileExA(temp_path, target_path,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove_temp(temp_path);
        return 0;
    }
    return 1;
#else
    if (rename(temp_path, target_path) != 0) {
        remove_temp(temp_path);
        return 0;
    }
    return sync_parent_directory(target_path);
#endif
}

/* =========================================================================
 * codex_compile -- Parse .txt, write binary
 * ========================================================================= */

EXPORT int codex_compile(const char *txt_path, const char *bin_path)
{
    char *temp_path = NULL;
    FILE *fp = NULL;
    CodexHeader hdr;
    int result = -1;

    if (!txt_path || !*txt_path || !bin_path || !*bin_path
        || paths_name_same_target(txt_path, bin_path)
        || !codex_layout_is_compatible()) {
        fprintf(stderr, "[!] codex_compile: invalid path or binary layout\n");
        return -1;
    }

    /* Parse text codex using existing infrastructure */
    Codex *src = codex_load(txt_path);
    if (!src) {
        fprintf(stderr, "[!] codex_compile: failed to parse %s\n", txt_path);
        return -1;
    }

    if (src->count < 0
        || (src->count > 0 && !src->entities)
        || (uint64_t)src->count > UINT32_MAX
        || (size_t)(unsigned int)src->count
              > (SIZE_MAX - sizeof(CodexHeader)) / sizeof(BinaryEntity)) {
        fprintf(stderr, "[!] codex_compile: invalid entity count\n");
        goto cleanup;
    }
    for (int i = 0; i < src->count; ++i) {
        if (!binary_entity_is_valid((const BinaryEntity *)&src->entities[i])) {
            fprintf(stderr, "[!] codex_compile: invalid entity record at %d\n", i);
            goto cleanup;
        }
    }

    if (!open_unique_temp(bin_path, &temp_path, &fp)) {
        fprintf(stderr, "[!] codex_compile: cannot create temporary output for %s\n",
                bin_path);
        goto cleanup;
    }

    /* Write header */
    hdr.magic    = CODEX_MAGIC;
    hdr.version  = CODEX_VERSION;
    hdr.count    = (uint32_t)src->count;
    hdr.reserved = 0;
    if (!write_exact(fp, &hdr, sizeof(hdr))) {
        fprintf(stderr, "[!] codex_compile: header write failed\n");
        goto cleanup;
    }

    /* Write entities as fixed-size BinaryEntity records */
    for (int i = 0; i < src->count; i++) {
        BinaryEntity be;
        memset(&be, 0, sizeof(BinaryEntity));
        strncpy(be.name, src->entities[i].name, sizeof(be.name) - 1);
        strncpy(be.tag,  src->entities[i].tag,  sizeof(be.tag)  - 1);
        be.alpha = src->entities[i].alpha;
        be.mu    = src->entities[i].mu;
        be.eps   = src->entities[i].eps;
        be.zoom  = src->entities[i].zoom;
        if (!write_exact(fp, &be, sizeof(be))) {
            fprintf(stderr, "[!] codex_compile: entity write failed at %d\n", i);
            goto cleanup;
        }
    }

    if (!commit_atomic_file(&fp, temp_path, bin_path)) {
        fprintf(stderr, "[!] codex_compile: durable replacement failed for %s\n",
                bin_path);
        goto cleanup;
    }

    printf(ANSI_GOLD "[>] Compiled %u entities -> %s" ANSI_RESET "\n",
           hdr.count, bin_path);
    result = 0;

cleanup:
    if (fp) fclose(fp);
    if (result != 0) remove_temp(temp_path);
    free(temp_path);
    codex_free(src);
    return result;
}

/* =========================================================================
 * codex_load_binary -- Memory-map a .bin codex
 * ========================================================================= */

EXPORT Codex *codex_load_binary(const char *bin_path)
{
    CodexHeader hdr;
    BinaryEntity *bin_entities;
    size_t expected_size;

    if (!bin_path || !*bin_path || !codex_layout_is_compatible()) return NULL;

    MappedCodex *mc = (MappedCodex *)calloc(1, sizeof(MappedCodex));
    if (!mc) return NULL;
#ifdef _WIN32
    mc->h_file = INVALID_HANDLE_VALUE;
#else
    mc->fd = -1;
#endif

#ifdef _WIN32
    /* --- Windows memory mapping --- */
    mc->h_file = CreateFileA(
        bin_path, GENERIC_READ, FILE_SHARE_READ,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL
    );
    if (mc->h_file == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "[!] codex_load_binary: cannot open %s\n", bin_path);
        free(mc);
        return NULL;
    }

    LARGE_INTEGER file_size;
    if (GetFileType(mc->h_file) != FILE_TYPE_DISK
        || !GetFileSizeEx(mc->h_file, &file_size)
        || file_size.QuadPart < 0
        || (uint64_t)file_size.QuadPart > (uint64_t)SIZE_MAX) {
        fprintf(stderr, "[!] codex_load_binary: invalid file type or size\n");
        codex_unmap(&mc->codex);
        return NULL;
    }
    mc->map_size = (size_t)file_size.QuadPart;
    if (mc->map_size < sizeof(CodexHeader)) {
        fprintf(stderr, "[!] codex_load_binary: truncated header\n");
        codex_unmap(&mc->codex);
        return NULL;
    }

    mc->h_mapping = CreateFileMappingA(
        mc->h_file, NULL, PAGE_READONLY, 0, 0, NULL
    );
    if (!mc->h_mapping) {
        fprintf(stderr, "[!] codex_load_binary: CreateFileMapping failed\n");
        CloseHandle(mc->h_file);
        free(mc);
        return NULL;
    }

    mc->map_base = MapViewOfFile(mc->h_mapping, FILE_MAP_READ, 0, 0, 0);
    if (!mc->map_base) {
        fprintf(stderr, "[!] codex_load_binary: MapViewOfFile failed\n");
        CloseHandle(mc->h_mapping);
        CloseHandle(mc->h_file);
        free(mc);
        return NULL;
    }

#else
    /* --- POSIX memory mapping --- */
    mc->fd = open(bin_path, O_RDONLY);
    if (mc->fd < 0) {
        fprintf(stderr, "[!] codex_load_binary: cannot open %s\n", bin_path);
        free(mc);
        return NULL;
    }

    struct stat st;
    if (fstat(mc->fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0
        || (uint64_t)st.st_size > (uint64_t)SIZE_MAX) {
        fprintf(stderr, "[!] codex_load_binary: invalid file type or size\n");
        codex_unmap(&mc->codex);
        return NULL;
    }
    mc->map_size = (size_t)st.st_size;
    if (mc->map_size < sizeof(CodexHeader)) {
        fprintf(stderr, "[!] codex_load_binary: truncated header\n");
        codex_unmap(&mc->codex);
        return NULL;
    }

    mc->map_base = mmap(NULL, mc->map_size, PROT_READ, MAP_PRIVATE, mc->fd, 0);
    if (mc->map_base == MAP_FAILED) {
        fprintf(stderr, "[!] codex_load_binary: mmap failed\n");
        close(mc->fd);
        free(mc);
        return NULL;
    }
#endif

    /* Validate header */
    memcpy(&hdr, mc->map_base, sizeof(hdr));
    if (hdr.magic != CODEX_MAGIC) {
        fprintf(stderr, "[!] codex_load_binary: bad magic (expected 0x%X, got 0x%X)\n",
                CODEX_MAGIC, hdr.magic);
        codex_unmap(&mc->codex);
        return NULL;
    }
    if (hdr.version != CODEX_VERSION) {
        fprintf(stderr, "[!] codex_load_binary: version mismatch (expected %u, got %u)\n",
                CODEX_VERSION, hdr.version);
        codex_unmap(&mc->codex);
        return NULL;
    }
    if (hdr.reserved != 0 || hdr.count > (uint32_t)INT_MAX
        || (size_t)hdr.count
              > (SIZE_MAX - sizeof(CodexHeader)) / sizeof(BinaryEntity)) {
        fprintf(stderr, "[!] codex_load_binary: invalid header fields\n");
        codex_unmap(&mc->codex);
        return NULL;
    }

    expected_size = sizeof(CodexHeader) + (size_t)hdr.count * sizeof(BinaryEntity);
    if (expected_size != mc->map_size) {
        fprintf(stderr, "[!] codex_load_binary: size mismatch\n");
        codex_unmap(&mc->codex);
        return NULL;
    }

    /* Point entities directly into the mapped region (zero-copy) */
    bin_entities = (BinaryEntity *)((char *)mc->map_base + sizeof(CodexHeader));
    for (uint32_t i = 0; i < hdr.count; ++i) {
        if (!binary_entity_is_valid(&bin_entities[i])) {
            fprintf(stderr, "[!] codex_load_binary: invalid entity record at %u\n", i);
            codex_unmap(&mc->codex);
            return NULL;
        }
    }

    /*
     * BinaryEntity and Entity have identical memory layout
     * (name[256], tag[64], alpha, mu, eps, zoom) so we can cast directly.
     */
    mc->codex.entities = (Entity *)bin_entities;
    mc->codex.count    = (int)hdr.count;
    mc->codex.capacity = (int)hdr.count;

    printf(ANSI_GREEN "[+] Loaded %d entities from binary codex (memory-mapped)"
           ANSI_RESET "\n", mc->codex.count);

    return &mc->codex;
}

/* =========================================================================
 * codex_unmap -- Release memory mapping
 * ========================================================================= */

EXPORT void codex_unmap(Codex *codex)
{
    if (!codex) return;

    /* Recover the MappedCodex container */
    MappedCodex *mc = (MappedCodex *)codex;

#ifdef _WIN32
    if (mc->map_base)   UnmapViewOfFile(mc->map_base);
    if (mc->h_mapping)  CloseHandle(mc->h_mapping);
    if (mc->h_file && mc->h_file != INVALID_HANDLE_VALUE) CloseHandle(mc->h_file);
#else
    if (mc->map_base && mc->map_base != MAP_FAILED) {
        munmap(mc->map_base, mc->map_size);
    }
    if (mc->fd >= 0) close(mc->fd);
#endif

    /* Zero out entities pointer so nobody dereferences stale mmap */
    mc->codex.entities = NULL;
    mc->codex.count    = 0;

    free(mc);
}

/* =========================================================================
 * codex_load_smart -- Auto-detect best loading path
 * ========================================================================= */

static int file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static time_t file_mtime(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return st.st_mtime;
}

static int derive_bin_path(const char *txt_path, char *bin_path, size_t max_len)
{
    size_t len;
    if (!txt_path || !*txt_path || !bin_path || max_len == 0) return 0;
    len = strlen(txt_path);
    if (len >= max_len) return 0;
    memcpy(bin_path, txt_path, len + 1u);

    /* Replace .txt extension with .bin */
    if (len >= 4 && strcmp(&bin_path[len - 4], ".txt") == 0) {
        bin_path[len - 3] = 'b';
        bin_path[len - 2] = 'i';
        bin_path[len - 1] = 'n';
    } else {
        /* Append .bin */
        if (len > SIZE_MAX - 4u || len + 4u >= max_len) return 0;
        memcpy(bin_path + len, ".bin", 5u);
    }
    return 1;
}

EXPORT Codex *codex_load_smart(const char *txt_path)
{
    char bin_path[1024];
    if (!derive_bin_path(txt_path, bin_path, sizeof(bin_path))) {
        fprintf(stderr, "[!] codex_load_smart: invalid or overlong text path\n");
        return NULL;
    }

    /* Check if binary exists and is newer than text */
    if (file_exists(bin_path) && file_exists(txt_path)) {
        time_t bin_time = file_mtime(bin_path);
        time_t txt_time = file_mtime(txt_path);
        if (bin_time >= txt_time) {
            Codex *mapped;
            printf(ANSI_DIM "[.] Binary codex is fresh, loading mapped..."
                   ANSI_RESET "\n");
            mapped = codex_load_binary(bin_path);
            if (mapped) return mapped;
            fprintf(stderr, "[!] codex_load_smart: cached binary is invalid, "
                    "recompiling from text\n");
        } else {
            printf(ANSI_DIM "[.] Text codex is newer, recompiling..."
                   ANSI_RESET "\n");
        }
    } else if (file_exists(bin_path) && !file_exists(txt_path)) {
        /* Only binary exists -- load it directly */
        return codex_load_binary(bin_path);
    }

    /* Need to compile (or recompile) */
    if (!file_exists(txt_path)) {
        fprintf(stderr, "[!] codex_load_smart: neither %s nor %s found\n",
                txt_path, bin_path);
        return NULL;
    }

    if (codex_compile(txt_path, bin_path) != 0) {
        fprintf(stderr, "[!] codex_load_smart: compilation failed, "
                "falling back to text parse\n");
        return codex_load(txt_path);
    }

    return codex_load_binary(bin_path);
}
