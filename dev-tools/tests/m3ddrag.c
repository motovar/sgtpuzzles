/*
 * Maze 3D: the finger on the picture of the Real 3D view.  A touch is sent to interpret_move of the game the way
 * GameView.kt and the midend send it: LEFT_BUTTON where the finger came down, LEFT_DRAG for every place it goes to
 * (after the first move past the touch slop), LEFT_RELEASE where it is lifted (a tap is just the first and the last).
 *
 *   - a tap does what it did before (the zone of the picture) in the Classic view, with Drag off, and in the Real 3D
 *     view with Drag on - at every point of a grid, with some jitter, and at every size of the picture;
 *   - a finger that comes down off the picture, the Classic view and Drag off make nothing of a drag;
 *   - sideways drags turn left or right, up and down drags walk (the middle) or look (the top and bottom, or
 *     Drag = Look), the other preference flips them, one step for each so many units - the number of steps is
 *     checked against what the spacing of the events of the finger gives - and the diagonals wait;
 *   - random touches with random preferences: every result is one that the midend takes, the moves can be made,
 *     the finger is up when it is released, and nothing but a step comes of a drag.
 *
 *   JNI=<jni> XSRC="<jni>/extras-stppc2x/maze3dc.c <jni>/extras-stppc2x/maze3dr.c" \
 *     sh nb.sh prog maze3d tests/m3dwb_game.c tests/m3ddrag.c m3ddrag -I<jni>/extras-stppc2x
 *   b/m3ddrag [random touches]       (ASAN=1 for the sanitizers)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puzzles.h"
#include "maze3dc.h"

extern const game GAMESYM;
void wb_pos(const game_state *s, int *x, int *y, int *z, int *d);
MAZE *wb_maze(const game_state *s);
game_drawstate *wb_ds(void);
void wb_free_ds(game_drawstate *ds);
void wb_ui(game_ui *ui, int view3d, int drag, int dragdir);
int wb_ui_down(const game_ui *ui);
int wb_set_pos(game_state *s, int x, int y, int z, int d);
void wb_ds_size(game_drawstate *ds, int tilesize);
int wb_const(int which);

static int TURN, WALK, SLOP, EDGE;
static int D_OFF, D_LOOK, D_WALK, DIR_FINGER, DIR_PICTURE;

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (failures++ < 40) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* the letters of the moves */
#define L_FWD ('A' + MAZE_FORWARD)
#define L_BACK ('A' + MAZE_BACK)
#define L_LEFT ('A' + MAZE_LEFT)
#define L_RIGHT ('A' + MAZE_RIGHT)
#define L_UP ('A' + MAZE_UP)
#define L_DOWN ('A' + MAZE_DOWN)
#define L_CLOCK ('A' + MAZE_CLOCK)
#define L_ANTI ('A' + MAZE_ANTICLOCK)

/* what an event gave: '-' unused, '.' no effect, '~' only the ui, or the letter of the move */
static char res(char *m)
{
    char c;
    if (m == NULL || m == MOVE_UNUSED) return '-';
    if (m == MOVE_NO_EFFECT) return '.';
    if (m == MOVE_UI_UPDATE) return '~';
    c = m[0];
    CHECK(m[1] == 0 && c >= 'A' && c <= 'J', "a move that is not a single letter: \"%s\"", m);
    sfree(m);
    return c;
}

struct pt { int x, y; };

/*
 * A touch (the first point is where the finger comes down, the last where it is lifted) through the game, which
 * stays where it is (nothing is made of the moves).  What each event gave is put into out (a letter each).
 */
static void feed(game_state *s, game_ui *ui, game_drawstate *ds, const struct pt *p, int n, char *out)
{
    int i;
    for (i = 0; i < n; i++) {
        int button = i == 0 ? LEFT_BUTTON : i == n - 1 ? LEFT_RELEASE : LEFT_DRAG;
        out[i] = res(GAMESYM.interpret_move(s, ui, ds, p[i].x, p[i].y, button));
    }
    out[n] = 0;
}

/* the moves in a string of results */
static void moves_of(const char *out, char *mv)
{
    int k = 0;
    for (; *out; out++) if (*out >= 'A') mv[k++] = *out;
    mv[k] = 0;
}

static int all_same(const char *mv, char c)
{
    for (; *mv; mv++) if (*mv != c) return 0;
    return 1;
}

