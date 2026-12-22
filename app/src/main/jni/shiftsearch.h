/*
 * shiftsearch.h: the "show next step" hint for the puzzles in which every
 * move is a permutation of the cells of the grid: Sixteen, Netslide and
 * Twiddle.
 *
 * The caller describes the puzzle as a ps_model (the cells, and for every
 * move the permutation it makes) and calls ps_hint() with the arrangement
 * now and the arrangement to reach.  It returns the next move, or NULL with
 * an error message.
 *
 * ps_hint() works in three steps:
 *
 *  1. If the current arrangement is one of the arrangements of the plan that
 *     was made by an earlier call, the next move of that plan is returned
 *     (this is what makes repeated hints finish the puzzle, and it makes them
 *     instant).
 *
 *  2. Otherwise a bidirectional breadth-first search looks for the shortest
 *     solution.  Its budget is small, so it finds the whole solution only
 *     when the puzzle is not far from solved.
 *
 *  3. If the search does not finish, a plan is made by placing the tiles one
 *     by one.  A tile is first tried to be placed with a few plain moves that
 *     keep the tiles already placed; if that is not possible, it is placed
 *     with a "three-cycle": a sequence of moves that moves exactly three
 *     cells and leaves every other cell where it was (the commutator of two
 *     sequences that share exactly one cell; for Sixteen it is the well
 *     known "row, column, row back, column back").  The sequences are found
 *     by the program itself, so any shape of the board and any kind of move
 *     works.  A three-cycle on any three cells is made by conjugating a known
 *     one with a short sequence of moves that brings the three cells to it
 *     (a breadth-first search over positions of three cells).  The plan
 *     always ends with the solved puzzle, whatever the size of the board.
 *
 * The plan is kept (as the hashes of all arrangements on the way), so that
 * the next hint is the next move of the plan, unless the player has played
 * something else, in which case a new plan is made.
 */
#ifndef SHIFTSEARCH_H
#define SHIFTSEARCH_H

/* ------------------------------------------------------------------ */
/* The model of a puzzle                                              */
/* ------------------------------------------------------------------ */

typedef struct ps_model {
    int n;                /* number of cells */
    int nm;               /* number of moves */
    int *perm;            /* nm*n: new[i] = old[perm[m*n+i]] */
    int *fwd;             /* nm*n: the tile of cell j goes to fwd[m*n+j] */
    int *inv;             /* inv[m]: the move that undoes move m */
    char **name;          /* name[m]: the move as the game wants it */
    /* for estimating how far two cells are */
    int gw, gh;
    bool torus;
    /* derived by ps_model_finish() */
    int *orbit;           /* orbit[i]: the orbit of cell i (cells that are moved to each other) */
    int norbit;
    int *orbsize;
    int *orbmov;          /* orbmov[o]: index among the orbits of 2 or more cells, or -1 */
    int nmov;             /* number of orbits of 2 or more cells */
    unsigned *par;        /* par[m]: bit k set if move m is an odd permutation of movable orbit k */
} ps_model;

static ps_model *ps_model_new(int n, int nm)
{
    ps_model *M = snew(ps_model);
    int m;
    memset(M, 0, sizeof(*M));
    M->n = n; M->nm = nm;
    M->perm = snewn((size_t)n * nm + 1, int);
    M->inv = snewn(nm + 1, int);
    M->name = snewn(nm + 1, char *);
    for (m = 0; m < nm; m++) { M->name[m] = NULL; M->inv[m] = m ^ 1; }
    M->gw = n; M->gh = 1; M->torus = false;
    return M;
}

static void ps_model_free(ps_model *M)
{
    int m;
    if (!M) return;
    for (m = 0; m < M->nm; m++) sfree(M->name[m]);
    sfree(M->perm); sfree(M->fwd); sfree(M->inv); sfree(M->name);
    sfree(M->orbit); sfree(M->orbsize); sfree(M->orbmov); sfree(M->par);
    sfree(M);
}

static int ps_find(int *dsu, int x)
{
    while (dsu[x] != x) { dsu[x] = dsu[dsu[x]]; x = dsu[x]; }
    return x;
}

/* Parity (1 = odd) of every cycle structure of the move m, per orbit. */
static void ps_model_finish(ps_model *M)
{
    int n = M->n, nm = M->nm, m, i, o;
    int *dsu = snewn(n, int), *root = snewn(n, int);
    unsigned char *seen = snewn(n, unsigned char);
    M->fwd = snewn((size_t)n * nm + 1, int);
    for (m = 0; m < nm; m++)
        for (i = 0; i < n; i++)
            M->fwd[(size_t)m * n + M->perm[(size_t)m * n + i]] = i;
    for (i = 0; i < n; i++) dsu[i] = i;
    for (m = 0; m < nm; m++)
        for (i = 0; i < n; i++) {
            int a = ps_find(dsu, i), b = ps_find(dsu, M->perm[(size_t)m * n + i]);
            if (a != b) dsu[a] = b;
        }
    M->orbit = snewn(n, int);
    M->orbsize = snewn(n + 1, int);
    M->norbit = 0;
    for (i = 0; i < n; i++) root[i] = -1;
    for (i = 0; i < n; i++) {
        int r = ps_find(dsu, i);
        if (root[r] < 0) { root[r] = M->norbit; M->orbsize[M->norbit] = 0; M->norbit++; }
        M->orbit[i] = root[r];
        M->orbsize[root[r]]++;
    }
    M->orbmov = snewn(M->norbit + 1, int);
    M->nmov = 0;
    for (o = 0; o < M->norbit; o++)
        M->orbmov[o] = (M->orbsize[o] >= 2) ? M->nmov++ : -1;
    M->par = snewn(nm + 1, unsigned);
    for (m = 0; m < nm; m++) {
        unsigned v = 0;
        memset(seen, 0, n);
        for (i = 0; i < n; i++) {
            int j, len = 0;
            if (seen[i]) continue;
            for (j = i; !seen[j]; j = M->perm[(size_t)m * n + j]) { seen[j] = 1; len++; }
            if (!(len & 1) && M->orbmov[M->orbit[i]] >= 0 && M->orbmov[M->orbit[i]] < 32)
                v ^= 1u << M->orbmov[M->orbit[i]];
        }
        M->par[m] = v;
    }
    sfree(dsu); sfree(root); sfree(seen);
}

/* out[i] = in[perm of move m][i] */
static void ps_apply(const ps_model *M, int m, const int *in, int *out)
{
    const int *p = M->perm + (size_t)m * M->n;
    int i;
    for (i = 0; i < M->n; i++) out[i] = in[p[i]];
}

/* ------------------------------------------------------------------ */
/* Exact search: bidirectional breadth-first search                   */
/* ------------------------------------------------------------------ */

struct ss_side {
    unsigned char *st;    /* node states, n bytes each */
    int *par;             /* the node that this one was reached from, -1 for the root */
    unsigned short *mv;   /* forward: the move that reached this node;
                           * backward: the move from this node towards the target */
    int *tab;             /* hash table of node index + 1 */
    size_t tabcap;
    int count, cap;
    int *front, nfront, *next, nnext;
};

static unsigned long long ss_hash(const unsigned char *s, int n)
{
    unsigned long long h = 1469598103934665603ULL;
    int i;
    for (i = 0; i < n; i++) { h ^= s[i]; h *= 1099511628211ULL; }
    return h;
}

static int ss_find(struct ss_side *sd, const unsigned char *s, int n)
{
    size_t i = (size_t)(ss_hash(s, n) % sd->tabcap);
    while (sd->tab[i]) {
        if (!memcmp(sd->st + (size_t)(sd->tab[i]-1) * n, s, n))
            return sd->tab[i]-1;
        i = (i + 1) % sd->tabcap;
    }
    return -1;
}

