/*
 * Test of the exact hint of Mines ("Show next step": hint_game and mh_exact
 * in mines.c) against a complete enumeration.
 *
 * Build it with tests/empty.c as the game file (mines.c is included here) and
 * the sources of the grids that mines.c needs:
 *   XSRC="$JNI/grid.c $JNI/penrose.c $JNI/penrose-legacy.c $JNI/hat.c \
 *         $JNI/spectre.c $JNI/tdq.c $JNI/loopgen.c $JNI/matching.c" \
 *     sh nb.sh prog mines tests/empty.c tests/minehint.c minehint
 *
 *   minehint rand <games> [first seed (1)] [max tiles (44)] [grid type (any)]
 *       small random boards of every grid type (random size and number of
 *       mines), played with the hint.  Before every hint ALL the
 *       arrangements of the mines that fit what is visible (the numbers, the
 *       flags and the total number of mines) are enumerated, and then
 *         - a move has to be certain in every arrangement (a square that is
 *           opened has to be safe in all of them, a flag has to be on a mine
 *           in all of them, "clear around" must not open a mine),
 *         - when the hint finds no move there must be no square that has the
 *           same value in every arrangement (nothing may be missed),
 *         - then the advice to guess has to name a square with the least
 *           risk of a mine, and the percentage has to be the real one.
 *       Between the hints a few squares are opened, flagged or marked with a
 *       question mark at random (always correctly) to reach other positions,
 *       and after a guess the advised square is opened (the game ends if it
 *       was a mine).
 *       The environment: MH_MAXSIDE (largest width and height, 7), MH_PCTLO
 *       and MH_PCTHI (the share of mines in percent, 10 and 40), MH_NODES
 *       (the size of the enumeration, 30000000; a larger position is skipped).
 *   minehint sumset <count> [first seed (1)]
 *       the bit sets of mh_sumset against a plain sum of sets
 *   minehint list
 *       the grid types
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/time.h>

#include "mines.c"

static int t_env(const char *name, int def)
{
    const char *e = getenv(name);
    return e ? atoi(e) : def;
}

static double t_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec * 1e-6;
}

static unsigned long long t_rs = 88172645463325252ULL;
static unsigned t_rnd(unsigned n)
{
    t_rs ^= t_rs << 13; t_rs ^= t_rs >> 7; t_rs ^= t_rs << 17;
    return (unsigned)((t_rs >> 11) % n);
}

/* ---- complete enumeration of what the visible part of the board allows ---- */

struct bf {
    int nt, nunk, M;            /* tiles, covered tiles without a flag, mines still hidden */
    int nfront, f;              /* covered tiles next to a number, and the rest of them */
    int *ft, *fidx;             /* tile of a frontier index, frontier index of a tile (or -1) */
    int nn, *nr, *nrem, *ncur;  /* numbers: mines needed, covered tiles left, mines so far */
    int **cn, *ncn;             /* per frontier tile: the numbers around it */
    char *val;
    long double total, nfe;     /* all the arrangements; sum of (mines away from numbers) */
    long double *wmine;         /* per frontier tile: arrangements that have a mine there */
    long double *binom;         /* C(f, r) */
    char *canm, *cans;          /* per tile: can be a mine, can be safe */
    bool fcanm, fcans;          /* the same for the tiles away from every number */
    long double *p;             /* per tile: the share of the arrangements with a mine there */
    long nodes, limit;
    bool aborted;
};