/* the moves that the zones of the picture mean (what a tap does), written here again from the controls of the game */
static char zone_letter(int x, int y)
{
    int l = x < 100, r = x >= 350, t = y < 100, b = y >= 350;
    if (x < 0 || y < 0 || x >= 450 || y >= 450) return 0;
    if ((l && t) || (r && b)) return L_ANTI;
    if ((l && b) || (r && t)) return L_CLOCK;
    if (t) return L_UP;
    if (r) return L_RIGHT;
    if (b) return L_DOWN;
    if (l) return L_LEFT;
    return L_FWD;
}

struct world {
    game_params *p;
    char *desc, *aux;
    game_state *s;
    game_ui *ui;
    game_drawstate *ds;
};

static int can(game_state *s, int back)
{
    int x, y, z, d;
    wb_pos(s, &x, &y, &z, &d);
    return m3d_can_step(wb_maze(s), x, y, z, d, back);
}

/* stand somewhere that one can step both forward and back */
static int stand_in_passage(game_state *s, int xx, int yy, int zz)
{
    int x, y, z, f, t;
    for (x = 0; x < xx; x++) for (y = 0; y < yy; y++) for (z = 0; z < zz; z++)
        for (f = 0; f < 6; f++) for (t = 0; t < 6; t++)
            if (wb_set_pos(s, x, y, z, (f << 4) | t) == 0 && can(s, 0) && can(s, 1)) return 1;
    return 0;
}

static struct world *new_world(const char *pstr, const char *seed, int view3d, int drag, int dragdir)
{
    struct world *w = snew(struct world);
    random_state *rs = random_new(seed, (int)strlen(seed));
    int xx = 1, yy = 1, zz = 1;
    w->aux = NULL;
    w->p = GAMESYM.default_params();
    GAMESYM.decode_params(w->p, pstr);
    CHECK(GAMESYM.validate_params(w->p, true) == NULL, "parameters %s", pstr);
    w->desc = GAMESYM.new_desc(w->p, rs, &w->aux, false);
    w->s = GAMESYM.new_game(NULL, w->p, w->desc);
    w->ui = GAMESYM.new_ui(w->s);
    w->ds = wb_ds();
    sscanf(pstr, "%dx%dx%d", &xx, &yy, &zz);
    CHECK(stand_in_passage(w->s, xx, yy, zz), "no passage in %s (seed %s)", pstr, seed);
    wb_ui(w->ui, view3d, drag, dragdir);
    random_free(rs);
    return w;
}
static void free_world(struct world *w)
{
    GAMESYM.free_game(w->s);
    GAMESYM.free_ui(w->ui);
    wb_free_ds(w->ds);
    sfree(w->desc);
    sfree(w->aux);
    GAMESYM.free_params(w->p);
    sfree(w);
}

/* a straight touch: the finger comes down at (x0, y0), goes on by (ex, ey) for n events, and is lifted where it is */
static int line(struct pt *p, int x0, int y0, int ex, int ey, int n)
{
    int i;
    for (i = 0; i <= n; i++) { p[i].x = x0 + i * ex; p[i].y = y0 + i * ey; }
    p[n + 1] = p[n];
    return n + 2;
}

static int ceil_div(int a, int b) { return (a + b - 1) / b; }