static void ss_rehash(struct ss_side *sd, int n)
{
    int k; size_t i;
    sfree(sd->tab);
    sd->tabcap *= 2;
    sd->tab = snewn(sd->tabcap, int);
    memset(sd->tab, 0, sd->tabcap * sizeof(int));
    for (k = 0; k < sd->count; k++) {
        i = (size_t)(ss_hash(sd->st + (size_t)k*n, n) % sd->tabcap);
        while (sd->tab[i]) i = (i + 1) % sd->tabcap;
        sd->tab[i] = k+1;
    }
}

static int ss_add(struct ss_side *sd, const unsigned char *s, int n,
                  int parent, int mv)
{
    size_t i;
    if (sd->count >= sd->cap) {
        sd->cap *= 2;
        sd->st = sresize(sd->st, (size_t)sd->cap * n, unsigned char);
        sd->par = sresize(sd->par, sd->cap, int);
        sd->mv = sresize(sd->mv, sd->cap, unsigned short);
    }
    if ((size_t)(sd->count + 1) * 2 > sd->tabcap) ss_rehash(sd, n);
    memcpy(sd->st + (size_t)sd->count * n, s, n);
    sd->par[sd->count] = parent;
    sd->mv[sd->count] = (unsigned short)mv;
    i = (size_t)(ss_hash(s, n) % sd->tabcap);
    while (sd->tab[i]) i = (i + 1) % sd->tabcap;
    sd->tab[i] = ++sd->count;
    return sd->count - 1;
}

static void ss_init(struct ss_side *sd, int n, const unsigned char *root)
{
    sd->cap = 1024;
    sd->st = snewn((size_t)sd->cap * n, unsigned char);
    sd->par = snewn(sd->cap, int);
    sd->mv = snewn(sd->cap, unsigned short);
    sd->tabcap = 4096;
    sd->tab = snewn(sd->tabcap, int);
    memset(sd->tab, 0, sd->tabcap * sizeof(int));
    sd->count = 0;
    sd->front = snewn(1, int); sd->next = snewn(1, int);
    sd->nfront = 1; sd->nnext = 0;
    ss_add(sd, root, n, -1, 0);
    sd->front[0] = 0;
}

static void ss_free(struct ss_side *sd)
{
    sfree(sd->st); sfree(sd->par); sfree(sd->mv); sfree(sd->tab);
    sfree(sd->front); sfree(sd->next);
}

/*
 * The shortest sequence of moves from start to target, as far as it is
 * found when no more than "budget" arrangements have been looked at.  The
 * arrangements are arrays of bytes (equal tiles are equal bytes).
 * Returns 1 and the moves in *path (to be freed) if found, 0 if not found,
 * -1 if start and target are equal.
 */
static int ps_exact(const ps_model *M, const unsigned char *start,
                    const unsigned char *target, long budget,
                    int **pathp, int *lenp)
{
    int n = M->n, nm = M->nm;
    struct ss_side sd[2];
    unsigned char *c = snewn(n, unsigned char);
    int found = 0, k, m, i;
    int meet_p = -1, meet_o = -1, meet_m = -1, meet_bwd = 0;
    *pathp = NULL; *lenp = 0;
    if (!memcmp(start, target, n)) { sfree(c); return -1; }
    ss_init(&sd[0], n, start);
    ss_init(&sd[1], n, target);
    while (!found && (sd[0].nfront || sd[1].nfront) &&
           (long)(sd[0].count + sd[1].count) < budget) {
        struct ss_side *me, *ot;
        int bwd;
        if (!sd[0].nfront) bwd = 1;
        else if (!sd[1].nfront) bwd = 0;
        else bwd = sd[1].nfront < sd[0].nfront;
        me = &sd[bwd]; ot = &sd[1-bwd];
        me->next = sresize(me->next, (size_t)me->nfront * nm + 1, int);
        me->nnext = 0;
        for (k = 0; k < me->nfront && !found; k++) {
            int p = me->front[k];
            if ((long)(sd[0].count + sd[1].count) >= budget) break;
            for (m = 0; m < nm; m++) {
                int o, s;
                const int *pm = M->perm + (size_t)m * n;
                for (i = 0; i < n; i++)
                    c[i] = me->st[(size_t)p*n + pm[i]];
                if (ss_find(me, c, n) >= 0) continue;
                o = ss_find(ot, c, n);
                if (o >= 0) {
                    found = 1; meet_p = p; meet_o = o; meet_m = m;
                    meet_bwd = bwd;
                    break;
                }
                s = ss_add(me, c, n, p, bwd ? M->inv[m] : m);
                me->next[me->nnext++] = s;
            }
        }
        {
            int *t = me->front; me->front = me->next; me->next = t;
            me->nfront = me->nnext;
        }
    }
    if (found) {
        /* forward part: root .. fnode, then the joining move, then the
         * backward part: bnode .. target */
        struct ss_side *fw = &sd[0], *bw = &sd[1];
        int fnode, bnode, jm, len = 0, x, cap;
        int *path;
        if (!meet_bwd) { fnode = meet_p; bnode = meet_o; jm = meet_m; }
        else { fnode = meet_o; bnode = meet_p; jm = M->inv[meet_m]; }
        for (x = fnode; fw->par[x] >= 0; x = fw->par[x]) len++;
        len++;
        for (x = bnode; bw->par[x] >= 0; x = bw->par[x]) len++;
        cap = len;
        path = snewn(cap + 1, int);
        {
            int pos = 0;
            for (x = fnode; fw->par[x] >= 0; x = fw->par[x]) pos++;
            /* forward moves are stored backwards: fill from the end */
            i = pos - 1;
            for (x = fnode; fw->par[x] >= 0; x = fw->par[x]) path[i--] = fw->mv[x];
            path[pos++] = jm;
            for (x = bnode; bw->par[x] >= 0; x = bw->par[x]) path[pos++] = bw->mv[x];
            *lenp = pos;
        }
        *pathp = path;
    }
    ss_free(&sd[0]); ss_free(&sd[1]); sfree(c);
    return found;
}

/* ------------------------------------------------------------------ */
/* Words, three-cycles and the library                                */
/* ------------------------------------------------------------------ */

#define PS_MAXWORD 100000

typedef struct ps_ent {
    int off, len;         /* the word, in the pool */
    int a, b, c;          /* the tile of a goes to b, of b to c, of c to a */
} ps_ent;

/* An element of the pool from which the library grows */
typedef struct ps_elt {
    int *word; int len;
    int *perm;            /* perm of the word: new[i] = old[perm[i]] */
    unsigned long long *supp;
    int sz;
    unsigned long long hash;
} ps_elt;

typedef struct ps_lib {
    int n;
    int *wp; int nwp, wpcap;                 /* pool of words */
    ps_ent *ent; int nent, entcap;
    unsigned long long *tkey; int *tval; size_t tabcap; int tabcount;
    int minlen;
    int level;                               /* 0 nothing built, then the rounds of growth */
    ps_elt *f1; int nf1;                     /* powers of single moves */
    ps_elt *pool; int npool;                 /* the pool of the descent */
    int W;                                   /* words per support set */
    unsigned long long work;                 /* a count of what the growth has done */
    unsigned long long rng;
} ps_lib;

static void ps_elt_free(ps_elt *e)
{
    sfree(e->word); sfree(e->perm); sfree(e->supp);
}

