/*
 * ARMISTICE PARALLEL -- Implementation
 *
 * AUTHOR: Star Seeker
 */

#include "armistice_parallel.h"

#ifdef _OPENMP
#include <omp.h>
#else
static int omp_get_num_procs(void) { return 1; }
static int omp_get_max_threads(void) { return 1; }
static void omp_set_num_threads(int n) { (void)n; }
static double omp_get_wtime(void) { return 0; }
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * CPU GOVERNOR
 * ═══════════════════════════════════════════════════════════════════════ */

int cpu_cores(void) {
    return omp_get_num_procs();
}

void cpu_set_threads(int n) {
    if (n <= 0) n = omp_get_num_procs() / 2;  /* governed: half cores */
    if (n < 1) n = 1;
    omp_set_num_threads(n);
}

int cpu_get_threads(void) {
    return omp_get_max_threads();
}

/* ═══════════════════════════════════════════════════════════════════════
 * PARAMETER SWEEP
 * ═══════════════════════════════════════════════════════════════════════ */

double sweep_2d(double x_lo, double x_hi, int nx,
                double y_lo, double y_hi, int ny,
                SweepFn fn, void *user_data, double *output) {
    double t0 = omp_get_wtime();
    double dx = (nx > 1) ? (x_hi - x_lo) / (nx - 1) : 0;
    double dy = (ny > 1) ? (y_hi - y_lo) / (ny - 1) : 0;

    #pragma omp parallel for collapse(2) schedule(dynamic, 4)
    for (int iy = 0; iy < ny; iy++) {
        for (int ix = 0; ix < nx; ix++) {
            double x = x_lo + ix * dx;
            double y = y_lo + iy * dy;
            output[iy * nx + ix] = fn(ix, iy, x, y, user_data);
        }
    }

    return (omp_get_wtime() - t0) * 1000.0;
}

/* ═══════════════════════════════════════════════════════════════════════
 * BATCH DISPATCH
 * ═══════════════════════════════════════════════════════════════════════ */

void batch_dispatch(int n, BatchFn fn, void *user_data) {
    #pragma omp parallel for schedule(dynamic, 1)
    for (int i = 0; i < n; i++) {
        fn(i, user_data);
    }
}

void batch_dispatch_progress(int n, BatchFn fn, void *user_data,
                             int report_interval, ProgressFn progress) {
    int done = 0;
    #pragma omp parallel for schedule(dynamic, 1)
    for (int i = 0; i < n; i++) {
        fn(i, user_data);
        #pragma omp atomic
        done++;
        if (progress && (done % report_interval == 0)) {
            #pragma omp critical
            progress(done, n);
        }
    }
    if (progress) progress(n, n);
}