int main(int argc, char **argv)
{
    long nrandom = argc > 1 ? atol(argv[1]) : 20000;
    struct world *w;
    int x, y, i, e, n, v, mode, fingerdir, vertical, sign;
    static char out[4096], mv[4096];
    static struct pt p[4096];

    TURN = wb_const(0); WALK = wb_const(1); SLOP = wb_const(2); EDGE = wb_const(3);
    D_OFF = wb_const(4); D_LOOK = wb_const(5); D_WALK = wb_const(6); DIR_FINGER = wb_const(7); DIR_PICTURE = wb_const(8);
    printf("steps: turn %d, walk %d; tap slop %d; edge %d\n", TURN, WALK, SLOP, EDGE);

    /* ---- taps: Classic, Drag off and Real 3D with Drag on all do what the zone says ---- */
    for (v = 0; v < 4; v++) {
        int view3d = v != 0, drag = v == 1 ? D_OFF : v == 2 ? D_LOOK : D_WALK;
        static const int tiles[] = { 450, 300, 900, 777 };
        static const int jit[][2] = { { 0, 0 }, { 5, -4 }, { -12, 9 }, { 15, 15 }, { -15, -15 } };
        int tile;
        for (tile = 0; tile < 4; tile++) {
            w = new_world("6x6x6cws", "taps", view3d, drag, DIR_FINGER);
            wb_ds_size(w->ds, tiles[tile]);
            for (y = -30; y < 480; y += 10) for (x = -30; x < 480; x += 10) {
                int ux = (int)((long)x * tiles[tile] / 450), uy = (int)((long)y * tiles[tile] / 450);
                char want = zone_letter((int)((long)ux * 450 / tiles[tile]), (int)((long)uy * 450 / tiles[tile]));
                for (i = 0; i < 5; i++) {
                    p[0].x = ux; p[0].y = uy;
                    p[1].x = ux + jit[i][0] * tiles[tile] / 450; p[1].y = uy + jit[i][1] * tiles[tile] / 450;
                    feed(w->s, w->ui, w->ds, p, 2, out);
                    moves_of(out, mv);
                    CHECK((int)strlen(mv) == (want ? 1 : 0) && (!want || mv[0] == want),
                          "tap view3d %d drag %d tile %d at (%d,%d) jitter (%d,%d): the zone says '%c', got moves \"%s\" (\"%s\")",
                          view3d, drag, tiles[tile], x, y, jit[i][0], jit[i][1], want ? want : '0', mv, out);
                    CHECK(!wb_ui_down(w->ui), "the finger is still down after a tap");
                    if (view3d && drag != D_OFF && want)
                        CHECK(out[0] == '.', "the press of a tap in the Real 3D view with Drag on gave '%c', not 'no effect'", out[0]);
                    if (!view3d || drag == D_OFF)
                        CHECK(out[1] == '-', "the release of a tap with Classic or Drag off gave '%c'", out[1]);
                }
            }
            free_world(w);
        }
    }
    printf("taps: %d checks, %d failures\n", checks, failures);

    /* ---- Classic and Drag off: a drag and a release make nothing; a finger that comes down off the picture neither ---- */
    for (v = 0; v < 2; v++) {
        w = new_world("6x6x6cws", "classic", v == 0 ? 0 : 1, v == 0 ? D_WALK : D_OFF, DIR_FINGER);
        for (i = 0; i < 300; i++) {
            int x0 = (i * 37) % 450, y0 = (i * 91) % 450;
            p[0].x = x0; p[0].y = y0;
            for (n = 1; n < 12; n++) { p[n].x = x0 + n * 30; p[n].y = y0 - n * 20; }
            feed(w->s, w->ui, w->ds, p, 12, out);
            moves_of(out, mv);
            CHECK(strlen(mv) <= 1 && strspn(out + 1, "-") == 11, "view3d %d drag off: what a drag gave was \"%s\"", v, out);
        }
        free_world(w);
    }
    {
        static const struct pt starts[] = { { 460, 225 }, { 225, 460 }, { -3, 100 }, { 100, -3 }, { 450, 0 }, { 0, 450 }, { 1000, 1000 }, { -50, -50 } };
        w = new_world("6x6x6cws", "outside", 1, D_WALK, DIR_FINGER);
        for (i = 0; i < 8; i++) {
            int dir;
            for (dir = 0; dir < 4; dir++) {
                static const int dd[4][2] = { { 40, -3 }, { -40, 3 }, { 3, 40 }, { -3, -40 } };
                for (n = 1; n < 20; n++) { p[n].x = starts[i].x + n * dd[dir][0]; p[n].y = starts[i].y + n * dd[dir][1]; }
                p[0] = starts[i];
                feed(w->s, w->ui, w->ds, p, 20, out);
                moves_of(out, mv);
                CHECK(mv[0] == 0, "a touch that came down at (%d,%d) off the picture made a move: \"%s\"", starts[i].x, starts[i].y, out);
                CHECK(!wb_ui_down(w->ui), "the finger is down after a touch off the picture");
            }
        }
        free_world(w);
    }
    printf("classic, off, outside: %d checks, %d failures\n", checks, failures);

    /* ---- straight drags: the steps they make (mode 0: Look and walk, from the middle; 1: Look; 2: Look and walk, from the top or bottom) ---- */
    for (mode = 0; mode < 3; mode++) for (fingerdir = 0; fingerdir < 2; fingerdir++) for (vertical = 0; vertical < 2; vertical++) {
        w = new_world("9x9x9cws", "drag", 1, mode == 1 ? D_LOOK : D_WALK, fingerdir ? DIR_FINGER : DIR_PICTURE);
        for (sign = -1; sign <= 1; sign += 2) {
            for (e = 1; e <= 40; e += (e < 10 ? 1 : 5)) {
                int walks = (mode != 1 && mode != 2) && vertical;
                int T = walks ? WALK : TURN;
                for (n = 1; n * e <= 900; n = n < 8 ? n + 1 : n * 3 / 2 + 1) {
                    int x0 = 225, y0 = 225, ex = vertical ? 0 : sign * e, ey = vertical ? sign * e : 0, steps;
                    char want, tap;
                    if (mode == 2) y0 = (vertical ? sign > 0 : 1) ? 20 : 430;	/* the top, or the bottom for a drag that goes up */
                    line(p, x0, y0, ex, ey, n);
                    feed(w->s, w->ui, w->ds, p, n + 2, out);
                    moves_of(out, mv);
                    if (vertical) want = walks ? (((sign < 0) == (fingerdir != 0)) ? L_FWD : L_BACK) : (((sign < 0) == (fingerdir != 0)) ? L_UP : L_DOWN);
                    else want = ((sign > 0) == (fingerdir != 0)) ? L_RIGHT : L_LEFT;
                    steps = n / ceil_div(T, e);
                    tap = zone_letter(x0, y0);
                    if (n * e < SLOP) {
                        /* not further than a tap: it is one */
                        CHECK(strlen(mv) == 1 && mv[0] == tap, "a touch that went %d units (a tap at (%d,%d)): \"%s\", the zone says '%c'", n * e, x0, y0, out, tap);
                    } else {
                        CHECK((int)strlen(mv) == steps && all_same(mv, want),
                              "drag %s %s mode %d finger %d e %d n %d from (%d,%d): %d steps of '%c' wanted, got \"%s\" (\"%s\")",
                              vertical ? "vertical" : "sideways", sign > 0 ? "+" : "-", mode, fingerdir, e, n, x0, y0, steps, want, mv, out);
                        CHECK(out[0] == '.', "the press of a drag gave '%c'", out[0]);
                    }
                    CHECK(!wb_ui_down(w->ui), "the finger is down at the end of a drag");
                }
            }
        }
        free_world(w);
    }
    printf("drags: %d checks, %d failures\n", checks, failures);

    /* ---- up and down: a drag that comes down at the top or bottom looks, in the rest it walks (and Look always looks) ---- */
    for (y = -20; y < 470; y++) {
        for (mode = 0; mode < 2; mode++) {
            char first, want;
            int edge = (y < EDGE || y >= 450 - EDGE);
            w = new_world("9x9x9cws", "zones", 1, mode == 0 ? D_WALK : D_LOOK, DIR_FINGER);
            p[0].x = 225; p[0].y = y;
            p[1].x = 225; p[1].y = y - 90;
            p[2] = p[1];
            feed(w->s, w->ui, w->ds, p, 3, out);
            first = out[1];
            if (y < 0 || y >= 450) want = '-';		/* (off the picture) */
            else want = (mode == 1 || edge) ? L_UP : L_FWD;
            CHECK(first == want, "a drag up from y = %d (%s): the first event gave '%c', wanted '%c'", y, mode == 1 ? "Look" : "Look and walk", first, want);
            free_world(w);
        }
    }
    printf("zones: %d checks, %d failures\n", checks, failures);

    /* ---- the diagonals wait ---- */
    {
        static const int d[][2] = { { 10, 10 }, { 10, -10 }, { -10, 10 }, { -10, -10 }, { 45, 45 }, { 45, -45 }, { -45, 45 }, { -45, -45 }, { 1, 1 }, { 12, 10 }, { 10, 12 }, { 3, -3 } };
        w = new_world("9x9x9cws", "diag", 1, D_WALK, DIR_FINGER);
        for (i = 0; i < 12; i++) {
            int per = abs(d[i][0]);
            n = 500 / per;
            line(p, 225, 225, d[i][0], d[i][1], n);		/* (it goes out of the picture: the finger can) */
            feed(w->s, w->ui, w->ds, p, n + 2, out);
            moves_of(out, mv);
            CHECK(mv[0] == 0, "a drag by (%d,%d) each (the ratio is below the 1.3 of the game) made \"%s\"", d[i][0], d[i][1], mv);
        }
        /* a little less clear, and it is one or the other */
        for (i = 0; i < 4; i++) {
            static const int c[][2] = { { 14, 10 }, { -14, 10 }, { 10, 14 }, { 10, -14 } };
            int per, steps;
            char want;
            n = 40;
            line(p, 225, 225, c[i][0], c[i][1], n);
            feed(w->s, w->ui, w->ds, p, n + 2, out);
            moves_of(out, mv);
            if (i < 2) { per = ceil_div(TURN, 14); want = c[i][0] > 0 ? L_RIGHT : L_LEFT; }
            else { per = ceil_div(WALK, 14); want = c[i][1] < 0 ? L_FWD : L_BACK; }
            steps = n / per;
            CHECK((int)strlen(mv) == steps && all_same(mv, want), "a drag by (%d,%d) each: %d steps of '%c' wanted, got \"%s\"", c[i][0], c[i][1], steps, want, mv);
        }
        free_world(w);
    }
    printf("diagonals: %d checks, %d failures\n", checks, failures);

    /* ---- random touches (and the moves are made, as the midend makes them) ---- */
    {
        random_state *rs = random_new("random touches", 14);
        long t, nmoves = 0, nturn = 0, nwalk = 0, nlook = 0;
        game_state *s;
        game_ui *ui;
        game_drawstate *ds;
        char *aux = NULL, *desc;
        game_params *gp = GAMESYM.default_params();
        GAMESYM.decode_params(gp, "5x5x5cws");
        desc = GAMESYM.new_desc(gp, rs, &aux, false);
        s = GAMESYM.new_game(NULL, gp, desc);
        ui = GAMESYM.new_ui(s);
        ds = wb_ds();
        for (t = 0; t < nrandom; t++) {
            int view3d = (int)random_upto(rs, 4) != 0;
            int drag = (int)random_upto(rs, 3), dd = (int)random_upto(rs, 2);
            int len = 2 + (int)random_upto(rs, 40), k, tile = 200 + (int)random_upto(rs, 700);
            int x0 = (int)random_upto(rs, 560) - 55, y0 = (int)random_upto(rs, 560) - 55;
            int shape = (int)random_upto(rs, 4);	/* a line, a curve, a zigzag, jumps */
            int vx = (int)random_upto(rs, 41) - 20, vy = (int)random_upto(rs, 41) - 20;
            int cx = x0, cy = y0, nm = 0, press_inside = 0;
            wb_ui(ui, view3d, drag, dd);
            wb_ds_size(ds, tile);
            for (k = 0; k < len; k++) {
                int button = k == 0 ? LEFT_BUTTON : k == len - 1 ? LEFT_RELEASE : LEFT_DRAG;
                int px, py;
                char r;
                switch (shape) {
                case 0: break;
                case 1: vx += (int)random_upto(rs, 7) - 3; vy += (int)random_upto(rs, 7) - 3; break;
                case 2: vx = -vx; vy += (int)random_upto(rs, 5) - 2; break;
                case 3: vx = (int)random_upto(rs, 201) - 100; vy = (int)random_upto(rs, 201) - 100; break;
                }
                if (k > 0) { cx += vx; cy += vy; }
                px = (int)((long)cx * tile / 450); py = (int)((long)cy * tile / 450);
                if (k == 0) {
                    /* (the game scales the pixels back to units the way it does) */
                    int ux = (int)((long)px * 450 / tile), uy = (int)((long)py * 450 / tile);
                    press_inside = (ux >= 0 && ux < 450 && uy >= 0 && uy < 450);
                }
                r = res(GAMESYM.interpret_move(s, ui, ds, px, py, button));
                if (r >= 'A') {
                    game_state *ns = GAMESYM.execute_move(s, (char[]){ r, 0 });
                    CHECK(ns != NULL, "the game would not make its own move '%c'", r);
                    if (ns) { GAMESYM.free_game(s); s = ns; }
                    nm++; nmoves++;
                    if (r == L_LEFT || r == L_RIGHT) nturn++;
                    if (r == L_FWD || r == L_BACK) nwalk++;
                    if (r == L_UP || r == L_DOWN) nlook++;
                    if (button == LEFT_BUTTON)
                        CHECK(!(view3d && drag != D_OFF && press_inside), "the press made a move '%c' with a drag on", r);
                    if (button == LEFT_DRAG)
                        CHECK(r == L_LEFT || r == L_RIGHT || r == L_FWD || r == L_BACK || r == L_UP || r == L_DOWN, "a drag made the move '%c'", r);
                }
                if (button == LEFT_RELEASE) CHECK(!wb_ui_down(ui), "the finger is down after the release");
                if ((!view3d || drag == D_OFF) && button != LEFT_BUTTON)
                    CHECK(r == '-', "Classic or Drag off: a %s gave '%c'", button == LEFT_DRAG ? "drag" : "release", r);
                if (view3d && drag != D_OFF && button == LEFT_DRAG && !press_inside)
                    CHECK(r == '-', "a drag of a finger that came down off the picture gave '%c'", r);
            }
            CHECK(nm <= len, "a touch of %d events made %d moves", len, nm);
        }
        printf("random touches: %ld, moves %ld (turns %ld, walks %ld, looks %ld)\n", nrandom, nmoves, nturn, nwalk, nlook);
        GAMESYM.free_game(s);
        GAMESYM.free_ui(ui);
        wb_free_ds(ds);
        sfree(desc);
        sfree(aux);
        GAMESYM.free_params(gp);
        random_free(rs);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
