/* White-box tests of Minor Finder: it includes the game.  Build with tests/empty.c as the game source.
 *
 *   mftest [what [rounds]]      what: all ops sets brute semantic planted hints iso params range
 *                                     descfuzz moves play sym bigk pieces
 *
 * Meant to be built three ways: as it is, with -DMF_WORD=uint8_t (so that every set of more than
 * 8 points has several words), and with -fsanitize=address,undefined. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "minorfinder.c"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static random_state *rs;
static int rnd(int n) { return (int)random_upto(rs, n); }

#define TN 400                          /* the most points that a test graph (a "mat") has */

/* ---- sets: every operation against plain arrays of bool ---- */
static void test_sets(int rounds)
{
    int r, i;
    for (r = 0; r < rounds; r++) {
        int n = 1 + rnd(r % 4 == 0 ? 40 : 300), nw = set_words(n), pa = rnd(101), pb = rnd(101);
        word_t *a = snewn(nw, word_t), *b = snewn(nw, word_t), *c = snewn(nw, word_t);
        bool *na = snewn(n, bool), *nb = snewn(n, bool);
        int cnt = 0, cab = 0, v;
        bool sub = true, meet = false, eq = true;

        set_clear(a, nw);
        set_clear(b, nw);
        for (i = 0; i < n; i++) {
            na[i] = rnd(100) < pa;
            nb[i] = rnd(100) < pb;
            if (na[i]) { set_add(a, i); cnt++; }
            if (nb[i]) set_add(b, i);
            if (na[i] && nb[i]) { cab++; meet = true; }
            if (na[i] && !nb[i]) sub = false;
            if (na[i] != nb[i]) eq = false;
        }
        for (i = 0; i < n; i++) CHECK(set_has(a, i) == na[i]);
        CHECK(set_count(a, nw) == cnt);
        CHECK(set_count_and(a, b, nw) == cab);
        CHECK(set_empty(a, nw) == (cnt == 0));
        CHECK(set_equal(a, b, nw) == eq);
        CHECK(set_subset(a, b, nw) == sub);
        CHECK(set_meet(a, b, nw) == meet);
        CHECK(set_equal(a, a, nw) && set_subset(a, a, nw));
        /* going through the set, and from every place in it */
        i = 0;
        for (v = set_first(a, nw); v >= 0; v = set_next(a, nw, v + 1)) {
            while (i < n && !na[i]) i++;
            CHECK(i == v);
            i++;
        }
        while (i < n && !na[i]) i++;
        CHECK(i >= n);
        for (i = 0; i < n + 2 * WORD_BITS + 3; i++) {
            int want = -1, j;
            for (j = i; j < n; j++) if (na[j]) { want = j; break; }
            CHECK(set_next(a, nw, i) == want);
        }
        set_copy(c, a, nw); set_or(c, b, nw);
        for (i = 0; i < n; i++) CHECK(set_has(c, i) == (na[i] || nb[i]));
        set_copy(c, a, nw); set_and(c, b, nw);
        for (i = 0; i < n; i++) CHECK(set_has(c, i) == (na[i] && nb[i]));
        set_copy(c, a, nw); set_andnot(c, b, nw);
        for (i = 0; i < n; i++) CHECK(set_has(c, i) == (na[i] && !nb[i]));
        for (i = 0; i < nw * WORD_BITS; i++) {      /* nothing in the bits that are no points */
            CHECK(i < n || !set_has(c, i));
        }
        set_fill(c, n, nw);
        CHECK(set_count(c, nw) == n);
        for (i = 0; i < nw * WORD_BITS; i++) CHECK(set_has(c, i) == (i < n));
        set_del(c, n - 1);
        CHECK(set_count(c, nw) == n - 1);
        set_clear(c, nw);
        CHECK(set_empty(c, nw) && set_first(c, nw) == -1);
        sfree(a); sfree(b); sfree(c); sfree(na); sfree(nb);
    }
    printf("sets: %d rounds\n", rounds);
}

/* ---- a plain adjacency matrix, for comparing ---- */
typedef struct { int n; bool alive[TN]; bool a[TN][TN]; } naive;

static void naive_from(naive *g, const bgraph *b, int n)
{
    int i, j;
    g->n = n;
    for (i = 0; i < n; i++) {
        g->alive[i] = set_has(BG_ALIVE(b), i);
        for (j = 0; j < n; j++) g->a[i][j] = set_has(BG_ADJ(b, i), j);
    }
}

static void naive_contract(naive *g, int dom, int rec)
{
    int i;
    for (i = 0; i < g->n; i++)
        if (g->a[rec][i] && i != dom && i != rec) { g->a[dom][i] = g->a[i][dom] = true; }
    for (i = 0; i < g->n; i++) g->a[rec][i] = g->a[i][rec] = false;
    g->alive[rec] = false;
}
static void naive_delvert(naive *g, int v)
{
    int i;
    for (i = 0; i < g->n; i++) g->a[v][i] = g->a[i][v] = false;
    g->alive[v] = false;
}

static bool same(const naive *g, const bgraph *b)
{
    int i, j, np = 0, ne = 0;
    for (i = 0; i < g->n; i++) {
        if (g->alive[i] != set_has(BG_ALIVE(b), i)) return false;
        np += g->alive[i];
        for (j = 0; j < g->n; j++) {
            if (g->a[i][j] != set_has(BG_ADJ(b, i), j)) return false;
            ne += g->a[i][j];
        }
    }
    return bg_points(b) == np && bg_edges(b) == ne / 2;
}

static void test_ops(int rounds)
{
    static naive g;
    int r, i, j;
    for (r = 0; r < rounds; r++) {
        int n = 3 + rnd(r % 5 == 0 ? 30 : 140), steps;
        bgraph b, d;
        bg_init(&b, n);
        set_fill(BG_ALIVE(&b), n, b.nw);
        for (i = 0; i < n; i++) for (j = i + 1; j < n; j++)
            if (rnd(100) < 30) { set_add(BG_ADJ(&b, i), j); set_add(BG_ADJ(&b, j), i); }
        naive_from(&g, &b, n);
        CHECK(same(&g, &b));
        for (steps = 0; steps < 3 * n; steps++) {
            int op = rnd(3), a = rnd(n), c = rnd(n);
            if (!g.alive[a] || !g.alive[c] || a == c) continue;
            if (op == 0 && g.a[a][c]) { bg_contract(&b, a, c); naive_contract(&g, a, c); }
            else if (op == 1 && g.a[a][c]) { bg_delete_edge(&b, a, c); g.a[a][c] = g.a[c][a] = false; }
            else if (op == 2) { bg_delete_vertex(&b, a); naive_delvert(&g, a); }
            CHECK(same(&g, &b));
        }
        bg_dup(&d, &b);
        CHECK(bg_equal(&d, &b));
        if (bg_points(&d) > 0) {
            bg_delete_vertex(&d, set_first(BG_ALIVE(&d), d.nw));
            CHECK(!bg_equal(&d, &b));
        }
        bg_free(&d);
        bg_free(&b);
    }
    printf("ops: %d rounds\n", rounds);
}

/* ---- graphs made for the tests ---- */
typedef struct { int n; bool a[TN][TN]; } mat;

static void rand_mat(mat *m, int n, int pct)
{
    int i, j;
    memset(m, 0, sizeof *m);
    m->n = n;
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++)
        if (rnd(100) < pct) m->a[i][j] = m->a[j][i] = true;
}

static void mat_to_bg(const mat *m, bgraph *b)
{
    int i, j;
    bg_init(b, m->n);
    set_fill(BG_ALIVE(b), m->n, b->nw);
    for (i = 0; i < m->n; i++) for (j = 0; j < m->n; j++)
        if (m->a[i][j]) set_add(BG_ADJ(b, i), j);
}

