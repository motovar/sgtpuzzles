/*
 * Tests of the solver of "Show next step" of Sokoban (unfinished/sokosolve.h).
 *
 * Build it with tests/empty.c as the game file and the generators of Sokoban:
 *   XSRC="$PWD/tests/sokostub.c $JNI/unfinished/sokoban-yasgen/yasgen150.c" \
 *     sh nb.sh prog sokoban tests/empty.c tests/sokohint.c sokohint -I$JNI/unfinished
 *
 *   sokohint rand <count> [first seed] [max side (6)] [max barrels (3)] [mode]
 *       small random levels, compared with a breadth-first search over the
 *       states of the real game (execute_move): a level that can be solved
 *       must be solved, one that cannot must be reported as unsolvable, and
 *       every plan must complete the level in the real game.  mode 0: as many
 *       barrels as targets, 1: spare barrels and goals, pits and deep pits,
 *       2: both
 *   sokohint gen <params> <count> [first seed] [seconds (2)]
 *       levels of the generators (params as in the game ID, e.g. 12x10 or
 *       10x10g3); the plan is checked with the real game
 *   sokohint file <level file> [seconds (2)]
 *       levels in the usual notation (# wall, space, $ barrel, . target,
 *       * barrel on a target, @ player, + player on a target, p pit, d deep
 *       pit), several separated by empty lines or lines with ;
 *
 * The environment: SKS_W (weight in quarters of a push, 16), SKS_M (matching 1/0), SKS_MB (memory).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "sokoban.c"
#include "sokosolve.h"

static double now(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec * 1e-6;
}

static int env_int(const char *name, int def)
{
    const char *s = getenv(name);
    return s ? atoi(s) : def;
}

static unsigned long long rs = 88172645463325252ULL;
static unsigned rnd(unsigned n)
{
    rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17;
    return (unsigned)((rs >> 11) % n);
}

/* ---- a level: grid (without the player), the player ---- */

typedef struct level {
    int w, h, px, py;
    unsigned char *g;
} level;

static char *level_desc(const level *L)
{
    int n = L->w * L->h, i;
    char *d = (char *)malloc(n + 1);
    for (i = 0; i < n; i++) d[i] = L->g[i];
    d[L->py * L->w + L->px] = L->g[L->py * L->w + L->px] == TARGET ? PLAYERTARGET : PLAYER;
    d[n] = 0;
    return d;
}

static game_params *level_params(const level *L)
{
    game_params *gp = default_params();
    gp->w = L->w;
    gp->h = L->h;
    return gp;
}

/* does the plan complete the level in the real game? returns the number of
 * steps used, or -1 (illegal move at *bad) or -2 (not complete) */
static int verify(const level *L, const char *plan, int *bad)
{
    game_params *gp = level_params(L);
    char *desc = level_desc(L);
    game_state *s = new_game(NULL, gp, desc), *t;
    int i, r = -2;
    for (i = 0; plan[i]; i++) {
        char mv[2];
        mv[0] = plan[i]; mv[1] = 0;
        t = execute_move(s, mv);
        if (!t) { *bad = i; r = -1; break; }
        free_game(s);
        s = t;
    }
    if (r == -2 && s->completed) r = i;
    free_game(s);
    free_params(gp);
    free(desc);
    return r;
}

/* ---- breadth-first search with the game itself ---- */

typedef struct oset { unsigned long long *t; size_t cap, n; } oset;

static int oset_add(oset *s, unsigned long long k)
{
    size_t i, j;
    if (!k) k = 1;
    if ((s->n + 1) * 2 > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 1 << 12;
        unsigned long long *nt = (unsigned long long *)calloc(nc, sizeof *nt);
        for (j = 0; j < s->cap; j++)
            if (s->t[j]) {
                for (i = (size_t)(s->t[j] ^ (s->t[j] >> 29)) & (nc - 1); nt[i]; i = (i + 1) & (nc - 1));
                nt[i] = s->t[j];
            }
        free(s->t);
        s->t = nt;
        s->cap = nc;
    }
    for (i = (size_t)(k ^ (k >> 29)) & (s->cap - 1); s->t[i]; i = (i + 1) & (s->cap - 1))
        if (s->t[i] == k) return 0;
    s->t[i] = k;
    s->n++;
    return 1;
}

