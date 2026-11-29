/* how often the pieces of the generator are no solution, and what the search says then */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "minorfinder.c"

static double now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }

int main(int argc, char **argv)
{
    static const struct { int mode, nb, nm; } cfgs[] = {
        { 0, 15, 4 }, { 0, 19, 5 }, { 0, 23, 6 }, { 1, 19, 5 }, { 1, 23, 6 }, { 0, 30, 8 }, { 0, 40, 10 }, { 0, 60, 12 }, { 0, 100, 20 },
        { 0, 200, 30 }, { 0, 400, 40 }
    };
    int N = argc > 1 ? atoi(argv[1]) : 200, c, i;
    long limit_mult = argc > 2 ? atol(argv[2]) : 1;
    for (c = 0; c < (int)lenof(cfgs); c++) {
        game_params p = { cfgs[c].mode, cfgs[c].nb, cfgs[c].nm };
        int ok_pieces = 0, found = 0, none = 0, gave_up = 0;
        long nodes_max = 0;
        double t0 = now(), tgen = 0, tsolve = 0;
        int n = p.n_base < 150 ? N : N / 5 + 1;
        if (validate_params(&p, true)) continue;
        for (i = 0; i < n; i++) {
            char sbuf[32];
            random_state *r;
            char *desc;
            game_state *s = NULL;
            int *sizes = snewn(p.n_min, int), *lab = snewn(p.n_base, int), j, v, off = 0;
            double t1 = now();
            sprintf(sbuf, "g%d.%d.%d.%d", p.mode, p.n_base, p.n_min, i);
            r = random_new(sbuf, strlen(sbuf));
            desc = generate_once(&p, r);
            tgen += now() - t1;
            if (parse_desc(&p, desc, &s, sizes)) { printf("bad desc\n"); return 1; }
            for (v = 0; v < p.n_base; v++) lab[v] = -1;
            for (j = 0; j < p.n_min; j++) { for (v = off; v < off + sizes[j]; v++) lab[v] = j; off += sizes[j]; }
            if (model_valid(&s->g, s->sh->madj, p.n_min, lab)) ok_pieces++;
            else {
                struct msolver S;
                int rc;
                t1 = now();
                ms_init(&S, &s->g, s->sh->madj, p.n_min, GEN_NODES * limit_mult);
                S.work_limit = GEN_WORK * limit_mult;
                rc = ms_solve(&S);
                tsolve += now() - t1;
                if (S.nodes > nodes_max) nodes_max = S.nodes;
                if (rc == 1) found++; else if (rc == 0) none++; else gave_up++;
                ms_free(&S);
            }
            free_game(s); sfree(desc); sfree(sizes); sfree(lab); random_free(r);
        }
        printf("%d-%dx%d: %d games: pieces fine %d, else search found %d / no solution %d / gave up %d (max nodes %ld); gen %.3f s, search %.3f s\n",
               p.mode, p.n_base, p.n_min, n, ok_pieces, found, none, gave_up, nodes_max, tgen, tsolve);
    }
    return 0;
}
