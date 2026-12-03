/*
 * Maze 3D: does the perspective picture show the walls that the game's rules have?  For random mazes and random
 * walks (the moves are made through interpret_move and execute_move of the game, as the app does), the walls of
 * the room one is in, as the picture draws them, are compared with what the game lets one do: a side is open if
 * one can turn to it (key 4, 6, 8 or 2) and then step forward; the front is open if one can step forward.
 * The rooms next to the one one is in are checked as well: what the picture draws as a wall of the room in front
 * (or beside, above, below) must be a wall for the game when one has stepped there.
 *
 *   JNI=<jni> XSRC="<jni>/extras-stppc2x/maze3dc.c <jni>/extras-stppc2x/maze3dr.c" \
 *     sh nb.sh prog maze3d tests/m3dwb_game.c tests/m3drules.c m3drules -I<jni>/extras-stppc2x
 *   b/m3drules [mazes [steps]]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puzzles.h"
#include "maze3dc.h"
#include "maze3dr.h"

extern const game GAMESYM;
void wb_pos(const game_state *s, int *x, int *y, int *z, int *d);
MAZE *wb_maze(const game_state *s);
void wb_view(game_state *s, MAZEVIEW *v);
game_drawstate *wb_ds(void);
void wb_free_ds(game_drawstate *ds);

#define MAXROOMS 64
struct rec {
    int n;
    struct { int i, j, k, what; } poly[4096];
};
static void r_poly(void *ctx, const double *xy, int n, int fill, int outline, int x, int y, int z, int what)
{
    struct rec *r = ctx;
    if (what < 0 || what >= 6) return;
    if (r->n < (int)(sizeof r->poly / sizeof r->poly[0])) {
        r->poly[r->n].i = x; r->poly[r->n].j = y; r->poly[r->n].k = z; r->poly[r->n].what = what;
        r->n++;
    }
}
static void r_line(void *ctx, double x1, double y1, double x2, double y2, double w, int c) {}

/* a key through the game; the state is replaced if the key made a move (*moved is set) */
static game_state *key(game_state *s, game_ui *ui, game_drawstate *ds, int k, int *moved)
{
    char *mv = GAMESYM.interpret_move(s, ui, ds, 0, 0, k);
    game_state *n;
    *moved = 0;
    if (mv == MOVE_UNUSED || mv == MOVE_NO_EFFECT || mv == MOVE_UI_UPDATE || !mv) return s;
    n = GAMESYM.execute_move(s, mv);
    sfree(mv);
    if (!n) return s;
    GAMESYM.free_game(s);
    *moved = 1;
    return n;
}

static int can_fwd(game_state *s)
{
    int x, y, z, d;
    wb_pos(s, &x, &y, &z, &d);
    return m3d_can_step(wb_maze(s), x, y, z, d, 0);
}

/* the walls of the first room as the picture of the state has them (1 = there is a polygon for it) */
static void picture(M3DR *r, game_state *s, struct rec *rec)
{
    MAZEVIEW v;
    m3dr_sink sink;
    m3dr_info info;
    sink.ctx = rec; sink.polygon = r_poly; sink.line = r_line;
    rec->n = 0;
    wb_view(s, &v);
    m3dr_draw(r, wb_maze(s), &v, 0, 0, &sink, &info);
}
static int has(const struct rec *rec, int i, int j, int k, int what)
{
    int n;
    for (n = 0; n < rec->n; n++)
        if (rec->poly[n].i == i && rec->poly[n].j == j && rec->poly[n].k == k && rec->poly[n].what == what) return 1;
    return 0;
}