static ps_lib *ps_lib_new(const ps_model *M)
{
    ps_lib *L = snew(ps_lib);
    memset(L, 0, sizeof(*L));
    L->n = M->n;
    L->W = (M->n + 63) / 64;
    L->wpcap = 1024; L->wp = snewn(L->wpcap, int);
    L->entcap = 256; L->ent = snewn(L->entcap, ps_ent);
    L->tabcap = 4096;
    L->tkey = snewn(L->tabcap, unsigned long long);
    L->tval = snewn(L->tabcap, int);
    memset(L->tval, 0, L->tabcap * sizeof(int));
    L->minlen = 1 << 30;
    L->rng = 88172645463325252ULL;
    return L;
}

static void ps_lib_free(ps_lib *L)
{
    int i;
    if (!L) return;
    for (i = 0; i < L->nf1; i++) ps_elt_free(&L->f1[i]);
    for (i = 0; i < L->npool; i++) ps_elt_free(&L->pool[i]);
    sfree(L->f1); sfree(L->pool);
    sfree(L->wp); sfree(L->ent); sfree(L->tkey); sfree(L->tval);
    sfree(L);
}

static unsigned long long ps_tkey(const ps_lib *L, int a, int b, int c)
{
    return ((unsigned long long)a * L->n + b) * L->n + c;
}

static size_t ps_tslot(const ps_lib *L, unsigned long long key)
{
    unsigned long long h = key * 0x9E3779B97F4A7C15ULL;
    return (size_t)((h >> 20) % L->tabcap);
}

/* the entry of the three-cycle a->b->c->a (any rotation), or -1 */
static int ps_lib_get(const ps_lib *L, int a, int b, int c)
{
    unsigned long long key = ps_tkey(L, a, b, c);
    size_t i = ps_tslot(L, key);
    while (L->tval[i]) {
        if (L->tkey[i] == key) return L->tval[i] - 1;
        i = (i + 1) % L->tabcap;
    }
    return -1;
}

static void ps_lib_put(ps_lib *L, int a, int b, int c, int e)
{
    unsigned long long key = ps_tkey(L, a, b, c);
    size_t i;
    if ((size_t)(L->tabcount + 1) * 2 > L->tabcap) {
        unsigned long long *ok = L->tkey; int *ov = L->tval; size_t oc = L->tabcap, k;
        L->tabcap *= 2;
        L->tkey = snewn(L->tabcap, unsigned long long);
        L->tval = snewn(L->tabcap, int);
        memset(L->tval, 0, L->tabcap * sizeof(int));
        L->tabcount = 0;
        for (k = 0; k < oc; k++)
            if (ov[k]) {
                size_t j = ps_tslot(L, ok[k]);
                while (L->tval[j]) j = (j + 1) % L->tabcap;
                L->tkey[j] = ok[k]; L->tval[j] = ov[k]; L->tabcount++;
            }
        sfree(ok); sfree(ov);
    }
    i = ps_tslot(L, key);
    while (L->tval[i]) {
        if (L->tkey[i] == key) { L->tval[i] = e + 1; return; }
        i = (i + 1) % L->tabcap;
    }
    L->tkey[i] = key; L->tval[i] = e + 1; L->tabcount++;
}

/* adds the three-cycle a->b->c->a made by the word (if there is no shorter) */
static void ps_lib_add(ps_lib *L, const int *word, int len, int a, int b, int c)
{
    int old = ps_lib_get(L, a, b, c), e;
    if (old >= 0 && L->ent[old].len <= len) return;
    if (L->nent >= 400000) return;
    if (L->nwp + len > L->wpcap) {
        while (L->nwp + len > L->wpcap) L->wpcap *= 2;
        L->wp = sresize(L->wp, L->wpcap, int);
    }
    if (L->nent >= L->entcap) { L->entcap *= 2; L->ent = sresize(L->ent, L->entcap, ps_ent); }
    e = L->nent++;
    memcpy(L->wp + L->nwp, word, len * sizeof(int));
    L->ent[e].off = L->nwp; L->ent[e].len = len;
    L->ent[e].a = a; L->ent[e].b = b; L->ent[e].c = c;
    L->nwp += len;
    ps_lib_put(L, a, b, c, e);
    ps_lib_put(L, b, c, a, e);
    ps_lib_put(L, c, a, b, e);
    if (len < L->minlen) L->minlen = len;
}

static int ps_popcount(unsigned long long x)
{
    int c = 0;
    while (x) { x &= x - 1; c++; }
    return c;
}

static unsigned long long ps_hash_ints(const int *a, int n)
{
    unsigned long long h = 1469598103934665603ULL;
    int i;
    for (i = 0; i < n; i++) { h ^= (unsigned long long)(unsigned)a[i] + 0x9E37; h *= 1099511628211ULL; h ^= h >> 29; }
    return h;
}

/* The permutation made by a word, and its support */
static void ps_word_perm(const ps_model *M, const int *word, int len, int *perm,
                         int *tmp)
{
    int i, k, n = M->n;
    int *a = perm, *b = tmp, *t;
    for (i = 0; i < n; i++) a[i] = i;
    for (k = 0; k < len; k++) {
        const int *pm = M->perm + (size_t)word[k] * n;
        for (i = 0; i < n; i++) b[i] = a[pm[i]];
        t = a; a = b; b = t;
    }
    if (a != perm) memcpy(perm, a, n * sizeof(int));
}

static int ps_perm_support(const int *perm, int n, unsigned long long *supp, int W)
{
    int i, sz = 0;
    memset(supp, 0, W * sizeof(unsigned long long));
    for (i = 0; i < n; i++)
        if (perm[i] != i) { supp[i >> 6] |= 1ULL << (i & 63); sz++; }
    return sz;
}

static void ps_elt_make(const ps_model *M, const ps_lib *L, ps_elt *e,
                        const int *word, int len, int *tmp)
{
    e->len = len;
    e->word = snewn(len + 1, int);
    memcpy(e->word, word, len * sizeof(int));
    e->perm = snewn(M->n, int);
    e->supp = snewn(L->W, unsigned long long);
    ps_word_perm(M, word, len, e->perm, tmp);
    e->sz = ps_perm_support(e->perm, M->n, e->supp, L->W);
    e->hash = ps_hash_ints(e->perm, M->n);
}

/*
 * The commutator [f,g] = f g f^-1 g^-1 of two elements whose supports
 * overlap.  If f and g share exactly one cell it is a three-cycle (the
 * cell, the place f takes it to, the place g takes it to).  Returns the
 * size of the support of the result (0: the identity) and fills in *res
 * (when res is not NULL).
 */
static int ps_commutator(const ps_model *M, const ps_lib *L, const ps_elt *f,
                         const ps_elt *g, ps_elt *res, int *wbuf, int *tmp)
{
    int len = 0, i;
    for (i = 0; i < f->len; i++) wbuf[len++] = f->word[i];
    for (i = 0; i < g->len; i++) wbuf[len++] = g->word[i];
    for (i = f->len - 1; i >= 0; i--) wbuf[len++] = M->inv[f->word[i]];
    for (i = g->len - 1; i >= 0; i--) wbuf[len++] = M->inv[g->word[i]];
    ps_elt_make(M, L, res, wbuf, len, tmp);
    return res->sz;
}

/* The cells a, b, c of a three-cycle given by its permutation */
static void ps_cycle_cells(const int *perm, int n, int *a, int *b, int *c)
{
    int i, x = -1;
    for (i = 0; i < n; i++) if (perm[i] != i) { x = i; break; }
    /* perm[b] = a means the tile of a goes to b */
    *a = *b = *c = x;
    for (i = 0; i < n; i++) if (perm[i] == x) { *b = i; break; }
    for (i = 0; i < n; i++) if (perm[i] == *b) { *c = i; break; }
}