static unsigned long long state_key(const game_state *s)
{
    unsigned long long h = 1469598103934665603ULL;
    int i, n = s->p.w * s->p.h;
    for (i = 0; i < n; i++) { h ^= s->grid[i]; h *= 1099511628211ULL; }
    h ^= (unsigned)(s->px * 4099 + s->py);
    h *= 1099511628211ULL;
    return h ^ (h >> 32);
}

/* 1 solvable, 0 not, -1 too many states */
static int oracle(const level *L, size_t maxstates)
{
    static const char dirs[4] = { '4', '8', '6', '2' };
    game_params *gp = level_params(L);
    char *desc = level_desc(L);
    game_state **q = (game_state **)malloc(sizeof(game_state *) * (maxstates + 1));
    size_t qh = 0, qt = 0;
    oset seen = { NULL, 0, 0 };
    int res = 0, d;

    q[qt++] = new_game(NULL, gp, desc);
    oset_add(&seen, state_key(q[0]));
    while (qh < qt && res == 0) {
        game_state *s = q[qh++];
        for (d = 0; d < 4 && res == 0; d++) {
            char mv[2];
            game_state *t;
            mv[0] = dirs[d]; mv[1] = 0;
            t = execute_move(s, mv);
            if (!t) continue;
            if (t->completed) { res = 1; free_game(t); break; }
            if (oset_add(&seen, state_key(t))) {
                if (qt >= maxstates) { res = -1; free_game(t); break; }
                q[qt++] = t;
            } else free_game(t);
        }
        free_game(s);
    }
    while (qh < qt) free_game(q[qh++]);
    free(q);
    free(seen.t);
    free_params(gp);
    free(desc);
    return res;
}

/* ---- running the solver ---- */

static double g_seconds = 2.0;

static const char *status_name(int s)
{
    return s == SKS_SOLVED ? "solved" : s == SKS_UNSOLVABLE ? "unsolvable" :
           s == SKS_GAVEUP ? "gave up" : "complete";
}

typedef struct runres {
    int status, steps, pushes, verify, bad;
    double sec;
    sks_stats st;
} runres;

static char *run_level(const level *L, runres *rr)
{
    int status = 0, bad = 0;
    double t0 = now();
    char *plan = sks_solve(L->g, L->w, L->h, L->px, L->py, g_seconds,
                           (size_t)env_int("SKS_MB", 96) << 20, env_int("SKS_W", 16),
                           env_int("SKS_M", 1), &status, &rr->st);
    rr->sec = now() - t0;
    rr->status = status;
    rr->steps = plan ? (int)strlen(plan) : 0;
    rr->pushes = rr->st.pushes;
    rr->verify = 0;
    rr->bad = -1;
    if (status == SKS_SOLVED) {
        rr->verify = verify(L, plan, &bad);
        rr->bad = bad;
    }
    return plan;
}

/* ---- random small levels ---- */

static level *random_level(int maxside, int maxbox, int mode)
{
    level *L = (level *)calloc(1, sizeof *L);
    int w = 4 + rnd(maxside - 3), h = 4 + rnd(maxside - 3), n = w * h, i, k;
    int nb, nt, npit = 0, ndeep = 0, dens = 5 + rnd(30);
    int *free_ = (int *)malloc(sizeof(int) * n), nf = 0;
    int loose = mode == 1 || (mode == 2 && rnd(2));

    L->w = w; L->h = h;
    L->g = (unsigned char *)malloc(n);
    for (i = 0; i < n; i++) {
        int x = i % w, y = i / w;
        L->g[i] = (x == 0 || y == 0 || x == w - 1 || y == h - 1 || (int)rnd(100) < dens) ? WALL : SPACE;
        if (L->g[i] == SPACE) free_[nf++] = i;
    }
    nb = 1 + rnd(maxbox);
    nt = nb;
    if (loose) {
        nt = 1 + rnd(maxbox);
        npit = rnd(3) == 0 ? 1 + rnd(2) : 0;
        ndeep = rnd(4) == 0 ? 1 : 0;
    }
    if (nf < nb + nt + npit + ndeep + 1) { free(free_); free(L->g); free(L); return NULL; }
    /* shuffle the free squares */
    for (i = nf - 1; i > 0; i--) { int j = rnd(i + 1), t = free_[i]; free_[i] = free_[j]; free_[j] = t; }
    k = 0;
    L->px = free_[k] % w; L->py = free_[k] / w; k++;
    for (i = 0; i < nt; i++) L->g[free_[k++]] = TARGET;
    for (i = 0; i < npit; i++) L->g[free_[k++]] = PIT;
    for (i = 0; i < ndeep; i++) L->g[free_[k++]] = DEEP_PIT;
    for (i = 0; i < nb; i++) {
        int c = free_[k++];
        L->g[c] = BARREL;
    }
    /* some barrels on targets: put the barrels on target squares now and then */
    for (i = 0; i < n; i++)
        if (L->g[i] == TARGET && rnd(5) == 0 && nb > 0) {
            int j;
            for (j = 0; j < n; j++)
                if (L->g[j] == BARREL) { L->g[j] = SPACE; L->g[i] = BARRELTARGET; break; }
        }
    free(free_);
    return L;
}

