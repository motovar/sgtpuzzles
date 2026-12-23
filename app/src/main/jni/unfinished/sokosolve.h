/*
 * sokosolve.h: the solver behind "Show next step" of Sokoban.
 *
 * It is included by sokoban.c (all functions are static) and by the test
 * programs.  It works on the grid of a game state (the characters of
 * sokoban.c, without the player) and the position of the player, and
 * returns the whole way to the end of the level as a string of steps
 * ('4' left, '8' up, '6' right, '2' down; a step into a barrel pushes it).
 *
 * The search is over pushes (what the player does between two pushes is
 * found by a walk at the end):
 *
 *  - best-first with the key  pushes + weight * estimate  (a greedy search
 *    with a bit of A*), the newest of equal keys first;
 *  - the estimate is the sum of the pushes that every barrel needs to reach
 *    the nearest goal (found with pulls from the goals), refined when a
 *    state is taken from the queue by the cheapest way of giving every
 *    barrel a goal of its own (the Hungarian method);
 *  - squares that a barrel can never leave towards a goal (dead squares)
 *    are never pushed onto, and a push that freezes a barrel somewhere
 *    (against walls and other frozen barrels, in both directions) is
 *    dropped;
 *  - a state is the barrels, the pits that are filled and the part of the
 *    level that the player can walk about in (its smallest square), and a
 *    state that has been expanded is never expanded again;
 *  - the work is limited by time and by memory.  A search that ends because
 *    nothing is left to try has proved that the position cannot be solved
 *    (the cuts are exact), so the player is told so.
 *
 * Levels with spare barrels, spare goals or pits (the pits are goals that
 * take one barrel and become floor, deep pits take any number) are searched
 * too; there the cuts are made when a state is taken from the queue and
 * count the barrels that are lost.
 */

#ifndef SOKOSOLVE_H
#define SOKOSOLVE_H

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SKS_SOLVED      0
#define SKS_UNSOLVABLE  1               /* the search ran to its end: no way */
#define SKS_GAVEUP      2               /* out of time or memory */
#define SKS_COMPLETE    3               /* nothing to push: any step ends the level */

#define SKS_INF         (1 << 26)
#define SKS_MATCH_MAX   80              /* the matching is made up to this many barrels */
#define SKS_PD_MAX      (12 << 20)      /* entries of the table of the distances to every goal */

/* switches for the tests (they make the cuts weaker: the answers stay right) */
static int sks_dbg_nofreeze = 0, sks_dbg_nodead = 0;

typedef struct sks_stats {
    long pops, generated, closed, refined, dead, frozen, dups;
    int pushes, steps, standard, matching;
    double seconds;
    size_t bytes;
} sks_stats;

/* ---------------------------------------------------------------------- */
/* a set of 64-bit keys (hashes; no key is stored twice, 0 is not a key)  */

typedef struct sks_set {
    unsigned long long *t;
    size_t cap, count;
} sks_set;

static void sks_set_free(sks_set *s)
{
    free(s->t);
    s->t = NULL;
    s->cap = s->count = 0;
}

static bool sks_set_init(sks_set *s, size_t cap)
{
    s->t = (unsigned long long *)calloc(cap, sizeof(unsigned long long));
    s->cap = s->t ? cap : 0;
    s->count = 0;
    return s->t != NULL;
}

static size_t sks_set_slot(unsigned long long k, size_t mask)
{
    return (size_t)(k ^ (k >> 31)) & mask;
}

static bool sks_set_has(const sks_set *s, unsigned long long k)
{
    size_t m = s->cap - 1, i;
    if (!k) k = 1;
    for (i = sks_set_slot(k, m); s->t[i]; i = (i + 1) & m)
        if (s->t[i] == k) return true;
    return false;
}

/* 1: added, 0: it was there, -1: out of memory */
static int sks_set_add(sks_set *s, unsigned long long k)
{
    size_t m, i;
    if (!k) k = 1;
    if ((s->count + 1) * 2 > s->cap) {
        size_t ncap = s->cap * 2, j, q;
        unsigned long long *nt = (unsigned long long *)calloc(ncap, sizeof *nt);
        if (!nt) return -1;
        for (j = 0; j < s->cap; j++) {
            if (!s->t[j]) continue;
            for (q = sks_set_slot(s->t[j], ncap - 1); nt[q]; q = (q + 1) & (ncap - 1));
            nt[q] = s->t[j];
        }
        free(s->t);
        s->t = nt;
        s->cap = ncap;
    }
    m = s->cap - 1;
    for (i = sks_set_slot(k, m); s->t[i]; i = (i + 1) & m)
        if (s->t[i] == k) return 0;
    s->t[i] = k;
    s->count++;
    return 1;
}

/* ---------------------------------------------------------------------- */
/* the level: squares, distances                                          */