/* the rows of the adjacency of a minor, as the solver wants them (free it) */
static word_t *mat_rows(const mat *m)
{
    int i, j, kw = set_words(m->n);
    word_t *rows = snewn((size_t)(m->n > 0 ? m->n : 1) * kw, word_t);
    memset(rows, 0, (size_t)(m->n > 0 ? m->n : 1) * kw * sizeof(word_t));
    for (i = 0; i < m->n; i++) for (j = 0; j < m->n; j++)
        if (m->a[i][j]) set_add(ROW(rows, kw, i), j);
    return rows;
}

static int mat_edges(const mat *m)
{
    int i, j, e = 0;
    for (i = 0; i < m->n; i++) for (j = i + 1; j < m->n; j++) e += m->a[i][j];
    return e;
}

/* a state of a game (no pieces of the generator), the big graph g and the minor h */
static game_state *mkstate(const mat *g, const mat *h)
{
    int i, j, nme = 0, nb = g->n, nm = h->n, kw = set_words(nm);
    game_state *s = snew(game_state);
    struct shared *sh = snew(struct shared);
    memset(s, 0, sizeof *s);
    memset(sh, 0, sizeof *sh);
    s->params.mode = 0; s->params.n_base = nb; s->params.n_min = nm;
    s->sh = sh;
    sh->refcount = 1; sh->n_base = nb; sh->n_min = nm; sh->kw = kw;
    sh->mx = snewn(nm, long);
    sh->my = snewn(nm, long);
    sh->madj = snewn((size_t)nm * kw, word_t);
    memset(sh->madj, 0, (size_t)nm * kw * sizeof(word_t));
    for (i = 0; i < nm; i++) {
        sh->mx[i] = 20 + 5 * i; sh->my[i] = 30 + 3 * i;
        for (j = 0; j < nm; j++) if (h->a[i][j]) { set_add(MADJ(sh, i), j); if (j > i) nme++; }
    }
    sh->nmedges = nme;
    sh->piece = snewn(nb, int);
    for (i = 0; i < nb; i++) sh->piece[i] = -1;
    shared_prepare(sh);
    sh->hint_valid = false;
    sh->hint_lab = snewn(nb, int);
    mat_to_bg(g, &s->g);
    s->x = snewn(nb, long);
    s->y = snewn(nb, long);
    for (i = 0; i < nb; i++) { s->x[i] = 16 + 7 * i; s->y[i] = 16 + 5 * i; }
    return s;
}

/* ---- the truth, by trying every labelling ---- */
static bool brute_has_minor(const mat *g, const mat *h)
{
    bgraph b;
    word_t *hadj = mat_rows(h);
    int lab[TN], n = g->n, k = h->n, i;
    long total = 1, code;
    bool found = false;
    mat_to_bg(g, &b);
    for (i = 0; i < n; i++) total *= (k + 1);
    for (code = 0; code < total && !found; code++) {
        long c = code;
        for (i = 0; i < n; i++) { lab[i] = (int)(c % (k + 1)) - 1; c /= (k + 1); }
        if (model_valid(&b, hadj, k, lab)) found = true;
    }
    bg_free(&b);
    sfree(hadj);
    return found;
}

/* run a plan (or Solve) on a state and see that it ends in the minor */
static bool run_moves(const game_state *s0, const char *moves)
{
    game_state *s = execute_move(s0, moves);
    bool ok;
    if (!s) return false;
    ok = s->solved && bg_is_minor(&s->g, s->sh);
    free_game(s);
    return ok;
}

static bool check_solution(const game_state *s, const char *label)
{
    const char *err = NULL;
    char *mv = solve_game(s, s, NULL, &err);
    bool ok;
    if (!mv) { printf("FAIL %s: solve gave no moves (%s)\n", label, err); failures++; return false; }
    ok = run_moves(s, mv);
    if (!ok) { printf("FAIL %s: the solution does not work: %s\n", label, mv); failures++; }
    sfree(mv);
    return ok;
}

static void test_brute(int rounds)
{
    int r, yes = 0, no = 0, giveup = 0;
    long nodes = 0;
    for (r = 0; r < rounds; r++) {
        int n = 2 + rnd(6), k = 1 + rnd(5), gp = 10 + rnd(70), hp = rnd(101);
        mat g, h;
        bool truth, got;
        int rc;
        game_state *s;
        struct msolver S;
        bgraph b;
        word_t *hadj;
        if (k > n) k = n;
        if (n >= 7 && k >= 5) k = 4;
        rand_mat(&g, n, gp);
        rand_mat(&h, k, hp);
        truth = brute_has_minor(&g, &h);
        mat_to_bg(&g, &b);
        hadj = mat_rows(&h);
        ms_init(&S, &b, hadj, k, 10000000L);
        rc = ms_solve(&S);
        nodes += S.nodes;
        got = rc == 1;
        if (rc == -1) giveup++;
        else {
            if (got != truth) {
                printf("FAIL brute: n=%d k=%d truth=%d solver=%d\n", n, k, truth, rc);
                failures++;
            }
            if (got) {
                CHECK(model_valid(&b, hadj, k, S.lab));
                yes++;
                s = mkstate(&g, &h);
                if (!s->solved && !bg_is_minor(&s->g, s->sh)) check_solution(s, "brute");
                free_game(s);
            } else no++;
        }
        ms_free(&S);
        bg_free(&b);
        sfree(hadj);
    }
    printf("brute: %d rounds, %d with a minor, %d without, %d gave up, %.1f nodes on average\n",
           rounds, yes, no, giveup, (double)nodes / rounds);
}

/* ---- the truth by the rules of the game: contract, delete an edge, delete a point ---- */
static unsigned char *sem_seen;
static long sem_states;
static int sem_n;

static unsigned sem_key(const bgraph *g, int n)
{
    unsigned key = 0;
    int i, j, bit = n;
    for (i = 0; i < n; i++) if (set_has(BG_ALIVE(g), i)) key |= 1u << i;
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++) { if (set_has(BG_ADJ(g, i), j)) key |= 1u << bit; bit++; }
    return key;
}

static bool sem_search(const bgraph *g, const struct shared *sh);

/* op: 0 delete the point a, 1 delete the edge a-b, 2 contract a-b */
static bool sem_child(const bgraph *g, const struct shared *sh, int op, int a, int b)
{
    bgraph c;
    bool r;
    bg_dup(&c, g);
    if (op == 0) bg_delete_vertex(&c, a);
    else if (op == 1) bg_delete_edge(&c, a, b);
    else bg_contract(&c, a, b);
    r = sem_search(&c, sh);
    bg_free(&c);
    return r;
}

static bool sem_search(const bgraph *g, const struct shared *sh)
{
    int n = sem_n, a, b;
    unsigned key = sem_key(g, n);
    int ne = bg_edges(g);
    if (sem_seen[key >> 3] >> (key & 7) & 1) return false;
    sem_seen[key >> 3] |= 1 << (key & 7);
    sem_states++;
    if (bg_points(g) < sh->n_min || ne < sh->nmedges) return false;
    if (bg_is_minor(g, sh)) return true;
    for (a = 0; a < n; a++) {
        if (!set_has(BG_ALIVE(g), a)) continue;
        if (sem_child(g, sh, 0, a, -1)) return true;
        for (b = 0; b < n; b++) {
            if (!set_has(BG_ADJ(g, a), b)) continue;
            if (b > a && sem_child(g, sh, 1, a, b)) return true;
            if (sem_child(g, sh, 2, a, b)) return true;
        }
    }
    return false;
}

static bool semantic_has_minor(const mat *g, const mat *h)
{
    game_state *s = mkstate(g, h);
    bool r;
    int bits = g->n + g->n * (g->n - 1) / 2;
    sem_n = g->n;
    sem_seen = calloc(((size_t)1 << bits) / 8 + 1, 1);
    r = sem_search(&s->g, s->sh);
    free(sem_seen);
    free_game(s);
    return r;
}