/* the picture of the state after a key, and what it says about the first room, to be compared later */
int main(int argc, char **argv)
{
    int nmazes = argc > 1 ? atoi(argv[1]) : 200, nsteps = argc > 2 ? atoi(argv[2]) : 30;
    int m, bad = 0, tested = 0, nb_tested = 0, nb_bad = 0, st;
    long cnt_open[6] = {0}, cnt_wall[6] = {0};
    M3DR *r = m3dr_new();
    random_state *rs = random_new("rules", 5);
    static const int keys[] = { '4', '6', '8', '2', '5', 'b', 't', 'a', 'c', '5', '5' };
    static struct rec rec, rec2;
    /* the key that turns to each side of the picture (F has none) and the offsets of the room on that side */
    static const int sidekey[6] = { 0, 0, '4', '6', '8', '2' };
    static const int di[6] = { 0, 0, -1, 1, 0, 0 }, dj[6] = { 0, 0, 0, 0, 1, -1 }, dk[6] = { 1, -1, 0, 0, 0, 0 };

    for (m = 0; m < nmazes; m++) {
        char pstr[64], *desc, *aux = NULL;
        const char *err;
        game_params *p = GAMESYM.default_params();
        game_state *s;
        game_ui *ui;
        game_drawstate *ds = wb_ds();

        sprintf(pstr, "%dx%dx%d%c%c%c", 1 + (int)random_upto(rs, 6), 1 + (int)random_upto(rs, 6), 1 + (int)random_upto(rs, 6),
                "cefa"[random_upto(rs, 4)], "nlw"[random_upto(rs, 3)], "ds"[random_upto(rs, 2)]);
        GAMESYM.decode_params(p, pstr);
        err = GAMESYM.validate_params(p, true);
        if (err) { GAMESYM.free_params(p); wb_free_ds(ds); continue; }
        desc = GAMESYM.new_desc(p, rs, &aux, false);
        s = GAMESYM.new_game(NULL, p, desc);
        ui = GAMESYM.new_ui(s);

        for (st = 0; st < nsteps; st++) {
            int rd, moved, sx, sy, sz, sd;

            wb_pos(s, &sx, &sy, &sz, &sd);
            picture(r, s, &rec);
            for (rd = 0; rd < 6; rd++) {
                int open;
                game_state *t;
                if (rd == MAZE_D_B) continue;
                if (rd == MAZE_D_F) {
                    open = can_fwd(s);
                    t = GAMESYM.dup_game(s);
                } else {
                    t = GAMESYM.dup_game(s);
                    t = key(t, ui, ds, sidekey[rd], &moved);
                    open = can_fwd(t);
                }
                tested++;
                if (open) cnt_open[rd]++; else cnt_wall[rd]++;
                if (open == has(&rec, sx, sy, sz, rd)) {
                    if (bad < 8) {
                        printf("MISMATCH %s at (%d,%d,%d) dir %d: side %d is %s for the game, the picture has %s\n", pstr, sx, sy, sz, sd, rd,
                               open ? "open" : "a wall", has(&rec, sx, sy, sz, rd) ? "a wall" : "no wall");
                    }
                    bad++;
                }
                /*
                 * The room on that side: step there (turn, step) and look at it from the same direction as the
                 * first picture does: what that picture draws as its walls must be walls.  The picture of the
                 * room one has stepped to is made with the orientation one has after the turn, so the sides of
                 * its picture are not those of the first one: only the first room's picture is compared with
                 * the neighbour's walls through the compass.
                 */
                if (open) {
                    game_state *u = GAMESYM.dup_game(t);
                    int mv3;
                    u = key(u, ui, ds, '5', &mv3);
                    if (mv3) {
                        int rd2, ux, uy, uz, ud;
                        wb_pos(u, &ux, &uy, &uz, &ud);
                        /* the picture of u has the same sides as the one of t; the neighbour is the room that u is in */
                        picture(r, t, &rec2);	/* t: turned to the side, the room is in front of it */
                        for (rd2 = 0; rd2 < 6; rd2++) {
                            if (rd2 == MAZE_D_B) continue;
                            /* the room in front of t is the room (0,0,1) in t's picture; its walls as t's picture draws them */
                            if (has(&rec2, ux, uy, uz, rd2)) {
                                int w;
                                game_state *v = GAMESYM.dup_game(u);
                                int mv4;
                                if (rd2 == MAZE_D_F) w = !can_fwd(u);
                                else {
                                    v = key(v, ui, ds, sidekey[rd2], &mv4);
                                    w = !can_fwd(v);
                                }
                                nb_tested++;
                                if (!w) { nb_bad++; if (nb_bad < 8) printf("NEIGHBOUR MISMATCH %s: picture draws side %d of the room in front as a wall, the game has it open\n", pstr, rd2); }
                                GAMESYM.free_game(v);
                            }
                        }
                    }
                    GAMESYM.free_game(u);
                }
                GAMESYM.free_game(t);
            }
            s = key(s, ui, ds, keys[random_upto(rs, lenof(keys))], &moved);
        }
        GAMESYM.free_ui(ui);
        GAMESYM.free_game(s);
        wb_free_ds(ds);
        GAMESYM.free_params(p);
        sfree(desc);
        sfree(aux);
    }
    printf("sides of the first room tested %d (F open %ld wall %ld; L %ld %ld; R %ld %ld; U %ld %ld; D %ld %ld), mismatches %d\n", tested,
           cnt_open[0], cnt_wall[0], cnt_open[2], cnt_wall[2], cnt_open[3], cnt_wall[3], cnt_open[4], cnt_wall[4], cnt_open[5], cnt_wall[5], bad);
    printf("walls of the room in front as drawn, checked with the game: %d, mismatches %d\n", nb_tested, nb_bad);
    m3dr_free(r);
    random_free(rs);
    return bad != 0 || nb_bad != 0;
}
