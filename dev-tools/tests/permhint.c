/* permhint.c: unit test of the "next step" engine of Sixteen, Netslide and Twiddle (shiftsearch.h),
 * without the games.  It builds the model of the puzzle (the permutation of every move) itself, makes
 * a scrambled arrangement, and asks for hints, following them, until the puzzle is solved.
 *
 *   permhint <kind> <w> <h> <n> <nseeds> [scramble moves] [first seed] [deviation % (default 0)] [dups] [cross]
 *      kind: sx (Sixteen), ns (Netslide, the centre row and column do not move), tw (Twiddle, block n)
 *      n: the block size of Twiddle (ignored for the others)
 *      dups: 0 all tiles different (default), k: the tiles are numbers 0..k-1 (equal tiles; like Netslide)
 *      cross: 1 also tests that a plan kept for one target is not used for another target
 *
 * Build with tests/empty.c as the game file (it includes shiftsearch.h from the app).
 * Prints the plan lengths (hints needed), the time of the first hint and the worst hint, and exits with
 * status 1 if a puzzle was not solved by following the hints.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <limits.h>
#include <assert.h>
#include "puzzles.h"
#include "shiftsearch.h"

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
double ps_debug_now(void) { return now(); }

double ps_debug_now(void);
static unsigned long long rs = 88172645463325252ULL;
static unsigned rnd(unsigned n)
{
    rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17;
    return (unsigned)((rs >> 11) % n);
}

static ps_model *build_sx(int w, int h, bool netslide)
{
    int n = w * h, nm = 0, i, x, y, d, cx = w / 2, cy = h / 2;
    int cap = 2 * (w + h);
    ps_model *M = ps_model_new(n, cap);
    char buf[64];
    for (y = 0; y < h; y++) {
        if (netslide && y == cy) continue;
        for (d = 1; d >= -1; d -= 2) {
            int *p = M->perm + (size_t)nm * n;
            for (i = 0; i < n; i++) p[i] = i;
            for (x = 0; x < w; x++) p[y * w + ((x + d + w) % w)] = y * w + x;
            sprintf(buf, "R%d,%d", y, d);
            M->name[nm] = dupstr(buf);
            nm++;
        }
    }
    for (x = 0; x < w; x++) {
        if (netslide && x == cx) continue;
        for (d = 1; d >= -1; d -= 2) {
            int *p = M->perm + (size_t)nm * n;
            for (i = 0; i < n; i++) p[i] = i;
            for (y = 0; y < h; y++) p[((y + d + h) % h) * w + x] = y * w + x;
            sprintf(buf, "C%d,%d", x, d);
            M->name[nm] = dupstr(buf);
            nm++;
        }
    }
    M->nm = nm;
    M->gw = w; M->gh = h; M->torus = true;
    ps_model_finish(M);
    return M;
}

static ps_model *build_tw(int w, int h, int bn)
{
    int n = w * h, nm = 0, x, y, d, i, j, k;
    int cap = 2 * (w - bn + 1) * (h - bn + 1);
    ps_model *M = ps_model_new(n, cap);
    char buf[64];
    for (y = 0; y + bn <= h; y++) for (x = 0; x + bn <= w; x++)
        for (d = 1; d >= -1; d -= 2) {
            int *pm = M->perm + (size_t)nm * n;
            for (i = 0; i < n; i++) pm[i] = i;
            for (i = 0; i < (bn + 1) / 2; i++) for (j = 0; j < bn / 2; j++) {
                int p[4];
                p[0] = (y + j) * w + (x + i);
                p[1] = (y + i) * w + (x + bn - j - 1);
                p[2] = (y + bn - j - 1) * w + (x + bn - i - 1);
                p[3] = (y + bn - i - 1) * w + (x + j);
                for (k = 0; k < 4; k++) pm[p[k]] = p[(k + d) & 3];
            }
            sprintf(buf, "M%d,%d,%d", x, y, d);
            M->name[nm] = dupstr(buf);
            nm++;
        }
    M->nm = nm;
    M->gw = w; M->gh = h; M->torus = false;
    ps_model_finish(M);
    return M;
}

static int move_by_name(const ps_model *M, const char *s)
{
    int m;
    for (m = 0; m < M->nm; m++) if (!strcmp(M->name[m], s)) return m;
    return -1;
}

/* follow the hints from cur to target (cur is changed); the number of hints, or -1 if the puzzle was not solved */
static int run_steps(const ps_model *M, int n, int *cur, const int *target, ps_cache *C)
{
    int steps = 0, *nxt = snewn(n, int);
    while (memcmp(cur, target, n * sizeof(int)) && steps < 200000) {
        const char *err = NULL;
        char *mv = ps_hint(M, cur, target, C, &err);
        int m = mv ? move_by_name(M, mv) : -1;
        sfree(mv);
        if (m < 0) break;
        ps_apply(M, m, cur, nxt);
        memcpy(cur, nxt, n * sizeof(int));
        steps++;
    }
    sfree(nxt);
    return memcmp(cur, target, n * sizeof(int)) ? -1 : steps;
}