static void test_semantic(int rounds)
{
    int r, yes = 0, no = 0, giveup = 0;
    long nodes = 0;
    for (r = 0; r < rounds; r++) {
        int hard = r & 1;
        int n = hard ? 5 + rnd(3) : 3 + rnd(4), k = hard ? 3 + rnd(3) : 1 + rnd(4);
        int gp = hard ? 25 + rnd(45) : 15 + rnd(70), hp = hard ? 50 + rnd(51) : rnd(101);
        mat g, h;
        bool truth, got;
        int rc;
        struct msolver S;
        bgraph b;
        word_t *hadj;
        if (k > n) k = n;
        rand_mat(&g, n, gp);
        rand_mat(&h, k, hp);
        truth = semantic_has_minor(&g, &h);
        mat_to_bg(&g, &b);
        hadj = mat_rows(&h);
        ms_init(&S, &b, hadj, k, 10000000L);
        rc = ms_solve(&S);
        nodes += S.nodes;
        if (rc == -1) giveup++;
        else {
            got = rc == 1;
            if (got != truth) { printf("FAIL semantic: n=%d k=%d truth=%d solver=%d\n", n, k, truth, rc); failures++; }
            if (got) yes++; else no++;
        }
        ms_free(&S);
        bg_free(&b);
        sfree(hadj);
    }
    printf("semantic: %d rounds, %d with a minor, %d without, %d gave up\n", rounds, yes, no, giveup);
}

/* ---- graphs that have the minor by construction ---- */
static void plant(mat *g, const mat *h, int target_n, int extra_pct)
{
    int n = h->n, i, j;
    static mat cur;
    cur = *h;
    /* split points until there are target_n of them (or add isolated/pendant points) */
    while (n < target_n) {
        int op = rnd(10), v = rnd(n);
        if (op < 7) {                   /* split v: the new point w gets some of the edges of v */
            int w = n++;
            for (i = 0; i < w; i++) cur.a[w][i] = cur.a[i][w] = false;
            for (i = 0; i < w; i++)
                if (cur.a[v][i] && rnd(2)) { cur.a[w][i] = cur.a[i][w] = true; if (rnd(2)) {} else cur.a[v][i] = cur.a[i][v] = false; }
            cur.a[v][w] = cur.a[w][v] = true;
        } else if (op < 9) {            /* a point that hangs on v */
            int w = n++;
            for (i = 0; i < w; i++) cur.a[w][i] = cur.a[i][w] = false;
            cur.a[v][w] = cur.a[w][v] = true;
        } else {                        /* a lonely point */
            int w = n++;
            for (i = 0; i < w; i++) cur.a[w][i] = cur.a[i][w] = false;
        }
        cur.n = n;
    }
    /* more edges, but that only helps */
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++)
        if (rnd(100) < extra_pct) cur.a[i][j] = cur.a[j][i] = true;
    /* shuffle the points */
    {
        int *perm = snewn(n, int);
        for (i = 0; i < n; i++) perm[i] = i;
        shuffle(perm, n, sizeof(int), rs);
        memset(g, 0, sizeof *g);
        g->n = n;
        for (i = 0; i < n; i++) for (j = 0; j < n; j++) g->a[perm[i]][perm[j]] = cur.a[i][j];
        sfree(perm);
    }
}

static void test_planted(int rounds)
{
    static mat h, g;
    int r, ok = 0, giveup = 0, bad = 0;
    long nodes = 0, maxnodes = 0;
    int maxn = getenv("MF_PLANTED_N") ? atoi(getenv("MF_PLANTED_N")) : 36;
    double t0 = now(), worst = 0;
    for (r = 0; r < rounds; r++) {
        int k = 3 + rnd(4), n = k + rnd(maxn - k + 1);
        int rc;
        struct msolver S;
        bgraph b;
        word_t *hadj;
        double t1;
        game_state *s;
        rand_mat(&h, k, 30 + rnd(70));
        plant(&g, &h, n, rnd(25));
        mat_to_bg(&g, &b);
        hadj = mat_rows(&h);
        ms_init(&S, &b, hadj, k, SOLVE_NODES);
        S.work_limit = SOLVE_WORK;
        t1 = now();
        rc = ms_solve(&S);
        t1 = now() - t1;
        if (t1 > worst) worst = t1;
        nodes += S.nodes;
        if (S.nodes > maxnodes) maxnodes = S.nodes;
        if (rc == 1) {
            ok++;
            CHECK(model_valid(&b, hadj, k, S.lab));
            s = mkstate(&g, &h);
            if (!bg_is_minor(&s->g, s->sh))
                check_solution(s, "planted");
            free_game(s);
        } else if (rc == -1) {
            giveup++;
            if (getenv("MF_VERBOSE")) {
                struct msolver S2;
                int rc2;
                double t2 = now();
                printf("gave up: n=%d k=%d hedges=%d gedges=%d:", n, k, mat_edges(&h), bg_edges(&b));
                ms_init(&S2, &b, hadj, k, 300000000L);
                rc2 = ms_solve(&S2);
                printf(" with 300M nodes: rc=%d nodes=%ld in %.2f s\n", rc2, S2.nodes, now() - t2);
                ms_free(&S2);
            }
        }
        else { bad++; printf("FAIL planted: solver says no minor, n=%d k=%d\n", n, k); failures++; }
        ms_free(&S);
        bg_free(&b);
        sfree(hadj);
    }
    printf("planted: %d rounds up to %d points: %d solved, %d gave up, %d wrongly refused; %.1f nodes on average, %ld at most, %.4f s at most, %.3f s in all\n",
           rounds, maxn, ok, giveup, bad, (double)nodes / rounds, maxnodes, worst, now() - t0);
}

/* ---- what has to be true of every state ---- */
static void check_state(const game_state *s)
{
    const bgraph *g = &s->g;
    int n = g->n, nw = g->nw, a, b;
    CHECK(n == s->params.n_base);
    CHECK(nw == set_words(n));
    for (a = 0; a < n; a++) {
        const word_t *ra = BG_ADJ(g, a);
        CHECK(!set_has(ra, a));
        if (!set_has(BG_ALIVE(g), a)) CHECK(set_empty(ra, nw));
        for (b = 0; b < n; b++) {
            CHECK(set_has(ra, b) == set_has(BG_ADJ(g, b), a));
            if (set_has(ra, b)) CHECK(set_has(BG_ALIVE(g), b));
        }
    }
    for (a = n; a < nw * WORD_BITS; a++) {
        CHECK(!set_has(BG_ALIVE(g), a));
        for (b = 0; b < n; b++) CHECK(!set_has(BG_ADJ(g, b), a));
    }
    CHECK(s->solved == bg_is_minor(g, s->sh));
}