static int ps_elt_cmp(const void *x, const void *y)
{
    const ps_elt *a = (const ps_elt *)x, *b = (const ps_elt *)y;
    if (a->sz != b->sz) return a->sz - b->sz;
    if (a->len != b->len) return a->len - b->len;
    if (a->hash != b->hash) return a->hash < b->hash ? -1 : 1;
    return 0;
}

/* The group generated by the moves has an element of order ord(m);
 * here we need only the powers of the moves up to half of the order. */
static int ps_move_order(const ps_model *M, int m)
{
    int n = M->n, i, ord = 1;
    unsigned char *seen = snewn(n, unsigned char);
    memset(seen, 0, n);
    for (i = 0; i < n; i++) {
        int j, len = 0;
        if (seen[i]) continue;
        for (j = i; !seen[j]; j = M->perm[(size_t)m * n + j]) { seen[j] = 1; len++; }
        if (len > 1) {
            int g = ord, h = len;
            while (h) { int t = g % h; g = h; h = t; }
            ord = ord / g * len;
            if (ord > 1000) { ord = 1000; break; }
        }
    }
    sfree(seen);
    return ord;
}

#define PS_F1_MAXPOW 12
#define PS_POOL_MAX 400
#define PS_TOP_F 120
#define PS_MAX_ROUNDS 6
#define PS_CAND_MAX 100000
#ifndef PS_CHEAP_WORDS
#define PS_CHEAP_WORDS 200000.0
#endif
#define PS_SETUP_EXTRA 20000

/* Grow the library by one level.  Returns false when there is no next level. */
static bool ps_lib_grow(const ps_model *M, ps_lib *L)
{
    int n = M->n, m, k, i, j;
    int *wbuf, *tmp;
    ps_elt *cand = NULL; int ncand = 0, candcap = 0;
    int jmax;
    ps_elt *src; int nsrc;
    int topf;
    bool progress = false;

    if (L->level >= PS_MAX_ROUNDS) return false;

    wbuf = snewn(PS_MAXWORD, int);
    tmp = snewn(n, int);

    if (L->level == 0) {
        /* the powers of the single moves (as many as the size of the board lets us afford) */
        int cap = 16, powcap = PS_F1_MAXPOW;
        while (powcap > 2 && 32.0 * n * (double)n * powcap * powcap * powcap > 2e8) powcap--;
        L->f1 = snewn(cap, ps_elt); L->nf1 = 0;
        for (m = 0; m < M->nm; m++) {
            int ord = ps_move_order(M, m), maxp = ord / 2;
            if (maxp > powcap) maxp = powcap;
            if (maxp < 1) maxp = 1;
            for (k = 1; k <= maxp; k++) {
                ps_elt e;
                int dup = 0;
                for (i = 0; i < k; i++) wbuf[i] = m;
                ps_elt_make(M, L, &e, wbuf, k, tmp);
                if (e.sz == 0) { ps_elt_free(&e); break; }
                for (j = 0; j < L->nf1; j++)
                    if (L->f1[j].hash == e.hash && !memcmp(L->f1[j].perm, e.perm, n * sizeof(int))) {
                        dup = 1;
                        if (L->f1[j].len > e.len) {
                            ps_elt_free(&L->f1[j]);
                            L->f1[j] = e;
                            dup = 2;
                        }
                        break;
                    }
                if (dup == 1) ps_elt_free(&e);
                else if (dup == 0) {
                    if (L->nf1 >= cap) { cap *= 2; L->f1 = sresize(L->f1, cap, ps_elt); }
                    L->f1[L->nf1++] = e;
                }
            }
        }
        /* the pool starts as the powers */
        L->pool = snewn(L->nf1 + 1, ps_elt);
        L->npool = 0;
        for (i = 0; i < L->nf1; i++) {
            ps_elt e;
            ps_elt_make(M, L, &e, L->f1[i].word, L->f1[i].len, tmp);
            L->pool[L->npool++] = e;
        }
    }
    L->level++;

    /* one round: the commutators of the elements of the pool with the pool and the powers */
    src = L->pool; nsrc = L->npool;
    qsort(src, nsrc, sizeof(ps_elt), ps_elt_cmp);
    topf = nsrc;
    if (L->level > 1 && topf > PS_TOP_F) topf = PS_TOP_F;
    if (topf > 400) topf = 400;
    /* in the first round the pool is the powers of the moves */
    jmax = nsrc + (L->level > 1 ? L->nf1 : 0);
    for (i = 0; i < topf; i++) {
        for (j = 0; j < jmax; j++) {
            const ps_elt *g = (j < nsrc) ? &src[j] : &L->f1[j - nsrc];
            const ps_elt *f = &src[i];
            int inter = 0, w, sz;
            ps_elt r;
            if (f->len + g->len > PS_MAXWORD / 4 - 4) continue;
            for (w = 0; w < L->W; w++) inter += ps_popcount(f->supp[w] & g->supp[w]);
            if (inter == 0) continue;
            L->work++;
            sz = ps_commutator(M, L, f, g, &r, wbuf, tmp);
            if (sz == 0) { ps_elt_free(&r); continue; }
            if (sz == 3) {
                int a, b, c;
                ps_cycle_cells(r.perm, n, &a, &b, &c);
                ps_lib_add(L, r.word, r.len, a, b, c);
                progress = true;
                ps_elt_free(&r);
                continue;
            }
            if (ncand >= PS_CAND_MAX || sz >= n) { ps_elt_free(&r); continue; }
            if (ncand >= candcap) {
                candcap = candcap ? candcap * 2 : 1024;
                cand = sresize(cand, candcap, ps_elt);
            }
            cand[ncand++] = r;
        }
    }
    /* the new pool: the smallest supports among the old pool and the new elements */
    if (ncand > 0) {
        ps_elt *all = snewn(nsrc + ncand + 1, ps_elt);
        int nall = 0, keep;
        memcpy(all, src, nsrc * sizeof(ps_elt)); nall = nsrc;
        memcpy(all + nall, cand, ncand * sizeof(ps_elt)); nall += ncand;
        qsort(all, nall, sizeof(ps_elt), ps_elt_cmp);
        /* drop duplicates (equal permutations) */
        {
            int out = 0;
            for (i = 0; i < nall; i++) {
                if (out > 0 && all[out-1].hash == all[i].hash &&
                    !memcmp(all[out-1].perm, all[i].perm, n * sizeof(int))) {
                    ps_elt_free(&all[i]);
                    continue;
                }
                all[out++] = all[i];
            }
            nall = out;
        }
        keep = nall < PS_POOL_MAX ? nall : PS_POOL_MAX;
        for (i = keep; i < nall; i++) ps_elt_free(&all[i]);
        sfree(src); sfree(cand);
        L->pool = all; L->npool = keep;
    } else {
        sfree(cand);
    }
    sfree(wbuf); sfree(tmp);
    (void)progress;
    return true;
}

/* ------------------------------------------------------------------ */
/* Making the plan                                                    */
/* ------------------------------------------------------------------ */

typedef struct ps_plan {
    int *mv; int len, cap;
} ps_plan;

static void ps_plan_add(ps_plan *p, int m)
{
    if (p->len >= p->cap) { p->cap = p->cap ? p->cap * 2 : 256; p->mv = sresize(p->mv, p->cap, int); }
    p->mv[p->len++] = m;
}

typedef struct ps_work {
    const ps_model *M;
    ps_lib *L;
    int n;
    int *want;            /* the cell where the tile of this cell must go */
    int *cur;             /* the tiles (values) now */
    int *tmp1, *tmp2;
    unsigned char *placed;
    ps_plan plan;
    long nodes_left;      /* a budget for the breadth-first searches */
} ps_work;