typedef struct sks_prob {
    int w, h, n;
    unsigned char *kind;        /* 0 wall, 1 floor, 2 pit, 3 deep pit */
    unsigned char *tgt;         /* a target square */
    unsigned char *alive;       /* a lone barrel here can be pushed to a goal */
    int *nbr;                   /* 4 per square: left, up, right, down; -1 outside */
    int *dmin;                  /* pushes to the nearest goal (SKS_INF: dead square) */
    int *ddeep;                 /* pushes to the nearest deep pit (SKS_INF: none) */
    int nb0, ntgt, npit, ndeep; /* barrels at the start, targets, pits, deep pits */
    int *pitcell, *pitno;       /* the pits; the number of the pit on a square or -1 */
    int ng, *gcell;             /* goals for one barrel: the targets, then the pits */
    int *pd;                    /* pd[g*n+c]: pushes from c to goal g (or NULL) */
    unsigned long long *zb, *zf, *zq;   /* keys: barrel, filled pit, player square */
    int pw;                     /* words of the flags of the filled pits */
    bool standard;              /* as many barrels as targets, no pits */
} sks_prob;

static void sks_prob_free(sks_prob *P)
{
    if (!P) return;
    free(P->kind); free(P->tgt); free(P->alive); free(P->nbr); free(P->dmin);
    free(P->ddeep); free(P->pitcell); free(P->pitno); free(P->gcell); free(P->pd);
    free(P->zb); free(P->zf); free(P->zq);
    free(P);
}

/* pushes each square needs to bring a barrel to one of the seed squares:
 * pulls from the seeds (a barrel at x is pushed to y when the player can
 * stand on the square behind x); pits count as floor here (they are
 * filled by a barrel and then they are) */
static void sks_back_bfs(const sks_prob *P, const int *seed, int nseed,
                         int *dist, int *q)
{
    int n = P->n, qh = 0, qt = 0, i, d;
    for (i = 0; i < n; i++) dist[i] = SKS_INF;
    for (i = 0; i < nseed; i++)
        if (dist[seed[i]] == SKS_INF) { dist[seed[i]] = 0; q[qt++] = seed[i]; }
    while (qh < qt) {
        int y = q[qh++];
        for (d = 0; d < 4; d++) {
            int x = P->nbr[y*4 + (d ^ 2)], p;
            if (x < 0 || P->kind[x] == 0 || P->kind[x] == 3 ||
                dist[x] != SKS_INF) continue;
            p = P->nbr[x*4 + (d ^ 2)];
            if (p < 0 || P->kind[p] == 0 || P->kind[p] == 3) continue;
            dist[x] = dist[y] + 1;
            q[qt++] = x;
        }
    }
}

