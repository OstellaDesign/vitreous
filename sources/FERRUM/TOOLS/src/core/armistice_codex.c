/*
 * ARMISTICE CODEX -- Implementation
 *
 * AUTHOR: Star Seeker
 */

#include "armistice_codex.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

/* ═══════════════════════════════════════════════════════════════════════
 * RESULTS
 * ═══════════════════════════════════════════════════════════════════════ */

void codex_results_free(CodexResults *r) {
    free(r->indices); r->indices = NULL; r->count = 0;
}

static CodexResults results_alloc(int capacity) {
    CodexResults r;
    r.indices = (int *)malloc(capacity * sizeof(int));
    r.count = 0;
    return r;
}

/* ═══════════════════════════════════════════════════════════════════════
 * FILTERING
 * ═══════════════════════════════════════════════════════════════════════ */

CodexResults codex_filter_alpha(const Codex *c, double lo, double hi) {
    CodexResults r = results_alloc(c->count);
    for (int i = 0; i < c->count; i++)
        if (c->entities[i].alpha >= lo && c->entities[i].alpha <= hi)
            r.indices[r.count++] = i;
    return r;
}

CodexResults codex_filter_mu(const Codex *c, double lo, double hi) {
    CodexResults r = results_alloc(c->count);
    for (int i = 0; i < c->count; i++)
        if (c->entities[i].mu >= lo && c->entities[i].mu <= hi)
            r.indices[r.count++] = i;
    return r;
}

CodexResults codex_filter_eps(const Codex *c, double lo, double hi) {
    CodexResults r = results_alloc(c->count);
    for (int i = 0; i < c->count; i++)
        if (c->entities[i].eps >= lo && c->entities[i].eps <= hi)
            r.indices[r.count++] = i;
    return r;
}

