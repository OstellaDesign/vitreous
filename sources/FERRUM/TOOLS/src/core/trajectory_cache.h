/*
 * TRAJECTORY CACHE -- Shared memory trajectory cache.
 * Compute once, reuse across forges. Named shared memory region
 * holding pre-computed trajectories keyed by entity name hash.
 *
 * Windows: CreateFileMapping + MapViewOfFile with name "ARMISTICE_TRAJ_CACHE"
 * so multiple forge processes can share the same computed trajectories.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef TRAJECTORY_CACHE_H
#define TRAJECTORY_CACHE_H

#include <stdint.h>
#include "../engine.h"

#ifdef _WIN32
  #define EXPORT __declspec(dllexport)
#else
  #define EXPORT __attribute__((visibility("default")))
#endif

/* =========================================================================
 * CACHE CONSTANTS
 * ========================================================================= */

#define TCACHE_SHARED_NAME  "ARMISTICE_TRAJ_CACHE"
#define TCACHE_MAGIC        0x4A525441  /* "ATRJ" little-endian */
#define TCACHE_VERSION      1

/* =========================================================================
 * CACHE HEADER (lives at offset 0 of shared memory)
 * ========================================================================= */

typedef struct {
    uint32_t magic;
    uint32_t version;
    int32_t  max_entries;
    int32_t  max_iter;        /* max trajectory length per entry         */
    int32_t  entry_count;     /* current number of populated entries     */
    int32_t  reserved;
    uint64_t total_bytes;     /* total shared memory size                */
} TCacheHeader;

/* =========================================================================
 * TRAJECTORY ENTRY
 *
 * Each entry is fixed-size based on max_iter. Layout in memory:
 *   [TrajectoryEntry header]
 *   [double xs[max_iter]]
 *   [double ys[max_iter]]
 * ========================================================================= */

typedef struct {
    uint32_t name_hash;     /* FNV-1a hash of entity name              */
    int32_t  count;         /* number of valid points                  */
    int32_t  n_iter;        /* iterations requested                    */
    int32_t  n_warmup;      /* warmup used                             */
    uint32_t occupied;      /* 1 if slot is in use, 0 if empty         */
    uint32_t reserved;
} TrajectoryEntry;

/* =========================================================================
 * CACHE HANDLE
 * ========================================================================= */

typedef struct {
    void    *mapping;       /* Windows HANDLE (CreateFileMapping)       */
    void    *view;          /* Mapped pointer (MapViewOfFile)           */
    size_t   capacity;      /* Total bytes of shared region             */
    int      max_entries;   /* Max cached trajectories                  */
    int      max_iter;      /* Max points per trajectory                */
} TrajectoryCache;

/* =========================================================================
 * API
 * ========================================================================= */

/*
 * Create or open the shared trajectory cache.
 * If the named shared memory already exists, opens and validates it.
 * If not, creates a new region sized for max_entities * max_iter points.
 * Returns NULL on failure.
 */
EXPORT TrajectoryCache *tcache_open(int max_entities, int max_iter);

/*
 * Close the cache handle and unmap shared memory.
 * Does NOT destroy the shared memory -- other processes may still use it.
 */
EXPORT void tcache_close(TrajectoryCache *cache);

/*
 * Look up a cached trajectory by entity name and iteration count.
 * Returns pointer to the TrajectoryEntry if found, NULL if not cached.
 * The xs/ys arrays follow the entry in memory and can be accessed via
 * tcache_get_xs() / tcache_get_ys() helpers.
 */
EXPORT const TrajectoryEntry *tcache_get(
    TrajectoryCache *cache,
    const char *entity_name,
    int n_iter
);

/*
 * Get pointer to xs array for a cache entry.
 */
EXPORT const double *tcache_get_xs(TrajectoryCache *cache, const TrajectoryEntry *entry);

/*
 * Get pointer to ys array for a cache entry.
 */
EXPORT const double *tcache_get_ys(TrajectoryCache *cache, const TrajectoryEntry *entry);

/*
 * Store a computed trajectory into the cache.
 * Uses linear probing on name_hash. If the cache is full, silently drops.
 */
EXPORT void tcache_put(
    TrajectoryCache *cache,
    const char *entity_name,
    const double *xs, const double *ys,
    int count, int n_iter, int n_warmup
);

/*
 * Cached version of cosmo_trajectory.
 * Checks cache first; on miss, computes via engine, stores result.
 * Allocates out_x / out_y (caller must free).
 * Returns number of valid points.
 */
EXPORT int cosmo_trajectory_cached(
    TrajectoryCache *cache,
    const char *entity_name,
    double alpha, double mu, double eps,
    int n_iter, int n_warmup, double v,
    double **out_x, double **out_y
);

/*
 * FNV-1a hash utility (exposed for testing / external key generation).
 */
EXPORT uint32_t fnv1a_hash(const char *str);

#endif /* TRAJECTORY_CACHE_H */
