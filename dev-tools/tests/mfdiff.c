/*
 * Compares two versions of Minor Finder: the old one (-DMF_OLD, masks of 32 bits) and the new one
 * (sets of any width).  Both are fed the same things from a generator of their own and have to
 * print the same: the solver (the result, the number of nodes, the labels, the steps of the
 * plan) on random graphs, and the game (descriptions, moves, hints and solutions).
 *
 *   mfdiff solver <rounds> <seed>     one line for each instance
 *   mfdiff game <games> <seed>        one line for each step of each game
 *
 * Build with tests/empty.c as the game source and -I of the directory of the version.
 * The new one has to be built with -DMF_NO_PIECES (the old one never tried the pieces first).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "minorfinder.c"

static unsigned long long rs64 = 88172645463325252ULL;
static unsigned rnd32(void)
{
    rs64 ^= rs64 >> 12;
    rs64 ^= rs64 << 25;
    rs64 ^= rs64 >> 27;
    return (unsigned)((rs64 * 2685821657736338717ULL) >> 32);
}
static int rnd(int n) { return (int)(rnd32() % (unsigned)n); }

#define N 24
typedef struct { int n; unsigned char a[N][N]; } mat;

static void rand_mat(mat *m, int n, int pct)
{
    int i, j;
    memset(m, 0, sizeof *m);
    m->n = n;
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++)
        if (rnd(100) < pct) m->a[i][j] = m->a[j][i] = 1;
}

/* a graph that has the minor h by construction (split points, add hanging points, more edges) */
static void plant(mat *g, const mat *h, int target_n, int extra_pct)
{
    int n = h->n, i, j;
    mat cur = *h;
    int perm[N];
    while (n < target_n) {
        int op = rnd(10), v = rnd(n), w = n++;
        for (i = 0; i < w; i++) cur.a[w][i] = cur.a[i][w] = 0;
        if (op < 7) {
            for (i = 0; i < w; i++)
                if (cur.a[v][i] && rnd(2)) { cur.a[w][i] = cur.a[i][w] = 1; if (rnd(2)) {} else cur.a[v][i] = cur.a[i][v] = 0; }
            cur.a[v][w] = cur.a[w][v] = 1;
        } else if (op < 9) {
            cur.a[v][w] = cur.a[w][v] = 1;
        }
        cur.n = n;
    }
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++)
        if (rnd(100) < extra_pct) cur.a[i][j] = cur.a[j][i] = 1;
    for (i = 0; i < n; i++) perm[i] = i;
    for (i = n - 1; i > 0; i--) { j = rnd(i + 1); int t = perm[i]; perm[i] = perm[j]; perm[j] = t; }
    memset(g, 0, sizeof *g);
    g->n = n;
    for (i = 0; i < n; i++) for (j = 0; j < n; j++) g->a[perm[i]][perm[j]] = cur.a[i][j];
}

/* ---- the solver ---- */
static void print_plan(const struct plan *pl, int k)
{
    int i;
    printf(" plan");
    for (i = 0; i < pl->n; i++) printf(" %c%d,%d", pl->kind[i], pl->a[i], pl->b[i]);
    printf(" roots");
    for (i = 0; i < k; i++) printf(" %d", pl->root[i]);
}