/* random moves from an arrangement */
static void scramble(const ps_model *M, int n, int *cur, int count)
{
    int k, prev = -1, *nxt = snewn(n, int);
    for (k = 0; k < count; k++) {
        int m;
        do { m = rnd(M->nm); } while (prev >= 0 && m == M->inv[prev]);
        ps_apply(M, m, cur, nxt);
        memcpy(cur, nxt, n * sizeof(int));
        prev = m;
    }
    sfree(nxt);
}

/*
 * The plan that is kept from hint to hint belongs to one target.  Follow a few
 * hints towards the identity, then ask for another target, with the same plan
 * cache: this must take as many hints as it takes with an empty cache (a plan
 * for the wrong target would first lead back to the identity).
 */
static bool cross_test(const ps_model *M, int n, int scr)
{
    int *t1 = snewn(n, int), *t2 = snewn(n, int), *x = snewn(n, int), *y = snewn(n, int);
    int *nxt = snewn(n, int), i, k, shared, fresh;
    ps_cache A, B;
    bool ok;
    memset(&A, 0, sizeof(A)); memset(&B, 0, sizeof(B));
    for (i = 0; i < n; i++) t1[i] = i;
    memcpy(x, t1, n * sizeof(int));
    scramble(M, n, x, scr);
    for (k = 0; k < 5 && memcmp(x, t1, n * sizeof(int)); k++) {
        const char *err = NULL;
        char *mv = ps_hint(M, x, t1, &A, &err);
        int m = mv ? move_by_name(M, mv) : -1;
        sfree(mv);
        if (m < 0) break;
        ps_apply(M, m, x, nxt);
        memcpy(x, nxt, n * sizeof(int));
    }
    memcpy(t2, t1, n * sizeof(int));
    scramble(M, n, t2, 9);                         /* the other target */
    memcpy(y, x, n * sizeof(int));
    shared = run_steps(M, n, y, t2, &A);
    memcpy(y, x, n * sizeof(int));
    fresh = run_steps(M, n, y, t2, &B);
    ok = shared >= 0 && fresh >= 0 && shared == fresh;
    if (!ok) printf("cross: %d hints with the old plan cache, %d with an empty one\n", shared, fresh);
    ps_cache_clear(&A); ps_cache_clear(&B);
    sfree(t1); sfree(t2); sfree(x); sfree(y); sfree(nxt);
    return ok;
}

