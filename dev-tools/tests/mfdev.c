/* the solver on positions after moves that are not in keeping with the pieces of the generator */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "minorfinder.c"

static double now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }

int main(int argc, char **argv)
{
    static const struct { int mode, nb, nm; } cfgs[] = {
        { 0, 15, 4 }, { 0, 23, 6 }, { 1, 23, 6 }, { 0, 30, 8 }, { 0, 40, 10 }, { 0, 60, 12 }, { 0, 100, 20 }, { 0, 200, 30 }
    };
    int N = argc > 1 ? atoi(argv[1]) : 30, steps_max = argc > 2 ? atoi(argv[2]) : 3, c, i;
    random_state *rr = random_new("dev", 3);
    for (c = 0; c < (int)lenof(cfgs); c++) {
        game_params p = { cfgs[c].mode, cfgs[c].nb, cfgs[c].nm };
        int found = 0, none = 0, gave = 0, n = p.n_base > 100 ? N / 3 + 1 : N;
        double tmax = 0, ttot = 0;
        long nmax = 0;
        for (i = 0; i < n; i++) {
            char sbuf[32], *aux = NULL, *desc;
            random_state *r;
            game_state *s, *t;
            int st, *lab;
            sprintf(sbuf, "dv%d.%d.%d.%d", p.mode, p.n_base, p.n_min, i);
            r = random_new(sbuf, strlen(sbuf));
            desc = new_game_desc(&p, r, &aux, false);
            s = new_game(NULL, &p, desc);
            /* contract edges between points of different pieces */
            for (st = 0; st < steps_max; st++) {
                int tries;
                for (tries = 0; tries < 200; tries++) {
                    int a = (int)random_upto(rr, p.n_base), b = (int)random_upto(rr, p.n_base);
                    char mv[40];
                    if (a == b || !set_has(BG_ALIVE(&s->g), a) || !set_has(BG_ADJ(&s->g, a), b)) continue;
                    if (s->sh->piece[a] == s->sh->piece[b]) continue;
                    sprintf(mv, "2:%d-%d;", a, b);
                    t = execute_move(s, mv);
                    free_game(s);
                    s = t;
                    break;
                }
            }
            lab = snewn(p.n_base, int);
            {
                double t0 = now(), dt;
                int rc = find_model(s, lab, false);
                dt = now() - t0;
                if (dt > tmax) tmax = dt;
                ttot += dt;
                if (rc == 1) found++; else if (rc == 0) none++; else gave++;
            }
            sfree(lab);
            free_game(s); sfree(desc); sfree(aux); random_free(r);
        }
        printf("%d-%dx%d, %d cross contractions: %d games: still a minor %d / no minor %d / not found in time %d; slowest %.3f s, %.3f s in all\n",
               p.mode, p.n_base, p.n_min, steps_max, n, found, none, gave, tmax, ttot);
        (void)nmax;
    }
    return 0;
}