static void bf_dfs(struct bf *B, int k, int mines)
{
    int i, j;
    if (B->aborted) return;
    if (++B->nodes > B->limit) { B->aborted = true; return; }
    if (mines > B->M) return;
    if (k == B->nfront) {
        int rest = B->M - mines;
        long double w;
        if (rest < 0 || rest > B->f) return;
        w = B->binom[rest];
        B->total += w;
        for (i = 0; i < B->nfront; i++) {
            if (B->val[i]) { B->wmine[i] += w; B->canm[B->ft[i]] = 1; }
            else B->cans[B->ft[i]] = 1;
        }
        if (B->f > 0) {
            if (rest >= 1) B->fcanm = true;
            if (rest <= B->f - 1) B->fcans = true;
            B->nfe += w * rest;
        }
        return;
    }
    for (j = 0; j < 2; j++) {
        bool ok = true;
        B->val[k] = j;
        for (i = 0; i < B->ncn[k]; i++) {
            int q = B->cn[k][i];
            B->nrem[q]--; B->ncur[q] += j;
        }
        for (i = 0; i < B->ncn[k]; i++) {
            int q = B->cn[k][i];
            if (B->ncur[q] > B->nr[q] || B->ncur[q] + B->nrem[q] < B->nr[q])
                ok = false;
        }
        if (ok) bf_dfs(B, k + 1, mines + j);
        for (i = 0; i < B->ncn[k]; i++) {
            int q = B->cn[k][i];
            B->nrem[q]++; B->ncur[q] -= j;
        }
        if (B->aborted) return;
    }
}

static bool t_covered(const game_state *st, int t)
{
    return st->board[t] == -2 || st->board[t] == -3;
}

static bool t_number(const game_state *st, int t)
{
    return st->board[t] >= 0 && st->board[t] < 64;
}

/* Enumerates; returns false when the enumeration was cut off (limit nodes). */
static bool bf_run(struct bf *B, const game_state *st, int ntotal, long limit)
{
    int nt = st->grid->ntiles, ns = st->grid->nsize, i, j, k, nflags = 0;
    memset(B, 0, sizeof *B);
    B->nt = nt;
    B->limit = limit;
    for (i = 0; i < nt; i++) {
        if (st->board[i] == -1) nflags++;
        else if (t_covered(st, i)) B->nunk++;
    }
    B->M = ntotal - nflags;
    B->fidx = snewn(nt, int);
    B->ft = snewn(nt, int);
    B->canm = snewn(nt, char);
    B->cans = snewn(nt, char);
    B->p = snewn(nt, long double);
    memset(B->canm, 0, nt);
    memset(B->cans, 0, nt);
    for (i = 0; i < nt; i++) { B->fidx[i] = -1; B->p[i] = -1; }
    for (i = 0; i < nt; i++) {
        if (!t_covered(st, i)) continue;
        for (j = 0; j < ns; j++) {
            int ni = st->grid->neighbours[i * ns + j];
            if (ni >= 0 && t_number(st, ni)) { B->fidx[i] = 0; break; }
        }
    }
    for (i = 0; i < nt; i++)
        if (B->fidx[i] == 0) { B->ft[B->nfront] = i; B->fidx[i] = B->nfront++; }
    B->f = B->nunk - B->nfront;
    B->val = snewn(B->nfront + 1, char);
    B->cn = snewn(B->nfront + 1, int *);
    B->ncn = snewn(B->nfront + 1, int);
    for (i = 0; i < B->nfront; i++) { B->cn[i] = snewn(ns + 1, int); B->ncn[i] = 0; }
    B->nr = snewn(nt, int); B->nrem = snewn(nt, int); B->ncur = snewn(nt, int);
    for (i = 0; i < nt; i++) {
        int fl = 0, un = 0;
        if (!t_number(st, i)) continue;
        for (j = 0; j < ns; j++) {
            int ni = st->grid->neighbours[i * ns + j];
            if (ni < 0) continue;
            if (st->board[ni] == -1) fl++;
            else if (t_covered(st, ni)) un++;
        }
        if (!un) continue;
        B->nr[B->nn] = st->board[i] - fl;
        B->nrem[B->nn] = un;
        B->ncur[B->nn] = 0;
        for (j = 0; j < ns; j++) {
            int ni = st->grid->neighbours[i * ns + j];
            if (ni >= 0 && t_covered(st, ni)) {
                int c = B->fidx[ni];
                B->cn[c][B->ncn[c]++] = B->nn;
            }
        }
        B->nn++;
    }
    B->wmine = snewn(B->nfront + 1, long double);
    for (i = 0; i < B->nfront; i++) B->wmine[i] = 0;
    B->binom = snewn(B->f + 2, long double);
    B->binom[0] = 1;
    for (k = 1; k <= B->f; k++)
        B->binom[k] = B->binom[k - 1] * (long double)(B->f - k + 1) / k;
    bf_dfs(B, 0, 0);
    if (B->aborted) return false;
    if (B->total > 0) {
        for (i = 0; i < nt; i++) {
            if (!t_covered(st, i)) continue;
            if (B->fidx[i] >= 0)
                B->p[i] = B->wmine[B->fidx[i]] / B->total;
            else {
                B->p[i] = B->f > 0 ? B->nfe / B->f / B->total : 0;
                B->canm[i] = B->fcanm;
                B->cans[i] = B->fcans;
            }
        }
    }
    return true;
}

