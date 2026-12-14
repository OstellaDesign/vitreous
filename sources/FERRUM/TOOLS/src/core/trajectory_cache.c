/*
 * TRAJECTORY CACHE -- Implementation.
 * Windows named shared memory for cross-process trajectory reuse.
 *
 * Memory layout:
 *   [TCacheHeader]
 *   [Entry 0: TrajectoryEntry + double xs[max_iter] + double ys[max_iter]]
 *   [Entry 1: ...]
 *   ...
 *   [Entry N-1: ...]
 *
 * Lookup: FNV-1a hash of entity name -> linear probing on slot array.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#include "trajectory_cache.h"
#include "forge_common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
#else
  #include <sys/mman.h>
  #include <sys/stat.h>
  #include <fcntl.h>
  #include <unistd.h>
#endif

/* =========================================================================
 * FNV-1a HASH
 * ========================================================================= */

EXPORT uint32_t fnv1a_hash(const char *str)
{
    uint32_t hash = 2166136261u;
    while (*str) {
        hash ^= (uint8_t)*str++;
        hash *= 16777619u;
    }
    return hash;
}

/* =========================================================================
 * INTERNAL: Compute sizes
 * ========================================================================= */

static size_t entry_stride(int max_iter)
{
    /* TrajectoryEntry header + xs[max_iter] + ys[max_iter] */
    return sizeof(TrajectoryEntry) + 2 * (size_t)max_iter * sizeof(double);
}

static size_t total_size(int max_entries, int max_iter)
{
    return sizeof(TCacheHeader) + (size_t)max_entries * entry_stride(max_iter);
}

static TrajectoryEntry *get_entry_ptr(TrajectoryCache *cache, int slot)
{
    char *base = (char *)cache->view + sizeof(TCacheHeader);
    return (TrajectoryEntry *)(base + (size_t)slot * entry_stride(cache->max_iter));
}

static double *get_entry_xs(TrajectoryCache *cache, const TrajectoryEntry *entry)
{
    return (double *)((char *)entry + sizeof(TrajectoryEntry));
}

static double *get_entry_ys(TrajectoryCache *cache, const TrajectoryEntry *entry)
{
    return (double *)((char *)entry + sizeof(TrajectoryEntry)
                      + (size_t)cache->max_iter * sizeof(double));
}

/* =========================================================================
 * tcache_open
 * ========================================================================= */

EXPORT TrajectoryCache *tcache_open(int max_entities, int max_iter)
{
    size_t sz = total_size(max_entities, max_iter);

    TrajectoryCache *cache = (TrajectoryCache *)calloc(1, sizeof(TrajectoryCache));
    if (!cache) return NULL;

    cache->max_entries = max_entities;
    cache->max_iter    = max_iter;
    cache->capacity    = sz;

#ifdef _WIN32
    /* Try to open existing shared memory first */
    HANDLE hMap = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, TCACHE_SHARED_NAME);
    int created = 0;

    if (!hMap) {
        /* Create new shared memory */
        hMap = CreateFileMappingA(
            INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
            (DWORD)(sz >> 32), (DWORD)(sz & 0xFFFFFFFF),
            TCACHE_SHARED_NAME
        );
        if (!hMap) {
            fprintf(stderr, "[!] tcache_open: CreateFileMapping failed (err=%lu)\n",
                    GetLastError());
            free(cache);
            return NULL;
        }
        created = 1;
    }

    void *view = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sz);
    if (!view) {
        fprintf(stderr, "[!] tcache_open: MapViewOfFile failed (err=%lu)\n",
                GetLastError());
        CloseHandle(hMap);
        free(cache);
        return NULL;
    }

    cache->mapping = (void *)hMap;
    cache->view    = view;

    /* Initialize header if we created the region */
    if (created) {
        memset(view, 0, sz);
        TCacheHeader *hdr = (TCacheHeader *)view;
        hdr->magic       = TCACHE_MAGIC;
        hdr->version     = TCACHE_VERSION;
        hdr->max_entries = max_entities;
        hdr->max_iter    = max_iter;
        hdr->entry_count = 0;
        hdr->total_bytes = (uint64_t)sz;

        printf(ANSI_GREEN "[+] Created trajectory cache: %d slots, %d max iter "
               "(%zu MB)" ANSI_RESET "\n",
               max_entities, max_iter, sz / (1024 * 1024));
    } else {
        /* Validate existing header */
        TCacheHeader *hdr = (TCacheHeader *)view;
        if (hdr->magic != TCACHE_MAGIC) {
            fprintf(stderr, "[!] tcache_open: bad magic in existing cache\n");
            UnmapViewOfFile(view);
            CloseHandle(hMap);
            free(cache);
            return NULL;
        }
        cache->max_entries = hdr->max_entries;
        cache->max_iter    = hdr->max_iter;
        cache->capacity    = (size_t)hdr->total_bytes;

        printf(ANSI_DIM "[.] Attached to existing trajectory cache: "
               "%d/%d entries" ANSI_RESET "\n",
               hdr->entry_count, hdr->max_entries);
    }

