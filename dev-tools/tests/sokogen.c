/*
 * Test that the "Original" level generator of Sokoban is the one of upstream.
 *
 * tests/sokoup.c holds the unchanged file unfinished/sokoban.c of upstream (the snapshot
 * puzzles-20260923.616da16) as a unit of its own.  This test makes levels with the same random
 * seed with that file and with the game of the app (the generator "Original", g0) and compares
 * the descriptions: they must be the same (the app adds ",N", the fewest moves, which is cut off
 * here).  It also prints how many squares of the levels are walls.
 *
 *   UP=<snapshot>/unfinished/sokoban.c       (any copy of the upstream file)
 *   XSRC="$PWD/tests/sokoup.c $PWD/tests/sokostub.c $JNI/unfinished/sokoban-yasgen/yasgen150.c" \
 *     sh nb.sh prog sokoban tests/empty.c tests/sokogen.c sokogen -I$JNI/unfinished "-DSOKOUP_SRC=\"$UP\""
 *
 *   sokogen [games per size (100)] [first seed (0)]
 *       the sizes: the presets of the game and some more, from the smallest up to 40x30
 *
 * Exit status 0 when every level is the same as upstream's.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sokoban.c"

char *sokoup_new_game_desc(int w, int h, random_state *rs);   /* tests/sokoup.c */

/* the walls (all, and those that are not on the edge of the board) and the boxes of a description */
static void count_walls(const char *d, int w, int h, int *walls, int *inner, int *boxes)
{
    int pos = 0;
    *walls = *inner = *boxes = 0;
    while (*d && *d != ',') {
        char c = *d++;
        int n = 1, k;
        if (*d >= '0' && *d <= '9') {
            n = atoi(d);
            while (*d >= '0' && *d <= '9') d++;
        }
        for (k = 0; k < n; k++, pos++) {
            int x = pos % w, y = pos / w;
            if (c == 'w' || c == 'i') {
                (*walls)++;
                if (x > 0 && x < w-1 && y > 0 && y < h-1) (*inner)++;
            }
            if (c == 'b' || c == 'f') (*boxes)++;
        }
    }
    if (pos != w * h) {
        fprintf(stderr, "description of the wrong length: %d squares instead of %d\n", pos, w * h);
        exit(2);
    }
}

int main(int argc, char **argv)
{
    int games = argc > 1 ? atoi(argv[1]) : 100;
    int seed0 = argc > 2 ? atoi(argv[2]) : 0;
    int sizes[64][2], nsizes = 0, i, s;
    int total = 0, different = 0;
    static const int extra[][2] = {
        {5,5}, {6,9}, {8,8}, {10,10}, {12,10}, {15,10}, {16,12}, {20,16}, {24,18}, {30,20}, {40,30}
    };

    /* the presets of the game, then the others (every size once) */
    for (i = 0; ; i++) {
        char *name;
        game_params *p;
        if (!game_fetch_preset(i, &name, &p)) break;
        sizes[nsizes][0] = p->w;
        sizes[nsizes][1] = p->h;
        nsizes++;
        sfree(name);
        free_params(p);
    }
    for (i = 0; i < (int)(sizeof extra / sizeof extra[0]); i++) {
        int k, seen = 0;
        for (k = 0; k < nsizes; k++)
            if (sizes[k][0] == extra[i][0] && sizes[k][1] == extra[i][1]) seen = 1;
        if (!seen && nsizes < 64) {
            sizes[nsizes][0] = extra[i][0];
            sizes[nsizes][1] = extra[i][1];
            nsizes++;
        }
    }

    printf("%-7s %6s %9s   %-27s %-27s %s\n", "size", "games", "different",
           "walls of the app (all/inner)", "walls of upstream (all/inner)", "boxes of upstream (min/avg/max)");
    for (i = 0; i < nsizes; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        game_params *p = default_params();
        long cw = 0, ci = 0, uw = 0, ui = 0, ub = 0;
        int diff = 0, done = 0, bmin = 1 << 30, bmax = 0;
        p->w = w;
        p->h = h;
        p->gen = 0;
        if (validate_params(p, true)) {
            free_params(p);
            continue;
        }
        for (s = 0; s < games; s++) {
            char seed[64], *a, *b, *comma, *aux = NULL;
            random_state *r1, *r2;
            int cwalls, cinner, uwalls, uinner, cboxes, uboxes;
            sprintf(seed, "sokogen %d %d %d", w, h, seed0 + s);
            r1 = random_new(seed, strlen(seed));
            r2 = random_new(seed, strlen(seed));
            a = new_game_desc(p, r1, &aux, false);
            b = sokoup_new_game_desc(w, h, r2);
            if ((comma = strchr(a, ',')) != NULL) *comma = '\0';
            if (strcmp(a, b) != 0) {
                diff++;
                if (diff == 1 && getenv("V"))
                    printf("  first difference, seed \"%s\":\n    app:      %s\n    upstream: %s\n", seed, a, b);
            }
            count_walls(a, w, h, &cwalls, &cinner, &cboxes);
            count_walls(b, w, h, &uwalls, &uinner, &uboxes);
            cw += cwalls; ci += cinner; uw += uwalls; ui += uinner; ub += uboxes;
            if (uboxes < bmin) bmin = uboxes;
            if (uboxes > bmax) bmax = uboxes;
            done++;
            sfree(a);
            sfree(b);
            sfree(aux);
            random_free(r1);
            random_free(r2);
        }
        printf("%2dx%-4d %6d %9d   %5.1f %% / %5.1f %%             %5.1f %% / %5.1f %%             %d / %.1f / %d\n",
               w, h, done, diff,
               100.0 * cw / ((double)done * w * h),
               100.0 * ci / ((double)done * (w - 2) * (h - 2)),
               100.0 * uw / ((double)done * w * h),
               100.0 * ui / ((double)done * (w - 2) * (h - 2)),
               bmin, (double)ub / done, bmax);
        total += done;
        different += diff;
        free_params(p);
    }
    printf("%d levels, %d of them different from upstream's\n", total, different);
    return different ? 1 : 0;
}