static void bf_free(struct bf *B)
{
    int i;
    for (i = 0; i < B->nfront; i++) sfree(B->cn[i]);
    sfree(B->cn); sfree(B->ncn); sfree(B->val); sfree(B->fidx); sfree(B->ft);
    sfree(B->nr); sfree(B->nrem); sfree(B->ncur); sfree(B->wmine);
    sfree(B->binom); sfree(B->canm); sfree(B->cans); sfree(B->p);
}

/* ---- the game ---- */

struct stats {
    long games, won, lost, steps, moves, nulls, guesses, skipped, fails;
    long extra, covered_max, rem_max;
    double worst, total_time;
};

static void t_dump(const game_state *st, const bool *mines)
{
    int i, nt = st->grid->ntiles;
    if (st->grid->type == MINES_GRID_SQUARE) {
        int x, y;
        for (y = 0; y < st->h; y++) {
            for (x = 0; x < st->w; x++) {
                int v = st->board[y * st->w + x];
                putchar(v == -2 ? '#' : v == -3 ? '?' : v == -1 ? 'F' :
                        v == 0 ? '.' : v < 10 ? '0' + v : '*');
            }
            printf("    ");
            for (x = 0; x < st->w; x++)
                putchar(mines[y * st->w + x] ? '*' : '-');
            putchar('\n');
        }
    } else {
        for (i = 0; i < nt; i++)
            printf("%d:%s%d%s ", i, st->board[i] == -2 ? "#" : st->board[i] == -3 ? "?" :
                   st->board[i] == -1 ? "F" : "", st->board[i] >= 0 ? st->board[i] : 0,
                   mines[i] ? "*" : "");
        putchar('\n');
    }
}

static bool t_parse(const game_state *st, const char *mv, char *cmd, int *tile)
{
    int n = 0;
    const char *p = mv;
    while (*p >= 'A' && *p <= 'Z' && n < 3) cmd[n++] = *p++;
    cmd[n] = 0;
    if (!n) return false;
    if (st->grid->type == MINES_GRID_SQUARE) {
        int x, y;
        if (sscanf(p, "%d,%d", &x, &y) != 2) return false;
        if (x < 0 || x >= st->w || y < 0 || y >= st->h) return false;
        *tile = y * st->w + x;
    } else {
        if (sscanf(p, "%d", tile) != 1) return false;
        if (*tile < 0 || *tile >= st->grid->ntiles) return false;
    }
    return true;
}