static void ps_work_move(ps_work *W, int m)
{
    const ps_model *M = W->M;
    ps_apply(M, m, W->want, W->tmp1);
    memcpy(W->want, W->tmp1, W->n * sizeof(int));
    ps_apply(M, m, W->cur, W->tmp1);
    memcpy(W->cur, W->tmp1, W->n * sizeof(int));
    ps_plan_add(&W->plan, m);
}

/*
 * A few plain moves that put the tile for T on T and leave the placed tiles
 * where they are.  Iterative deepening to the given depth.  Returns the
 * length, or 0 if there is no such sequence.
 */
static int ps_cheap_dfs(ps_work *W, int T, int depth, int last, int *seq, int level,
                        int **stack, unsigned parity)
{
    const ps_model *M = W->M;
    int n = W->n, m, i;
    const int *w = stack[level];
    if (level == depth) {
        /* the parity of the permutation that remains must not change, or the
         * three-cycles could not finish the puzzle */
        if (parity != 0) return 0;
        if (w[T] != T) return 0;
        for (i = 0; i < n; i++)
            if (W->placed[i] && w[i] != i) return 0;
        return 1;
    }
    for (m = 0; m < M->nm; m++) {
        if (last >= 0 && m == M->inv[last]) continue;
        ps_apply(M, m, stack[level], stack[level+1]);
        seq[level] = m;
        if (ps_cheap_dfs(W, T, depth, m, seq, level + 1, stack, parity ^ M->par[m])) return 1;
    }
    return 0;
}

/* the cells in the same orbit as T, not placed, not T, not P: candidates for the third cell */
static int ps_third_cells(ps_work *W, int T, int P, int *cand)
{
    int i, nc = 0;
    for (i = 0; i < W->n; i++)
        if (i != T && i != P && !W->placed[i] && W->M->orbit[i] == W->M->orbit[T])
            cand[nc++] = i;
    return nc;
}

typedef struct ps_node { int p, q, r; int par; unsigned short mv; } ps_node;

/*
 * A breadth-first search over the positions of three tiles: from (P,T,X)
 * (for each X in the candidates) to the positions of a three-cycle of the
 * library.  The answer is the whole word: the setup moves, the three-cycle
 * and the setup moves undone.  The effect of the word is that the tile of P
 * goes to T, the tile of T to X and the tile of X to P, and all other tiles
 * stay.
 */
static int ps_setup_search(ps_work *W, int P, int T, const int *cand, int ncand,
                           long maxnodes, int **wordp, int *wordlen)
{
    const ps_model *M = W->M;
    ps_lib *L = W->L;
    int n = W->n, nm = M->nm;
    ps_node *nodes = NULL; int nn = 0, ncap = 0;
    unsigned long long *hk = NULL; int *hv = NULL; size_t hcap = 0; int hcount = 0;
    int best = -1, bestcost = 1 << 30, bestdepth = 0;
    int level_start, level_end, depth = 0, k, m;
    int result = 0;

    hcap = 1024;
    hk = snewn(hcap, unsigned long long);
    hv = snewn(hcap, int);
    memset(hv, 0, hcap * sizeof(int));

#define PS_KEY(p, q, r) (((unsigned long long)(p) * n + (q)) * n + (r))
#define PS_SLOT(key) ((size_t)(((key) * 0x9E3779B97F4A7C15ULL >> 20) % hcap))

    /* nodes are added by this local routine (a macro to keep the variables) */
#define PS_ADDNODE(P_, Q_, R_, PAR_, MV_, ISNEW_) do {                        \
        unsigned long long key_ = PS_KEY(P_, Q_, R_);                         \
        size_t s_;                                                            \
        if ((size_t)(hcount + 1) * 2 > hcap) {                                \
            unsigned long long *ok = hk; int *ov = hv; size_t oc = hcap, kk;  \
            hcap *= 2;                                                        \
            hk = snewn(hcap, unsigned long long); hv = snewn(hcap, int);      \
            memset(hv, 0, hcap * sizeof(int)); hcount = 0;                    \
            for (kk = 0; kk < oc; kk++) if (ov[kk]) {                         \
                size_t j_ = PS_SLOT(ok[kk]);                                  \
                while (hv[j_]) j_ = (j_ + 1) % hcap;                          \
                hk[j_] = ok[kk]; hv[j_] = ov[kk]; hcount++;                   \
            }                                                                 \
            sfree(ok); sfree(ov);                                             \
        }                                                                     \
        s_ = PS_SLOT(key_);                                                   \
        ISNEW_ = 1;                                                           \
        while (hv[s_]) { if (hk[s_] == key_) { ISNEW_ = 0; break; } s_ = (s_ + 1) % hcap; } \
        if (ISNEW_) {                                                         \
            if (nn >= ncap) { ncap = ncap ? ncap * 2 : 1024; nodes = sresize(nodes, ncap, ps_node); } \
            nodes[nn].p = (P_); nodes[nn].q = (Q_); nodes[nn].r = (R_);       \
            nodes[nn].par = (PAR_); nodes[nn].mv = (unsigned short)(MV_);     \
            hk[s_] = key_; hv[s_] = nn + 1; hcount++; nn++;                   \
        }                                                                     \
    } while (0)

    for (k = 0; k < ncand; k++) {
        int isnew;
        PS_ADDNODE(P, T, cand[k], -1, 0, isnew);
        (void)isnew;
    }
    level_start = 0; level_end = nn;
    while (1) {
        int i;
        /* check the goals of this level */
        for (i = level_start; i < level_end; i++) {
            int e = ps_lib_get(L, nodes[i].p, nodes[i].q, nodes[i].r);
            if (e >= 0) {
                int cost = 2 * depth + L->ent[e].len;
                if (cost < bestcost) { bestcost = cost; best = i; bestdepth = depth; }
            }
        }
        if (best >= 0 && 2 * (depth + 1) + L->minlen >= bestcost) break;
        if (level_start == level_end || nn > maxnodes) break;
        /* a way is known: the search for a cheaper one must stay small */
        if (best >= 0 && (nn > PS_SETUP_EXTRA || depth >= 2)) break;
        /* expand */
        for (i = level_start; i < level_end; i++) {
            int p = nodes[i].p, q = nodes[i].q, r = nodes[i].r;
            if (nn > maxnodes) break;
            for (m = 0; m < nm; m++) {
                int isnew;
                const int *fw = M->fwd + (size_t)m * n;
                if (nodes[i].par >= 0 && m == M->inv[nodes[i].mv]) continue;
                PS_ADDNODE(fw[p], fw[q], fw[r], i, m, isnew);
                (void)isnew;
            }
        }
        level_start = level_end; level_end = nn;
        depth++;
    }
    W->nodes_left -= nn;
    if (best >= 0) {
        int e = ps_lib_get(L, nodes[best].p, nodes[best].q, nodes[best].r);
        int *setup = snewn(bestdepth + 1, int), x, len = 0, pos = 0, *word;
        for (x = best; nodes[x].par >= 0; x = nodes[x].par) setup[bestdepth - 1 - len++] = nodes[x].mv;
        /* len == bestdepth */
        word = snewn(2 * len + L->ent[e].len + 1, int);
        for (k = 0; k < len; k++) word[pos++] = setup[k];
        for (k = 0; k < L->ent[e].len; k++) word[pos++] = L->wp[L->ent[e].off + k];
        for (k = len - 1; k >= 0; k--) word[pos++] = M->inv[setup[k]];
        sfree(setup);
        *wordp = word; *wordlen = pos;
        result = 1;
    }
    sfree(nodes); sfree(hk); sfree(hv);
