/*
 * ARMISTICE PARALLEL -- Thread pool and batch dispatch
 * OpenMP-based parallel primitives for parameter sweeps,
 * batch rendering, and multi-entity analysis.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_PARALLEL_H
#define ARMISTICE_PARALLEL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * CPU GOVERNOR (from master_opus pattern)
 * ═══════════════════════════════════════════════════════════════════════ */

/* Get number of available CPU cores */
int cpu_cores(void);

/* Set thread count for OpenMP (0 = auto = cores/2, governed) */
void cpu_set_threads(int n);

/* Get current thread count */
int cpu_get_threads(void);

/* ═══════════════════════════════════════════════════════════════════════
 * PARAMETER SWEEP (2D grid with callback)
 * ═══════════════════════════════════════════════════════════════════════ */

/* Callback: receives (ix, iy, x_val, y_val, user_data), writes result.
 * Called in parallel across grid points. Must be thread-safe. */
typedef double (*SweepFn)(int ix, int iy, double x, double y, void *user_data);

/* Sweep a 2D grid in parallel. Results written to output[iy * nx + ix].
 * Returns elapsed time in milliseconds. */
double sweep_2d(double x_lo, double x_hi, int nx,
                double y_lo, double y_hi, int ny,
                SweepFn fn, void *user_data, double *output);

/* ═══════════════════════════════════════════════════════════════════════
 * BATCH DISPATCH (process array of items with callback)
 * ═══════════════════════════════════════════════════════════════════════ */

/* Callback: receives (index, user_data). Must be thread-safe. */
typedef void (*BatchFn)(int index, void *user_data);

/* Dispatch n items across threads. Governor-limited. */
void batch_dispatch(int n, BatchFn fn, void *user_data);

/* Same but with progress callback every `report_interval` items */
typedef void (*ProgressFn)(int done, int total);
void batch_dispatch_progress(int n, BatchFn fn, void *user_data,
                             int report_interval, ProgressFn progress);

#ifdef __cplusplus
}
#endif

#endif /* ARMISTICE_PARALLEL_H */