static bool *t_layout(const game_state *st, int tile, int *n)
{
    int nt = st->grid->ntiles, ns = st->grid->nsize, i, j, avail = 0;
    bool *m = snewn(nt, bool), *forbid = snewn(nt, bool);
    for (i = 0; i < nt; i++) m[i] = forbid[i] = false;
    forbid[tile] = true;
    for (j = 0; j < ns; j++) {
        int ni = st->grid->neighbours[tile * ns + j];
        if (ni >= 0) forbid[ni] = true;
    }
    for (i = 0; i < nt; i++) if (!forbid[i]) avail++;
    if (avail < 1) {               /* the first click and its neighbours are the whole board */
        sfree(m); sfree(forbid);
        return NULL;
    }
    if (*n > avail) *n = avail;
    if (*n < 1) *n = 1;
    for (i = 0; i < *n; ) {
        int t = t_rnd(nt);
        if (forbid[t] || m[t]) continue;
        m[t] = true;
        i++;
    }
    sfree(forbid);
    return m;
}

#define FAIL(...) do { printf("FAIL seed %lu type %d: ", seed, p->type); \
    printf(__VA_ARGS__); printf("\n"); S->fails++; failed = true; } while (0)

/* Plays one game; returns false when something failed. */
static bool play_game(unsigned long seed, int type, int maxtiles, struct stats *S)
{
    game_params *p;
    random_state *rs;
    char seedbuf[32], *desc, *aux = NULL;
    game_state *st, *nst;
    const char *err = NULL;
    char *mv, cmd[8];
    int tile, nt, i, step, ntotal, pct, tries = 0;
    bool failed = false, unfinished = false, *mines = NULL;
    struct bf B;

    t_rs = 88172645463325252ULL ^ (seed * 0x9E3779B97F4A7C15ULL);
    for (i = 0; i < 5; i++) t_rnd(2);
    for (;;) {
        p = default_params();
        p->type = type >= 0 ? type : (int)t_rnd(NUM_GRID_TYPES);
        p->w = 2 + t_rnd(t_env("MH_MAXSIDE", 7) - 1);
        p->h = 2 + t_rnd(t_env("MH_MAXSIDE", 7) - 1);
        pct = t_env("MH_PCTLO", 10) +
            t_rnd(t_env("MH_PCTHI", 40) - t_env("MH_PCTLO", 10) + 1);
        p->nmines_is_proportion = true;
        p->nmines = pct * MINES_PROPORTION_PERCENT;
        p->unique = false;
        p->first_click_tile = -1;
        if (!validate_params(p, true)) {
            sprintf(seedbuf, "mh%lu.%d", seed, tries);
            rs = random_new(seedbuf, strlen(seedbuf));
            desc = new_game_desc(p, rs, &aux, true);
            st = new_game(NULL, p, desc);
            nt = st->grid->ntiles;
            sfree(desc); sfree(aux); aux = NULL;
            random_free(rs);
            if (nt >= 8 && nt <= maxtiles) break;
            free_game(st);
        }
        free_params(p);
        if (++tries > 2000) { printf("no board of this kind\n"); return false; }
    }
    S->games++;
    if (nt > S->covered_max) S->covered_max = nt;

    /* the first move */
    mv = hint_game(st, st, &err);
    if (!mv || !t_parse(st, mv, cmd, &tile) || strcmp(cmd, "O")) {
        FAIL("no first move (%s)", err ? err : "?");
        goto out;
    }
    ntotal = (int)((long long)nt * pct / 100);
    mines = t_layout(st, tile, &ntotal);
    if (!mines) {                  /* a board that is too small to play: skip it */
        S->games--;
        sfree(mv);
        goto out;
    }
    st->layout->mines = snewn(nt, bool);
    memcpy(st->layout->mines, mines, nt * sizeof(bool));
    if (st->layout->rs) random_free(st->layout->rs);
    st->layout->rs = NULL;
    st->layout->start_tile = tile;
    st->layout->nmines_is_proportion = false;
    st->layout->nmines = ntotal;
    nst = execute_move(st, mv);
    sfree(mv);
    if (!nst) { FAIL("the first move was refused"); goto out; }
    free_game(st);
    st = nst;

    for (step = 0; step < 6 * nt + 50 && !failed; step++) {
        double t0, dt;
        int r;
        if (st->dead || st->won) break;

        /* now and then a correct action of our own, to reach other positions */
        r = t_rnd(100);
        if (r < 18) {
            int t, tries2;
            for (tries2 = 0; tries2 < 50; tries2++) {
                t = t_rnd(nt);
                if (st->board[t] == -2 || st->board[t] == -3) break;
            }
            if (tries2 < 50) {
                char buf[48];
                const char *c;
                if (r < 3 && st->board[t] == -2) c = "PQ";
                else if (mines[t]) c = st->board[t] == -3 ? "PF" : "F";
                else c = "O";
                if (st->grid->type == MINES_GRID_SQUARE)
                    sprintf(buf, "%s%d,%d", c, t % st->w, t / st->w);
                else
                    sprintf(buf, "%s%d", c, t);
                nst = execute_move(st, buf);
                if (!nst) { FAIL("own move %s refused", buf); break; }
                free_game(st);
                st = nst;
                S->extra++;
                continue;
            }
        }

        /* the enumeration of everything the position allows */
        if (!bf_run(&B, st, ntotal, t_env("MH_NODES", 30000000))) {
            bf_free(&B);
            S->skipped++;
            /* play on with the hint unchecked */
            mv = hint_game(st, st, &err);
            if (!mv) {
                int row, col;
                if (err && st->grid->type == MINES_GRID_SQUARE &&
                    sscanf(err, "No certain move. Safest guess: row %d, column %d",
                           &row, &col) == 2) {
                    char buf[48];
                    sprintf(buf, "O%d,%d", col - 1, row - 1);
                    nst = execute_move(st, buf);
                    if (!nst) { FAIL("guess refused"); break; }
                    free_game(st); st = nst;
                    continue;
                }
                unfinished = true;      /* a guess we cannot follow */
                break;
            }
            nst = execute_move(st, mv);
            sfree(mv);
            if (!nst) { FAIL("move refused"); break; }
            free_game(st); st = nst;
            continue;
        }
        if (B.M > S->rem_max) S->rem_max = B.M;
        if (!(B.total > 0)) {
            FAIL("the position has no arrangement at all");
            t_dump(st, mines);
            bf_free(&B);
            break;
        }

        err = NULL;
        t0 = t_now();
        mv = hint_game(st, st, &err);
        dt = t_now() - t0;
        S->steps++;
        S->total_time += dt;
        if (dt > S->worst) S->worst = dt;

        if (mv) {
            bool bad = false;
            S->moves++;
            if (!t_parse(st, mv, cmd, &tile)) {
                FAIL("move %s does not parse", mv);
                bad = true;
            } else if (!strcmp(cmd, "O") || !strcmp(cmd, "F") || !strcmp(cmd, "PF")) {
                bool opening = !strcmp(cmd, "O");
                if (!t_covered(st, tile)) {
                    FAIL("%s on a tile that is not covered (%d)", mv, tile);
                    bad = true;
                } else if (opening ? B.canm[tile] : B.cans[tile]) {
                    FAIL("%s is not certain (tile %d can be a %s, p=%.4Lf)", mv, tile,
                         opening ? "mine" : "safe square", B.p[tile]);
                    bad = true;
                } else if (!strcmp(cmd, "F") && st->board[tile] != -2) {
                    FAIL("%s: plain flag on a question mark", mv);
                    bad = true;
                } else if (!strcmp(cmd, "PF") && st->board[tile] != -3) {
                    FAIL("%s: PF on something that is not a question mark", mv);
                    bad = true;
                }
            } else if (!strcmp(cmd, "C")) {
                int fl = 0, un = 0, j, ns = st->grid->nsize;
                if (!t_number(st, tile)) {
                    FAIL("%s: not a number", mv);
                    bad = true;
                } else {
                    for (j = 0; j < ns; j++) {
                        int ni = st->grid->neighbours[tile * ns + j];
                        if (ni < 0) continue;
                        if (st->board[ni] == -1) fl++;
                        else if (t_covered(st, ni)) {
                            un++;
                            if (B.canm[ni]) {
                                FAIL("%s opens tile %d that can be a mine", mv, ni);
                                bad = true;
                            }
                        }
                    }
                    if (!bad && (fl != st->board[tile] || !un)) {
                        FAIL("%s: %d flags around a %d, %d covered", mv, fl,
                             st->board[tile], un);
                        bad = true;
                    }
                }
            } else {
                FAIL("unknown command in %s", mv);
                bad = true;
            }
            if (bad) {
                printf("move %s\n", mv);
                t_dump(st, mines);
                sfree(mv);
                bf_free(&B);
                break;
            }
            nst = execute_move(st, mv);
            sfree(mv);
            if (!nst) { FAIL("move refused by the game"); bf_free(&B); break; }
            free_game(st);
            st = nst;
            bf_free(&B);
            continue;
        }

        /* no move: is it right that nothing is certain? */
        S->nulls++;
        {
            int t, best = -1;
            long double pmin = 2;
            for (t = 0; t < nt; t++) {
                if (!t_covered(st, t)) continue;
                if (!B.canm[t] || !B.cans[t]) {
                    FAIL("the hint says \"%s\" but tile %d is certain (%s)",
                         err ? err : "(null)", t, B.canm[t] ? "safe" : "mine");
                    t_dump(st, mines);
                    break;
                }
                if (B.p[t] < pmin - 1e-12L) { pmin = B.p[t]; best = t; }
            }
            if (t < nt) { bf_free(&B); break; }
            if (best < 0) { FAIL("no covered tile but the game goes on"); bf_free(&B); break; }
            if (!err || strncmp(err, "No certain move", 15)) {
                FAIL("no advice to guess: \"%s\"", err ? err : "(null)");
                t_dump(st, mines);
                bf_free(&B);
                break;
            }
            S->guesses++;
            {
                int row = -1, col = -1, pc = -1, chosen = best;
                const char *q = strstr(err, "about ");
                long double pe;
                if (q) pc = atoi(q + 6);
                else if (strstr(err, "under 1%")) pc = 0;
                if (st->grid->type == MINES_GRID_SQUARE) {
                    if (sscanf(err, "No certain move. Safest guess: row %d, column %d",
                               &row, &col) != 2 ||
                        row < 1 || row > st->h || col < 1 || col > st->w) {
                        FAIL("cannot read the guess in \"%s\"", err);
                        bf_free(&B);
                        break;
                    }
                    chosen = (row - 1) * st->w + (col - 1);
                    if (!t_covered(st, chosen)) {
                        FAIL("the guess \"%s\" is not a covered tile", err);
                        bf_free(&B);
                        break;
                    }
                }
                pe = B.p[chosen];
                if (pe > pmin + 1e-9L) {
                    FAIL("\"%s\": tile %d has p=%.6Lf but tile %d has p=%.6Lf",
                         err, chosen, pe, best, pmin);
                    t_dump(st, mines);
                    bf_free(&B);
                    break;
                }
                if (pc < 0 || fabsl(pe * 100 - pc) > 0.5L + 1e-6L) {
                    FAIL("\"%s\": the real risk is %.4Lf%%", err, pe * 100);
                    t_dump(st, mines);
                    bf_free(&B);
                    break;
                }
                /* take the guess */
                {
                    char buf[48];
                    if (st->grid->type == MINES_GRID_SQUARE)
                        sprintf(buf, "O%d,%d", chosen % st->w, chosen / st->w);
                    else
                        sprintf(buf, "O%d", chosen);
                    bf_free(&B);
                    nst = execute_move(st, buf);
                    if (!nst) { FAIL("guess refused"); break; }
                    free_game(st);
                    st = nst;
                }
            }
        }
    }
    if (!failed && !unfinished) {
        if (st->won) S->won++;
        else if (st->dead) S->lost++;
        else { FAIL("the game did not end"); t_dump(st, mines); }
    }
out:
    sfree(mines);
    free_game(st);
    free_params(p);
    return !failed;
}