/* ---- a game, played with hints ---- */
static void test_hints(int per_preset, int seed0)
{
    static const struct { int mode, nb, nm, share; } cfgs[] = {
        { 0, 15, 4, 1 }, { 0, 15, 5, 1 }, { 0, 15, 6, 1 }, { 0, 19, 4, 1 }, { 0, 19, 5, 1 }, { 0, 19, 6, 1 },
        { 0, 23, 4, 1 }, { 0, 23, 5, 1 }, { 0, 23, 6, 1 },
        { 1, 19, 5, 1 }, { 1, 23, 6, 1 }, { 1, 12, 6, 1 }, { 1, 10, 5, 1 },
        { 0, 2, 1, 1 }, { 0, 3, 1, 1 }, { 0, 4, 2, 1 }, { 0, 7, 3, 1 },
        { 0, 30, 8, 2 }, { 0, 40, 10, 3 }, { 0, 70, 12, 5 }, { 0, 130, 20, 10 }
    };
    int c, seed;
    long games = 0, steps = 0, maxsteps = 0, fails = 0;
    double t0 = now(), worst = 0;
    for (c = 0; c < (int)lenof(cfgs); c++) {
        game_params p;
        int per = per_preset / cfgs[c].share;
        p.mode = cfgs[c].mode; p.n_base = cfgs[c].nb; p.n_min = cfgs[c].nm;
        if (per < 1) per = 1;
        if (validate_params(&p, true)) { printf("FAIL hints: parameters %d-%dx%d are not valid\n", p.mode, p.n_base, p.n_min); failures++; continue; }
        for (seed = seed0; seed < seed0 + per; seed++) {
            char sbuf[32], *aux = NULL, *desc;
            random_state *r;
            game_state *orig, *cur;
            int n = 0, cap = 20 * p.n_base + 200;
            sprintf(sbuf, "h%d", seed);
            r = random_new(sbuf, strlen(sbuf));
            desc = new_game_desc(&p, r, &aux, false);
            CHECK(validate_desc(&p, desc) == NULL);
            orig = new_game(NULL, &p, desc);
            check_state(orig);
            cur = dup_game(orig);
            games++;
            while (!cur->solved && n < cap) {
                const char *err = NULL;
                char *mv;
                game_state *nx;
                double t1 = now();
                int before = bg_points(&cur->g) + bg_edges(&cur->g);
                mv = hint_game(orig, cur, &err);
                t1 = now() - t1;
                if (t1 > worst) worst = t1;
                if (!mv) { printf("FAIL hints: no hint (%s) %d-%dx%d %s step %d\n", err, p.mode, p.n_base, p.n_min, sbuf, n); fails++; failures++; break; }
                nx = execute_move(cur, mv);
                if (!nx) { printf("FAIL hints: bad move %s\n", mv); fails++; failures++; sfree(mv); break; }
                if (bg_points(&nx->g) + bg_edges(&nx->g) >= before) { printf("FAIL hints: no progress with %s\n", mv); failures++; }
                if (n % 7 == 0) check_state(nx);
                sfree(mv);
                free_game(cur);
                cur = nx;
                n++;
            }
            if (!cur->solved) { fails++; if (n >= cap) { printf("FAIL hints: too many steps\n"); failures++; } }
            else check_state(cur);
            steps += n;
            if (n > maxsteps) maxsteps = n;
            /* and Solve from the start */
            {
                const char *err = NULL;
                char *mv = solve_game(orig, orig, NULL, &err);
                if (!mv) { printf("FAIL solve: %s\n", err); failures++; }
                else {
                    game_state *s = execute_move(orig, mv);
                    if (!s || !s->solved || !s->cheated) { printf("FAIL solve: result %s\n", mv); failures++; }
                    if (s) free_game(s);
                    sfree(mv);
                }
            }
            free_game(cur); free_game(orig); sfree(desc); sfree(aux); random_free(r);
        }
    }
    printf("hints: %ld games, %ld steps (at most %ld), %ld failed, slowest hint %.4f s, %.2f s in all\n",
           games, steps, maxsteps, fails, worst, now() - t0);
}

/* ---- is the graph the minor?  (against trying every permutation) ---- */
static bool brute_iso_rec(const mat *g, const mat *h, int *perm, bool *used, int i)
{
    int c, j, n = g->n;
    if (i == n) return true;
    for (c = 0; c < n; c++) {
        bool ok = true;
        if (used[c]) continue;
        for (j = 0; j < i && ok; j++)
            if (g->a[c][perm[j]] != h->a[i][j]) ok = false;
        if (!ok) continue;
        perm[i] = c;
        used[c] = true;
        if (brute_iso_rec(g, h, perm, used, i + 1)) return true;
        used[c] = false;
    }
    return false;
}

static bool brute_iso(const mat *g, const mat *h)
{
    int perm[16], i;
    bool used[16];
    if (g->n != h->n) return false;
    for (i = 0; i < 16; i++) used[i] = false;
    return brute_iso_rec(g, h, perm, used, 0);
}

/* the graph, on some of n + extra places (the others are no points) */
static bool is_minor_on(const mat *g, int extra, const struct shared *sh)
{
    int n = g->n, N = n + extra, i, j;
    int *idx = snewn(N, int);
    bgraph b;
    bool r;
    for (i = 0; i < N; i++) idx[i] = i;
    shuffle(idx, N, sizeof(int), rs);
    bg_init(&b, N);
    for (i = 0; i < n; i++) set_add(BG_ALIVE(&b), idx[i]);
    for (i = 0; i < n; i++) for (j = 0; j < n; j++)
        if (g->a[i][j]) set_add(BG_ADJ(&b, idx[i]), idx[j]);
    r = bg_is_minor(&b, sh);
    bg_free(&b);
    sfree(idx);
    return r;
}

static void permute(mat *g, const mat *h)
{
    int n = h->n, i, j;
    int *perm = snewn(n, int);
    for (i = 0; i < n; i++) perm[i] = i;
    shuffle(perm, n, sizeof(int), rs);
    memset(g, 0, sizeof *g);
    g->n = n;
    for (i = 0; i < n; i++) for (j = 0; j < n; j++) g->a[perm[i]][perm[j]] = h->a[i][j];
    sfree(perm);
}

static void test_iso(int rounds)
{
    static mat h, g;
    int r, same_n = 0, diff_n = 0;
    for (r = 0; r < rounds; r++) {
        int k = 1 + rnd(9), i, j, extra = rnd(4);
        game_state *hs;
        bool truth;
        rand_mat(&h, k, rnd(101));
        hs = mkstate(&h, &h);
        /* a copy of it */
        permute(&g, &h);
        CHECK(is_minor_on(&g, extra, hs->sh));
        /* one edge turned over */
        if (k >= 2) {
            permute(&g, &h);
            i = rnd(k); do j = rnd(k); while (j == i);
            g.a[i][j] = g.a[j][i] = !g.a[i][j];
            truth = brute_iso(&g, &h);
            CHECK(is_minor_on(&g, extra, hs->sh) == truth);
            if (truth) same_n++; else diff_n++;
        }
        /* two edges exchanged (the degrees stay as they are) */
        if (k >= 4) {
            int a, b, c, d, tries;
            permute(&g, &h);
            for (tries = 0; tries < 50; tries++) {
                a = rnd(k); b = rnd(k); c = rnd(k); d = rnd(k);
                if (a == b || a == c || a == d || b == c || b == d || c == d) continue;
                if (g.a[a][b] && g.a[c][d] && !g.a[a][c] && !g.a[b][d]) {
                    g.a[a][b] = g.a[b][a] = g.a[c][d] = g.a[d][c] = false;
                    g.a[a][c] = g.a[c][a] = g.a[b][d] = g.a[d][b] = true;
                    break;
                }
            }
            truth = brute_iso(&g, &h);
            CHECK(is_minor_on(&g, extra, hs->sh) == truth);
            if (truth) same_n++; else diff_n++;
        }
        /* another graph with as many edges */
        {
            int want = mat_edges(&h), have;
            rand_mat(&g, k, 50);
            have = mat_edges(&g);
            for (i = 0; i < k && have != want; i++) for (j = i + 1; j < k && have != want; j++) {
                if (have < want && !g.a[i][j]) { g.a[i][j] = g.a[j][i] = true; have++; }
                else if (have > want && g.a[i][j]) { g.a[i][j] = g.a[j][i] = false; have--; }
            }
            truth = brute_iso(&g, &h);
            CHECK(is_minor_on(&g, extra, hs->sh) == truth);
            if (truth) same_n++; else diff_n++;
        }
        /* one more point than the minor has */
        permute(&g, &h);
        g.n = k + 1;
        for (i = 0; i < g.n; i++) g.a[k][i] = g.a[i][k] = false;
        CHECK(!is_minor_on(&g, extra, hs->sh));
        if (k > 1) {                    /* one point less */
            permute(&g, &h);
            g.n = k - 1;
            CHECK(!is_minor_on(&g, extra, hs->sh));
        }
        free_game(hs);
    }
    printf("iso: %d rounds, %d graphs that are the same, %d that are not\n", rounds, same_n, diff_n);
}

/* the same, for graphs of any size and graphs that colours do not tell apart */
static void mat_clear(mat *m, int n) { memset(m, 0, sizeof *m); m->n = n; }
static void mat_edge(mat *m, int a, int b) { m->a[a][b] = m->a[b][a] = true; }

static bool iso_timed(const mat *h, const mat *g, const char *what, bool expect)
{
    game_state *hs = mkstate(h, h);
    double t = now();
    bool r = is_minor_on(g, 0, hs->sh);
    t = now() - t;
    printf("  %s: %s in %.4f s\n", what, r ? "the same" : "not the same", t);
    if (r != expect) { printf("FAIL iso: %s\n", what); failures++; }
    free_game(hs);
    return r;
}

