/* debugging the search for minors with many automorphisms */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "minorfinder.c"

static random_state *rs;
static int rnd(int n) { return (int)random_upto(rs, n); }
#define TN 64
typedef struct { int n; bool a[TN][TN]; } mat;
static void mat_clear(mat *m, int n) { memset(m, 0, sizeof *m); m->n = n; }
static void mat_edge(mat *m, int a, int b) { m->a[a][b] = m->a[b][a] = true; }
static void mk_kab(mat *m, int a, int b) { int i, j; mat_clear(m, a + b); for (i = 0; i < a; i++) for (j = 0; j < b; j++) mat_edge(m, i, a + j); }
static void mk_complete(mat *m, int k) { int i, j; mat_clear(m, k); for (i = 0; i < k; i++) for (j = i + 1; j < k; j++) mat_edge(m, i, j); }
static void mat_to_bg(const mat *m, bgraph *b)
{
    int i, j;
    bg_init(b, m->n);
    set_fill(BG_ALIVE(b), m->n, b->nw);
    for (i = 0; i < m->n; i++) for (j = 0; j < m->n; j++) if (m->a[i][j]) set_add(BG_ADJ(b, i), j);
}
static word_t *mat_rows(const mat *m)
{
    int i, j, kw = set_words(m->n);
    word_t *rows = snewn((size_t)m->n * kw, word_t);
    memset(rows, 0, (size_t)m->n * kw * sizeof(word_t));
    for (i = 0; i < m->n; i++) for (j = 0; j < m->n; j++) if (m->a[i][j]) set_add(ROW(rows, kw, i), j);
    return rows;
}
static double now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }

int main(int argc, char **argv)
{
    int a = argc > 1 ? atoi(argv[1]) : 5, b = argc > 2 ? atoi(argv[2]) : 5, extra = argc > 3 ? atoi(argv[3]) : 1;
    long limit = argc > 4 ? atol(argv[4]) : 100000000L;
    int mode = argc > 5 ? atoi(argv[5]) : 0, n, i, j;
    mat h, g;
    struct msolver S;
    bgraph bg;
    word_t *hadj;
    int rc;
    double t;
    rs = random_new("symdbg", 6);
    if (mode == 0) mk_kab(&h, a, b); else mk_complete(&h, a);
    n = h.n;
    /* G: H with `extra` points split off */
    g = h;
    while (g.n < n + extra) {
        int v = rnd(g.n), w = g.n++;
        for (i = 0; i < w; i++) g.a[w][i] = g.a[i][w] = false;
        for (i = 0; i < w; i++) if (g.a[v][i] && rnd(2)) { g.a[w][i] = g.a[i][w] = true; if (rnd(2)) g.a[v][i] = g.a[i][v] = false; }
        g.a[v][w] = g.a[w][v] = true;
    }
    mat_to_bg(&g, &bg);
    hadj = mat_rows(&h);
    ms_init(&S, &bg, hadj, h.n, limit);
    printf("k=%d n=%d nauto=%d\n", h.n, g.n, S.nauto);
    t = now();
    rc = ms_solve(&S);
    printf("rc=%d nodes=%ld in %.2f s\n", rc, S.nodes, now() - t);
    ms_free(&S);
    return 0;
}