/* ---- mh_sumset against the plain sum of two sets ---- */

static bool t_sumset_test(long count, long first)
{
    long it;
    for (it = 0; it < count; it++) {
        int rem, W, a, b, k, dens;
        mh_u64 *A, *B, *D;
        bool *sa, *sb, *sd, ok = true;
        t_rs = 88172645463325252ULL ^ ((first + it) * 0x9E3779B97F4A7C15ULL);
        for (k = 0; k < 5; k++) t_rnd(2);
        rem = t_rnd(400);
        W = rem / 64 + 1;
        A = snewn(W, mh_u64); B = snewn(W, mh_u64); D = snewn(W, mh_u64);
        sa = snewn(rem + 1, bool); sb = snewn(rem + 1, bool); sd = snewn(rem + 1, bool);
        for (k = 0; k < W; k++) A[k] = B[k] = 0;
        dens = 1 + t_rnd(30);
        for (k = 0; k <= rem; k++) {
            sa[k] = t_rnd(100) < (unsigned)dens;
            sb[k] = t_rnd(100) < (unsigned)dens;
            sd[k] = false;
            if (sa[k]) A[k >> 6] |= ((mh_u64)1) << (k & 63);
            if (sb[k]) B[k >> 6] |= ((mh_u64)1) << (k & 63);
        }
        for (a = 0; a <= rem; a++)
            for (b = 0; a + b <= rem; b++)
                if (sa[a] && sb[b]) sd[a + b] = true;
        mh_sumset(D, A, B, rem, W);
        for (k = 0; k <= rem; k++)
            if (mh_bit(D, k) != sd[k]) ok = false;
        /* nothing above rem may be set in the last word */
        for (k = rem + 1; k < W * 64; k++)
            if (mh_bit(D, k)) ok = false;
        sfree(A); sfree(B); sfree(D); sfree(sa); sfree(sb); sfree(sd);
        if (!ok) {
            printf("FAIL sumset seed %ld rem %d\n", first + it, rem);
            return false;
        }
    }
    printf("%ld sumsets agree with the plain sum\n", count);
    return true;
}