static void free_level(level *L) { free(L->g); free(L); }

static void print_level(const level *L)
{
    int x, y;
    for (y = 0; y < L->h; y++) {
        for (x = 0; x < L->w; x++) {
            int v = L->g[y * L->w + x];
            int c = v == WALL ? '#' : v == TARGET ? '.' : v == BARREL ? '$' : v == BARRELTARGET ? '*' :
                    v == PIT ? 'p' : v == DEEP_PIT ? 'd' : IS_BARREL(v) ? (IS_ON_TARGET(v) ? '*' : '$') : ' ';
            if (x == L->px && y == L->py) c = v == TARGET ? '+' : '@';
            putchar(c);
        }
        putchar('\n');
    }
}

static int cmd_rand(int argc, char **argv)
{
    int count = argc > 2 ? atoi(argv[2]) : 100;
    int seed0 = argc > 3 ? atoi(argv[3]) : 1;
    int maxside = argc > 4 ? atoi(argv[4]) : 6;
    int maxbox = argc > 5 ? atoi(argv[5]) : 3;
    int mode = argc > 6 ? atoi(argv[6]) : 0;
    int i, ntested = 0, nsolv = 0, nunsolv = 0, nskip = 0, bad = 0, gaveup_ok = 0, nstd = 0, ncomplete = 0;
    double tmax = 0, tsum = 0;

    for (i = 0; i < count; i++) {
        level *L;
        runres rr;
        char *plan;
        int o;
        rs = 88172645463325252ULL ^ ((unsigned long long)(seed0 + i) * 0x9E3779B97F4A7C15ULL);
        rnd(2); rnd(2); rnd(2);
        L = random_level(maxside, maxbox, mode);
        if (!L) { nskip++; continue; }
        o = oracle(L, 3000000);
        if (o < 0) { nskip++; free_level(L); continue; }
        plan = run_level(L, &rr);
        ntested++;
        if (rr.st.standard) nstd++;
        tsum += rr.sec; if (rr.sec > tmax) tmax = rr.sec;
        if (o == 1) {
            nsolv++;
            if (rr.status == SKS_GAVEUP) gaveup_ok++;
            if (!(rr.status == SKS_SOLVED || rr.status == SKS_COMPLETE) || (rr.status == SKS_SOLVED && rr.verify < 0)) {
                bad++;
                printf("seed %d: solvable, solver says %s (verify %d, bad step %d)\n", seed0 + i, status_name(rr.status), rr.verify, rr.bad);
                print_level(L);
            }
        } else {
            nunsolv++;
            /* a level that is complete at the start (the game notices it only after a move) */
            if (rr.status == SKS_COMPLETE) ncomplete++;
            else if (rr.status != SKS_UNSOLVABLE) {
                bad++;
                printf("seed %d: unsolvable, solver says %s\n", seed0 + i, status_name(rr.status));
                print_level(L);
            }
        }
        free(plan);
        free_level(L);
    }
    printf("rand: %d levels tested (%d standard), solvable %d, unsolvable %d (%d of them complete at the start), skipped %d; wrong %d; gave up on solvable %d; time avg %.4f max %.3f\n",
           ntested, nstd, nsolv, nunsolv, ncomplete, nskip, bad, gaveup_ok, ntested ? tsum / ntested : 0.0, tmax);
    return bad ? 1 : 0;
}

/* ---- generated levels ---- */

static level *level_from_game(const game_state *s)
{
    level *L = (level *)calloc(1, sizeof *L);
    int n = s->p.w * s->p.h;
    L->w = s->p.w; L->h = s->p.h; L->px = s->px; L->py = s->py;
    L->g = (unsigned char *)malloc(n);
    memcpy(L->g, s->grid, n);
    return L;
}

