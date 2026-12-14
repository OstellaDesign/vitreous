/*
 * RENDER PIPELINE -- Implementation.
 * Compute once, fan out to many forges.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#include "pipeline.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _OPENMP
  #include <omp.h>
#endif

#ifdef _WIN32
  #include <direct.h>
  #define MKDIR(p) _mkdir(p)
  #define PATH_SEP '\\'
#else
  #define MKDIR(p) mkdir(p, 0755)
  #define PATH_SEP '/'
#endif

/* =========================================================================
 * INTERNAL: Ensure directory exists (non-recursive, one level)
 * ========================================================================= */

static void ensure_dir(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        MKDIR(path);
    }
}

/* =========================================================================
 * pipeline_create
 * ========================================================================= */

EXPORT RenderPipeline *pipeline_create(void)
{
    RenderPipeline *p = (RenderPipeline *)calloc(1, sizeof(RenderPipeline));
    if (!p) return NULL;

    p->capacity = 16;
    p->stages      = (PipelineStage *)calloc(p->capacity, sizeof(PipelineStage));
    p->stage_names = (const char **)  calloc(p->capacity, sizeof(const char *));
    p->count = 0;

    return p;
}

/* =========================================================================
 * pipeline_add
 * ========================================================================= */

EXPORT void pipeline_add(RenderPipeline *p, const char *name, PipelineStage fn)
{
    if (!p || !fn) return;

    if (p->count >= p->capacity) {
        int new_cap = p->capacity * 2;
        PipelineStage *new_stages = (PipelineStage *)realloc(
            p->stages, new_cap * sizeof(PipelineStage));
        const char **new_names = (const char **)realloc(
            p->stage_names, new_cap * sizeof(const char *));
        if (!new_stages || !new_names) return;

        p->stages      = new_stages;
        p->stage_names = new_names;
        p->capacity    = new_cap;
    }

    p->stages[p->count]      = fn;
    p->stage_names[p->count] = name;
    p->count++;
}

/* =========================================================================
 * pipeline_free
 * ========================================================================= */

EXPORT void pipeline_free(RenderPipeline *p)
{
    if (!p) return;
    free(p->stages);
    free(p->stage_names);
    free(p);
}

/* =========================================================================
 * pipeline_execute -- Single entity through all stages
 * ========================================================================= */

EXPORT void pipeline_execute(
    RenderPipeline *p,
    const char *entity_name,
    double alpha, double mu, double eps, double zoom,
    int traj_iter, int density_iter, int density_w, int density_h,
    const char *base_output_dir)
{
    if (!p || p->count == 0) return;

    /* --- Phase 1: Compute trajectory (once) --- */
    double *xs = (double *)malloc((size_t)traj_iter * sizeof(double));
    double *ys = (double *)malloc((size_t)traj_iter * sizeof(double));
    if (!xs || !ys) {
        free(xs); free(ys);
        fprintf(stderr, "[!] pipeline: allocation failed for %s\n", entity_name);
        return;
    }

    int n_pts = cosmo_trajectory(
        alpha, mu, eps, traj_iter, traj_iter / 10,
        SACRED_V_VISC, xs, ys
    );

    /* --- Phase 2: Compute density (once) --- */
    float *density = NULL;
    if (density_w > 0 && density_h > 0) {
        density = (float *)calloc((size_t)density_w * density_h, sizeof(float));
        if (density) {
            double scale = (zoom > 0.0) ? zoom : 1.0;
            cosmo_density(
                alpha, mu, eps, density_iter,
                density_w, density_h, scale,
                density_iter / 10, SACRED_V_VISC, density
            );
        }
    }

    /* --- Phase 3: Fan out to all stages --- */
    char stage_dir[1024];
    for (int s = 0; s < p->count; s++) {
        snprintf(stage_dir, sizeof(stage_dir), "%s%c%s",
                 base_output_dir, PATH_SEP, p->stage_names[s]);
        ensure_dir(stage_dir);

        p->stages[s](
            entity_name, alpha, mu, eps, zoom,
            xs, ys, n_pts,
            density, density_w, density_h,
            stage_dir
        );
    }

    /* --- Cleanup --- */
    free(xs);
    free(ys);
    free(density);
}

/* =========================================================================
 * pipeline_execute_batch -- All entities, OpenMP parallel
 * ========================================================================= */

EXPORT void pipeline_execute_batch(
    RenderPipeline *p,
    const Codex *codex,
    int traj_iter, int density_iter, int density_w, int density_h,
    const char *base_output_dir,
    int skip_existing,
    int n_threads)
{
    if (!p || !codex || p->count == 0 || codex->count == 0) return;

    /* Ensure all stage subdirectories exist */
    char stage_dir[1024];
    ensure_dir(base_output_dir);
    for (int s = 0; s < p->count; s++) {
        snprintf(stage_dir, sizeof(stage_dir), "%s%c%s",
                 base_output_dir, PATH_SEP, p->stage_names[s]);
        ensure_dir(stage_dir);
    }

    int total = codex->count;
    int rendered = 0;
    int skipped  = 0;

    printf(ANSI_GOLD "[>] Pipeline: %d entities x %d stages = %d renders"
           ANSI_RESET "\n", total, p->count, total * p->count);

#ifdef _OPENMP
    if (n_threads > 0) omp_set_num_threads(n_threads);
#else
    (void)n_threads;
#endif

    int i;
    #pragma omp parallel for schedule(dynamic, 1) reduction(+:rendered,skipped)
    for (i = 0; i < total; i++) {
        const Entity *e = &codex->entities[i];

        /* Skip check: test if first stage output exists */
        if (skip_existing && p->count > 0) {
            char safe_name[512];
            sanitize_name(e->name, safe_name, sizeof(safe_name));
            char check_path[1024];
            snprintf(check_path, sizeof(check_path), "%s%c%s%c%s.png",
                     base_output_dir, PATH_SEP, p->stage_names[0],
                     PATH_SEP, safe_name);
            struct stat st;
            if (stat(check_path, &st) == 0) {
                skipped++;
                continue;
            }
        }

        pipeline_execute(
            p, e->name, e->alpha, e->mu, e->eps, e->zoom,
            traj_iter, density_iter, density_w, density_h,
            base_output_dir
        );
        rendered++;

        #pragma omp critical
        {
            if (rendered % 50 == 0) {
                printf(ANSI_DIM "  [.] %d/%d rendered, %d skipped"
                       ANSI_RESET "\n", rendered, total, skipped);
            }
        }
    }

    printf(ANSI_GREEN "[+] Pipeline complete: %d rendered, %d skipped"
           ANSI_RESET "\n", rendered, skipped);
}