#else
    /* POSIX shared memory (for portability, though ARMISTICE targets Windows) */
    int fd = shm_open("/" TCACHE_SHARED_NAME, O_CREAT | O_RDWR, 0666);
    if (fd < 0) {
        fprintf(stderr, "[!] tcache_open: shm_open failed\n");
        free(cache);
        return NULL;
    }
    ftruncate(fd, (off_t)sz);

    void *view = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (view == MAP_FAILED) {
        fprintf(stderr, "[!] tcache_open: mmap failed\n");
        free(cache);
        return NULL;
    }

    cache->mapping = NULL;
    cache->view    = view;

    TCacheHeader *hdr = (TCacheHeader *)view;
    if (hdr->magic != TCACHE_MAGIC) {
        memset(view, 0, sz);
        hdr->magic       = TCACHE_MAGIC;
        hdr->version     = TCACHE_VERSION;
        hdr->max_entries = max_entities;
        hdr->max_iter    = max_iter;
        hdr->entry_count = 0;
        hdr->total_bytes = (uint64_t)sz;
    }
#endif

    return cache;
}

/* =========================================================================
 * tcache_close
 * ========================================================================= */

EXPORT void tcache_close(TrajectoryCache *cache)
{
    if (!cache) return;

#ifdef _WIN32
    if (cache->view)    UnmapViewOfFile(cache->view);
    if (cache->mapping) CloseHandle((HANDLE)cache->mapping);
#else
    if (cache->view) munmap(cache->view, cache->capacity);
#endif

    free(cache);
}

/* =========================================================================
 * tcache_get -- Lookup by name + iteration count
 * ========================================================================= */

EXPORT const TrajectoryEntry *tcache_get(
    TrajectoryCache *cache,
    const char *entity_name,
    int n_iter)
{
    if (!cache || !cache->view) return NULL;

    uint32_t hash = fnv1a_hash(entity_name);
    int start = (int)(hash % (uint32_t)cache->max_entries);

    for (int i = 0; i < cache->max_entries; i++) {
        int slot = (start + i) % cache->max_entries;
        TrajectoryEntry *e = get_entry_ptr(cache, slot);

        if (!e->occupied) return NULL;  /* empty slot = miss */

        if (e->name_hash == hash && e->n_iter >= n_iter) {
            return e;
        }
    }

    return NULL;
}

/* =========================================================================
 * tcache_get_xs / tcache_get_ys -- Public accessors
 * ========================================================================= */

EXPORT const double *tcache_get_xs(TrajectoryCache *cache, const TrajectoryEntry *entry)
{
    return (const double *)get_entry_xs(cache, (TrajectoryEntry *)entry);
}

EXPORT const double *tcache_get_ys(TrajectoryCache *cache, const TrajectoryEntry *entry)
{
    return (const double *)get_entry_ys(cache, (TrajectoryEntry *)entry);
}

/* =========================================================================
 * tcache_put -- Store trajectory
 * ========================================================================= */

EXPORT void tcache_put(
    TrajectoryCache *cache,
    const char *entity_name,
    const double *xs, const double *ys,
    int count, int n_iter, int n_warmup)
{
    if (!cache || !cache->view) return;
    if (count > cache->max_iter) count = cache->max_iter;

    TCacheHeader *hdr = (TCacheHeader *)cache->view;
    if (hdr->entry_count >= hdr->max_entries) return;  /* full */

    uint32_t hash = fnv1a_hash(entity_name);
    int start = (int)(hash % (uint32_t)cache->max_entries);

    for (int i = 0; i < cache->max_entries; i++) {
        int slot = (start + i) % cache->max_entries;
        TrajectoryEntry *e = get_entry_ptr(cache, slot);

        /* Found empty slot or same-key slot (overwrite) */
        if (!e->occupied || (e->name_hash == hash)) {
            if (!e->occupied) hdr->entry_count++;

            e->name_hash = hash;
            e->count     = count;
            e->n_iter    = n_iter;
            e->n_warmup  = n_warmup;
            e->occupied  = 1;

            double *dst_xs = get_entry_xs(cache, e);
            double *dst_ys = get_entry_ys(cache, e);
            memcpy(dst_xs, xs, (size_t)count * sizeof(double));
            memcpy(dst_ys, ys, (size_t)count * sizeof(double));

            return;
        }
    }
    /* Cache full -- silently drop */
}

/* =========================================================================
 * cosmo_trajectory_cached -- Cache-aware trajectory computation
 * ========================================================================= */

EXPORT int cosmo_trajectory_cached(
    TrajectoryCache *cache,
    const char *entity_name,
    double alpha, double mu, double eps,
    int n_iter, int n_warmup, double v,
    double **out_x, double **out_y)
{
    /* Check cache first */
    if (cache) {
        const TrajectoryEntry *hit = tcache_get(cache, entity_name, n_iter);
        if (hit) {
            const double *cx = tcache_get_xs(cache, hit);
            const double *cy = tcache_get_ys(cache, hit);
            int count = hit->count;

            *out_x = (double *)malloc((size_t)count * sizeof(double));
            *out_y = (double *)malloc((size_t)count * sizeof(double));
            if (!*out_x || !*out_y) {
                free(*out_x); free(*out_y);
                *out_x = *out_y = NULL;
                return 0;
            }
            memcpy(*out_x, cx, (size_t)count * sizeof(double));
            memcpy(*out_y, cy, (size_t)count * sizeof(double));
            return count;
        }
    }

    /* Cache miss -- compute */
    *out_x = (double *)malloc((size_t)n_iter * sizeof(double));
    *out_y = (double *)malloc((size_t)n_iter * sizeof(double));
    if (!*out_x || !*out_y) {
        free(*out_x); free(*out_y);
        *out_x = *out_y = NULL;
        return 0;
    }

    int count = cosmo_trajectory(alpha, mu, eps, n_iter, n_warmup, v, *out_x, *out_y);

    /* Store in cache */
    if (cache && count > 0) {
        tcache_put(cache, entity_name, *out_x, *out_y, count, n_iter, n_warmup);
    }

    return count;
}