static int cmd_gen(int argc, char **argv)
{
    const char *pstr = argc > 2 ? argv[2] : "12x10";
    int count = argc > 3 ? atoi(argv[3]) : 10;
    int seed0 = argc > 4 ? atoi(argv[4]) : 1;
    int i, nsolved = 0, ngave = 0, nuns = 0, nbad = 0;
    double tsum = 0, tmax = 0, ssum = 0;
    long popssum = 0;
    int verbose = env_int("V", 0);

    if (argc > 5) g_seconds = atof(argv[5]);
    for (i = 0; i < count; i++) {
        game_params *gp = default_params();
        random_state *rst;
        char seedbuf[32], *desc, *aux = NULL;
        game_state *s;
        level *L;
        runres rr;
        char *plan;
        int nbox = 0, k;

        decode_params(gp, pstr);
        sprintf(seedbuf, "%d", seed0 + i);
        rst = random_new(seedbuf, (int)strlen(seedbuf));
        desc = new_game_desc(gp, rst, &aux, false);
        s = new_game(NULL, gp, desc);
        L = level_from_game(s);
        for (k = 0; k < L->w * L->h; k++) if (IS_BARREL(L->g[k])) nbox++;
        plan = run_level(L, &rr);
        tsum += rr.sec; if (rr.sec > tmax) tmax = rr.sec;
        popssum += rr.st.pops;
        if (rr.status == SKS_SOLVED && rr.verify >= 0) { nsolved++; ssum += rr.steps; }
        else {
            if (rr.status == SKS_GAVEUP) ngave++;
            else if (rr.status == SKS_UNSOLVABLE) nuns++;
            else nbad++;
        }
        if (verbose >= 2 || (verbose && !(rr.status == SKS_SOLVED && rr.verify >= 0))) print_level(L);
        if (verbose || !(rr.status == SKS_SOLVED && rr.verify >= 0))
            printf("%s#%d: %dx%d boxes %d: %s, %.3f s, pops %ld gen %ld, pushes %d steps %d verify %d%s\n",
                   pstr, seed0 + i, L->w, L->h, nbox, status_name(rr.status), rr.sec, rr.st.pops, rr.st.generated,
                   rr.pushes, rr.steps, rr.verify, rr.status == SKS_SOLVED && rr.verify < 0 ? "  *** WRONG PLAN ***" : "");
#ifdef SKS_DEBUG
        if (verbose >= 3 && rr.status == SKS_GAVEUP) {
            int x, y, k2;
            printf("   best state seen: estimate %d (popped %ld)\n", sks_dbg_besth, sks_dbg_bestpops);
            for (y = 0; y < L->h; y++) {
                for (x = 0; x < L->w; x++) {
                    int c = y * L->w + x, v = L->g[c], ch;
                    int isb = 0;
                    for (k2 = 0; k2 < sks_dbg_bestn; k2++) if (sks_dbg_bestb[k2] == c) isb = 1;
                    if (v == WALL) ch = '#';
                    else if (isb) ch = (v == TARGET || IS_ON_TARGET(v)) ? '*' : '$';
                    else if (v == TARGET || IS_ON_TARGET(v)) ch = '.';
                    else ch = ' ';
                    putchar(ch);
                }
                putchar('\n');
            }
        }
#endif
        if (verbose)
            printf("   closed %ld refined %ld dead %ld frozen %ld dups %ld mem %.1f MB matching %d\n", rr.st.closed, rr.st.refined,
                   rr.st.dead, rr.st.frozen, rr.st.dups, rr.st.bytes / 1048576.0, rr.st.matching);
        if (rr.status == SKS_SOLVED && rr.verify < 0) nbad++;
        free(plan);
        free_level(L);
        free_game(s);
        sfree(desc);
        sfree(aux);
        random_free(rst);
        free_params(gp);
    }
    printf("gen %s: %d levels: solved %d, gave up %d, unsolvable %d, wrong %d; steps avg %.0f; time avg %.3f max %.3f; pops avg %ld\n",
           pstr, count, nsolved, ngave, nuns, nbad, nsolved ? ssum / nsolved : 0.0, tsum / count, tmax, popssum / count);
    return nbad ? 1 : 0;
}

/* ---- level files ---- */