static void solver_instance(const mat *g, const mat *h, long limit, unsigned rng)
{
    int n = g->n, k = h->n, i, j, rc, v;
    long nodes;
    int labbuf[256], lab2[256];
#ifdef MF_OLD
    bgraph b;
    mask_t hadj[MAXM];
    struct msolver S;
    struct plan pl;
    memset(&b, 0, sizeof b);
    b.alive = n == 32 ? ~0u : ((mask_t)1 << n) - 1;
    for (i = 0; i < n; i++) for (j = 0; j < n; j++) if (g->a[i][j]) b.adj[i] |= (mask_t)1 << j;
    for (i = 0; i < k; i++) { hadj[i] = 0; for (j = 0; j < k; j++) if (h->a[i][j]) hadj[i] |= (mask_t)1 << j; }
    ms_init(&S, &b, hadj, k, limit);
    S.rng = rng;
    rc = ms_solve(&S);
    nodes = S.nodes;
    for (v = 0; v < MAXB; v++) labbuf[v] = rc == 1 ? S.lab[v] : -1;
    printf("n=%d k=%d rc=%d nodes=%ld lab", n, k, rc, nodes);
    for (v = 0; v < n; v++) printf(" %d", labbuf[v]);
    if (rc == 1) {
        printf(" valid=%d", model_valid(&b, hadj, k, labbuf));
        for (v = 0; v < MAXB; v++) lab2[v] = labbuf[v];
        if (make_plan(&b, hadj, k, lab2, &pl)) print_plan(&pl, k);
        else printf(" noplan");
        printf(" pruned");
        for (v = 0; v < n; v++) printf(" %d", lab2[v]);
    }
    printf("\n");
#else
    bgraph b;
    word_t *hadj;
    struct msolver S;
    struct plan pl;
    int kw = set_words(k);
    bg_init(&b, n);
    set_fill(BG_ALIVE(&b), n, b.nw);
    for (i = 0; i < n; i++) for (j = 0; j < n; j++) if (g->a[i][j]) set_add(BG_ADJ(&b, i), j);
    hadj = snewn((size_t)k * kw, word_t);
    memset(hadj, 0, (size_t)k * kw * sizeof(word_t));
    for (i = 0; i < k; i++) for (j = 0; j < k; j++) if (h->a[i][j]) set_add(ROW(hadj, kw, i), j);
    ms_init(&S, &b, hadj, k, limit);
    S.rng = rng;
    rc = ms_solve(&S);
    nodes = S.nodes;
    for (v = 0; v < n; v++) labbuf[v] = rc == 1 ? S.lab[v] : -1;
    printf("n=%d k=%d rc=%d nodes=%ld lab", n, k, rc, nodes);
    for (v = 0; v < n; v++) printf(" %d", labbuf[v]);
    if (rc == 1) {
        printf(" valid=%d", model_valid(&b, hadj, k, labbuf));
        for (v = 0; v < n; v++) lab2[v] = labbuf[v];
        if (make_plan(&b, hadj, k, lab2, &pl)) print_plan(&pl, k);
        else printf(" noplan");
        plan_free(&pl);
        printf(" pruned");
        for (v = 0; v < n; v++) printf(" %d", lab2[v]);
    }
    printf("\n");
    ms_free(&S);
    bg_free(&b);
    sfree(hadj);
#endif
}

static void test_solver(int rounds)
{
    int r;
    for (r = 0; r < rounds; r++) {
        mat g, h;
        int planted = rnd(2);
        int k = 1 + rnd(6), n;
        long limit = rnd(4) == 0 ? 300 + rnd(3000) : 400000;
        unsigned rng = rnd(3) == 0 ? rnd32() | 1 : 0;
        rand_mat(&h, k, rnd(101));
        if (planted) {
            n = k + rnd(23 - k + 1);
            plant(&g, &h, n, rnd(25));
        } else {
            n = k + rnd(23 - k + 1);
            if (n < 2) n = 2;
            rand_mat(&g, n, 5 + rnd(60));
        }
        if (g.n < k) continue;
        solver_instance(&g, &h, limit, rng);
    }
}

/* ---- the game ---- */
static bool alive_p(const game_state *s, int v)
{
#ifdef MF_OLD
    return s->g.alive >> v & 1;
#else
    return set_has(BG_ALIVE(&s->g), v);
#endif
}
static bool adj_p(const game_state *s, int a, int b)
{
#ifdef MF_OLD
    return s->g.adj[a] >> b & 1;
#else
    return set_has(BG_ADJ(&s->g, a), b);
#endif
}

static void dump_state(const game_state *s)
{
    int v, w, n = s->params.n_base;
    printf(" solved=%d cheated=%d;", s->solved, s->cheated);
    for (v = 0; v < n; v++) {
        if (!alive_p(s, v)) continue;
        printf(" %d(%ld,%ld):", v, s->x[v], s->y[v]);
        for (w = 0; w < n; w++) if (adj_p(s, v, w)) printf("%d,", w);
    }
}