static void test_iso_big(int rounds)
{
    static mat h, g, h2;
    int r, i, j;
    for (r = 0; r < rounds; r++) {
        int k = 10 + rnd(r % 3 == 0 ? 380 : 120);
        game_state *hs;
        rand_mat(&h, k, 2 + rnd(60));
        hs = mkstate(&h, &h);
        permute(&g, &h);
        CHECK(is_minor_on(&g, rnd(5), hs->sh));
        i = rnd(k); do j = rnd(k); while (j == i);
        g.a[i][j] = g.a[j][i] = !g.a[i][j];     /* the number of edges is not the same */
        CHECK(!is_minor_on(&g, 0, hs->sh));
        free_game(hs);
    }
    printf("iso big: %d rounds\n", rounds);
    /* graphs that every point of looks the same (the colours are no help) */
    mat_clear(&h, 64);
    for (i = 0; i < 64; i++) for (j = 0; j < 6; j++) if (!(i >> j & 1)) mat_edge(&h, i, i | 1 << j);
    permute(&g, &h);
    iso_timed(&h, &g, "hypercube of 6 against a copy", true);
    mat_clear(&h, 100);
    for (i = 0; i < 100; i++) mat_edge(&h, i, (i + 1) % 100);
    mat_clear(&g, 100);
    for (i = 0; i < 50; i++) { mat_edge(&g, i, (i + 1) % 50); mat_edge(&g, 50 + i, 50 + (i + 1) % 50); }
    permute(&h2, &g);
    iso_timed(&h, &h2, "cycle of 100 against two cycles of 50", false);
    iso_timed(&g, &h2, "two cycles of 50 against a copy", true);
    /* the rook's graph on 4 x 4 and the Shrikhande graph: both 6-regular on 16 points, any two
     * points that are joined have 2 neighbours in common, as have any two that are not */
    mat_clear(&h, 16);
    for (i = 0; i < 16; i++) for (j = i + 1; j < 16; j++)
        if (i / 4 == j / 4 || i % 4 == j % 4) mat_edge(&h, i, j);
    mat_clear(&g, 16);
    for (i = 0; i < 16; i++) {
        int x = i / 4, y = i % 4, d;
        static const int dx[6] = { 1, 3, 0, 0, 1, 3 }, dy[6] = { 0, 0, 1, 3, 1, 3 };
        for (d = 0; d < 6; d++) mat_edge(&g, i, (x + dx[d]) % 4 * 4 + (y + dy[d]) % 4);
    }
    CHECK(mat_edges(&h) == 48 && mat_edges(&g) == 48);
    permute(&h2, &g);
    iso_timed(&h, &h2, "rook's graph against the Shrikhande graph", false);
    permute(&h2, &h);
    iso_timed(&h, &h2, "rook's graph against a copy", true);
    permute(&h2, &g);
    iso_timed(&g, &h2, "Shrikhande graph against a copy", true);
}

/* ---- the parameters ---- */
static bool params_equal(const game_params *a, const game_params *b)
{
    return a->mode == b->mode && a->n_base == b->n_base && a->n_min == b->n_min;
}

static void test_params(int rounds)
{
    static const char alphabet[] = "0123456789-x+ .abc\t9";
    static const char *fixed[] = {
        "", "0", "0-", "0-15", "0-15x", "0-15x4", "0-15x4junk", "1-19x5", "1-19x6", "1-19x7", "2-19x5",
        "0-2000x1000", "0-2000x1001", "0-2001x1", "0-1999x999", "0-0x0", "0-1x1", "0-2x1", "0-3x1",
        "99999999999999999999-5x5", "0-99999999999999999999x5", "0-10x99999999999999999999",
        "0--5x5", "0-5x-5", "-1-5x5", "0-2147483647x1", "0-4294967296x1", "0-4294967297x4294967296",
        "000-0015x004", "1-12x6", "1-11x6", "1-10x5", "1-9x5"
    };
    int r, i, valid = 0, invalid = 0;
    for (i = 0; i < (int)lenof(fixed); i++) {
        game_params p, q;
        char *e;
        const char *err;
        decode_params(&p, fixed[i]);
        err = validate_params(&p, true);
        e = encode_params(&p, true);
        decode_params(&q, e);
        CHECK(params_equal(&p, &q));
        sfree(e);
        (void)err;
    }
    {
        game_params p;
        decode_params(&p, "0-15x4");           CHECK(p.mode == 0 && p.n_base == 15 && p.n_min == 4 && !validate_params(&p, true));
        decode_params(&p, "1-19x6");           CHECK(p.mode == 1 && p.n_base == 19 && p.n_min == 6 && !validate_params(&p, true));
        decode_params(&p, "1-19x7");           CHECK(validate_params(&p, true) != NULL);
        decode_params(&p, "0-2000x1000");      CHECK(!validate_params(&p, true));
        decode_params(&p, "0-2001x1");         CHECK(validate_params(&p, true) != NULL);
        decode_params(&p, "0-1999x1000");      CHECK(validate_params(&p, true) != NULL);
        decode_params(&p, "0-2x1");            CHECK(!validate_params(&p, true));
        decode_params(&p, "0-1x1");            CHECK(validate_params(&p, true) != NULL);
        decode_params(&p, "0-5x0");            CHECK(validate_params(&p, true) != NULL);
        decode_params(&p, "5-15x4");           CHECK(validate_params(&p, true) != NULL);
        decode_params(&p, "garbage");          CHECK(params_equal(&p, &default_presets[0]));
        decode_params(&p, "99999999999999999999-5x5"); CHECK(validate_params(&p, true) != NULL);
    }
    for (r = 0; r < rounds; r++) {
        char buf[64];
        int len = rnd(24), i2;
        game_params p, q, *d;
        const char *err;
        char *e;
        config_item *cfg;
        if (r & 1) {                    /* numbers in the right places */
            int w1 = rnd(3), w2 = rnd(14), w3 = rnd(12);
            char *b = buf;
            for (i2 = 0; i2 < 3; i2++) {
                int digits = i2 == 0 ? w1 : i2 == 1 ? w2 : w3, d2;
                if (i2 == 1) *b++ = '-';
                if (i2 == 2) *b++ = 'x';
                for (d2 = 0; d2 < digits; d2++) *b++ = (char)('0' + rnd(10));
                if (!rnd(8) && b < buf + 40) *b++ = alphabet[rnd(sizeof alphabet - 1)];
            }
            *b = 0;
        } else {
            for (i2 = 0; i2 < len; i2++) buf[i2] = alphabet[rnd(sizeof alphabet - 1)];
            buf[len] = 0;
        }
        decode_params(&p, buf);
        err = validate_params(&p, true);
        if (err) invalid++;
        else {
            valid++;
            CHECK(p.mode == MODE_DEFAULT ? p.n_min >= 1 : (p.n_min == 5 || p.n_min == 6));
            CHECK(p.n_base <= MAX_BASE_POINTS && (long)p.n_base >= 2L * p.n_min);
        }
        e = encode_params(&p, true);
        decode_params(&q, e);
        CHECK(params_equal(&p, &q));
        sfree(e);
        /* the same through the dialog */
        cfg = game_configure(&p);
        d = custom_params(cfg);
        CHECK(params_equal(&p, d));
        sfree(d);
        sfree(cfg[1].u.string.sval);
        sfree(cfg[2].u.string.sval);
        for (i2 = 0; i2 < 2; i2++) {
            int len2 = rnd(14), j;
            char b2[40];
            if (r & 2) { for (j = 0; j < len2; j++) b2[j] = alphabet[rnd(sizeof alphabet - 1)]; }
            else { for (j = 0; j < len2; j++) b2[j] = (char)('0' + rnd(10)); }
            b2[len2] = 0;
            cfg[1 + i2].u.string.sval = dupstr(b2);
        }
        cfg[0].u.choices.selected = rnd(3);
        d = custom_params(cfg);
        err = validate_params(d, true);
        if (!err) CHECK(d->n_base >= 2 * d->n_min && d->n_base <= MAX_BASE_POINTS && d->n_min >= 1);
        sfree(d);
        sfree(cfg[1].u.string.sval);
        sfree(cfg[2].u.string.sval);
        sfree(cfg);
    }
    CHECK(config_int("12") == 12);
    CHECK(config_int("  12  ") == 12);
    CHECK(config_int("-3") == -3);
    CHECK(config_int("") == 0);
    CHECK(config_int("abc") == 0);
    CHECK(config_int("1 2") == 0);
    CHECK(config_int("12a") == 0);
    CHECK(config_int("99999999999999999999") >= 100000000);
    CHECK(config_int("-99999999999999999999") <= -100000000);
    {
        /* the presets are valid, and the menu has them all */
        struct preset_menu *m = game_preset_menu();
        int n = 0;
        for (i = 0; i < m->n_entries; i++) {
            if (m->entries[i].params) {
                CHECK(validate_params(m->entries[i].params, true) == NULL);
                n++;
                free_params(m->entries[i].params);
            }
            sfree(m->entries[i].title);
        }
        CHECK(n == (int)(lenof(default_presets) + lenof(special_presets)));
        sfree(m->entries);
        sfree(m);
    }
    printf("params: %d random strings (%d valid, %d not)\n", rounds, valid, invalid);
}

