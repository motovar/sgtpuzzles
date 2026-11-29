/* Games of any size: make them, check them, play them to the end with hints, and Solve. 
 *   mfext <n_base> <n_min> <seeds> [mode [first seed]]      */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "minorfinder.c"

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    int nb = argc > 1 ? atoi(argv[1]) : 30, nm = argc > 2 ? atoi(argv[2]) : 6;
    int seeds = argc > 3 ? atoi(argv[3]) : 5, mode = argc > 4 ? atoi(argv[4]) : 0;
    int seed0 = argc > 5 ? atoi(argv[5]) : 0, seed;
    int bad = 0, ok = 0;
    double tgen = 0, thint = 0, tsolve = 0, tmaxhint = 0, tmaxgen = 0;
    long steps = 0, maxsteps = 0;
    game_params p;
    const char *perr;

    p.mode = mode; p.n_base = nb; p.n_min = nm;
    perr = validate_params(&p, true);
    if (perr) { printf("%d-%dx%d: refused: %s\n", mode, nb, nm, perr); return 0; }
    for (seed = seed0; seed < seed0 + seeds; seed++) {
        char sbuf[32], *aux = NULL, *desc;
        random_state *r;
        game_state *orig, *cur;
        const char *err;
        int n = 0;
        double t0;
        sprintf(sbuf, "x%d", seed);
        r = random_new(sbuf, strlen(sbuf));
        t0 = now();
        desc = new_game_desc(&p, r, &aux, false);
        t0 = now() - t0;
        tgen += t0;
        if (t0 > tmaxgen) tmaxgen = t0;
        err = validate_desc(&p, desc);
        if (err) { printf("INVALID %s: %s\n", sbuf, err); bad++; sfree(desc); sfree(aux); random_free(r); continue; }
        if (!desc_is_good(&p, desc)) { printf("NOT GOOD %s\n", sbuf); bad++; }
        orig = new_game(NULL, &p, desc);
        cur = dup_game(orig);
        while (!cur->solved && n < 100000) {
            const char *e = NULL;
            char *mv;
            game_state *nx;
            double t1 = now();
            mv = hint_game(orig, cur, &e);
            t1 = now() - t1;
            thint += t1;
            if (t1 > tmaxhint) tmaxhint = t1;
            if (!mv) { printf("FAIL %s: no hint (%s) at step %d\n", sbuf, e, n); bad++; break; }
            nx = execute_move(cur, mv);
            if (!nx) { printf("FAIL %s: bad hint %s\n", sbuf, mv); bad++; sfree(mv); break; }
            sfree(mv);
            free_game(cur);
            cur = nx;
            n++;
        }
        if (cur->solved) ok++;
        steps += n;
        if (n > maxsteps) maxsteps = n;
        free_game(cur);
        {
            const char *e = NULL;
            char *mv;
            t0 = now();
            mv = solve_game(orig, orig, NULL, &e);
            tsolve += now() - t0;
            if (!mv) { printf("FAIL %s: solve: %s\n", sbuf, e); bad++; }
            else {
                game_state *s = execute_move(orig, mv);
                if (!s || !s->solved) { printf("FAIL %s: the solution does not work\n", sbuf); bad++; }
                if (s) free_game(s);
                sfree(mv);
            }
        }
        free_game(orig);
        sfree(desc); sfree(aux); random_free(r);
    }
    printf("%d-%dx%d: %d games, %d played to the end, %d problems; generating %.3f s (at most %.3f), hints %.3f s (slowest %.3f), %ld steps (at most %ld), Solve %.3f s\n",
           mode, nb, nm, seeds, ok, bad, tgen / seeds, tmaxgen, thint / seeds, tmaxhint, steps, maxsteps, tsolve / seeds);
    return bad != 0;
}