static int cmd_file(int argc, char **argv)
{
    FILE *f;
    char line[4096];
    char *rows[2048];
    int nrows = 0, nlev = 0, nfail = 0;

    if (argc < 3) return 2;
    if (argc > 3) g_seconds = atof(argv[3]);
    f = fopen(argv[2], "r");
    if (!f) { perror(argv[2]); return 2; }
    for (;;) {
        bool eof = !fgets(line, sizeof line, f);
        bool sep = !eof && (line[0] == ';' || line[0] == '\n' || line[0] == '\r');
        if (!eof && !sep) {
            size_t l = strlen(line);
            while (l && (line[l-1] == '\n' || line[l-1] == '\r')) line[--l] = 0;
            rows[nrows++] = strdup(line);
        }
        if ((eof || sep) && nrows > 0) {
            int w = 0, h = nrows, x, y, np = 0;
            level *L = (level *)calloc(1, sizeof *L);
            runres rr;
            char *plan;
            for (y = 0; y < h; y++) if ((int)strlen(rows[y]) > w) w = (int)strlen(rows[y]);
            L->w = w; L->h = h;
            L->g = (unsigned char *)malloc(w * h);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    int ch = x < (int)strlen(rows[y]) ? rows[y][x] : ' ', v;
                    switch (ch) {
                      case '#': v = WALL; break;
                      case '$': v = BARREL; break;
                      case '.': v = TARGET; break;
                      case '*': v = BARRELTARGET; break;
                      case '@': v = SPACE; L->px = x; L->py = y; np++; break;
                      case '+': v = TARGET; L->px = x; L->py = y; np++; break;
                      case 'p': v = PIT; break;
                      case 'd': v = DEEP_PIT; break;
                      default: v = SPACE; break;
                    }
                    L->g[y * w + x] = v;
                }
            /* the outside of the level is wall */
            {
                /* flood from the border: spaces that touch the outside are not part of the level */
                unsigned char *out = (unsigned char *)calloc(w * h, 1);
                int *q = (int *)malloc(sizeof(int) * w * h), qh = 0, qt = 0, c, d;
                for (c = 0; c < w * h; c++)
                    if ((c % w == 0 || c % w == w - 1 || c / w == 0 || c / w == h - 1) && L->g[c] == SPACE && !out[c]) { out[c] = 1; q[qt++] = c; }
                while (qh < qt) {
                    c = q[qh++];
                    for (d = 0; d < 4; d++) {
                        int nx = c % w + (d == 0 ? -1 : d == 2 ? 1 : 0), ny = c / w + (d == 1 ? -1 : d == 3 ? 1 : 0), z;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        z = ny * w + nx;
                        if (L->g[z] == SPACE && !out[z] && !(nx == L->px && ny == L->py)) { out[z] = 1; q[qt++] = z; }
                    }
                }
                for (c = 0; c < w * h; c++) if (out[c]) L->g[c] = WALL;
                free(out); free(q);
            }
            nlev++;
            if (np != 1) { printf("level %d: %d players\n", nlev, np); nfail++; }
            else {
                plan = run_level(L, &rr);
                printf("level %d (%dx%d): %s, %.3f s, pops %ld gen %ld, pushes %d steps %d verify %d%s\n", nlev, w, h,
                       status_name(rr.status), rr.sec, rr.st.pops, rr.st.generated, rr.pushes, rr.steps, rr.verify,
                       rr.status == SKS_SOLVED && rr.verify < 0 ? "  *** WRONG PLAN ***" : "");
                if (!(rr.status == SKS_SOLVED && rr.verify >= 0)) nfail++;
                free(plan);
            }
            free_level(L);
            for (y = 0; y < nrows; y++) free(rows[y]);
            nrows = 0;
        }
        if (eof) break;
    }
    fclose(f);
    printf("file: %d levels, not solved %d\n", nlev, nfail);
    return nfail ? 1 : 0;
}

int main(int argc, char **argv)
{
    sks_dbg_stuckp = env_int("SKS_STUCKP", SKS_STUCK);
    sks_dbg_short = env_int("SKS_SHORT", SKS_SHORT);
    sks_dbg_noise = env_int("SKS_NOISE", SKS_NOISE);
    sks_dbg_seed0 = env_int("SKS_SEED0", 0);
    sks_dbg_unit = env_int("SKS_UNIT_MS", (int)(SKS_UNIT * 1000 + 0.5)) / 1000.0;
    sks_dbg_nofreeze = env_int("SKS_NOFREEZE", 0);
    sks_dbg_nodead = env_int("SKS_NODEAD", 0);
    if (argc >= 2 && !strcmp(argv[1], "rand")) return cmd_rand(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "gen")) return cmd_gen(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "file")) return cmd_file(argc, argv);
    fprintf(stderr, "usage: sokohint rand|gen|file ...\n");
    return 2;
}