/* every combination of the sizes of a small game */
static void test_range(int maxbase)
{
    int mode, nb, nm, games = 0, bad = 0, invalid = 0;
    double t0 = now();
    for (mode = 0; mode < 2; mode++)
        for (nb = 0; nb <= maxbase; nb++)
            for (nm = 0; nm <= nb / 2 + 2; nm++) {
                game_params p;
                bool expect;
                const char *err;
                int seed;
                p.mode = mode; p.n_base = nb; p.n_min = nm;
                expect = nm >= 1 && nb >= 2 * nm && (mode == 0 || nm == 5 || nm == 6);
                err = validate_params(&p, true);
                if (expect != (err == NULL)) { printf("FAIL range: %d-%dx%d: %s\n", mode, nb, nm, err ? err : "valid"); failures++; bad++; }
                if (err) { invalid++; continue; }
                for (seed = 0; seed < 2; seed++) {
                    char sbuf[32], *aux = NULL, *desc;
                    random_state *r;
                    game_state *s, *t;
                    char *mv;
                    const char *e2 = NULL;
                    int steps = 0;
                    sprintf(sbuf, "r%d-%d-%d-%d", mode, nb, nm, seed);
                    r = random_new(sbuf, strlen(sbuf));
                    desc = new_game_desc(&p, r, &aux, false);
                    if (validate_desc(&p, desc)) { printf("FAIL range: %s: bad description\n", sbuf); failures++; bad++; }
                    else {
                        s = new_game(NULL, &p, desc);
                        check_state(s);
                        CHECK(bg_points(&s->g) == nb && !s->solved);
                        games++;
                        mv = solve_game(s, s, NULL, &e2);
                        if (!mv) { printf("FAIL range: %s: solve: %s\n", sbuf, e2); failures++; bad++; }
                        else {
                            t = execute_move(s, mv);
                            if (!t || !t->solved) { printf("FAIL range: %s: solution fails\n", sbuf); failures++; bad++; }
                            if (t) { check_state(t); free_game(t); }
                            sfree(mv);
                        }
                        /* and by hints */
                        t = dup_game(s);
                        while (!t->solved && steps < 20 * nb + 20) {
                            game_state *u;
                            mv = hint_game(s, t, &e2);
                            if (!mv) { printf("FAIL range: %s: hint: %s\n", sbuf, e2); failures++; bad++; break; }
                            u = execute_move(t, mv);
                            sfree(mv);
                            if (!u) { printf("FAIL range: %s: bad hint\n", sbuf); failures++; bad++; break; }
                            free_game(t);
                            t = u;
                            steps++;
                        }
                        CHECK(t->solved);
                        free_game(t);
                        free_game(s);
                    }
                    sfree(desc); sfree(aux); random_free(r);
                }
            }
    printf("range: %d games of all sizes up to %d points (%d combinations are not valid), %d wrong, %.2f s\n",
           games, maxbase, invalid, bad, now() - t0);
}

/* ---- bad descriptions and moves must not hurt ---- */
static char *mutate(const char *desc, int n_ops)
{
    static const char alpha[] = "0123456789-,;x:S 9";
    size_t len = strlen(desc), cap = len * 2 + 64;
    char *b = snewn(cap, char);
    int op;
    strcpy(b, desc);
    for (op = 0; op < n_ops; op++) {
        size_t l = strlen(b);
        size_t pos = l ? (size_t)rnd((int)l) : 0;
        switch (rnd(8)) {
          case 0: b[pos] = 0; break;                                          /* cut */
          case 1: if (l) memmove(b + pos, b + pos + 1, l - pos); break;      /* delete */
          case 2: if (l) b[pos] = alpha[rnd(sizeof alpha - 1)]; break;       /* replace */
          case 3: if (l + 2 < cap) { memmove(b + pos + 1, b + pos, l - pos + 1); b[pos] = alpha[rnd(sizeof alpha - 1)]; } break;
          case 4: {                                                           /* repeat a piece */
            size_t n = (size_t)rnd(12);
            if (pos + n > l) n = l - pos;
            if (l + n + 2 < cap) { memmove(b + pos + n, b + pos, l - pos + 1); memcpy(b + pos, b + pos + n, n); }
            break;
          }
          case 5: if (l > 1) { size_t q = (size_t)rnd((int)l); char t = b[pos]; b[pos] = b[q]; b[q] = t; } break;
          default:                                                            /* a digit up or down */
            if (l) {
                size_t q;
                for (q = pos; q < l; q++)
                    if (b[q] >= '0' && b[q] <= '9') { b[q] = (char)('0' + (b[q] - '0' + 1 + rnd(8)) % 10); break; }
            }
            break;
        }
    }
    return b;
}

static void test_descfuzz(int rounds)
{
    static const struct { int mode, nb, nm; } ps[] = { { 0, 15, 4 }, { 1, 19, 5 }, { 0, 30, 8 }, { 0, 12, 6 }, { 0, 2, 1 }, { 0, 40, 3 } };
    enum { NP = lenof(ps), PER = 3 };
    char *descs[NP * PER];
    game_params pp[NP];
    int i, r, ok = 0, bad = 0, played = 0;
    for (i = 0; i < NP; i++) {
        int s;
        pp[i].mode = ps[i].mode; pp[i].n_base = ps[i].nb; pp[i].n_min = ps[i].nm;
        for (s = 0; s < PER; s++) {
            char sbuf[16], *aux = NULL;
            random_state *rr;
            sprintf(sbuf, "fz%d.%d", i, s);
            rr = random_new(sbuf, strlen(sbuf));
            descs[i * PER + s] = new_game_desc(&pp[i], rr, &aux, false);
            CHECK(validate_desc(&pp[i], descs[i * PER + s]) == NULL);
            sfree(aux);
            random_free(rr);
        }
    }
    for (r = 0; r < rounds; r++) {
        int pi = rnd(NP), di = pi * PER + rnd(PER);
        int use = rnd(5) ? pi : rnd(NP);        /* sometimes the parameters of another game */
        char *m = r % 11 == 0 ? dupstr(descs[di]) : mutate(descs[di], 1 + rnd(3));
        const char *err = validate_desc(&pp[use], m);
        if (err) bad++;
        else {
            game_state *s = new_game(NULL, &pp[use], m);
            ok++;
            check_state(s);
            if (pp[use].n_base <= 19 && !(r % 4)) {
                const char *e2 = NULL;
                char *mv = solve_game(s, s, NULL, &e2);
                if (mv) {
                    game_state *t = execute_move(s, mv);
                    CHECK(t && t->solved);
                    if (t) free_game(t);
                    sfree(mv);
                }
                mv = hint_game(s, s, &e2);
                if (mv) sfree(mv);
                played++;
            }
            free_game(s);
        }
        sfree(m);
    }
    /* strings made of the right kind of characters */
    for (r = 0; r < rounds; r++) {
        static const char alpha[] = "0123456789-,;";
        char b[200];
        int len = rnd(150), j, pi = rnd(NP);
        for (j = 0; j < len; j++) b[j] = alpha[rnd(r & 1 ? 13 : 11)];
        b[len] = 0;
        if (!validate_desc(&pp[pi], b)) { printf("FAIL descfuzz: accepted %s\n", b); failures++; }
    }
    for (i = 0; i < NP * PER; i++) sfree(descs[i]);
    printf("descfuzz: %d mutated descriptions: %d accepted (%d of them played), %d refused\n", rounds, ok, played, bad);
}