static unsigned long long sks_rand64(unsigned long long *s)
{
    unsigned long long x = *s;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    *s = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static sks_prob *sks_prob_new(const unsigned char *grid, int w, int h)
{
    sks_prob *P = (sks_prob *)calloc(1, sizeof *P);
    int n = w * h, c, g, k, *q = NULL, *seed = NULL;
    unsigned long long rs = 0x9E3779B97F4A7C15ULL;
    bool ok = P != NULL;

    if (!ok) return NULL;
    P->w = w; P->h = h; P->n = n;
    P->kind = (unsigned char *)malloc(n);
    P->tgt = (unsigned char *)calloc(n, 1);
    P->alive = (unsigned char *)calloc(n, 1);
    P->nbr = (int *)malloc(sizeof(int) * 4 * n);
    P->dmin = (int *)malloc(sizeof(int) * n);
    P->ddeep = (int *)malloc(sizeof(int) * n);
    P->pitno = (int *)malloc(sizeof(int) * n);
    P->zb = (unsigned long long *)malloc(sizeof(unsigned long long) * n);
    P->zf = (unsigned long long *)malloc(sizeof(unsigned long long) * n);
    P->zq = (unsigned long long *)malloc(sizeof(unsigned long long) * n);
    q = (int *)malloc(sizeof(int) * n);
    seed = (int *)malloc(sizeof(int) * n);
    if (!P->kind || !P->tgt || !P->alive || !P->nbr || !P->dmin || !P->ddeep ||
        !P->pitno || !P->zb || !P->zf || !P->zq || !q || !seed) {
        ok = false;
        goto out;
    }

    for (c = 0; c < n; c++) {
        int v = grid[c];
        P->kind[c] = (v == WALL || v == INITIAL) ? 0 : v == PIT ? 2 :
                     v == DEEP_PIT ? 3 : 1;
        P->pitno[c] = -1;
        if (P->kind[c] == 1) {
            if (IS_ON_TARGET(v)) { P->tgt[c] = 1; P->ntgt++; }
            if (IS_BARREL(v)) P->nb0++;
        } else if (P->kind[c] == 2) P->npit++;
        else if (P->kind[c] == 3) P->ndeep++;
        P->zb[c] = sks_rand64(&rs);
        P->zf[c] = sks_rand64(&rs);
        P->zq[c] = sks_rand64(&rs);
        P->nbr[c*4 + 0] = c % w > 0 ? c - 1 : -1;
        P->nbr[c*4 + 1] = c / w > 0 ? c - w : -1;
        P->nbr[c*4 + 2] = c % w < w - 1 ? c + 1 : -1;
        P->nbr[c*4 + 3] = c / w < h - 1 ? c + w : -1;
    }
    P->pw = (P->npit + 31) / 32;
    P->standard = P->nb0 == P->ntgt && P->npit == 0 && P->ndeep == 0;

    P->ng = P->ntgt + P->npit;
    P->gcell = (int *)malloc(sizeof(int) * (P->ng + 1));
    P->pitcell = (int *)malloc(sizeof(int) * (P->npit + 1));
    if (!P->gcell || !P->pitcell) { ok = false; goto out; }
    g = k = 0;
    for (c = 0; c < n; c++) if (P->tgt[c]) P->gcell[g++] = c;
    for (c = 0; c < n; c++) if (P->kind[c] == 2) {
        P->gcell[g++] = c;
        P->pitno[c] = k;
        P->pitcell[k++] = c;
    }

    /* dead squares: no goal can be reached */
    k = 0;
    for (c = 0; c < n; c++)
        if (P->tgt[c] || P->kind[c] == 2 || P->kind[c] == 3) seed[k++] = c;
    sks_back_bfs(P, seed, k, P->dmin, q);
    for (c = 0; c < n; c++) P->alive[c] = P->dmin[c] < SKS_INF;
    k = 0;
    for (c = 0; c < n; c++) if (P->kind[c] == 3) seed[k++] = c;
    sks_back_bfs(P, seed, k, P->ddeep, q);

    /* the pushes to every goal (for the matching) */
    if (P->ng > 0 && (double)P->ng * n <= (double)SKS_PD_MAX) {
        P->pd = (int *)malloc(sizeof(int) * (size_t)P->ng * n);
        if (P->pd)
            for (g = 0; g < P->ng; g++)
                sks_back_bfs(P, &P->gcell[g], 1, P->pd + (size_t)g * n, q);
    }

  out:
    free(q);
    free(seed);
    if (!ok) { sks_prob_free(P); return NULL; }
    return P;
}

/* ---------------------------------------------------------------------- */
/* working memory of the search and the cuts                              */

typedef struct sks_ctx {
    const sks_prob *P;
    int nbx;                    /* most barrels in a state */
    unsigned char *occ;         /* a barrel stands here (the state at hand) */
    unsigned char *fil;         /* this pit is filled */
    unsigned char *vis;         /* freeze check: on the path */
    unsigned char *cmark;
    int *cq;
    int *reach, stamp;          /* the squares the player can reach: reach[c] == stamp */
    int *queue, *par;
    bool nodead;                /* the freeze check does not use dead squares */
    /* the matching */
    int *rows, *colg, *cost, *hp, *way;
    long long *hu, *hv, *minv;
    char *used;
    size_t costcap;
} sks_ctx;

static void sks_ctx_free(sks_ctx *X)
{
    free(X->occ); free(X->fil); free(X->vis); free(X->cmark); free(X->cq);
    free(X->reach); free(X->queue); free(X->par);
    free(X->rows); free(X->colg); free(X->cost); free(X->hp); free(X->way);
    free(X->hu); free(X->hv); free(X->minv); free(X->used);
    memset(X, 0, sizeof *X);
}

static bool sks_ctx_init(sks_ctx *X, const sks_prob *P)
{
    int n = P->n, nb = P->nb0 + 2;
    memset(X, 0, sizeof *X);
    X->P = P;
    X->nbx = P->nb0;
    X->occ = (unsigned char *)calloc(n, 1);
    X->fil = (unsigned char *)calloc(n, 1);
    X->vis = (unsigned char *)calloc(n, 1);
    X->cmark = (unsigned char *)calloc(n, 1);
    X->cq = (int *)malloc(sizeof(int) * nb);
    X->reach = (int *)calloc(n, sizeof(int));
    X->queue = (int *)malloc(sizeof(int) * n);
    X->par = (int *)malloc(sizeof(int) * n);
    if (!X->occ || !X->fil || !X->vis || !X->cmark || !X->cq || !X->reach ||
        !X->queue || !X->par) {
        sks_ctx_free(X);
        return false;
    }
    X->stamp = 0;
    return true;
}

/* ---- freeze deadlocks: a barrel that can never move again --------------- */

static bool sks_frozen(sks_ctx *X, int c, int depth);

static bool sks_cell_blocked(sks_ctx *X, int x, int depth)
{
    if (x < 0 || X->P->kind[x] == 0) return true;
    if (!X->occ[x]) return false;
    if (X->vis[x]) return true;       /* a barrel that is being looked at */
    return sks_frozen(X, x, depth + 1);
}

static bool sks_axis_blocked(sks_ctx *X, int c, int axis, int depth)
{
    const sks_prob *P = X->P;
    int a = P->nbr[c*4 + axis], b = P->nbr[c*4 + axis + 2];
    if (a < 0 || b < 0 || P->kind[a] == 0 || P->kind[b] == 0) return true;
    if (!X->nodead && !P->alive[a] && !P->alive[b]) return true;
    return sks_cell_blocked(X, a, depth) || sks_cell_blocked(X, b, depth);
}

static bool sks_frozen(sks_ctx *X, int c, int depth)
{
    bool r;
    if (depth > 60) return false;
    X->vis[c] = 1;
    r = sks_axis_blocked(X, c, 0, depth) && sks_axis_blocked(X, c, 1, depth);
    X->vis[c] = 0;
    return r;
}

/* a barrel has just been pushed onto t (X->occ is the state after the
 * push): is there a barrel now that is frozen and not on a target? */
static bool sks_deadlock_at(sks_ctx *X, int t)
{
    const sks_prob *P = X->P;
    int qh = 0, qt = 0, k, d;
    bool dead = false;
    if (!sks_frozen(X, t, 0)) return false;
    if (!P->tgt[t]) return true;
    /* on a target: the barrels that touch it may be frozen with it */
    X->cq[qt++] = t;
    X->cmark[t] = 1;
    while (qh < qt && !dead) {
        int y = X->cq[qh++];
        if (!P->tgt[y] && sks_frozen(X, y, 0)) { dead = true; break; }
        for (d = 0; d < 4; d++) {
            int z = P->nbr[y*4 + d];
            if (z >= 0 && X->occ[z] && !X->cmark[z] && qt < X->nbx + 1) {
                X->cmark[z] = 1;
                X->cq[qt++] = z;
            }
        }
    }
    for (k = 0; k < qt; k++) X->cmark[X->cq[k]] = 0;
    return dead;
}

/* ---- the matching of barrels to goals (Hungarian method) ---------------- */

/* cost[(i-1)*C + (j-1)], R <= C; the cost of the cheapest assignment */
static long long sks_hungarian(sks_ctx *X, int R, int C)
{
    int i, j, i0, j0, j1;
    const int *a = X->cost;
    long long *u = X->hu, *v = X->hv, *minv = X->minv;
    int *p = X->hp, *way = X->way;
    char *used = X->used;
    const long long BIG = 1LL << 60;

    for (j = 0; j <= C; j++) { v[j] = 0; p[j] = 0; way[j] = 0; }
    for (i = 0; i <= R; i++) u[i] = 0;
    for (i = 1; i <= R; i++) {
        p[0] = i;
        j0 = 0;
        for (j = 0; j <= C; j++) { minv[j] = BIG; used[j] = 0; }
        do {
            long long delta = BIG;
            used[j0] = 1;
            i0 = p[j0];
            j1 = 0;
            for (j = 1; j <= C; j++) {
                if (used[j]) continue;
                {
                    long long cur = (long long)a[(size_t)(i0 - 1) * C + (j - 1)] - u[i0] - v[j];
                    if (cur < minv[j]) { minv[j] = cur; way[j] = j0; }
                    if (minv[j] < delta) { delta = minv[j]; j1 = j; }
                }
            }
            for (j = 0; j <= C; j++) {
                if (used[j]) { u[p[j]] += delta; v[j] -= delta; }
                else minv[j] -= delta;
            }
            j0 = j1;
        } while (p[j0] != 0);
        do {
            j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0);
    }
    return -v[0];
}

/* the least pushes that give every barrel (of those that are not dead) a
 * goal of its own, or SKS_INF when it cannot be done */
static long long sks_match(sks_ctx *X, const int *b, int nb, const unsigned char *pitfil_unused)
{
    const sks_prob *P = X->P;
    int n = P->n, R = 0, C = 0, i, j, g, CC;
    long long r;
    (void)pitfil_unused;
    for (i = 0; i < nb; i++)
        if (P->dmin[b[i]] < SKS_INF) X->rows[R++] = b[i];
    if (R == 0) return 0;
    for (g = 0; g < P->ng; g++) {
        int c = P->gcell[g];
        if (P->kind[c] == 2 && X->fil[c]) continue;     /* a filled pit is floor */
        X->colg[C++] = g;
    }
    CC = C + (P->ndeep ? R : 0);
    if (CC == 0) return 0;
    if (R <= CC) {
        for (i = 0; i < R; i++)
            for (j = 0; j < CC; j++)
                X->cost[(size_t)i * CC + j] = j < C ?
                    P->pd[(size_t)X->colg[j] * n + X->rows[i]] : P->ddeep[X->rows[i]];
        r = sks_hungarian(X, R, CC);
    } else {
        for (j = 0; j < CC; j++)
            for (i = 0; i < R; i++)
                X->cost[(size_t)j * R + i] = P->pd[(size_t)X->colg[j] * n + X->rows[i]];
        r = sks_hungarian(X, CC, R);
    }
    return r;
}

static bool sks_match_prepare(sks_ctx *X)
{
    const sks_prob *P = X->P;
    size_t R = (size_t)P->nb0 + 1, C = (size_t)P->ng + (P->ndeep ? R : 0) + R + 1;
    X->costcap = R * C;
    X->rows = (int *)malloc(sizeof(int) * R);
    X->colg = (int *)malloc(sizeof(int) * C);
    X->cost = (int *)malloc(sizeof(int) * X->costcap);
    X->hp = (int *)malloc(sizeof(int) * C);
    X->way = (int *)malloc(sizeof(int) * C);
    X->hu = (long long *)malloc(sizeof(long long) * (C + 1));
    X->hv = (long long *)malloc(sizeof(long long) * (C + 1));
    X->minv = (long long *)malloc(sizeof(long long) * (C + 1));
    X->used = (char *)malloc(C + 1);
    return X->rows && X->colg && X->cost && X->hp && X->way && X->hu &&
           X->hv && X->minv && X->used;
}

/* ---------------------------------------------------------------------- */
/* the search                                                              */

typedef struct sks_item {
    long long key;
    int idx, flags;
} sks_item;

static void sks_heap_push(sks_item *hp, size_t *hn, sks_item it)
{
    size_t i = (*hn)++;
    while (i > 0) {
        size_t pa = (i - 1) / 2;
        if (hp[pa].key <= it.key) break;
        hp[i] = hp[pa];
        i = pa;
    }
    hp[i] = it;
}

static sks_item sks_heap_pop(sks_item *hp, size_t *hn)
{
    sks_item top = hp[0], last = hp[--(*hn)];
    size_t i = 0, n = *hn;
    while (1) {
        size_t c = 2 * i + 1;
        if (c >= n) break;
        if (c + 1 < n && hp[c + 1].key < hp[c].key) c++;
        if (hp[c].key >= last.key) break;
        hp[i] = hp[c];
        i = c;
    }
    if (n) hp[i] = last;
    return top;
}

static bool sks_grow(void **p, size_t *cap, size_t need, size_t elem)
{
    size_t ncap;
    void *np;
    if (need <= *cap) return true;
    ncap = *cap ? *cap * 2 : 1024;
    while (ncap < need) ncap *= 2;
    np = realloc(*p, ncap * elem);
    if (!np) return false;
    *p = np;
    *cap = ncap;
    return true;
}

static long long sks_key(long long f, int idx)
{
    return (f << 32) | (long long)(0xFFFFFFFFu - (unsigned)idx);
}

/* the squares the player can reach from pp; returns the smallest */
static int sks_flood(sks_ctx *X, int pp)
{
    const sks_prob *P = X->P;
    int qh = 0, qt = 0, d, canon = pp;
    X->stamp++;
    X->reach[pp] = X->stamp;
    X->queue[qt++] = pp;
    while (qh < qt) {
        int c = X->queue[qh++];
        if (c < canon) canon = c;
        for (d = 0; d < 4; d++) {
            int z = P->nbr[c*4 + d];
            if (z < 0 || X->reach[z] == X->stamp || X->occ[z]) continue;
            if (P->kind[z] == 0 || P->kind[z] == 3 ||
                (P->kind[z] == 2 && !X->fil[z])) continue;
            X->reach[z] = X->stamp;
            X->queue[qt++] = z;
        }
    }
    return canon;
}

static const char sks_dirch[4] = { '4', '8', '6', '2' };

/* the steps of the player for the pushes px[i] (the square of the barrel)
 * and pd[i] (the direction), starting from the level at the start */
static char *sks_make_plan(sks_ctx *X, const int *barrels, int nb, int pl0,
                           const int *pxs, const int *pds, int npush, int *len)
{
    const sks_prob *P = X->P;
    int n = P->n, i, k, d, pl = pl0, cap = npush * 8 + 64, l = 0;
    char *out = (char *)malloc(cap);
    unsigned char *seen = (unsigned char *)calloc(n, 1);

    if (!out || !seen) { free(out); free(seen); return NULL; }
    memset(X->occ, 0, n);
    memset(X->fil, 0, n);
    for (i = 0; i < nb; i++) X->occ[barrels[i]] = 1;
    for (i = 0; i < npush; i++) {
        int x = pxs[i], dir = pds[i], t = P->nbr[x*4 + dir];
        int from = P->nbr[x*4 + (dir ^ 2)], qh = 0, qt = 0, steps = 0;
        if (pl != from) {
            /* walk from pl to from */
            memset(seen, 0, n);
            X->queue[qt++] = pl;
            seen[pl] = 1;
            X->par[pl] = -1;
            while (qh < qt && !seen[from]) {
                int c = X->queue[qh++];
                for (d = 0; d < 4; d++) {
                    int z = P->nbr[c*4 + d];
                    if (z < 0 || seen[z] || X->occ[z]) continue;
                    if (P->kind[z] == 0 || P->kind[z] == 3 ||
                        (P->kind[z] == 2 && !X->fil[z])) continue;
                    seen[z] = 1;
                    X->par[z] = c * 4 + d;
                    X->queue[qt++] = z;
                }
            }
            if (!seen[from]) { free(out); free(seen); return NULL; }
            /* the steps, backwards */
            for (k = from; k != pl; k = X->par[k] / 4) steps++;
            if (l + steps + 2 > cap) {
                char *no;
                cap = (l + steps + 2) * 2;
                no = (char *)realloc(out, cap);
                if (!no) { free(out); free(seen); return NULL; }
                out = no;
            }
            k = from;
            {
                int pos = l + steps;
                while (k != pl) {
                    out[--pos] = sks_dirch[X->par[k] % 4];
                    k = X->par[k] / 4;
                }
            }
            l += steps;
        }
        if (l + 2 > cap) {
            char *no;
            cap = (l + 2) * 2;
            no = (char *)realloc(out, cap);
            if (!no) { free(out); free(seen); return NULL; }
            out = no;
        }
        out[l++] = sks_dirch[dir];
        /* the push */
        X->occ[x] = 0;
        if (P->kind[t] == 1 || (P->kind[t] == 2 && X->fil[t])) X->occ[t] = 1;
        else if (P->kind[t] == 2) X->fil[t] = 1;
        pl = x;
    }
    out[l] = '\0';
    *len = l;
    free(seen);
    return out;
}


/* the records of the generated states: the one they come from, the push
 * (square * 4 + direction), the pushes so far, the estimate, and the number
 * of the state that was kept when it was expanded */
typedef struct sks_recs {
    int *par, *mv, *g, *h, *cl;
    size_t n, cap;
} sks_recs;

static void sks_recs_free(sks_recs *R)
{
    free(R->par); free(R->mv); free(R->g); free(R->h); free(R->cl);
    memset(R, 0, sizeof *R);
}

static bool sks_recs_reserve(sks_recs *R, size_t need)
{
    size_t ncap;
    int *a;
    if (need <= R->cap) return true;
    ncap = R->cap ? R->cap * 2 : 1024;
    while (ncap < need) ncap *= 2;
#define SKS_RGROW(f) \
    a = (int *)realloc(R->f, ncap * sizeof(int)); \
    if (!a) return false; \
    R->f = a;
    SKS_RGROW(par) SKS_RGROW(mv) SKS_RGROW(g) SKS_RGROW(h) SKS_RGROW(cl)
#undef SKS_RGROW
    R->cap = ncap;
    return true;
}

/*
 * The plan from a position.  grid: the squares as in a game state (no
 * player in it), (px, py) the player.  seconds, maxbytes: the limits;
 * weight: the weight of the estimate in the key (4); matching: refine the
 * estimate (1).  Returns the steps in a string that has to be freed, or NULL
 * (status SKS_UNSOLVABLE, SKS_GAVEUP; SKS_COMPLETE with an empty string
 * "" when the level is complete already).
 */
static char *sks_solve(const unsigned char *grid, int w, int h, int px, int py,
                       double seconds, size_t maxbytes, int weight, int matching,
                       int *status, sks_stats *stt)
{
    sks_prob *P = NULL;
    sks_ctx X;
    sks_stats st;
    sks_set gen, closed;
    sks_item *heap = NULL;
    sks_recs R;
    size_t hn = 0, hcap = 0, ncl = 0, cpcap = 0, maxrec;
    int *cpool = NULL, *cur = NULL, *rootb = NULL, *pxs = NULL, *pds = NULL;
    unsigned int *curfil = NULL;
    int n = w * h, nbx = 0, slen = 0, pl0, i, d, nroot = 0, pit;
    char *plan = NULL;
    clock_t t0 = clock();
    bool ctx_ok = false, gen_ok = false, cl_ok = false, matching_ok = false;
    bool stop = false;
    long pops = 0;
    int rstatus = SKS_GAVEUP;

    memset(&R, 0, sizeof R);
    memset(&st, 0, sizeof st);
    *status = SKS_GAVEUP;
    if (w < 1 || h < 1 || px < 0 || py < 0 || px >= w || py >= h) goto out;
    P = sks_prob_new(grid, w, h);
    if (!P) goto out;
    if (!sks_ctx_init(&X, P)) goto out;
    ctx_ok = true;
    nbx = P->nb0;
    slen = 1 + nbx + P->pw;
    st.standard = P->standard;
    pl0 = py * w + px;
    maxrec = maxbytes / 64;

    /* the level may be complete already */
    {
        int on = 0;
        for (i = 0; i < n; i++)
            if (P->kind[i] == 1 && P->tgt[i] && IS_BARREL(grid[i])) on++;
        if (P->nb0 - on == 0 || (P->ndeep == 0 && P->ntgt - on + P->npit == 0)) {
            plan = (char *)calloc(1, 1);
            rstatus = plan ? SKS_COMPLETE : SKS_GAVEUP;
            goto out;
        }
    }

    cur = (int *)malloc(sizeof(int) * (nbx + 2));
    rootb = (int *)malloc(sizeof(int) * (nbx + 2));
    curfil = (unsigned int *)calloc(P->pw + 1, sizeof(unsigned int));
    if (!cur || !rootb || !curfil) goto out;
    for (i = 0; i < n; i++)
        if (P->kind[i] == 1 && IS_BARREL(grid[i])) rootb[nroot++] = i;

    matching_ok = matching && P->pd && nbx <= SKS_MATCH_MAX && P->ng > 0 &&
                  sks_match_prepare(&X);
    st.matching = matching_ok;
    X.nodead = !P->standard;

    gen_ok = sks_set_init(&gen, 1 << 12);
    cl_ok = sks_set_init(&closed, 1 << 12);
    if (!gen_ok || !cl_ok) goto out;

    /* the cuts that can be made at once, on the barrels of the start */
    if (P->standard) {
        bool dead = false;
        for (i = 0; i < nroot; i++) X.occ[rootb[i]] = 1;
        for (i = 0; i < nroot && !dead; i++) {
            int c = rootb[i];
            if (!P->tgt[c] && (!P->alive[c] || sks_frozen(&X, c, 0))) dead = true;
            else if (P->tgt[c] && sks_deadlock_at(&X, c)) dead = true;
        }
        for (i = 0; i < nroot; i++) X.occ[rootb[i]] = 0;
        if (dead) { rstatus = SKS_UNSOLVABLE; goto out; }
    }

    /* record 0: the start */
    {
        long hs0 = 0;
        unsigned long long hk = 0;
        sks_item it;
        for (i = 0; i < nroot; i++) {
            if (P->dmin[rootb[i]] < SKS_INF) hs0 += P->dmin[rootb[i]];
            hk ^= P->zb[rootb[i]];
        }
        if (!sks_recs_reserve(&R, 1)) goto out;
        R.par[0] = -1; R.mv[0] = -1; R.g[0] = 0; R.h[0] = (int)hs0; R.cl[0] = -1;
        R.n = 1;
        if (sks_set_add(&gen, hk ^ P->zq[pl0]) < 0) goto out;
        if (!sks_grow((void **)&heap, &hcap, 1, sizeof(sks_item))) goto out;
        it.key = sks_key((long long)hs0 * weight, 0);
        it.idx = 0;
        it.flags = 0;
        sks_heap_push(heap, &hn, it);
    }

    while (hn > 0) {
        sks_item it = sks_heap_pop(heap, &hn);
        int r = it.idx, curn = 0, pp, canon, nfilled = 0;
        unsigned long long hk = 0;
        int nbar, ontgt, unfilled;
        bool filled_state = false;

        pops++;
        if ((pops & 63) == 0) {
            size_t used = R.cap * 5 * sizeof(int) + hcap * sizeof(sks_item) +
                          cpcap * sizeof(int) + (gen.cap + closed.cap) * sizeof(unsigned long long);
            if ((double)(clock() - t0) / CLOCKS_PER_SEC > seconds || used > maxbytes) {
                stop = true;
                break;
            }
        }

        /* the state of the record: barrels (sorted), filled pits, the player */
        if (r == 0) {
            memcpy(cur, rootb, sizeof(int) * nroot);
            curn = nroot;
            memset(curfil, 0, sizeof(unsigned int) * (P->pw + 1));
            pp = pl0;
        } else {
            const int *ps = cpool + (size_t)R.cl[R.par[r]] * slen;
            int x = R.mv[r] >> 2, dd = R.mv[r] & 3, t = P->nbr[x*4 + dd], k;
            bool placed = false, in = false;
            if (P->pw) memcpy(curfil, ps + 1 + nbx, sizeof(unsigned int) * P->pw);
            if (P->kind[t] == 2) {
                int pno = P->pitno[t];
                if ((curfil[pno >> 5] >> (pno & 31)) & 1) placed = true;
                else curfil[pno >> 5] |= 1u << (pno & 31);
            } else if (P->kind[t] == 1) placed = true;
            for (k = 0; k < ps[0]; k++) {
                int c = ps[1 + k];
                if (c == x) continue;
                if (placed && !in && t < c) { cur[curn++] = t; in = true; }
                cur[curn++] = c;
            }
            if (placed && !in) cur[curn++] = t;
            pp = x;
        }

        /* the board of this state */
        for (i = 0; i < curn; i++) { X.occ[cur[i]] = 1; hk ^= P->zb[cur[i]]; }
        for (pit = 0; pit < P->npit; pit++)
            if ((curfil[pit >> 5] >> (pit & 31)) & 1) {
                X.fil[P->pitcell[pit]] = 1;
                hk ^= P->zf[P->pitcell[pit]];
                nfilled++;
                filled_state = true;
            }
        canon = sks_flood(&X, pp);
        hk ^= P->zq[canon];

        if (sks_set_has(&closed, hk)) { st.dups++; goto next; }

        nbar = curn;
        ontgt = 0;
        for (i = 0; i < curn; i++) if (P->tgt[cur[i]]) ontgt++;
        unfilled = P->npit - nfilled;

        /* levels with spare barrels or goals, pits: barrels that are lost */
        if (!P->standard) {
            int lost = 0, freeb = nbar - ontgt, freeg = P->ntgt - ontgt + unfilled;
            for (i = 0; i < curn; i++) {
                int c = cur[i];
                if (!P->tgt[c] && (!P->alive[c] || sks_frozen(&X, c, 0))) lost++;
            }
            if (lost > 0 && (P->ndeep > 0 || freeb - lost < freeg)) { st.dead++; goto next; }
        }

        /* the refined estimate: when it is worse than the next in the queue,
         * wait for the turn */
        if (matching_ok && !(it.flags & 1)) {
            long long m = sks_match(&X, cur, curn, NULL);
            st.refined++;
            if (m >= SKS_INF) { st.dead++; goto next; }
            {
                long long nk = sks_key((long long)R.g[r] + (long long)weight * m, r);
                if (hn > 0 && nk > heap[0].key) {
                    sks_item re;
                    re.key = nk; re.idx = r; re.flags = 1;
                    if (!sks_grow((void **)&heap, &hcap, hn + 1, sizeof(sks_item))) { stop = true; goto next; }
                    sks_heap_push(heap, &hn, re);
                    goto next;
                }
            }
        }

        if (sks_set_add(&closed, hk) < 0) { stop = true; goto next; }
        st.closed++;
        /* keep the state: the barrels and the pits that are filled */
        {
            int *dst;
            if (!sks_grow((void **)&cpool, &cpcap, (ncl + 1) * (size_t)slen, sizeof(int))) { stop = true; goto next; }
            dst = cpool + ncl * (size_t)slen;
            dst[0] = curn;
            memcpy(dst + 1, cur, sizeof(int) * curn);
            if (P->pw) memcpy(dst + 1 + nbx, curfil, sizeof(unsigned int) * P->pw);
            R.cl[r] = (int)ncl++;
        }

        /* the pushes */
        {
            int hs = R.h[r], g0 = R.g[r], bi;
            unsigned long long hbase = hk ^ P->zq[canon];    /* barrels and pits only */
            for (bi = 0; bi < curn && !stop; bi++) {
                int x = cur[bi];
                for (d = 0; d < 4; d++) {
                    int back = P->nbr[x*4 + (d ^ 2)], t = P->nbr[x*4 + d];
                    unsigned long long ck;
                    bool consumed, complete;
                    int nbar2, ontgt2, unf2, ins, hs2;

                    if (back < 0 || X.reach[back] != X.stamp) continue;
                    if (t < 0 || P->kind[t] == 0 || X.occ[t]) continue;
                    consumed = !(P->kind[t] == 1 || (P->kind[t] == 2 && X.fil[t]));
                    if (!consumed && P->standard && !sks_dbg_nodead && !P->alive[t]) { st.dead++; continue; }

                    ck = hbase ^ P->zb[x] ^ P->zq[x];
                    if (!consumed) ck ^= P->zb[t];
                    else if (P->kind[t] == 2) ck ^= P->zf[t];
                    ins = sks_set_add(&gen, ck);
                    if (ins < 0) { stop = true; break; }
                    if (ins == 0) { st.dups++; continue; }

                    nbar2 = nbar - (consumed ? 1 : 0);
                    ontgt2 = ontgt - (P->tgt[x] ? 1 : 0) + (!consumed && P->tgt[t] ? 1 : 0);
                    unf2 = unfilled - (consumed && P->kind[t] == 2 ? 1 : 0);
                    complete = nbar2 - ontgt2 == 0 ||
                               (P->ndeep == 0 && P->ntgt - ontgt2 + unf2 == 0);

                    if (!complete && P->standard && !consumed && !sks_dbg_nofreeze) {
                        bool dead;
                        X.occ[x] = 0;
                        X.occ[t] = 1;
                        dead = sks_deadlock_at(&X, t);
                        X.occ[t] = 0;
                        X.occ[x] = 1;
                        if (dead) { st.frozen++; continue; }
                    }

                    st.generated++;
                    if ((size_t)R.n + 1 > maxrec || !sks_recs_reserve(&R, R.n + 1)) { stop = true; break; }
                    hs2 = hs - (P->dmin[x] < SKS_INF ? P->dmin[x] : 0);
                    if (!consumed && P->dmin[t] < SKS_INF) hs2 += P->dmin[t];
                    R.par[R.n] = r;
                    R.mv[R.n] = x * 4 + d;
                    R.g[R.n] = g0 + 1;
                    R.h[R.n] = hs2;
                    R.cl[R.n] = -1;

                    if (complete) {
                        /* the pushes along the parents, then the walks between them */
                        int cnt = 0, k, q = (int)R.n, plen = 0;
                        for (k = q; k > 0; k = R.par[k]) cnt++;
                        pxs = (int *)malloc(sizeof(int) * cnt);
                        pds = (int *)malloc(sizeof(int) * cnt);
                        if (pxs && pds) {
                            int at = cnt;
                            for (k = q; k > 0; k = R.par[k]) {
                                pxs[--at] = R.mv[k] >> 2;
                                pds[at] = R.mv[k] & 3;
                            }
                            plan = sks_make_plan(&X, rootb, nroot, pl0, pxs, pds, cnt, &plen);
                            st.pushes = cnt;
                            st.steps = plen;
                        }
                        rstatus = plan ? SKS_SOLVED : SKS_GAVEUP;
                        R.n++;
                        /* the plan has used the board arrays */
                        memset(X.occ, 0, n);
                        memset(X.fil, 0, n);
                        goto finished;
                    }
                    {
                        sks_item ni;
                        ni.key = sks_key((long long)(g0 + 1) + (long long)weight * hs2, (int)R.n);
                        ni.idx = (int)R.n;
                        ni.flags = 0;
                        if (!sks_grow((void **)&heap, &hcap, hn + 1, sizeof(sks_item))) { stop = true; break; }
                        sks_heap_push(heap, &hn, ni);
                    }
                    R.n++;
                }
            }
        }

      next:
        for (i = 0; i < curn; i++) X.occ[cur[i]] = 0;
        if (filled_state)
            for (pit = 0; pit < P->npit; pit++) X.fil[P->pitcell[pit]] = 0;
        if (stop) break;
    }
    /* the queue ran dry: every way has been tried */
    if (!stop && hn == 0) rstatus = SKS_UNSOLVABLE;

  finished:
  out:
    st.pops = pops;
    st.seconds = (double)(clock() - t0) / CLOCKS_PER_SEC;
    st.bytes = R.cap * 5 * sizeof(int) + hcap * sizeof(sks_item) + cpcap * sizeof(int);
    *status = rstatus;
    if (stt) *stt = st;
    free(pxs); free(pds);
    free(heap); sks_recs_free(&R); free(cpool);
    free(cur); free(rootb); free(curfil);
    if (gen_ok) sks_set_free(&gen);
    if (cl_ok) sks_set_free(&closed);
    if (ctx_ok) sks_ctx_free(&X);
    sks_prob_free(P);
    return plan;
}

#endif /* SOKOSOLVE_H */
