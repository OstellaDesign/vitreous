/*
 * RENDER PIPELINE -- Pipeline composition for multi-forge rendering.
 * One trajectory feeds multiple forge renderers without recomputation.
 *
 * Usage:
 *   RenderPipeline *p = pipeline_create();
 *   pipeline_add(p, "ore",   ore_render_stage);
 *   pipeline_add(p, "bloom", bloom_render_stage);
 *   pipeline_execute(p, "GOLD", alpha, mu, eps, zoom, ...);
 *   pipeline_free(p);
 *
 * Batch mode uses OpenMP to parallelize across entities.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef PIPELINE_H
#define PIPELINE_H

#include "forge_common.h"

#ifdef _WIN32
  #define EXPORT __declspec(dllexport)
#else
  #define EXPORT __attribute__((visibility("default")))
#endif

/* =========================================================================
 * STAGE FUNCTION SIGNATURE
 *
 * Each forge implements this signature to participate in the pipeline.
 * Receives pre-computed trajectory + density -- never recomputes.
 * ========================================================================= */

typedef void (*PipelineStage)(
    const char *entity_name,
    double alpha, double mu, double eps, double zoom,
    const double *xs, const double *ys, int n_pts,
    const float *density, int density_w, int density_h,
    const char *output_dir
);

/* =========================================================================
 * PIPELINE
 * ========================================================================= */

typedef struct {
    PipelineStage *stages;
    const char   **stage_names;
    int            count;
    int            capacity;
} RenderPipeline;

/* =========================================================================
 * API
 * ========================================================================= */

/*
 * Create an empty pipeline.
 */
EXPORT RenderPipeline *pipeline_create(void);

/*
 * Register a named forge stage. Stages execute in registration order.
 * The name string is NOT copied -- caller must ensure it persists.
 */
EXPORT void pipeline_add(RenderPipeline *p, const char *name, PipelineStage fn);

/*
 * Free the pipeline and its internal arrays.
 * Does NOT free the stage function pointers themselves.
 */
EXPORT void pipeline_free(RenderPipeline *p);

/*
 * Execute all pipeline stages for a single entity.
 *   1. Compute trajectory once (traj_iter iterations)
 *   2. Compute density once (density_iter iterations, density_w x density_h)
 *   3. Feed both to every registered stage
 *
 * Each stage receives its own subdirectory: {base_output_dir}/{stage_name}/
 */
EXPORT void pipeline_execute(
    RenderPipeline *p,
    const char *entity_name,
    double alpha, double mu, double eps, double zoom,
    int traj_iter, int density_iter, int density_w, int density_h,
    const char *base_output_dir
);

/*
 * Execute the pipeline for ALL entities in a codex.
 * Parallelizes across entities with OpenMP (n_threads).
 *
 * If skip_existing is nonzero, checks whether the FIRST stage's output
 * file exists for each entity and skips if present (resume support).
 */
EXPORT void pipeline_execute_batch(
    RenderPipeline *p,
    const Codex *codex,
    int traj_iter, int density_iter, int density_w, int density_h,
    const char *base_output_dir,
    int skip_existing,
    int n_threads
);

#endif /* PIPELINE_H */