static void test_moves(int rounds)
{
    static const char alpha[] = "0123456789:-;S 9";
    char *aux = NULL, *desc;
    game_params p = { 0, 19, 5 };
    random_state *r0 = random_new("mv", 2);
    game_state *orig;
    int r, acc = 0;
    desc = new_game_desc(&p, r0, &aux, false);
    orig = new_game(NULL, &p, desc);
    for (r = 0; r < rounds; r++) {
        char b[160], *q = b;
        game_state *s;
        int n = 1 + rnd(5), i;
        if (r & 1) {                    /* strings of the right shape */
            if (!rnd(4)) *q++ = 'S';
            for (i = 0; i < n; i++) {
                switch (rnd(4)) {
                  case 0: q += sprintf(q, "1:%d-%d-%d;", rnd(24), rnd(500), rnd(500)); break;
                  case 1: q += sprintf(q, "2:%d-%d;", rnd(24), rnd(24)); break;
                  case 2: q += sprintf(q, "4:%d;", rnd(24)); break;
                  default: q += sprintf(q, "8:%d-%d;", rnd(24), rnd(24)); break;
                }
            }
            *q = 0;
        } else {
            int len = rnd(40);
            for (i = 0; i < len; i++) b[i] = alpha[rnd(sizeof alpha - 1)];
            b[len] = 0;
        }
        s = execute_move(orig, b);
        if (s) { acc++; check_state(s); free_game(s); }
    }
    printf("moves: %d strings, %d of them were moves\n", rounds, acc);
    free_game(orig);
    sfree(desc); sfree(aux); random_free(r0);
}

/* random moves (that are all right), and the state has to stay right */
static void test_play(int rounds)
{
    int r, solved = 0;
    for (r = 0; r < rounds; r++) {
        static const struct { int mode, nb, nm; } ps[] = { { 0, 15, 4 }, { 0, 23, 6 }, { 1, 19, 5 }, { 0, 40, 6 }, { 0, 8, 2 } };
        game_params p;
        char sbuf[16], *aux = NULL, *desc;
        random_state *rr;
        game_state *s;
        int step;
        p.mode = ps[r % 5].mode; p.n_base = ps[r % 5].nb; p.n_min = ps[r % 5].nm;
        sprintf(sbuf, "pl%d", r);
        rr = random_new(sbuf, strlen(sbuf));
        desc = new_game_desc(&p, rr, &aux, false);
        s = new_game(NULL, &p, desc);
        for (step = 0; step < 300 && !s->solved; step++) {
            char mv[64];
            int a = rnd(p.n_base), b = rnd(p.n_base);
            game_state *t;
            switch (rnd(5)) {
              case 0: sprintf(mv, "4:%d;", a); break;
              case 1: sprintf(mv, "8:%d-%d;", a, b); break;
              case 2: sprintf(mv, "1:%d-%d-%d;", a, rnd(300), rnd(300)); break;
              default: sprintf(mv, "2:%d-%d;", a, b); break;
            }
            t = execute_move(s, mv);
            if (!t) continue;
            check_state(t);
            free_game(s);
            s = t;
        }
        if (s->solved) solved++;
        free_game(s);
        sfree(desc); sfree(aux); random_free(rr);
    }
    printf("play: %d games played at random (%d were solved by luck)\n", rounds, solved);
}

/* ---- graphs with many symmetries, and graphs that cannot have the minor ---- */
static void mk_complete(mat *m, int k) { int i, j; mat_clear(m, k); for (i = 0; i < k; i++) for (j = i + 1; j < k; j++) mat_edge(m, i, j); }
static void mk_cycle(mat *m, int k) { int i; mat_clear(m, k); for (i = 0; i < k && k > 2; i++) mat_edge(m, i, (i + 1) % k); if (k == 2) mat_edge(m, 0, 1); }
static void mk_path(mat *m, int k) { int i; mat_clear(m, k); for (i = 0; i + 1 < k; i++) mat_edge(m, i, i + 1); }
static void mk_kab(mat *m, int a, int b) { int i, j; mat_clear(m, a + b); for (i = 0; i < a; i++) for (j = 0; j < b; j++) mat_edge(m, i, a + j); }
static void mk_grid(mat *m, int r, int c)
{
    int i, j;
    mat_clear(m, r * c);
    for (i = 0; i < r; i++) for (j = 0; j < c; j++) {
        if (j + 1 < c) mat_edge(m, i * c + j, i * c + j + 1);
        if (i + 1 < r) mat_edge(m, i * c + j, (i + 1) * c + j);
    }
}
static void mk_wheel(mat *m, int k) { int i; mk_cycle(m, k); m->n = k + 1; for (i = 0; i < k; i++) mat_edge(m, i, k); }

static int solve_mats(const mat *g, const mat *h, long limit, long *nodes, int *labs_ok)
{
    struct msolver S;
    bgraph b;
    word_t *hadj = mat_rows(h);
    int rc;
    mat_to_bg(g, &b);
    ms_init(&S, &b, hadj, h->n, limit);
    S.work_limit = SOLVE_WORK;
    rc = ms_solve(&S);
    if (nodes) *nodes = S.nodes;
    if (rc == 1) { bool v = model_valid(&b, hadj, h->n, S.lab); if (labs_ok) *labs_ok = v; if (!v) { printf("FAIL sym: model is not valid\n"); failures++; } }
    ms_free(&S);
    bg_free(&b);
    sfree(hadj);
    return rc;
}

