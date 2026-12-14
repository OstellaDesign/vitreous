/*
 * ARMISTICE CODEX -- Entity query engine
 * Filter, group, sort, and search entities by coordinates, tags, names.
 * Built on top of forge_common.h Entity/Codex types.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_CODEX_H
#define ARMISTICE_CODEX_H

#include "forge_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════════════
 * QUERY RESULTS (caller must free with codex_results_free)
 * ═══════════════════════════════════════════════════════════════════════ */

typedef struct {
    int *indices;    /* indices into the parent Codex */
    int count;
} CodexResults;

void codex_results_free(CodexResults *r);

/* ═══════════════════════════════════════════════════════════════════════
 * FILTERING
 * ═══════════════════════════════════════════════════════════════════════ */

/* Filter by coordinate range */
CodexResults codex_filter_alpha(const Codex *c, double lo, double hi);
CodexResults codex_filter_mu(const Codex *c, double lo, double hi);
CodexResults codex_filter_eps(const Codex *c, double lo, double hi);

/* Filter by tag (exact match, case-insensitive) */
CodexResults codex_filter_tag(const Codex *c, const char *tag);

/* Filter by name substring (case-insensitive) */
CodexResults codex_filter_name(const Codex *c, const char *substring);

/* Filter by custom predicate */
typedef int (*EntityPredicate)(const Entity *e, void *user_data);
CodexResults codex_filter(const Codex *c, EntityPredicate pred, void *user_data);

/* ═══════════════════════════════════════════════════════════════════════
 * SORTING
 * ═══════════════════════════════════════════════════════════════════════ */

typedef enum {
    SORT_ALPHA, SORT_MU, SORT_EPS, SORT_NAME, SORT_TAG
} CodexSortKey;

/* Sort results in place (ascending) */
void codex_sort(const Codex *c, CodexResults *r, CodexSortKey key);

/* ═══════════════════════════════════════════════════════════════════════
 * NEAREST NEIGHBOR SEARCH
 * ═══════════════════════════════════════════════════════════════════════ */

/* Find k nearest entities to (alpha, mu, eps) in coordinate space.
 * Returns up to k results sorted by distance. */
CodexResults codex_nearest(const Codex *c, double alpha, double mu, double eps, int k);

/* Distance between two entities in coordinate space */
double codex_distance(const Entity *a, const Entity *b);

/* ═══════════════════════════════════════════════════════════════════════
 * GROUPING
 * ═══════════════════════════════════════════════════════════════════════ */

typedef struct {
    char key[64];        /* group key (tag name) */
    CodexResults members;
} CodexGroup;

typedef struct {
    CodexGroup *groups;
    int n_groups;
} CodexGrouping;

/* Group entities by tag */
CodexGrouping codex_group_by_tag(const Codex *c);
void codex_grouping_free(CodexGrouping *g);

/* ═══════════════════════════════════════════════════════════════════════
 * STATISTICS ON RESULTS
 * ═══════════════════════════════════════════════════════════════════════ */

/* Compute stats on a coordinate across a result set */
void codex_stats_alpha(const Codex *c, const CodexResults *r,
                       double *mean, double *var);
void codex_stats_mu(const Codex *c, const CodexResults *r,
                    double *mean, double *var);
void codex_stats_eps(const Codex *c, const CodexResults *r,
                     double *mean, double *var);

#ifdef __cplusplus
}
#endif

#endif /* ARMISTICE_CODEX_H */