static void test_game(int games, int seed0)
{
    int g;
    for (g = 0; g < games; g++) {
        game_params p;
        char sbuf[32], *aux = NULL, *desc, *mv;
        random_state *r;
        game_state *orig, *cur;
        int step, nb, nm;
        const char *err;
        p.mode = rnd(3) == 0;
        nm = 4 + rnd(3);
        if (p.mode) nm = 5 + rnd(2);
        nb = nm >= 5 && p.mode ? 19 + rnd(5) : 15 + rnd(9);
        if (nb < 15) nb = 15;
        p.n_base = nb; p.n_min = nm;
        if (validate_params(&p, true)) continue;
        sprintf(sbuf, "g%d-%d", seed0, g);
        r = random_new(sbuf, strlen(sbuf));
        desc = new_game_desc(&p, r, &aux, false);
        err = validate_desc(&p, desc);
        printf("game %d-%dx%d %s: %s%s\n", p.mode, nb, nm, sbuf, err ? "INVALID " : "", desc);
        if (err) { sfree(desc); sfree(aux); random_free(r); continue; }
        orig = new_game(NULL, &p, desc);
        cur = dup_game(orig);
        /* random moves, many of them wrong */
        for (step = 0; step < 40; step++) {
            char buf[80];
            int t = rnd(5), a = rnd(nb + 1), b = rnd(nb + 1);
            game_state *nx;
            switch (t) {
              case 0: sprintf(buf, "1:%d-%d-%d;", a, 16 + rnd(16 * nb), 16 + rnd(16 * nb)); break;
              case 1: case 2: sprintf(buf, "2:%d-%d;", a, b); break;
              case 3: sprintf(buf, "4:%d;", a); break;
              default: sprintf(buf, "8:%d-%d;", a, b); break;
            }
            nx = execute_move(cur, buf);
            printf(" move %s -> %s", buf, nx ? "ok" : "refused");
            if (nx) { dump_state(nx); free_game(cur); cur = nx; }
            printf("\n");
        }
        /* hints until the end, from the position that the moves made if they leave a solution */
        free_game(cur);
        cur = dup_game(orig);
        for (step = 0; step < 120 && !cur->solved; step++) {
            const char *e = NULL;
            game_state *nx;
            mv = hint_game(orig, cur, &e);
            if (!mv) { printf(" hint none: %s\n", e); break; }
            printf(" hint %s", mv);
            nx = execute_move(cur, mv);
            if (!nx) { printf(" REFUSED\n"); sfree(mv); break; }
            dump_state(nx);
            printf("\n");
            free_game(cur);
            cur = nx;
            sfree(mv);
            if (step % 7 == 3) {
                /* and a move of the player's: delete a random point */
                char buf[32];
                sprintf(buf, "4:%d;", rnd(nb));
                nx = execute_move(cur, buf);
                if (nx) { printf(" player %s", buf); dump_state(nx); printf("\n"); free_game(cur); cur = nx; }
            }
        }
        free_game(cur);
        {
            const char *e = NULL;
            mv = solve_game(orig, orig, NULL, &e);
            if (mv) {
                game_state *s = execute_move(orig, mv);
                printf(" solve %s -> %s\n", mv, s ? (s->solved ? "solved" : "NOT solved") : "refused");
                if (s) free_game(s);
                sfree(mv);
            } else printf(" solve none: %s\n", e);
        }
        free_game(orig);
        sfree(desc); sfree(aux); random_free(r);
    }
}

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "solver";
    int n = argc > 2 ? atoi(argv[2]) : 100;
    if (argc > 3) rs64 ^= (unsigned long long)atoi(argv[3]) * 0x9e3779b97f4a7c15ULL;
    if (!strcmp(what, "solver")) test_solver(n);
    else test_game(n, argc > 3 ? atoi(argv[3]) : 0);
    return 0;
}