int main(int argc, char **argv)
{
    struct stats S;
    long n, first = 1, maxtiles = 44;
    int type = -1, i;
    double t0 = t_now();

    if (argc >= 2 && !strcmp(argv[1], "list")) {
        for (i = 0; i < (int)NUM_GRID_TYPES; i++) printf("%d %s\n", i, gridnames[i]);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "sumset"))
        return t_sumset_test(atol(argv[2]), argc > 3 ? atol(argv[3]) : 1) ? 0 : 1;
    if (argc < 3 || strcmp(argv[1], "rand")) {
        fprintf(stderr, "usage: %s rand <games> [first seed] [max tiles] [grid type]\n"
                "       %s list\n", argv[0], argv[0]);
        return 2;
    }
    n = atol(argv[2]);
    if (argc > 3) first = atol(argv[3]);
    if (argc > 4) maxtiles = atol(argv[4]);
    if (argc > 5) type = atoi(argv[5]);
    memset(&S, 0, sizeof S);
    for (i = 0; i < n; i++)
        play_game(first + i, type, (int)maxtiles, &S);
    printf("%ld games (%ld won, %ld lost on a guess), %ld hints checked "
           "(%ld moves, %ld advice to guess), %ld own actions, %ld positions too big, "
           "largest board %ld tiles, most hidden mines in a checked position %ld\n",
           S.games, S.won, S.lost, S.steps, S.moves, S.guesses, S.extra, S.skipped,
           S.covered_max, S.rem_max);
    printf("hint time: worst %.4f s, average %.5f s; total %.1f s\n", S.worst,
           S.steps ? S.total_time / S.steps : 0.0, t_now() - t0);
    if (S.fails) printf("%ld FAILURES\n", S.fails);
    else printf("all fine\n");
    return S.fails ? 1 : 0;
}
