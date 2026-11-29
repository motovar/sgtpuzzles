#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "minorfinder.c"
int main(int argc, char **argv)
{
    int k, seeds = argc > 1 ? atoi(argv[1]) : 20;
    for (k = 3; k <= 40; k += (k < 12 ? 1 : 4)) {
        int nb = 3 * k, seed;
        double me = 0, be = 0, maxdeg = 0;
        for (seed = 0; seed < seeds; seed++) {
            game_params p;
            char sbuf[32], *aux = NULL, *desc;
            random_state *r;
            game_state *s;
            int i;
            p.mode = 0; p.n_base = nb < 15 ? 15 : nb; p.n_min = k;
            sprintf(sbuf, "s%d", seed);
            r = random_new(sbuf, strlen(sbuf));
            desc = new_game_desc(&p, r, &aux, false);
            s = new_game(NULL, &p, desc);
            me += s->sh->nmedges;
            be += bg_edges(&s->g);
            for (i = 0; i < k; i++) maxdeg += set_count(MADJ(s->sh, i), s->sh->kw) / (double)k;
            free_game(s); sfree(desc); sfree(aux); random_free(r);
        }
        printf("k=%2d n=%3d: minor edges %.1f of %d (%.0f%%), mean degree %.1f; big graph edges %.1f\n", k, nb < 15 ? 15 : nb, me / seeds, k * (k - 1) / 2,
               100.0 * me / seeds / (k * (k - 1) / 2), 2 * me / seeds / k, be / seeds);
    }
    return 0;
}
