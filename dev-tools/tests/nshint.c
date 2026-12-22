/* nshint.c: checks of the "show next step" hint of Netslide, without the midend.
 *   nshint <params> <nseeds> [first seed] [deviation %]
 *   e.g.   nshint 5x5b1 20      nshint 4x4w 20 1 5     nshint 7x7 5
 * For every seed a game is made (with its aux info, as the midend keeps it), and the hint is asked for and played
 * until the network is connected.  Every move must be a legal move of the game: R<row>,<+-1> or C<column>,<+-1>
 * that is not on the centre row or the centre column (the user cannot slide those and the centre tile must stay),
 * and the game must be completed (the network connected) when the plan is finished.  With a deviation the player
 * sometimes plays another legal move instead.  Build with netslide.c as the game file.
 * Exit status 1 if anything is wrong. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "puzzles.h"

extern const game GAMESYM;
extern const char *midend_hint_aux;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    const char *pstr = argc > 1 ? argv[1] : "5x5";
    int nseeds = argc > 2 ? atoi(argv[2]) : 10;
    int seed0 = argc > 3 ? atoi(argv[3]) : 1;
    int dev = argc > 4 ? atoi(argv[4]) : 0;
    const game *g = &GAMESYM;
    game_params *p = g->default_params();
    int s, failed = 0;
    long total = 0, maxsteps = 0;
    double tmax = 0, tsum = 0;

    g->decode_params(p, pstr);
    for (s = 0; s < nseeds; s++) {
        char seedbuf[40];
        random_state *rs;
        char *aux = NULL, *desc;
        game_state *st, *orig;
        int steps = 0, bad = 0, cx, cy, w, h;
        sprintf(seedbuf, "nshint%d", seed0 + s);
        rs = random_new(seedbuf, strlen(seedbuf));
        desc = g->new_desc(p, rs, &aux, false);
        st = g->new_game(NULL, p, desc);
        orig = g->dup_game(st);
        {
            /* the centre, as the game has it */
            const char *e = g->validate_desc(p, desc);
            if (e) { printf("seed %d: bad description: %s\n", seed0 + s, e); failed++; continue; }
        }
        {
            /* width and height from the parameters string "WxH..." */
            int a = 0, b = 0;
            sscanf(pstr, "%dx%d", &a, &b);
            if (!b) b = a;
            w = a; h = b;
        }
        cx = w / 2; cy = h / 2;
        while (g->status(st) == 0 && steps < 100000) {
            const char *err = NULL;
            char *mv;
            double t0, t1;
            int row, col, d, ok = 0;
            game_state *nx;
            midend_hint_aux = aux;
            t0 = now();
            mv = g->hint(orig, st, &err);
            t1 = now();
            midend_hint_aux = NULL;
            tsum += t1 - t0; if (t1 - t0 > tmax) tmax = t1 - t0;
            if (!mv) { printf("seed %d step %d: %s\n", seed0 + s, steps, err); bad++; break; }
            if (sscanf(mv, "R%d,%d", &row, &d) == 2 && (d == 1 || d == -1) && row >= 0 && row < h && row != cy) ok = 1;
            if (sscanf(mv, "C%d,%d", &col, &d) == 2 && (d == 1 || d == -1) && col >= 0 && col < w && col != cx) ok = 1;
            if (!ok) { printf("seed %d step %d: illegal hint move %s\n", seed0 + s, steps, mv); bad++; sfree(mv); break; }
            if (dev && (int)random_upto(rs, 100) < dev) {
                /* the player plays another legal move */
                char buf[40];
                sfree(mv);
                if (random_upto(rs, 2)) {
                    int r;
                    do { r = random_upto(rs, h); } while (r == cy);
                    sprintf(buf, "R%d,%d", r, random_upto(rs, 2) ? 1 : -1);
                } else {
                    int c;
                    do { c = random_upto(rs, w); } while (c == cx);
                    sprintf(buf, "C%d,%d", c, random_upto(rs, 2) ? 1 : -1);
                }
                mv = dupstr(buf);
            }
            nx = g->execute_move(st, mv);
            sfree(mv);
            if (!nx) { printf("seed %d step %d: the game does not accept the move\n", seed0 + s, steps); bad++; break; }
            g->free_game(st);
            st = nx;
            steps++;
        }
        if (!bad && g->status(st) != 1) { printf("seed %d: not completed after %d steps\n", seed0 + s, steps); bad++; }
        if (bad) failed++; else { total += steps; if (steps > maxsteps) maxsteps = steps; }
        g->free_game(st); g->free_game(orig);
        sfree(desc); sfree(aux);
        random_free(rs);
    }
    printf("%s: %d games, failed %d | steps avg %.1f max %ld | hint time total %.3f worst %.3f\n", pstr, nseeds, failed,
           nseeds - failed ? (double)total / (nseeds - failed) : 0.0, maxsteps, tsum, tmax);
    g->free_params(p);
    return failed ? 1 : 0;
}