static void test_sym(int rounds)
{
    static mat h, g;
    int r, yes = 0, giveup = 0, no = 0, k;
    long maxn = 0, nodes;
    double t0 = now();
    /* minors with very many automorphisms, in graphs that have them */
    for (k = 3; k <= 12; k++) {
        int rep;
        for (rep = 0; rep < rounds; rep++) {
            int kind = rnd(5), n, rc;
            switch (kind) {
              case 0: mk_complete(&h, k); break;
              case 1: mk_cycle(&h, k); break;
              case 2: mk_path(&h, k); break;
              case 3: mk_kab(&h, k / 2, k - k / 2); break;
              default: mat_clear(&h, k); break;            /* no edges at all */
            }
            n = k + rnd(2 * k + 1);
            plant(&g, &h, n, rnd(10));
            rc = solve_mats(&g, &h, SOLVE_NODES, &nodes, NULL);
            if (nodes > maxn) maxn = nodes;
            if (rc == 1) yes++;
            else if (rc == -1) { giveup++; printf("  gave up: kind %d, k=%d n=%d\n", kind, k, g.n); }
            else { no++; printf("FAIL sym: kind %d k=%d n=%d: no minor, but there is one\n", kind, k, g.n); failures++; }
            if (kind == 0 && k > 10 && rep > 2) break;      /* these are the slow ones */
        }
    }
    printf("sym: planted: %d solved, %d gave up, %d refused wrongly, %ld nodes at most\n", yes, giveup, no, maxn);
    /* planar graphs have no K5 and no K3,3 */
    {
        int rc, nno = 0, ngive = 0;
        static const struct { int r, c; } grids[] = { { 2, 3 }, { 3, 3 }, { 3, 4 }, { 4, 4 }, { 3, 5 }, { 2, 8 } };
        int gi;
        for (gi = 0; gi < (int)lenof(grids); gi++) {
            mk_grid(&g, grids[gi].r, grids[gi].c);
            mk_complete(&h, 5);
            rc = solve_mats(&g, &h, 5000000L, &nodes, NULL);
            if (rc == 1) { printf("FAIL sym: K5 in the %dx%d grid\n", grids[gi].r, grids[gi].c); failures++; }
            else if (rc == 0) nno++; else ngive++;
            mk_kab(&h, 3, 3);
            rc = solve_mats(&g, &h, 5000000L, &nodes, NULL);
            if (rc == 1) { printf("FAIL sym: K3,3 in the %dx%d grid\n", grids[gi].r, grids[gi].c); failures++; }
            else if (rc == 0) nno++; else ngive++;
        }
        for (k = 4; k <= 8; k++) {
            mk_wheel(&g, k);
            mk_complete(&h, 5);
            rc = solve_mats(&g, &h, 5000000L, &nodes, NULL);
            if (rc == 1) { printf("FAIL sym: K5 in the wheel of %d\n", k); failures++; }
            else if (rc == 0) nno++; else ngive++;
            mk_complete(&h, 4);                          /* the wheel has K4 */
            rc = solve_mats(&g, &h, 5000000L, &nodes, NULL);
            if (rc != 1) { printf("FAIL sym: no K4 in the wheel of %d (%d)\n", k, rc); failures++; }
        }
        /* K5 is not in K6 without enough edges, but is in K6 and in K5 plus a point */
        mk_complete(&g, 6);
        mk_complete(&h, 5);
        CHECK(solve_mats(&g, &h, 1000000L, NULL, NULL) == 1);
        mk_complete(&g, 5);
        CHECK(solve_mats(&g, &h, 1000000L, NULL, NULL) == 1);
        mk_complete(&g, 4);
        CHECK(solve_mats(&g, &h, 1000000L, NULL, NULL) == 0);
        printf("sym: planar graphs: %d refused, %d gave up\n", nno, ngive);
    }
    /* many points, a minor with huge symmetry, no way: the answer must not be "yes" */
    for (r = 0; r < 3; r++) {
        int rc;
        mk_complete(&h, 9 + r);
        mk_cycle(&g, 30);               /* a cycle has no minor with 36 or more edges */
        rc = solve_mats(&g, &h, 2000000L, &nodes, NULL);
        CHECK(rc != 1);
        if (rc == 0) no++;
    }
    printf("sym: %.2f s\n", now() - t0);
}

/* ---- a minor with more than 64 points: a set of labels needs two words ---- */
static void test_bigk(int rounds)
{
    static mat h, g;
    int r, ok = 0, giveup = 0, bad = 0;
    long maxn = 0;
    double t0 = now(), worst = 0;
    for (r = 0; r < rounds; r++) {
        int k = 60 + rnd(80), n, rc, kind = r % 4, i;
        long nodes;
        double t1;
        switch (kind) {
          case 0: mk_path(&h, k); break;
          case 1: mk_cycle(&h, k); break;
          case 2: rand_mat(&h, k, 2 + rnd(3)); break;
          default:
            mat_clear(&h, k);                   /* a tree */
            for (i = 1; i < k; i++) mat_edge(&h, i, rnd(i));
            break;
        }
        n = k + 5 + rnd(TN - k - 5);
        if (n > 2 * k + 30) n = 2 * k + 30;
        plant(&g, &h, n, rnd(3));
        t1 = now();
        rc = solve_mats(&g, &h, SOLVE_NODES, &nodes, NULL);
        t1 = now() - t1;
        if (t1 > worst) worst = t1;
        if (nodes > maxn) maxn = nodes;
        if (getenv("MF_VERBOSE")) printf("  bigk round %d: kind %d k=%d n=%d rc=%d nodes=%ld %.3f s\n", r, kind, k, g.n, rc, nodes, t1);
        if (rc == 1) ok++;
        else if (rc == -1) giveup++;
        else { bad++; printf("FAIL bigk: kind %d k=%d n=%d: no minor, but there is one\n", kind, k, g.n); failures++; }
        if (rc == 1 && r < 8) {
            game_state *s = mkstate(&g, &h);
            check_solution(s, "bigk");
            free_game(s);
        }
    }
    printf("bigk: %d rounds: %d solved, %d gave up, %d refused wrongly, %ld nodes at most, %.3f s at most, %.2f s in all\n",
           rounds, ok, giveup, bad, maxn, worst, now() - t0);
}

/* ---- the search alone, and the pieces of the generator alone ---- */
static void test_pieces(int per)
{
    static const struct { int nb, nm; } cfgs[] = { { 15, 4 }, { 23, 6 }, { 30, 8 }, { 50, 10 } };
    int c, seed, mode;
    for (mode = 0; mode < 2; mode++) {
        long steps = 0, fails = 0, giveups = 0, games = 0;
        double t0 = now();
        use_pieces = mode == 0;
        for (c = 0; c < (int)lenof(cfgs); c++) {
            game_params p = { 0, cfgs[c].nb, cfgs[c].nm };
            for (seed = 0; seed < per; seed++) {
                char sbuf[16], *aux = NULL, *desc;
                random_state *rr;
                game_state *orig, *cur;
                int n = 0;
                sprintf(sbuf, "pc%d.%d", c, seed);
                rr = random_new(sbuf, strlen(sbuf));
                desc = new_game_desc(&p, rr, &aux, false);
                orig = new_game(NULL, &p, desc);
                cur = dup_game(orig);
                games++;
                while (!cur->solved && n < 20 * p.n_base) {
                    const char *err = NULL;
                    char *mv = hint_game(orig, cur, &err);
                    game_state *nx;
                    if (!mv) {
                        if (!strncmp(err, "No solution was found in time", 29)) giveups++;
                        else { printf("FAIL pieces(%d): %s\n", mode, err); failures++; }
                        fails++;
                        break;
                    }
                    nx = execute_move(cur, mv);
                    sfree(mv);
                    if (!nx) { printf("FAIL pieces: bad move\n"); failures++; break; }
                    free_game(cur);
                    cur = nx;
                    n++;
                }
                steps += n;
                if (mode == 0 && !cur->solved) { printf("FAIL pieces: not solved with the pieces\n"); failures++; }
                free_game(cur); free_game(orig); sfree(desc); sfree(aux); random_free(rr);
            }
        }
        printf("pieces %s: %ld games, %ld steps, %ld not finished (%ld of them for want of time), %.2f s\n",
               mode == 0 ? "on " : "off", games, steps, fails, giveups, now() - t0);
    }
    use_pieces = true;
}

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "all";
    int n = argc > 2 ? atoi(argv[2]) : 200;
    bool all = !strcmp(what, "all");
    rs = random_new("mftest", 6);
    if (all || !strcmp(what, "sets")) test_sets(n);
    if (all || !strcmp(what, "ops")) test_ops(n);
    if (all || !strcmp(what, "brute")) test_brute(n);
    if (all || !strcmp(what, "semantic")) test_semantic(n);
    if (all || !strcmp(what, "planted")) test_planted(n);
    if (all || !strcmp(what, "hints")) test_hints(n > 20 ? 20 : n, 0);
    if (all || !strcmp(what, "iso")) { test_iso(n); test_iso_big(n > 40 ? 40 : n); }
    if (all || !strcmp(what, "params")) test_params(n * 10);
    if (all || !strcmp(what, "range")) test_range(all ? 24 : n);
    if (all || !strcmp(what, "descfuzz")) test_descfuzz(n * 10);
    if (all || !strcmp(what, "moves")) test_moves(n * 10);
    if (all || !strcmp(what, "play")) test_play(n > 50 ? 50 : n);
    if (all || !strcmp(what, "sym")) test_sym(all ? 3 : n);
    if (all || !strcmp(what, "bigk")) test_bigk(all ? (n / 10 > 4 ? n / 10 : 4) : n);
    if (all || !strcmp(what, "pieces")) test_pieces(all ? 3 : n);
    printf(failures ? "%d FAILURES\n" : "all passed\n", failures);
    return failures != 0;
}