int main(int argc, char **argv)
{
    const char *kind = argc > 1 ? argv[1] : "sx";
    int w = argc > 2 ? atoi(argv[2]) : 4;
    int h = argc > 3 ? atoi(argv[3]) : 4;
    int bn = argc > 4 ? atoi(argv[4]) : 2;
    int nseeds = argc > 5 ? atoi(argv[5]) : 10;
    int scr = argc > 6 ? atoi(argv[6]) : -1;
    int seed0 = argc > 7 ? atoi(argv[7]) : 1;
    int dev = argc > 8 ? atoi(argv[8]) : 0;
    int dups = argc > 9 ? atoi(argv[9]) : 0;
    int cross = argc > 10 ? atoi(argv[10]) : 0;
    int n = w * h, s, failed = 0, i;
    ps_model *M;
    long tot = 0, maxlen = 0, nplans = 0;
    double t1sum = 0, t1max = 0, tworst = 0, tall = 0;
    int *target = snewn(n, int), *cur = snewn(n, int), *nxt = snewn(n, int);
    ps_cache C;
    memset(&C, 0, sizeof(C));

    if (!strcmp(kind, "sx")) M = build_sx(w, h, false);
    else if (!strcmp(kind, "ns")) M = build_sx(w, h, true);
    else M = build_tw(w, h, bn);
    if (scr < 0) scr = !strcmp(kind, "tw") ? w * h * bn * bn * 2 : w * h * 4;

    for (s = 0; s < nseeds; s++) {
        int k, steps = 0, errs = 0, first = 1;
        double t0;
        rs = 88172645463325252ULL ^ ((unsigned long long)(seed0 + s) * 0x9E3779B97F4A7C15ULL);
        for (k = 0; k < 20; k++) rnd(2);
        /* the target: the identity, or tiles that are not all different */
        for (i = 0; i < n; i++) target[i] = dups ? (int)rnd(dups) : i;
        if (dups && !strcmp(kind, "tw")) {
            /* rows of equal tiles, like the rows only mode */
            for (i = 0; i < n; i++) target[i] = i / w;
        }
        memcpy(cur, target, n * sizeof(int));
        {
            int prev = -1;
            /* every second game has an odd number of scrambling moves, so that
             * both parities of the permutation to undo are tested (moves that
             * are odd permutations make the parity follow the move count) */
            for (k = 0; k < scr + (s & 1); k++) {
                int m;
                do { m = rnd(M->nm); } while (prev >= 0 && m == M->inv[prev]);
                ps_apply(M, m, cur, nxt);
                memcpy(cur, nxt, n * sizeof(int));
                prev = m;
            }
        }
        if (!memcmp(cur, target, n * sizeof(int))) continue;
        /* the plan cache is kept from hint to hint; it is cleared when the puzzle is new */
        ps_cache_clear(&C);
        t0 = now();
        while (memcmp(cur, target, n * sizeof(int)) && steps < 200000) {
            const char *err = NULL;
            double a = now(), b;
            char *mv = ps_hint(M, cur, target, &C, &err);
            int m;
            b = now();
            if (first) { t1sum += b - a; if (b - a > t1max) t1max = b - a; first = 0; nplans++; }
            if (b - a > tworst) tworst = b - a;
            if (!mv) { printf("seed %d step %d: %s\n", seed0 + s, steps, err); errs++; break; }
            m = move_by_name(M, mv);
            sfree(mv);
            if (m < 0) { printf("seed %d: unknown move\n", seed0 + s); errs++; break; }
            if (dev && (int)rnd(100) < dev) m = rnd(M->nm);   /* the player plays something else */
            ps_apply(M, m, cur, nxt);
            memcpy(cur, nxt, n * sizeof(int));
            steps++;
        }
        tall += now() - t0;
        if (errs || memcmp(cur, target, n * sizeof(int))) {
            failed++;
            printf("seed %d: NOT solved after %d steps\n", seed0 + s, steps);
        } else {
            tot += steps; if (steps > maxlen) maxlen = steps;
        }
    }
    printf("%s %dx%d%s%s: %d games, failed %d | hints needed avg %.1f max %ld | first hint avg %.3f max %.3f | worst hint %.3f | all %.2fs\n",
           kind, w, h, !strcmp(kind, "tw") ? " n" : "", !strcmp(kind, "tw") ? "*" : "",
           nseeds, failed, nseeds - failed ? (double)tot / (nseeds - failed) : 0.0, maxlen,
           nplans ? t1sum / nplans : 0.0, t1max, tworst, tall);
    if (cross) {
        int bad = 0;
        for (s = 0; s < nseeds; s++) {
            rs = 88172645463325252ULL ^ ((unsigned long long)(seed0 + s + 1000) * 0x9E3779B97F4A7C15ULL);
            for (i = 0; i < 20; i++) rnd(2);
            if (!cross_test(M, n, scr + (s & 1))) bad++;
        }
        printf("cross (a plan cache of another target): %d games, wrong %d\n", nseeds, bad);
        failed += bad;
    }
    ps_cache_clear(&C);
    ps_model_free(M);
    sfree(target); sfree(cur); sfree(nxt);
    return failed ? 1 : 0;
}