#undef PS_KEY
#undef PS_SLOT
#undef PS_ADDNODE
    return result;
}

/* Which cells are placed first: the rows from the top, the last two rows column by column */
static int *ps_order(const ps_model *M)
{
    int n = M->n, gw = M->gw, gh = M->gh, i, x, y, k = 0;
    int *order = snewn(n, int);
    unsigned char *used = snewn(n, unsigned char);
    memset(used, 0, n);
    if (gw * gh == n && gh >= 3) {
        for (y = 0; y < gh - 2; y++)
            for (x = 0; x < gw; x++) { order[k++] = y * gw + x; used[y * gw + x] = 1; }
        for (x = 0; x < gw; x++)
            for (y = gh - 2; y < gh; y++) { order[k++] = y * gw + x; used[y * gw + x] = 1; }
    }
    for (i = 0; i < n; i++) if (!used[i]) order[k++] = i;
    sfree(used);
    return order;
}

/* the distance between two cells, for choosing the nearest of equal tiles */
static int ps_dist(const ps_model *M, int a, int b)
{
    int ax = a % M->gw, ay = a / M->gw, bx = b % M->gw, by = b / M->gw;
    int dx = abs(ax - bx), dy = abs(ay - by);
    if (M->torus) {
        if (M->gw - dx < dx) dx = M->gw - dx;
        if (M->gh - dy < dy) dy = M->gh - dy;
    }
    return dx + dy;
}

/*
 * Which cell does the tile of each cell have to go to?  Equal tiles are
 * given to the nearest cells.  Returns false if the tiles are not the
 * same.
 */
static bool ps_assign(const ps_model *M, const int *cur, const int *target,
                      const int *order, int *want)
{
    int n = M->n, i, k;
    unsigned char *taken = snewn(n, unsigned char);    /* the tile of this cell has a cell */
    unsigned char *filled = snewn(n, unsigned char);   /* this cell has a tile */
    bool ok = true;
    memset(taken, 0, n); memset(filled, 0, n);
    for (i = 0; i < n; i++) want[i] = -1;
    /* a tile that is on its cell stays there */
    for (i = 0; i < n; i++)
        if (cur[i] == target[i]) { want[i] = i; taken[i] = filled[i] = 1; }
    for (k = 0; k < n && ok; k++) {
        int T = order[k], bestp = -1, bestd = 1 << 30, p;
        if (filled[T]) continue;
        for (p = 0; p < n; p++) {
            int d;
            if (taken[p] || cur[p] != target[T]) continue;
            if (M->orbit[p] != M->orbit[T]) continue;
            d = ps_dist(M, p, T);
            if (d < bestd) { bestd = d; bestp = p; }
        }
        if (bestp < 0) ok = false;
        else { want[bestp] = T; taken[bestp] = 1; filled[T] = 1; }
    }
    sfree(taken); sfree(filled);
    return ok;
}

/* the parity of the permutation want on each movable orbit: a bit mask */
static unsigned ps_parity_vector(const ps_model *M, const int *want)
{
    int n = M->n, i;
    unsigned v = 0;
    unsigned char *seen = snewn(n, unsigned char);
    memset(seen, 0, n);
    for (i = 0; i < n; i++) {
        int j, len = 0;
        if (seen[i]) continue;
        for (j = i; !seen[j]; j = want[j]) { seen[j] = 1; len++; }
        if (!(len & 1) && M->orbmov[M->orbit[i]] >= 0 && M->orbmov[M->orbit[i]] < 32)
            v ^= 1u << M->orbmov[M->orbit[i]];
    }
    sfree(seen);
    return v;
}

/*
 * The cheapest word of moves whose parities (on each orbit) are 'need'.
 * Moves are breadth-first searched over the parity vectors.  Returns false if
 * there is none.
 */
static bool ps_parity_word(const ps_model *M, unsigned need, unsigned ignore,
                           int *word, int *len)
{
    int nmov = M->nmov, m;
    size_t nstates, s;
    int *dist, *from, *queue, qh = 0, qt = 0;
    unsigned goalmask;
    if (nmov > 16) return false;
    nstates = (size_t)1 << nmov;
    dist = snewn(nstates, int); from = snewn(nstates, int);
    queue = snewn(nstates, int);
    for (s = 0; s < nstates; s++) dist[s] = -1;
    dist[0] = 0; from[0] = -1; queue[qt++] = 0;
    goalmask = ~ignore;
    {
        int found = -1;
        if (((need ^ 0) & goalmask) == 0) found = 0;
        while (found < 0 && qh < qt) {
            int cur = queue[qh++];
            for (m = 0; m < M->nm; m++) {
                int nx = cur ^ (int)M->par[m];
                if (dist[nx] >= 0) continue;
                dist[nx] = dist[cur] + 1; from[nx] = m;
                queue[qt++] = nx;
                if ((((unsigned)nx ^ need) & goalmask) == 0) { found = nx; break; }
            }
        }
        if (found < 0) { sfree(dist); sfree(from); sfree(queue); return false; }
        {
            int x = found, k = dist[found];
            *len = k;
            while (x != 0) {
                int mm = from[x];
                word[--k] = mm;
                x ^= (int)M->par[mm];
            }
        }
    }
    sfree(dist); sfree(from); sfree(queue);
    return true;
}

#define PS_OK 0
#define PS_GAVEUP 1
#define PS_INTERNAL 2
#ifdef PS_DEBUG
#define PS_FAILPT(st) (fprintf(stderr, "ps_construct fails at line %d\n", __LINE__), (st))
#else
#define PS_FAILPT(st) (st)
#endif

/*
 * Makes the plan from start to target.  The plan is returned in *plan.
 */