static int strcasecmp_safe(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int strcasestr_safe(const char *haystack, const char *needle) {
    if (!needle[0]) return 1;
    for (; *haystack; haystack++) {
        const char *h = haystack, *n = needle;
        while (*h && *n && tolower((unsigned char)*h) == tolower((unsigned char)*n)) {
            h++; n++;
        }
        if (!*n) return 1;
    }
    return 0;
}

CodexResults codex_filter_tag(const Codex *c, const char *tag) {
    CodexResults r = results_alloc(c->count);
    for (int i = 0; i < c->count; i++)
        if (strcasecmp_safe(c->entities[i].tag, tag) == 0)
            r.indices[r.count++] = i;
    return r;
}

CodexResults codex_filter_name(const Codex *c, const char *substring) {
    CodexResults r = results_alloc(c->count);
    for (int i = 0; i < c->count; i++)
        if (strcasestr_safe(c->entities[i].name, substring))
            r.indices[r.count++] = i;
    return r;
}

CodexResults codex_filter(const Codex *c, EntityPredicate pred, void *user_data) {
    CodexResults r = results_alloc(c->count);
    for (int i = 0; i < c->count; i++)
        if (pred(&c->entities[i], user_data))
            r.indices[r.count++] = i;
    return r;
}

/* ═══════════════════════════════════════════════════════════════════════
 * SORTING
 * ═══════════════════════════════════════════════════════════════════════ */

static const Codex *_sort_codex;
static int _sort_alpha(const void *a, const void *b) {
    double da = _sort_codex->entities[*(const int *)a].alpha;
    double db = _sort_codex->entities[*(const int *)b].alpha;
    return (da > db) - (da < db);
}
static int _sort_mu(const void *a, const void *b) {
    double da = _sort_codex->entities[*(const int *)a].mu;
    double db = _sort_codex->entities[*(const int *)b].mu;
    return (da > db) - (da < db);
}
static int _sort_eps(const void *a, const void *b) {
    double da = _sort_codex->entities[*(const int *)a].eps;
    double db = _sort_codex->entities[*(const int *)b].eps;
    return (da > db) - (da < db);
}
static int _sort_name(const void *a, const void *b) {
    return strcasecmp_safe(
        _sort_codex->entities[*(const int *)a].name,
        _sort_codex->entities[*(const int *)b].name);
}

void codex_sort(const Codex *c, CodexResults *r, CodexSortKey key) {
    _sort_codex = c;
    int (*cmp)(const void *, const void *) = NULL;
    switch (key) {
        case SORT_ALPHA: cmp = _sort_alpha; break;
        case SORT_MU:    cmp = _sort_mu;    break;
        case SORT_EPS:   cmp = _sort_eps;   break;
        case SORT_NAME:  cmp = _sort_name;  break;
        case SORT_TAG:   cmp = _sort_name;  break; /* fallback */
    }
    if (cmp) qsort(r->indices, r->count, sizeof(int), cmp);
}

/* ═══════════════════════════════════════════════════════════════════════
 * NEAREST NEIGHBOR
 * ═══════════════════════════════════════════════════════════════════════ */

double codex_distance(const Entity *a, const Entity *b) {
    double da = a->alpha - b->alpha;
    double dm = a->mu - b->mu;
    double de = a->eps - b->eps;
    return sqrt(da * da + dm * dm + de * de);
}

typedef struct { int idx; double dist; } DistPair;
static int distpair_cmp(const void *a, const void *b) {
    double da = ((const DistPair *)a)->dist;
    double db = ((const DistPair *)b)->dist;
    return (da > db) - (da < db);
}

CodexResults codex_nearest(const Codex *c, double alpha, double mu, double eps, int k) {
    Entity query = {0};
    query.alpha = alpha; query.mu = mu; query.eps = eps;

    DistPair *pairs = (DistPair *)malloc(c->count * sizeof(DistPair));
    for (int i = 0; i < c->count; i++) {
        pairs[i].idx = i;
        pairs[i].dist = codex_distance(&query, &c->entities[i]);
    }
    qsort(pairs, c->count, sizeof(DistPair), distpair_cmp);

    int actual = (k < c->count) ? k : c->count;
    CodexResults r = results_alloc(actual);
    for (int i = 0; i < actual; i++)
        r.indices[r.count++] = pairs[i].idx;
    free(pairs);
    return r;
}

/* ═══════════════════════════════════════════════════════════════════════
 * GROUPING
 * ═══════════════════════════════════════════════════════════════════════ */

CodexGrouping codex_group_by_tag(const Codex *c) {
    /* Collect unique tags */
    char tags[256][64];
    int n_tags = 0;

    for (int i = 0; i < c->count; i++) {
        int found = 0;
        for (int t = 0; t < n_tags; t++) {
            if (strcasecmp_safe(tags[t], c->entities[i].tag) == 0) {
                found = 1; break;
            }
        }
        if (!found && n_tags < 256) {
            strncpy(tags[n_tags], c->entities[i].tag, 63);
            tags[n_tags][63] = '\0';
            n_tags++;
        }
    }

    CodexGrouping g;
    g.n_groups = n_tags;
    g.groups = (CodexGroup *)calloc(n_tags, sizeof(CodexGroup));

    for (int t = 0; t < n_tags; t++) {
        strncpy(g.groups[t].key, tags[t], 63);
        g.groups[t].members = results_alloc(c->count);
        for (int i = 0; i < c->count; i++) {
            if (strcasecmp_safe(c->entities[i].tag, tags[t]) == 0)
                g.groups[t].members.indices[g.groups[t].members.count++] = i;
        }
    }
    return g;
}

void codex_grouping_free(CodexGrouping *g) {
    for (int i = 0; i < g->n_groups; i++)
        codex_results_free(&g->groups[i].members);
    free(g->groups); g->groups = NULL; g->n_groups = 0;
}

/* ═══════════════════════════════════════════════════════════════════════
 * STATISTICS
 * ═══════════════════════════════════════════════════════════════════════ */

void codex_stats_alpha(const Codex *c, const CodexResults *r, double *mean, double *var) {
    double s = 0, s2 = 0;
    for (int i = 0; i < r->count; i++) {
        double v = c->entities[r->indices[i]].alpha;
        s += v; s2 += v * v;
    }
    *mean = r->count > 0 ? s / r->count : 0;
    *var = r->count > 0 ? (s2 / r->count) - (*mean) * (*mean) : 0;
}

void codex_stats_mu(const Codex *c, const CodexResults *r, double *mean, double *var) {
    double s = 0, s2 = 0;
    for (int i = 0; i < r->count; i++) {
        double v = c->entities[r->indices[i]].mu;
        s += v; s2 += v * v;
    }
    *mean = r->count > 0 ? s / r->count : 0;
    *var = r->count > 0 ? (s2 / r->count) - (*mean) * (*mean) : 0;
}

void codex_stats_eps(const Codex *c, const CodexResults *r, double *mean, double *var) {
    double s = 0, s2 = 0;
    for (int i = 0; i < r->count; i++) {
        double v = c->entities[r->indices[i]].eps;
        s += v; s2 += v * v;
    }
    *mean = r->count > 0 ? s / r->count : 0;
    *var = r->count > 0 ? (s2 / r->count) - (*mean) * (*mean) : 0;
}