static int ps_construct(const ps_model *M, ps_lib *L, const int *start, const int *target,
                        long maxnodes, ps_plan *plan)
{
    int n = M->n, i, k;
    ps_work W;
    int *order = ps_order(M);
    int *cand = snewn(n, int);
    int status = PS_OK;
    int cheapdepth = 1;
    int **stack;
    int *seq;
    int d;

    memset(&W, 0, sizeof(W));
    W.M = M; W.L = L; W.n = n;
    W.want = snewn(n, int); W.cur = snewn(n, int);
    W.tmp1 = snewn(n, int); W.tmp2 = snewn(n, int);
    W.placed = snewn(n, unsigned char);
    W.nodes_left = maxnodes;
    memcpy(W.cur, start, n * sizeof(int));
    memset(W.placed, 0, n);

    if (!ps_assign(M, start, target, order, W.want)) { status = PS_FAILPT(PS_INTERNAL); goto done; }

    /* the parity: every orbit must have an even permutation */
    {
        unsigned v = ps_parity_vector(M, W.want);
        if (v) {
            int word[64], wlen = 0;
            /* orbits that have two equal tiles can be fixed by swapping them */
            unsigned fixable = 0;
            int o;
            for (o = 0; o < M->norbit; o++) {
                int a, b, found = 0;
                if (M->orbmov[o] < 0 || M->orbmov[o] >= 32) continue;
                for (a = 0; a < n && !found; a++) {
                    if (M->orbit[a] != o) continue;
                    for (b = a + 1; b < n; b++)
                        if (M->orbit[b] == o && start[a] == start[b]) { found = 1; break; }
                }
                if (found) fixable |= 1u << M->orbmov[o];
            }
            if (!ps_parity_word(M, v, fixable, word, &wlen)) { status = PS_FAILPT(PS_GAVEUP); goto done; }
            for (i = 0; i < wlen; i++) ps_work_move(&W, word[i]);
            v = ps_parity_vector(M, W.want);
            /* swap equal tiles in the odd orbits */
            for (k = 0; k < M->nmov; k++) {
                int o, a, b;
                if (!(v & (1u << k))) continue;
                for (o = 0; o < M->norbit; o++) if (M->orbmov[o] == k) break;
                {
                    int ba = -1, bb = -1, bestd = 1 << 30;
                    for (a = 0; a < n; a++) {
                        if (M->orbit[a] != o) continue;
                        for (b = a + 1; b < n; b++) {
                            int dd;
                            if (M->orbit[b] != o || W.cur[a] != W.cur[b]) continue;
                            dd = ps_dist(M, a, W.want[a]) + ps_dist(M, b, W.want[b]);
                            dd = -dd + ps_dist(M, a, W.want[b]) + ps_dist(M, b, W.want[a]);
                            if (dd < bestd) { bestd = dd; ba = a; bb = b; }
                        }
                    }
                    if (ba < 0) { status = PS_FAILPT(PS_INTERNAL); goto done; }
                    { int t = W.want[ba]; W.want[ba] = W.want[bb]; W.want[bb] = t; }
                }
            }
            if (ps_parity_vector(M, W.want)) { status = PS_FAILPT(PS_INTERNAL); goto done; }
        }
    }

    /* the depth of the search for plain moves */
    {
        double cnt = 1;
        cheapdepth = 0;
        while (cheapdepth < 4 && cnt * M->nm <= PS_CHEAP_WORDS) { cnt *= M->nm; cheapdepth++; }
        if (cheapdepth < 1) cheapdepth = 1;
    }
    stack = snewn(cheapdepth + 2, int *);
    for (i = 0; i < cheapdepth + 2; i++) stack[i] = snewn(n, int);
    seq = snewn(cheapdepth + 2, int);

    for (k = 0; k < n; k++) {
        int T = order[k], P = -1, nc, ok = 0;
        int *word = NULL, wlen = 0;
        if (M->orbsize[M->orbit[T]] < 2) { W.placed[T] = 1; continue; }
        if (W.want[T] == T) { W.placed[T] = 1; continue; }
        for (i = 0; i < n; i++) if (W.want[i] == T) { P = i; break; }
        if (P < 0) { status = PS_FAILPT(PS_INTERNAL); break; }

        /* a few plain moves? */
        for (d = 1; d <= cheapdepth && !ok; d++) {
            memcpy(stack[0], W.want, n * sizeof(int));
            if (ps_cheap_dfs(&W, T, d, -1, seq, 0, stack, 0)) {
                for (i = 0; i < d; i++) ps_work_move(&W, seq[i]);
                ok = 1;
            }
        }
        if (ok) { W.placed[T] = 1; continue; }

        nc = ps_third_cells(&W, T, P, cand);
        if (nc == 0) { status = PS_FAILPT(PS_INTERNAL); break; }
        while (!ok) {
            if (W.nodes_left <= 0) { status = PS_FAILPT(PS_GAVEUP); break; }
            if (ps_setup_search(&W, P, T, cand, nc,
                                W.nodes_left < 400000 ? W.nodes_left : 400000,
                                &word, &wlen)) {
                for (i = 0; i < wlen; i++) ps_work_move(&W, word[i]);
                sfree(word);
                ok = 1;
            } else if (!ps_lib_grow(M, L)) {
                status = PS_FAILPT(PS_GAVEUP); break;
            }
        }
        if (!ok) break;
        if (W.want[T] != T) { status = PS_FAILPT(PS_INTERNAL); break; }
        W.placed[T] = 1;
        if (W.plan.len > 2000000) { status = PS_FAILPT(PS_GAVEUP); break; }
    }
    if (status == PS_OK)
        for (i = 0; i < n; i++)
            if (W.want[i] != i) { status = PS_FAILPT(PS_INTERNAL); break; }
#ifdef PS_DEBUG
    fprintf(stderr, "ps_construct: %ld nodes used, plan %d\n", maxnodes - W.nodes_left, W.plan.len);
#endif

    for (i = 0; i < cheapdepth + 2; i++) sfree(stack[i]);
    sfree(stack); sfree(seq);
done:
    if (status == PS_OK) { *plan = W.plan; W.plan.mv = NULL; }
    sfree(W.plan.mv);
    sfree(W.want); sfree(W.cur); sfree(W.tmp1); sfree(W.tmp2); sfree(W.placed);
    sfree(order); sfree(cand);
    return status;
}

/*
 * A plan may come back to an arrangement it has been in before (the setup
 * moves of a three-cycle can do that).  The moves between the two visits
 * are cut out.  Then it is checked that the plan still ends at the target.
 * Returns the new length (the old one if something is wrong).
 */
static int ps_plan_shorten(const ps_model *M, const int *start, const int *target,
                           int *moves, int len)
{
    int n = M->n, k, outlen = 0;
    int *cur = snewn(n, int), *nxt = snewn(n, int), *out = snewn(len + 1, int);
    unsigned long long *poshash = snewn(len + 2, unsigned long long);
    size_t cap = 1024, i;
    unsigned long long *hk;
    int *hv;
    int result = len;
    while (cap < (size_t)len * 4 + 16) cap *= 2;
    hk = snewn(cap, unsigned long long);
    hv = snewn(cap, int);
    memset(hv, 0, cap * sizeof(int));
    memcpy(cur, start, n * sizeof(int));
    poshash[0] = ps_hash_ints(cur, n);
    i = (size_t)((poshash[0] * 0x9E3779B97F4A7C15ULL >> 20) % cap);
    hk[i] = poshash[0]; hv[i] = 1;                 /* stored as position + 1 */
    for (k = 0; k < len; k++) {
        unsigned long long h;
        int *t, found = -1;
        ps_apply(M, moves[k], cur, nxt);
        t = cur; cur = nxt; nxt = t;
        h = ps_hash_ints(cur, n);
        i = (size_t)((h * 0x9E3779B97F4A7C15ULL >> 20) % cap);
        while (hv[i]) {
            if (hk[i] == h) {
                int pos = hv[i] - 1;
                if (pos <= outlen && poshash[pos] == h) found = pos;
                break;
            }
            i = (i + 1) % cap;
        }
        if (found >= 0) {
            outlen = found;                        /* back to the earlier visit */
        } else {
            out[outlen++] = moves[k];
            poshash[outlen] = h;
            hk[i] = h; hv[i] = outlen + 1;
        }
    }
    /* check */
    memcpy(cur, start, n * sizeof(int));
    for (k = 0; k < outlen; k++) {
        int *t;
        ps_apply(M, out[k], cur, nxt);
        t = cur; cur = nxt; nxt = t;
    }
    if (!memcmp(cur, target, n * sizeof(int))) {
        memcpy(moves, out, outlen * sizeof(int));
        result = outlen;
    }
    sfree(cur); sfree(nxt); sfree(out); sfree(poshash); sfree(hk); sfree(hv);
    return result;
}

/* ------------------------------------------------------------------ */
/* The plan kept between the hints                                    */
/* ------------------------------------------------------------------ */

typedef struct ps_cache {
    unsigned long long key;       /* the puzzle and the target */
    int len;                      /* number of moves */
    unsigned long long *h;        /* h[k]: hash of the arrangement after k moves */
    int *mv;
    int tried;                    /* the exact search has been tried near the end of the plan from this index */
} ps_cache;

static void ps_cache_clear(ps_cache *C)
{
    sfree(C->h); sfree(C->mv);
    C->h = NULL; C->mv = NULL; C->len = 0; C->key = 0; C->tried = -1;
}

static unsigned long long ps_model_key(const ps_model *M, const int *target)
{
    unsigned long long h = ps_hash_ints(target, M->n);
    int m, i;
    h ^= (unsigned long long)M->n * 1000003ULL + (unsigned long long)M->nm;
    for (m = 0; m < M->nm; m++)
        for (i = 0; i < M->n; i += (M->n > 64 ? M->n / 64 : 1))
            h = h * 1099511628211ULL + (unsigned long long)M->perm[(size_t)m * M->n + i];
    return h;
}

/* Stores a plan: the moves from the arrangement start */
static void ps_cache_store(ps_cache *C, const ps_model *M, const int *start,
                           const int *target, const int *moves, int len)
{
    int *cur = snewn(M->n, int), *nxt = snewn(M->n, int), k;
    ps_cache_clear(C);
    C->key = ps_model_key(M, target);
    C->tried = -1;
    C->len = len;
    C->h = snewn(len + 1, unsigned long long);
    C->mv = snewn(len + 1, int);
    memcpy(cur, start, M->n * sizeof(int));
    C->h[0] = ps_hash_ints(cur, M->n);
    for (k = 0; k < len; k++) {
        int *t;
        C->mv[k] = moves[k];
        ps_apply(M, moves[k], cur, nxt);
        t = cur; cur = nxt; nxt = t;
        C->h[k+1] = ps_hash_ints(cur, M->n);
    }
    sfree(cur); sfree(nxt);
}

/* The index of the current arrangement in the stored plan, or -1 */
static int ps_cache_find(const ps_cache *C, const ps_model *M, const int *cur,
                         const int *target)
{
    unsigned long long h;
    int k;
    if (!C->h || C->len <= 0) return -1;
    if (C->key != ps_model_key(M, target)) return -1;
    h = ps_hash_ints(cur, M->n);
    for (k = 0; k < C->len; k++) if (C->h[k] == h) return k;
    return -1;
}

/* ------------------------------------------------------------------ */
/* The hint                                                           */
/* ------------------------------------------------------------------ */

/* how much work the exact search may do: a number of arrangements looked at
 * multiplied by the number of moves tried on each of them */
#define PS_CONSTRUCT_NODES 8000000L
#define PS_EXACT_WORK 600000L
#define PS_EXACT_LAST_WORK 6000000L
/* near the end of a plan the exact search is tried again, for a shorter way */
#define PS_NEAR_END 14

static long ps_exact_nodes(const ps_model *M, long work)
{
    long b = work / (M->nm > 0 ? M->nm : 1);
    return b < 2000 ? 2000 : b;
}

static int ps_cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return x < y ? -1 : x > y;
}

/* The tiles as bytes for the exact search (the numbers of the tiles ranked), or
 * false if there are more than 255 kinds of tiles. */
static bool ps_to_bytes(const ps_model *M, const int *start, const int *target,
                        unsigned char *bs, unsigned char *bt)
{
    int n = M->n, i, nd = 0;
    int *vals = snewn(n, int);
    memcpy(vals, target, n * sizeof(int));
    qsort(vals, n, sizeof(int), ps_cmp_int);
    for (i = 0; i < n; i++) if (i == 0 || vals[i] != vals[i-1]) vals[nd++] = vals[i];
    if (nd > 255) { sfree(vals); return false; }
    for (i = 0; i < n; i++) {
        int lo = 0, hi = nd - 1;
        while (lo < hi) { int mid = (lo + hi) / 2; if (vals[mid] < start[i]) lo = mid + 1; else hi = mid; }
        bs[i] = lo;
        lo = 0; hi = nd - 1;
        while (lo < hi) { int mid = (lo + hi) / 2; if (vals[mid] < target[i]) lo = mid + 1; else hi = mid; }
        bt[i] = lo;
    }
    sfree(vals);
    return true;
}

/*
 * The next move from the arrangement start (the tiles of the cells) to the
 * arrangement target.  The tiles are small numbers; equal numbers are equal
 * tiles.  The answer is a new string, or NULL with *error set.  The model
 * and the cache belong to the game.
 */
static char *ps_hint(const ps_model *M, const int *start, const int *target,
                     ps_cache *C, const char **error)
{
    int n = M->n, k;
    int *path = NULL, plen = 0, r;
    ps_plan plan;
    unsigned char *bs = NULL, *bt = NULL;
    ps_lib *L;
    int status;
    bool bytes;
    char *ret;

    if (!memcmp(start, target, n * sizeof(int))) {
        *error = "Already solved"; return NULL;
    }
    /* are the tiles the same? */
    {
        int *a = snewn(n, int), *b = snewn(n, int);
        bool same;
        memcpy(a, start, n * sizeof(int)); memcpy(b, target, n * sizeof(int));
        qsort(a, n, sizeof(int), ps_cmp_int);
        qsort(b, n, sizeof(int), ps_cmp_int);
        same = !memcmp(a, b, n * sizeof(int));
        sfree(a); sfree(b);
        if (!same) { *error = "Solution not known for this puzzle"; return NULL; }
    }
    if (M->nm == 0) { *error = "There is no move to make"; return NULL; }

    bs = snewn(n, unsigned char); bt = snewn(n, unsigned char);
    bytes = ps_to_bytes(M, start, target, bs, bt);

    /* the plan of an earlier hint? */
    k = ps_cache_find(C, M, start, target);
    if (k >= 0) {
        int remaining = C->len - k;
        if (bytes && remaining > 2 && remaining <= PS_NEAR_END && C->tried != k) {
            /* near the end of the plan: is there a shorter way? */
            C->tried = k;
            r = ps_exact(M, bs, bt, ps_exact_nodes(M, PS_EXACT_WORK), &path, &plen);
            if (r == 1 && plen < remaining) {
                ret = dupstr(M->name[path[0]]);
                ps_cache_store(C, M, start, target, path, plen);
                C->tried = 0;
                sfree(path); sfree(bs); sfree(bt);
                return ret;
            }
            sfree(path); path = NULL;
        }
        sfree(bs); sfree(bt);
        return dupstr(M->name[C->mv[k]]);
    }

    /* the exact search, for a little while */
    if (bytes) {
        r = ps_exact(M, bs, bt, ps_exact_nodes(M, PS_EXACT_WORK), &path, &plen);
        if (r == 1) {
            ret = dupstr(M->name[path[0]]);
            ps_cache_store(C, M, start, target, path, plen);
            sfree(path); sfree(bs); sfree(bt);
            return ret;
        }
    }

    /* the plan by placing the tiles */
    L = ps_lib_new(M);
    ps_lib_grow(M, L);
    memset(&plan, 0, sizeof(plan));
    status = ps_construct(M, L, start, target, PS_CONSTRUCT_NODES, &plan);
#ifdef PS_DEBUG
    fprintf(stderr, "ps_construct: status %d, plan %d, lib level %d entries %d\n", status, status == PS_OK ? plan.len : -1, L->level, L->nent);
#endif
    ps_lib_free(L);
    if (status == PS_OK && plan.len > 0) {
        plan.len = ps_plan_shorten(M, start, target, plan.mv, plan.len);
        ret = dupstr(M->name[plan.mv[0]]);
        ps_cache_store(C, M, start, target, plan.mv, plan.len);
        sfree(plan.mv); sfree(bs); sfree(bt);
        return ret;
    }
    /* last resort: the exact search for a longer time */
    if (bytes) {
        r = ps_exact(M, bs, bt, ps_exact_nodes(M, PS_EXACT_LAST_WORK), &path, &plen);
        if (r == 1) {
            ret = dupstr(M->name[path[0]]);
            ps_cache_store(C, M, start, target, path, plen);
            sfree(path); sfree(bs); sfree(bt);
            return ret;
        }
    }
    sfree(bs); sfree(bt);
    *error = "Search gave up; the board is too big for the next step";
    return NULL;
}

#endif
