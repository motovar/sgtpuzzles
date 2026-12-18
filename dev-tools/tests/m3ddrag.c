/*
 * Maze 3D: the finger on the picture of the Real 3D view.  A touch is sent to interpret_move of the game the way
 * GameView.kt and the midend send it: LEFT_BUTTON where the finger came down, LEFT_DRAG for every place it goes to,
 * LEFT_RELEASE where it is lifted (a tap is just the first and the last).  The clock of the game (the speed of a
 * finger, for the flick of the end of a drag) is the one that the test sets.
 *
 *   - a tap does what it did before (the zone of the picture) in the Classic view, with Drag off, and in the Real 3D
 *     view with Drag on - at every point of a grid, with some jitter, and at every size of the picture;
 *   - a finger that comes down off the picture, the Classic view and Drag off make nothing of a drag;
 *   - the pose of the eye follows the finger exactly (from where the drag went past the slop), the preferences Drag
 *     and Drag direction decide what the finger does, the walk is held in by the walls and the target;
 *   - what the state of the game does when the finger is lifted (the nearest whole quarters of a turn or rooms, a flick
 *     takes the one that it was going to, a finger back where it came down does nothing), and the moves that come of it
 *     can be made;
 *   - the picture does not jump when the state of the game changes under the pose (a drag, a key, undo): the eye of
 *     the picture afterwards is the one of the picture before, and it settles to the state;
 *   - the three settings of Animation, the timer of the settling, a key that is pressed while a finger is down;
 *   - random touches, keys and ticks of the timer with random preferences, in the midend's order, with the invariants.
 *
 *   JNI=<jni> XSRC="<jni>/extras-stppc2x/maze3dc.c <jni>/extras-stppc2x/maze3dr.c" \
 *     sh nb.sh prog maze3d tests/m3dwb_game.c tests/m3ddrag.c m3ddrag -I<jni>/extras-stppc2x
 *   b/m3ddrag [random touches]       (ASAN=1 for the sanitizers)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "puzzles.h"
#include "maze3dc.h"

extern const game GAMESYM;
void wb_pos(const game_state *s, int *x, int *y, int *z, int *d);
MAZE *wb_maze(const game_state *s);
game_drawstate *wb_ds(void);
void wb_free_ds(game_drawstate *ds);
void wb_ui(game_ui *ui, int view3d, int drag, int dragdir, int anim);
int wb_ui_down(const game_ui *ui);
int wb_ui_dmode(const game_ui *ui);
int wb_ui_commit(const game_ui *ui);
void wb_set_commit(game_ui *ui, int v);
double wb_pose(const game_ui *ui, int k);
void wb_set_pose(game_ui *ui, double yaw, double pitch, double roll, double walk);
int wb_settling(const game_ui *ui);
void wb_settle_start(game_ui *ui);
double wb_settle_duration(const game_ui *ui);
int wb_set_pos(game_state *s, int x, int y, int z, int d);
void wb_ds_size(game_drawstate *ds, int tilesize);
int wb_target(const game_state *s);
void wb_sync(const game_state *s);
void wb_counts(const game_state *s, long *moves, long *rots);
void wb_clock(double t);
void wb_limits(const game_state *s, int stop, int *nf, int *nb);
void wb_camera(game_state *s, const game_ui *ui, double eye[3], double axes[3][3]);
double wb_const(int which);

static double TURN, WALK, SLOP, EDGE, F_TIME, F_MAX, F_AGE, BUMP_, S_MIN, S_PER, S_MAX;
static int D_OFF, D_LOOK, D_WALK, DIR_FINGER, DIR_PICTURE, A_OFF, A_DRAG, A_ALL, M_NONE, M_LOOK, M_WALK, P_YAW, P_PITCH, P_ROLL, P_WALK;

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (failures++ < 40) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* the letters of the moves */
#define L_FWD ('A' + MAZE_FORWARD)
#define L_TURN ('A' + MAZE_TURN)
#define L_BACK ('A' + MAZE_BACK)
#define L_LEFT ('A' + MAZE_LEFT)
#define L_RIGHT ('A' + MAZE_RIGHT)
#define L_UP ('A' + MAZE_UP)
#define L_DOWN ('A' + MAZE_DOWN)
#define L_CLOCK ('A' + MAZE_CLOCK)
#define L_ANTI ('A' + MAZE_ANTICLOCK)
#define L_MARK ('A' + MAZE_MARK)
static int is_turn(int c) { return c == L_TURN || c == L_LEFT || c == L_RIGHT || c == L_UP || c == L_DOWN || c == L_CLOCK || c == L_ANTI; }
static int is_step(int c) { return c == L_FWD || c == L_BACK; }

static double rnd(random_state *rs) { return random_upto(rs, 1 << 24) / 16777216.0; }

/* what an event gave: '-' unused, '.' no effect, '~' only the ui, '!' a move (the string is in move) */
struct result { char kind; char *move; };

static struct result send(game_state *s, game_ui *ui, game_drawstate *ds, int x, int y, int button, double t)
{
    struct result r;
    char *m;
    wb_clock(t);
    m = GAMESYM.interpret_move(s, ui, ds, x, y, button);
    r.move = NULL;
    if (m == NULL || m == MOVE_UNUSED) r.kind = '-';
    else if (m == MOVE_NO_EFFECT) r.kind = '.';
    else if (m == MOVE_UI_UPDATE) r.kind = '~';
    else { r.kind = '!'; r.move = m; }
    return r;
}
static void drop(struct result *r) { if (r->move) sfree(r->move); r->move = NULL; }

/* the move of the midend: execute, tell the ui, free the old state */
static game_state *make(game_state *s, game_ui *ui, const char *mv)
{
    game_state *ns = GAMESYM.execute_move(s, mv);
    CHECK(ns != NULL, "the game would not make its own move \"%s\"", mv);
    if (!ns) return s;
    GAMESYM.changed_state(ui, s, ns);
    GAMESYM.free_game(s);
    return ns;
}

struct pt { int x, y; };
struct world {
    game_params *p;
    char *desc, *aux;
    game_state *s;
    game_ui *ui;
    game_drawstate *ds;
    int xx, yy, zz;
};

static int can(game_state *s, int back)
{
    int x, y, z, d;
    wb_pos(s, &x, &y, &z, &d);
    return m3d_can_step(wb_maze(s), x, y, z, d, back);
}

/* stand somewhere that one can step both forward and back (and twice in each direction if one can) */
static int stand_in_passage(game_state *s, int xx, int yy, int zz, int want)
{
    int x, y, z, f, t;
    for (x = 0; x < xx; x++) for (y = 0; y < yy; y++) for (z = 0; z < zz; z++)
        for (f = 0; f < 6; f++) for (t = 0; t < 6; t++)
            if (wb_set_pos(s, x, y, z, (f << 4) | t) == 0 && can(s, 0) && can(s, 1)) {
                int nf, nb;
                wb_limits(s, 1, &nf, &nb);
                if (nf >= want && nb >= want) return 1;
            }
    return 0;
}

static struct world *new_world(const char *pstr, const char *seed, int view3d, int drag, int dragdir, int anim, int want)
{
    struct world *w = snew(struct world);
    int attempt;
    w->xx = w->yy = w->zz = 1;
    w->aux = NULL;
    w->p = GAMESYM.default_params();
    GAMESYM.decode_params(w->p, pstr);
    {
        const char *err = GAMESYM.validate_params(w->p, true);
        CHECK(err == NULL, "parameters %s: %s", pstr, err ? err : "");
    }
    sscanf(pstr, "%dx%dx%d", &w->xx, &w->yy, &w->zz);
    /* (a maze of that seed that has a straight passage of the length that the test wants, or the next seed that has) */
    for (attempt = 0; attempt < 60; attempt++) {
        char sd[64];
        random_state *rs;
        sprintf(sd, "%s#%d", seed, attempt);
        rs = random_new(sd, (int)strlen(sd));
        w->desc = GAMESYM.new_desc(w->p, rs, &w->aux, false);
        random_free(rs);
        w->s = GAMESYM.new_game(NULL, w->p, w->desc);
        w->ui = GAMESYM.new_ui(w->s);
        if (stand_in_passage(w->s, w->xx, w->yy, w->zz, want)) break;
        GAMESYM.free_game(w->s);
        GAMESYM.free_ui(w->ui);
        sfree(w->desc);
        sfree(w->aux);
        w->aux = NULL;
    }
    CHECK(attempt < 60, "no passage of %d rooms in %s (seed %s)", want, pstr, seed);
    w->ds = wb_ds();
    wb_ui(w->ui, view3d, drag, dragdir, anim);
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

static double nearest(double v) { return floor(v + 0.5); }

/* the moves that the whole quarters ky, kp of a turn and the n rooms make (what the game says it does at the end of a drag) */
static void expect_string(int ky, int kp, int n, char *out)
{
    int k, len = 0;
    ky = ((ky % 4) + 4) % 4;
    kp = ((kp % 4) + 4) % 4;
    if (ky == 1) out[len++] = L_RIGHT;
    if (ky == 2) out[len++] = L_TURN;
    if (ky == 3) out[len++] = L_LEFT;
    if (kp == 1 || kp == 2) out[len++] = L_UP;
    if (kp == 2) out[len++] = L_UP;
    if (kp == 3) out[len++] = L_DOWN;
    for (k = 0; k < abs(n); k++) out[len++] = n > 0 ? L_FWD : L_BACK;
    out[len] = 0;
}

/* a drag by straight steps: the finger comes down at (x0, y0), has gone on by (ex, ey) after each of n events, spaced dt seconds apart, from time t0 */
struct touch { int x0, y0, ex, ey, n; double dt, t0, rest; };

/*
 * The whole touch (the release is rest seconds after the last event, at the last place), sent to the game; the state is not
 * changed by what comes of it.  Returns what the release gave; *locked is where the drag was decided (1) or not (0).
 */
static struct result play(struct world *w, const struct touch *t, int *locked)
{
    int i, x, y;
    struct result r;
    double now = t->t0;
    r = send(w->s, w->ui, w->ds, t->x0, t->y0, LEFT_BUTTON, now);
    drop(&r);
    for (i = 1; i <= t->n; i++) {
        x = t->x0 + i * t->ex; y = t->y0 + i * t->ey;
        now += t->dt;
        r = send(w->s, w->ui, w->ds, x, y, LEFT_DRAG, now);
        drop(&r);
    }
    if (locked) *locked = wb_ui_dmode(w->ui) != M_NONE;
    now += t->rest;
    return send(w->s, w->ui, w->ds, t->x0 + t->n * t->ex, t->y0 + t->n * t->ey, LEFT_RELEASE, now);
}

static int pose_is_zero(const game_ui *ui)
{
    int k;
    for (k = 0; k < 4; k++) if (wb_pose(ui, k) != 0) return 0;
    return 1;
}

/* ------------------------------------------------------------------------------------------------ */

static void test_taps(void)
{
    struct world *w;
    int v, tile, x, y, i;
    static const int tiles[] = { 450, 300, 900, 777 };
    static const int jit[][2] = { { 0, 0 }, { 5, -4 }, { -12, 9 }, { 15, 15 }, { -15, -15 } };
    for (v = 0; v < 4; v++) {
        int view3d = v != 0, drag = v == 1 ? D_OFF : v == 2 ? D_LOOK : D_WALK;
        for (tile = 0; tile < 4; tile++) {
            w = new_world("6x6x6cws", "taps", view3d, drag, DIR_FINGER, A_ALL, 1);
            wb_ds_size(w->ds, tiles[tile]);
            for (y = -30; y < 480; y += 10) for (x = -30; x < 480; x += 10) {
                int ux = (int)((long)x * tiles[tile] / 450), uy = (int)((long)y * tiles[tile] / 450);
                char want = zone_letter((int)((long)ux * 450 / tiles[tile]), (int)((long)uy * 450 / tiles[tile]));
                for (i = 0; i < 5; i++) {
                    struct result a, b;
                    int classic = !view3d || drag == D_OFF;
                    a = send(w->s, w->ui, w->ds, ux, uy, LEFT_BUTTON, 1.0);
                    b = send(w->s, w->ui, w->ds, ux + jit[i][0] * tiles[tile] / 450, uy + jit[i][1] * tiles[tile] / 450, LEFT_RELEASE, 1.05);
                    if (classic) {
                        /* the touch acts when it comes down, as it always did; the release has nothing to do */
                        CHECK((a.kind == '!') == (want != 0) && (!want || (a.move[0] == want && a.move[1] == 0)),
                              "tap view3d %d drag %d tile %d at (%d,%d): the zone says '%c', the press gave %c \"%s\"",
                              view3d, drag, tiles[tile], x, y, want ? want : '0', a.kind, a.move ? a.move : "");
                        CHECK(b.kind == '-', "the release of a tap with Classic or Drag off gave '%c', not 'unused'", b.kind);
                    } else {
                        /* the press only says that a finger is down; the tap is made when it is lifted (nearly) where it came down */
                        CHECK(a.kind == (want ? '.' : '-'), "the press of a tap in the Real 3D view with Drag on gave '%c' (the zone says '%c')", a.kind, want ? want : '0');
                        CHECK((b.kind == '!') == (want != 0) && (!want || (b.move[0] == want && b.move[1] == 0)),
                              "tap view3d %d drag %d tile %d at (%d,%d) jitter (%d,%d): the zone says '%c', the release gave %c \"%s\"",
                              view3d, drag, tiles[tile], x, y, jit[i][0], jit[i][1], want ? want : '0', b.kind, b.move ? b.move : "");
                    }
                    CHECK(!wb_ui_down(w->ui), "the finger is still down after a tap");
                    CHECK(wb_pose(w->ui, 0) == 0 && wb_pose(w->ui, 3) == 0, "a tap moved the pose");
                    drop(&a); drop(&b);
                }
            }
            free_world(w);
        }
    }
    printf("taps: %d checks, %d failures\n", checks, failures);
}

static void test_nodrag(void)
{
    struct world *w;
    int v, i, n, dir;
    for (v = 0; v < 2; v++) {
        w = new_world("6x6x6cws", "classic", 1, v == 0 ? D_WALK : D_OFF, DIR_FINGER, A_ALL, 1);
        wb_ui(w->ui, v == 0 ? 0 : 1, v == 0 ? D_WALK : D_OFF, DIR_FINGER, A_ALL);
        for (i = 0; i < 300; i++) {
            int x0 = (i * 37) % 450, y0 = (i * 91) % 450;
            struct result r;
            r = send(w->s, w->ui, w->ds, x0, y0, LEFT_BUTTON, 1.0);
            drop(&r);
            for (n = 1; n < 11; n++) {
                r = send(w->s, w->ui, w->ds, x0 + n * 30, y0 - n * 20, LEFT_DRAG, 1.0 + 0.016 * n);
                CHECK(r.kind == '-', "view3d %d drag off: a drag event gave '%c'", v, r.kind);
                drop(&r);
            }
            r = send(w->s, w->ui, w->ds, x0 + 300, y0 - 200, LEFT_RELEASE, 2.0);
            CHECK(r.kind == '-', "view3d %d drag off: the release gave '%c'", v, r.kind);
            drop(&r);
            CHECK(wb_pose(w->ui, 0) == 0 && wb_pose(w->ui, 1) == 0 && wb_pose(w->ui, 3) == 0, "a drag with Classic or Drag off moved the pose");
        }
        free_world(w);
    }
    {
        static const struct pt starts[] = { { 460, 225 }, { 225, 460 }, { -3, 100 }, { 100, -3 }, { 450, 0 }, { 0, 450 }, { 1000, 1000 }, { -50, -50 } };
        static const int dd[4][2] = { { 40, -3 }, { -40, 3 }, { 3, 40 }, { -3, -40 } };
        w = new_world("6x6x6cws", "outside", 1, D_WALK, DIR_FINGER, A_ALL, 1);
        for (i = 0; i < 8; i++)
            for (dir = 0; dir < 4; dir++) {
                struct touch t;
                struct result r;
                t.x0 = starts[i].x; t.y0 = starts[i].y; t.ex = dd[dir][0]; t.ey = dd[dir][1]; t.n = 19; t.dt = 0.016; t.t0 = 1.0; t.rest = 0.01;
                r = play(w, &t, NULL);
                CHECK(r.kind != '!', "a touch that came down at (%d,%d) off the picture made a move: \"%s\"", starts[i].x, starts[i].y, r.move);
                CHECK(!wb_ui_down(w->ui), "the finger is down after a touch off the picture");
                CHECK(wb_pose(w->ui, 0) == 0 && wb_pose(w->ui, 1) == 0 && wb_pose(w->ui, 3) == 0, "a touch off the picture moved the pose");
                drop(&r);
            }
        free_world(w);
    }
    printf("classic, off, outside: %d checks, %d failures\n", checks, failures);
}

/* the pose that a drag has to have after event i (the test's own account of it) */
static void expect_pose(int mode, int fingerdir, int lx, int ly, int x, int y, double out[4])
{
    double sgn = fingerdir ? 1.0 : -1.0;
    out[0] = out[1] = out[2] = out[3] = 0;
    if (mode == 1) { out[0] = sgn * (x - lx) / TURN; out[1] = -sgn * (y - ly) / TURN; }
    else out[3] = -sgn * (y - ly) / WALK;
}

static void test_pose(void)
{
    int mode, fingerdir, dirn, start, e, i;
    for (mode = 0; mode < 3; mode++) for (fingerdir = 0; fingerdir < 2; fingerdir++) {
        /* mode 0: Look and walk, from the middle; 1: Look; 2: Look and walk, from the top or bottom */
        struct world *w = new_world("9x9x9cws", "pose", 1, mode == 1 ? D_LOOK : D_WALK, fingerdir ? DIR_FINGER : DIR_PICTURE, A_ALL, 3);
        int nf, nb;
        wb_limits(w->s, 1, &nf, &nb);
        for (dirn = 0; dirn < 8; dirn++) for (start = 0; start < 2; start++) for (e = 1; e <= 40; e += (e < 10 ? 3 : 15)) {
            static const int dx[8] = { 1, 0, -1, 0, 1, 1, -1, -1 }, dy[8] = { 0, 1, 0, -1, 1, -1, 1, -1 };
            int x0 = 225, y0 = start ? 20 : 430, locked_at = -1, lx = 0, ly = 0, want_mode = 0;
            double now = 1.0;
            struct result r;
            if (mode != 2) y0 = 225 + (start ? 20 : -20);
            r = send(w->s, w->ui, w->ds, x0, y0, LEFT_BUTTON, now);
            CHECK(r.kind == '.', "the press gave '%c'", r.kind);
            drop(&r);
            for (i = 1; i <= 120; i++) {
                int x = x0 + i * e * dx[dirn], y = y0 + i * e * dy[dirn];
                int adx = abs(x - x0), ady = abs(y - y0);
                double want[4], got[4];
                int k;
                now += 0.016;
                r = send(w->s, w->ui, w->ds, x, y, LEFT_DRAG, now);
                if (locked_at < 0 && (adx >= SLOP || ady >= SLOP)) {
                    int edge = y0 < EDGE || y0 >= 450 - EDGE;
                    locked_at = i; lx = x; ly = y;
                    want_mode = (mode == 1 || edge || ady * 10 < adx * 13) ? 1 : 2;
                    CHECK(wb_ui_dmode(w->ui) == (want_mode == 1 ? M_LOOK : M_WALK),
                          "mode %d finger %d dir %d e %d: decided %d, wanted %d (at the %dth event, (%d,%d) from (%d,%d))", mode, fingerdir, dirn, e,
                          wb_ui_dmode(w->ui), want_mode == 1 ? M_LOOK : M_WALK, i, x, y, x0, y0);
                    CHECK(r.kind == '~', "the event that decided the drag gave '%c'", r.kind);
                } else if (locked_at < 0) {
                    CHECK(r.kind == '.' && wb_ui_dmode(w->ui) == M_NONE, "a touch that has not gone past the slop gave '%c' (mode %d)", r.kind, wb_ui_dmode(w->ui));
                } else {
                    CHECK(r.kind == '~', "a drag event gave '%c'", r.kind);
                }
                drop(&r);
                for (k = 0; k < 4; k++) got[k] = wb_pose(w->ui, k);
                if (locked_at < 0) {
                    CHECK(got[0] == 0 && got[1] == 0 && got[2] == 0 && got[3] == 0, "the pose is not zero before the drag is decided");
                } else if (want_mode == 1) {
                    expect_pose(1, fingerdir, lx, ly, x, y, want);
                    for (k = 0; k < 4; k++)
                        CHECK(fabs(got[k] - want[k]) < 1e-12, "look mode %d finger %d dir %d e %d event %d: pose[%d] = %.9f, wanted %.9f", mode, fingerdir, dirn, e, i, k, got[k], want[k]);
                } else {
                    double lin = -(fingerdir ? 1.0 : -1.0) * (y - ly) / WALK;
                    CHECK(got[0] == 0 && got[1] == 0 && got[2] == 0, "the walk has a turn in it");
                    if (lin >= -nb && lin <= nf)
                        CHECK(fabs(got[3] - lin) < 1e-12, "walk mode %d finger %d dir %d e %d event %d: %.9f, wanted %.9f", mode, fingerdir, dirn, e, i, got[3], lin);
                    else if (lin > nf)
                        CHECK(got[3] > nf - 1e-12 && got[3] <= nf + BUMP_ + 1e-12 && got[3] <= lin + 1e-12, "walk %.9f past the end (%d) where the finger says %.9f", got[3], nf, lin);
                    else
                        CHECK(got[3] < -nb + 1e-12 && got[3] >= -nb - BUMP_ - 1e-12 && got[3] >= lin - 1e-12, "walk %.9f past the end (-%d) where the finger says %.9f", got[3], nb, lin);
                }
                if (y < -3000 || y > 3000 || x < -3000 || x > 3000) break;
            }
            /* lift the finger well after the last event, far from where it came down: whatever it makes is a move or the settling */
            r = send(w->s, w->ui, w->ds, x0 + i * e * dx[dirn], y0 + i * e * dy[dirn], LEFT_RELEASE, now + 5.0);
            CHECK(r.kind == '!' || r.kind == '~', "the release of a drag gave '%c'", r.kind);
            CHECK(!wb_ui_down(w->ui), "the finger is down after the release");
            drop(&r);
            wb_set_pose(w->ui, 0, 0, 0, 0);	/* (nothing is made of it here) */
        }
        free_world(w);
    }
    printf("pose: %d checks, %d failures\n", checks, failures);
}

/* ------------------------------------------------------------------------------------------------ */

/* how many steps in a row the game makes from here, forward or back (stopping in the target if stop) */
static int run_of_steps(game_state *s, int back, int stop)
{
    game_state *cur = GAMESYM.dup_game(s), *nx;
    int n = 0;
    char mv[2];
    mv[0] = back ? L_BACK : L_FWD; mv[1] = 0;
    for (;;) {
        nx = GAMESYM.execute_move(cur, mv);
        if (!nx) break;
        GAMESYM.free_game(cur);
        cur = nx;
        n++;
        if (stop && wb_target(cur) == 1) break;
    }
    GAMESYM.free_game(cur);
    wb_sync(s);			/* (the maze is left where the last state was: take it back) */
    return n;
}

/* every place and way of facing of some mazes: the limits of the walk are those of the game's own steps */
static void test_limits(void)
{
    static const char *const params[] = { "4x3x3cws", "5x5x1cws", "3x3x3c", "6x2x4cwsd", "3x2x12cws" };
    int pi, seed;
    for (pi = 0; pi < 5; pi++) for (seed = 0; seed < 4; seed++) {
        char sd[32];
        struct world *w;
        int x, y, z, f, t, places = 0, longest = 0, stopped = 0;
        sprintf(sd, "limits%d", seed);
        w = new_world(params[pi], sd, 1, D_WALK, DIR_FINGER, A_ALL, 0);
        for (x = 0; x < w->xx; x++) for (y = 0; y < w->yy; y++) for (z = 0; z < w->zz; z++)
            for (f = 0; f < 6; f++) for (t = 0; t < 6; t++) {
                int nf, nb, nf0, nb0, wf, wb_, wf0, wb0;
                if (wb_set_pos(w->s, x, y, z, (f << 4) | t) != 0) continue;
                places++;
                wb_limits(w->s, 1, &nf, &nb);
                wb_limits(w->s, 0, &nf0, &nb0);
                wf = run_of_steps(w->s, 0, 1); wb_ = run_of_steps(w->s, 1, 1);
                wf0 = run_of_steps(w->s, 0, 0); wb0 = run_of_steps(w->s, 1, 0);
                CHECK(nf == wf && nb == wb_, "%s seed %d at (%d,%d,%d) facing %02x: limits %d,%d (stop at the target), the steps of the game %d,%d", params[pi], seed, x, y, z, (f << 4) | t, nf, nb, wf, wb_);
                CHECK(nf0 == wf0 && nb0 == wb0, "%s seed %d at (%d,%d,%d) facing %02x: limits %d,%d, the steps of the game %d,%d", params[pi], seed, x, y, z, (f << 4) | t, nf0, nb0, wf0, wb0);
                CHECK(nf <= nf0 && nb <= nb0, "stopping at the target gave a longer walk");
                if (nf0 > longest) longest = nf0;
                if (nf != nf0 || nb != nb0) stopped++;
            }
        CHECK(places > 0, "no places in %s", params[pi]);
        free_world(w);
        if (seed == 0) printf("  %s: %d places, the longest walk %d, %d where the target stops it\n", params[pi], places, longest, stopped);
    }
    printf("limits of the walk: %d checks, %d failures\n", checks, failures);
}

static void same_state(game_state *a, game_state *b, const char *what, int line)
{
    int x1, y1, z1, d1, x2, y2, z2, d2;
    long m1, r1, m2, r2;
    wb_pos(a, &x1, &y1, &z1, &d1); wb_pos(b, &x2, &y2, &z2, &d2);
    wb_counts(a, &m1, &r1); wb_counts(b, &m2, &r2);
    CHECK(x1 == x2 && y1 == y2 && z1 == z2 && d1 == d2 && m1 == m2 && r1 == r2,
          "line %d: %s: (%d,%d,%d) %02x moves %ld turns %ld against (%d,%d,%d) %02x moves %ld turns %ld", line, what, x1, y1, z1, d1, m1, r1, x2, y2, z2, d2, m2, r2);
}

/* the string as one move, and as its letters made one after the other: the same state */
static void check_string_is_its_letters(game_state *s, const char *mv)
{
    game_state *a = GAMESYM.execute_move(s, mv), *b = GAMESYM.dup_game(s);
    const char *p;
    char one[2];
    CHECK(a != NULL, "the move \"%s\" could not be made", mv);
    one[1] = 0;
    for (p = mv; *p; p++) {
        game_state *nb;
        one[0] = *p;
        nb = GAMESYM.execute_move(b, one);
        CHECK(nb != NULL, "the move '%c' of \"%s\" could not be made", *p, mv);
        if (!nb) break;
        GAMESYM.free_game(b);
        b = nb;
    }
    if (a && b) same_state(a, b, mv, __LINE__);
    if (a) GAMESYM.free_game(a);
    GAMESYM.free_game(b);
    wb_sync(s);
}

/* the strings that the game makes of a finger that has gone so far: executed, they are the same as their letters */
static void test_commit(void)
{
    static const double qs[] = { -2.3, -1.6, -1.4, -0.6, -0.45, -0.1, 0, 0.2, 0.45, 0.55, 0.9, 1.3, 1.6, 2.4, 3.7, 5.2 };
    static const double ps[] = { -1.6, -0.7, 0.3, 0.8, 1.5, 2.2 };
    static const double ws[] = { -9.0, -2.6, -1.4, -0.45, -0.1, 0.1, 0.45, 0.55, 0.9, 1.45, 1.6, 2.6, 3.4, 9.0 };
    int fd, qi, pi, wi, turns = 0, walks = 0, nothing = 0, n_ = 0;
    for (fd = 0; fd < 2; fd++) {
        double sgn = fd ? 1.0 : -1.0;
        struct world *w = new_world("7x7x7cws", "commit", 1, D_LOOK, fd ? DIR_FINGER : DIR_PICTURE, A_ALL, 3);
        for (qi = 0; qi < (int)(sizeof qs / sizeof *qs); qi++) for (pi = 0; pi < (int)(sizeof ps / sizeof *ps); pi++) {
            int dx = (int)lround(qs[qi] * TURN * sgn), dy = (int)lround(-ps[pi] * TURN * sgn);
            double yaw = sgn * dx / TURN, pitch = -sgn * dy / TURN;
            char want[8], *wp;
            struct result r;
            stand_in_passage(w->s, w->xx, w->yy, w->zz, 3);
            r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 1.0); drop(&r);
            r = send(w->s, w->ui, w->ds, 255, 225, LEFT_DRAG, 1.02); drop(&r);
            r = send(w->s, w->ui, w->ds, 255 + dx, 225 + dy, LEFT_DRAG, 1.04); drop(&r);
            CHECK(wb_ui_dmode(w->ui) == M_LOOK, "not looking");
            CHECK(fabs(wb_pose(w->ui, 0) - yaw) < 1e-12 && fabs(wb_pose(w->ui, 1) - pitch) < 1e-12, "pose %.6f %.6f, wanted %.6f %.6f", wb_pose(w->ui, 0), wb_pose(w->ui, 1), yaw, pitch);
            r = send(w->s, w->ui, w->ds, 255 + dx, 225 + dy, LEFT_RELEASE, 1.5);
            expect_string((int)nearest(yaw), (int)nearest(pitch), 0, want);
            if (want[0]) {
                CHECK(r.kind == '!', "yaw %.3f pitch %.3f: the release gave '%c', wanted \"%s\"", yaw, pitch, r.kind, want);
                if (r.kind == '!') {
                    CHECK(strcmp(r.move, want) == 0, "yaw %.3f pitch %.3f: made \"%s\", wanted \"%s\"", yaw, pitch, r.move, want);
                    CHECK(wb_ui_commit(w->ui), "the move of a drag is not marked as one");
                    check_string_is_its_letters(w->s, r.move);
                    for (wp = r.move; *wp; wp++) CHECK(is_turn(*wp), "a letter that is not a turn in \"%s\"", r.move);
                    turns++;
                }
            } else {
                CHECK(r.kind == '~', "yaw %.3f pitch %.3f: the release gave '%c', not 'only the ui'", yaw, pitch, r.kind);
                CHECK(!wb_ui_commit(w->ui), "a drag that makes no move is marked as the end of one");
                CHECK(wb_settling(w->ui) == !pose_is_zero(w->ui), "no move: the picture should go back, settling %d, pose zero %d", wb_settling(w->ui), pose_is_zero(w->ui));
                nothing++;
            }
            CHECK(!wb_ui_down(w->ui), "the finger is down after the release");
            drop(&r);
            wb_set_pose(w->ui, 0, 0, 0, 0);
            n_++;
        }
        free_world(w);

        w = new_world("9x9x9cws", "commitw", 1, D_WALK, fd ? DIR_FINGER : DIR_PICTURE, A_ALL, 3);
        for (wi = 0; wi < (int)(sizeof ws / sizeof *ws); wi++) {
            int nf, nb, dy = (int)lround(-ws[wi] * WALK * sgn), n, k;
            double lin = -sgn * dy / WALK;
            char want[16];
            struct result r;
            stand_in_passage(w->s, w->xx, w->yy, w->zz, 3);
            wb_limits(w->s, 1, &nf, &nb);
            r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 1.0); drop(&r);
            /* (the first event decides the drag: straight up or down) */
            r = send(w->s, w->ui, w->ds, 225, 225 + (dy < 0 ? -30 : 30), LEFT_DRAG, 1.02); drop(&r);
            r = send(w->s, w->ui, w->ds, 225, 225 + (dy < 0 ? -30 : 30) + dy, LEFT_DRAG, 1.04); drop(&r);
            CHECK(wb_ui_dmode(w->ui) == M_WALK, "not walking (walk %.2f)", ws[wi]);
            r = send(w->s, w->ui, w->ds, 225, 225 + (dy < 0 ? -30 : 30) + dy, LEFT_RELEASE, 1.5);
            n = (int)nearest(lin);
            if (n > nf) n = nf;
            if (n < -nb) n = -nb;
            expect_string(0, 0, n, want);
            for (k = 0; k < 1; k++) {
                if (n) {
                    CHECK(r.kind == '!' && strcmp(r.move, want) == 0, "walk %.3f (limits %d %d): the release gave '%c' \"%s\", wanted \"%s\"", lin, nf, nb, r.kind, r.move ? r.move : "", want);
                    if (r.kind == '!') {
                        game_state *ns = GAMESYM.execute_move(w->s, r.move);
                        int x0, y0, z0, d0, x1, y1, z1, d1;
                        CHECK(ns != NULL, "the walk \"%s\" can't be made", r.move);
                        if (ns) {
                            wb_pos(w->s, &x0, &y0, &z0, &d0); wb_pos(ns, &x1, &y1, &z1, &d1);
                            CHECK(d0 == d1 && abs(x1 - x0) + abs(y1 - y0) + abs(z1 - z0) == abs(n), "the walk of %d rooms went from (%d,%d,%d) to (%d,%d,%d)", n, x0, y0, z0, x1, y1, z1);
                            GAMESYM.free_game(ns);
                            wb_sync(w->s);
                        }
                        walks++;
                    }
                } else {
                    CHECK(r.kind == '~', "walk %.3f: the release gave '%c', wanted none", lin, r.kind);
                    nothing++;
                }
            }
            drop(&r);
            wb_set_pose(w->ui, 0, 0, 0, 0);
            n_++;
        }
        free_world(w);
    }
    printf("commit: %d drags, %d made turns, %d made walks, %d made nothing: %d checks, %d failures\n", n_, turns, walks, nothing, checks, failures);
}

/* A flick takes the quarter or room that the finger was going to; a finger that rests, or goes slowly, or is back where it was, does not */
static void test_fling(void)
{
    struct world *w;
    struct touch t;
    struct result r;
    int locked, flicks = 0, dir;
    /* looking: 5 events of 20 units 17 ms apart, the drag is decided at the 2nd, the pose is 3 * 20 / TURN after the 5th */
    for (dir = 0; dir < 2; dir++) {
        w = new_world("9x9x9cws", "fling", 1, D_LOOK, DIR_FINGER, A_ALL, 3);
        t.x0 = 225; t.y0 = 225; t.ex = dir ? -20 : 20; t.ey = 0; t.n = 5; t.dt = 0.017; t.t0 = 1.0;
        t.rest = 0.001;
        r = play(w, &t, &locked);
        CHECK(locked, "the drag was not decided");
        CHECK(r.kind == '!' && r.move && r.move[1] == 0 && r.move[0] == (dir ? L_LEFT : L_RIGHT), "a quick flick (dir %d) gave '%c' \"%s\"", dir, r.kind, r.move ? r.move : "");
        if (r.kind == '!') flicks++;
        drop(&r);
        wb_set_pose(w->ui, 0, 0, 0, 0);
        t.rest = (F_AGE + 0.02);
        r = play(w, &t, &locked);
        CHECK(r.kind == '~', "a finger that rested before it was lifted gave '%c'", r.kind);
        drop(&r);
        wb_set_pose(w->ui, 0, 0, 0, 0);
        t.rest = 0.001; t.dt = 0.2;
        r = play(w, &t, &locked);
        CHECK(r.kind == '~', "a slow drag gave '%c' \"%s\"", r.kind, r.move ? r.move : "");
        drop(&r);
        wb_set_pose(w->ui, 0, 0, 0, 0);
        free_world(w);
    }
    /* walking: 4 events, up, 20 units each */
    for (dir = 0; dir < 2; dir++) {
        w = new_world("9x9x9cws", "flingw", 1, D_WALK, DIR_FINGER, A_ALL, 3);
        t.x0 = 225; t.y0 = 225; t.ex = 0; t.ey = dir ? 20 : -20; t.n = 4; t.dt = 0.017; t.t0 = 1.0; t.rest = 0.001;
        r = play(w, &t, &locked);
        CHECK(r.kind == '!' && r.move && r.move[1] == 0 && r.move[0] == (dir ? L_BACK : L_FWD), "a quick flick of a walk (dir %d) gave '%c' \"%s\"", dir, r.kind, r.move ? r.move : "");
        if (r.kind == '!') flicks++;
        drop(&r);
        wb_set_pose(w->ui, 0, 0, 0, 0);
        t.rest = (F_AGE + 0.02);
        r = play(w, &t, &locked);
        CHECK(r.kind == '~', "a walk that rested before it was lifted gave '%c'", r.kind);
        drop(&r);
        free_world(w);
    }
    printf("flicks: %d made the move that they were going to: %d checks, %d failures\n", flicks, checks, failures);
}

/* A finger that is lifted where it came down (or one unit from it: where the front end takes it back when a pinch begins) does nothing */
static void test_cancel(void)
{
    struct world *w = new_world("7x7x7cws", "cancel", 1, D_LOOK, DIR_FINGER, A_ALL, 3);
    int ox, oy, cancels = 0, others = 0;
    for (ox = -3; ox <= 3; ox++) for (oy = -3; oy <= 3; oy++) {
        struct result r;
        int cancel = abs(ox) <= 1 && abs(oy) <= 1;
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 1.0); drop(&r);
        r = send(w->s, w->ui, w->ds, 255, 225, LEFT_DRAG, 1.017); drop(&r);
        r = send(w->s, w->ui, w->ds, 285, 225, LEFT_DRAG, 1.034); drop(&r);
        r = send(w->s, w->ui, w->ds, 315, 225, LEFT_DRAG, 1.051); drop(&r);
        /* (the finger is back at the start at once, with a speed that would take it a long way the other way) */
        r = send(w->s, w->ui, w->ds, 225 + ox, 225 + oy, LEFT_RELEASE, 1.068);
        if (cancel) {
            CHECK(r.kind == '~', "released %d,%d from where it came down: '%c' \"%s\", wanted no move", ox, oy, r.kind, r.move ? r.move : "");
            CHECK(!wb_ui_commit(w->ui), "a cancelled drag is marked as the end of one");
            CHECK(wb_settling(w->ui), "a cancelled drag: the picture does not go back");
            cancels++;
        } else {
            CHECK(r.kind == '!' && r.move && r.move[0] == L_LEFT && r.move[1] == 0, "released %d,%d from where it came down: '%c' \"%s\", wanted the flick (L)", ox, oy, r.kind, r.move ? r.move : "");
            others++;
        }
        CHECK(!wb_ui_down(w->ui), "the finger is down");
        drop(&r);
        wb_set_pose(w->ui, 0, 0, 0, 0);
    }
    /* a touch whose events went about but never past the slop, lifted where it came down, is no tap; lifted elsewhere in the slop it is */
    {
        struct result r;
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 2.0); drop(&r);
        r = send(w->s, w->ui, w->ds, 230, 228, LEFT_DRAG, 2.02); drop(&r);
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_DRAG, 2.04); drop(&r);
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_RELEASE, 2.06);
        CHECK(r.kind == '.', "a touch taken back to where it came down, before it had gone past the slop: '%c'", r.kind);
        drop(&r);
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 3.0); drop(&r);
        r = send(w->s, w->ui, w->ds, 230, 228, LEFT_DRAG, 3.02); drop(&r);
        r = send(w->s, w->ui, w->ds, 232, 228, LEFT_RELEASE, 3.06);
        CHECK(r.kind == '!' && r.move && r.move[0] == L_FWD, "a tap that wobbled gave '%c'", r.kind);
        drop(&r);
    }
    free_world(w);
    printf("cancel: %d cancelled, %d not: %d checks, %d failures\n", cancels, others, checks, failures);
}

/* ------------------------------------------------------------------------------------------------ */

static double cam_diff(const double e1[3], double a1[3][3], const double e2[3], double a2[3][3])
{
    double m = 0;
    int i, j;
    for (i = 0; i < 3; i++) {
        double d = fabs(e1[i] - e2[i]);
        if (d > m) m = d;
        for (j = 0; j < 3; j++) { d = fabs(a1[i][j] - a2[i][j]); if (d > m) m = d; }
    }
    return m;
}

static void random_place(struct world *w, random_state *rs)
{
    int tries;
    for (tries = 0; tries < 100000; tries++) {
        int x = (int)random_upto(rs, w->xx), y = (int)random_upto(rs, w->yy), z = (int)random_upto(rs, w->zz);
        int f = (int)random_upto(rs, 6), t = (int)random_upto(rs, 6);
        if (wb_set_pos(w->s, x, y, z, (f << 4) | t) == 0) return;
    }
    CHECK(0, "no place");
}

/*
 * The picture does not jump when the state changes under the pose: the eye after the move (of the new state, with the
 * pose that the game has made of the old one) is the eye before it (of the old state, with the pose) - for a turn
 * with a pose that is a turn (or none), a step with a pose that is a walk (or none), a mark; where the pose and the
 * move are of different kinds the pose is let go, and where the move is a turn and a step it is cleared.
 */
static void test_compose(long trials)
{
    random_state *rs = random_new("compose", 7);
    struct world *w = new_world("5x5x5cws", "compose", 1, D_WALK, DIR_FINGER, A_ALL, 0);
    game_ui *ui0 = GAMESYM.new_ui(w->s);
    static const char turns[] = { L_TURN, L_LEFT, L_RIGHT, L_UP, L_DOWN, L_CLOCK, L_ANTI };
    long t, nfollow = 0, nnone = 0, nother = 0, nmixed = 0, nmarks = 0, nsteps = 0, nturns = 0;
    double worst = 0;
    wb_ui(ui0, 1, D_WALK, DIR_FINGER, A_ALL);
    for (t = 0; t < trials; t++) {
        double e0[3], a0[3][3], e1[3], a1[3][3], e2[3], a2[3][3], e3[3], a3[3][3];
        int kind = (int)random_upto(rs, 3);		/* the pose: look, walk, none */
        int mode = (int)random_upto(rs, 6);		/* the move: turns, steps, turn and step, mark */
        int nf0, nb0, k, len, x0, y0, z0, d0, x1, y1, z1, d1, nturn = 0, nstep = 0, mark = 0, same_facing;
        char mv[8];
        double before[4];
        game_state *ns;
        random_place(w, rs);
        wb_limits(w->s, 0, &nf0, &nb0);
        if (kind == 0) wb_set_pose(w->ui, (rnd(rs) - 0.5) * 4.6, (rnd(rs) - 0.5) * 2.8, random_upto(rs, 2) ? (rnd(rs) - 0.5) * 2.4 : 0, 0);
        else if (kind == 1) wb_set_pose(w->ui, 0, 0, 0, -nb0 - BUMP_ + (nb0 + nf0 + 2 * BUMP_) * rnd(rs));
        else wb_set_pose(w->ui, 0, 0, 0, 0);
        len = 1 + (int)random_upto(rs, 3);
        if (mode <= 1) for (k = 0; k < len; k++) mv[k] = turns[random_upto(rs, 7)];
        else if (mode <= 3) { char c = random_upto(rs, 2) ? L_FWD : L_BACK; for (k = 0; k < len; k++) mv[k] = c; }
        else if (mode == 4) { mv[0] = turns[random_upto(rs, 7)]; mv[1] = random_upto(rs, 2) ? L_FWD : L_BACK; len = 2; if (random_upto(rs, 2)) { char c = mv[0]; mv[0] = mv[1]; mv[1] = c; } }
        else { mv[0] = L_MARK; len = 1; }
        mv[len] = 0;
        for (k = 0; k < len; k++) { nturn += is_turn(mv[k]); nstep += is_step(mv[k]); mark += mv[k] == L_MARK; }
        for (k = 0; k < 4; k++) before[k] = wb_pose(w->ui, k);
        wb_camera(w->s, w->ui, e1, a1);		/* before: the old state, the pose */
        wb_camera(w->s, ui0, e0, a0);		/* the old state, no pose */
        wb_pos(w->s, &x0, &y0, &z0, &d0);
        ns = GAMESYM.execute_move(w->s, mv);
        if (!ns) { wb_sync(w->s); continue; }		/* (a step into a wall) */
        wb_pos(ns, &x1, &y1, &z1, &d1);
        same_facing = d0 == d1;
        wb_set_commit(w->ui, 1);
        GAMESYM.changed_state(w->ui, w->s, ns);
        wb_camera(ns, w->ui, e2, a2);		/* after: the new state, the pose that was made */
        wb_camera(ns, ui0, e3, a3);		/* the new state, no pose */
        CHECK(!(wb_pose(w->ui, 3) != 0 && (wb_pose(w->ui, 0) != 0 || wb_pose(w->ui, 1) != 0 || wb_pose(w->ui, 2) != 0)),
              "a pose of both kinds: yaw %.3f pitch %.3f roll %.3f walk %.3f", wb_pose(w->ui, 0), wb_pose(w->ui, 1), wb_pose(w->ui, 2), wb_pose(w->ui, 3));
        CHECK(wb_settling(w->ui) == !pose_is_zero(w->ui), "the pose after \"%s\": settling %d, zero %d", mv, wb_settling(w->ui), pose_is_zero(w->ui));
        CHECK(!wb_ui_commit(w->ui) && !wb_ui_down(w->ui), "commit or finger left after the move");
        if (mark) {
            /* (a mark leaves the pose as it was, and the picture with it) */
            nmarks++;
            for (k = 0; k < 4; k++) CHECK(wb_pose(w->ui, k) == before[k], "a mark changed the pose [%d]: %.6f to %.6f", k, before[k], wb_pose(w->ui, k));
            CHECK(cam_diff(e1, a1, e2, a2) < 1e-12, "a mark: the picture jumped");
        } else if (nturn && nstep) {
            nmixed++;
            CHECK(pose_is_zero(w->ui), "a turn and a step: the pose was not cleared (\"%s\")", mv);
            CHECK(cam_diff(e3, a3, e2, a2) < 1e-12, "a turn and a step: the picture is not the one of the state");
        } else if (same_facing && x0 == x1 && y0 == y1 && z0 == z1) {
            /* (turns that make none, or no move at all: nothing is let go) */
            CHECK(cam_diff(e1, a1, e2, a2) < 1e-9, "the move \"%s\" is none and the picture jumped by %g", mv, cam_diff(e1, a1, e2, a2));
            nnone++;
        } else if (nturn) {
            nturns++;
            if (kind == 1 && wb_pose(w->ui, 3) == 0 && !pose_is_zero(w->ui)) {
                /* (a walk is let go in a turn: the picture goes on from the one of the old state) */
                double dj = cam_diff(e0, a0, e2, a2);
                CHECK(dj < 1e-9, "\"%s\" after a walk: the picture is not the one of the old state (%g)", mv, dj);
                nother++;
            } else if (kind == 1) {
                CHECK(cam_diff(e0, a0, e2, a2) < 1e-9 || pose_is_zero(w->ui), "\"%s\" after a walk: the picture jumped", mv);
                nother++;
            } else {
                double dj = cam_diff(e1, a1, e2, a2);
                if (dj > worst) worst = dj;
                CHECK(dj < 1e-9, "\"%s\" with a pose of kind %d: the picture jumped by %g", mv, kind, dj);
                nfollow++;
            }
        } else {
            nsteps++;
            if (kind == 0) {
                /* (a look is let go in a step: the picture goes on from the one of the old state) */
                double dj = cam_diff(e0, a0, e2, a2);
                CHECK(dj < 1e-9, "\"%s\" after a look: the picture is not the one of the old state (%g)", mv, dj);
                nother++;
            } else {
                double dj = cam_diff(e1, a1, e2, a2);
                if (dj > worst) worst = dj;
                CHECK(dj < 1e-9, "\"%s\" with a pose of kind %d: the picture jumped by %g", mv, kind, dj);
                nfollow++;
            }
        }
        GAMESYM.free_game(ns);
        wb_sync(w->s);
    }
    printf("compose: %ld moves with a pose (%ld turns, %ld steps): %ld followed (worst jump %.2e), %ld of the other kind, %ld turn and step, %ld none, %ld marks\n",
           t, nturns, nsteps, nfollow, worst, nother, nmixed, nnone, nmarks);
    GAMESYM.free_ui(ui0);
    free_world(w);
    random_free(rs);
    printf("compose: %d checks, %d failures\n", checks, failures);
}

/* the picture settles: a quarter of the way in a quarter of the time, ending exactly at the state */
static void test_settle(void)
{
    static const double poses[][4] = { { 0.3, 0, 0, 0 }, { 0, -0.45, 0, 0 }, { 0, 0, 0.2, 0 }, { 0.2, 0.2, 0.2, 0 }, { 1.7, -1.1, 0.4, 0 },
                                       { 0, 0, 0, 0.35 }, { 0, 0, 0, -2.2 }, { 0, 0, 0, 8.0 }, { 5.0, 3.0, -4.0, 0 } };
    struct world *w = new_world("5x5x5cws", "settle", 1, D_WALK, DIR_FINGER, A_ALL, 1);
    game_ui *ui = w->ui;
    int i, k;
    for (i = 0; i < (int)(sizeof poses / sizeof *poses); i++) {
        double mag = 0, dur, t = 0, from[4];
        int ticks = 0;
        wb_set_pose(ui, poses[i][0], poses[i][1], poses[i][2], poses[i][3]);
        CHECK(!wb_settling(ui) && !GAMESYM.ui_timer(ui, 0), "a pose that is set is already settling");
        wb_settle_start(ui);
        for (k = 0; k < 4; k++) { from[k] = poses[i][k]; mag += fabs(from[k]); }
        dur = S_MIN + S_PER * mag;
        if (dur > S_MAX) dur = S_MAX;
        CHECK(fabs(wb_settle_duration(ui) - dur) < 1e-12, "pose %d: the settling takes %.6f, wanted %.6f", i, wb_settle_duration(ui), dur);
        CHECK(wb_settling(ui) && GAMESYM.ui_timer(ui, 0), "pose %d: not settling", i);
        for (;;) {
            double f;
            int more = GAMESYM.ui_timer(ui, 1.0f / 60);
            CHECK(more, "the timer did not say to redraw while the picture settles");
            ticks++;
            t += 1.0f / 60;
            if (!wb_settling(ui)) break;
            f = 1 - t / dur; f *= f;
            for (k = 0; k < 4; k++)
                CHECK(fabs(wb_pose(ui, k) - from[k] * f) < 1e-5 * (1 + fabs(from[k])), "pose %d at %.4f s: [%d] = %.6f, wanted %.6f", i, t, k, wb_pose(ui, k), from[k] * f);
            if (ticks > 200) break;
        }
        CHECK(pose_is_zero(ui) && !wb_settling(ui) && !GAMESYM.ui_timer(ui, 0), "pose %d: the settling did not end in none", i);
        CHECK(ticks == (int)ceil(dur * 60 - 1e-6) || ticks == (int)ceil(dur * 60 - 1e-6) + 1 || ticks == (int)ceil(dur * 60 - 1e-6) - 1, "pose %d: %d ticks for %.4f s", i, ticks, dur);
        CHECK(!GAMESYM.ui_timer(ui, 0.016f), "the timer says to redraw with nothing settling");
    }
    /* nothing to settle; a pose that is zero stays; a large step of time ends it at once */
    wb_set_pose(ui, 0, 0, 0, 0);
    wb_settle_start(ui);
    CHECK(!wb_settling(ui), "settling with no pose");
    wb_set_pose(ui, 0.4, 0, 0, 0);
    wb_settle_start(ui);
    CHECK(GAMESYM.ui_timer(ui, 5.0f) && pose_is_zero(ui) && !wb_settling(ui), "a long step of time does not end the settling");
    free_world(w);
    printf("settle: %d checks, %d failures\n", checks, failures);
}

/* ------------------------------------------------------------------------------------------------ */

/* a drag that goes by (dx, dy) after it was decided (look: a first event 30 units to the right; walk: 30 units up), lifted after a rest */
static struct result drag_by(struct world *w, int walk, int dx, int dy, double t0)
{
    struct result r;
    int fx = walk ? 225 : 255, fy = walk ? 195 : 225;
    r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, t0); drop(&r);
    r = send(w->s, w->ui, w->ds, fx, fy, LEFT_DRAG, t0 + 0.02); drop(&r);
    r = send(w->s, w->ui, w->ds, fx + dx, fy + dy, LEFT_DRAG, t0 + 0.04); drop(&r);
    return send(w->s, w->ui, w->ds, fx + dx, fy + dy, LEFT_RELEASE, t0 + 0.5);
}

/* the settings of Animation: what is kept of the pose when the state changes, and when it is let go */
static void test_anim(void)
{
    int anim, view3d, n = 0;
    for (view3d = 0; view3d < 2; view3d++) for (anim = 0; anim < 3; anim++) {
        int kept_by_key = view3d && anim == A_ALL, kept_by_drag = view3d && anim != A_OFF;
        struct world *w;
        struct result r;
        game_state *s1;
        w = new_world("7x7x7cws", "anim", view3d, D_WALK, DIR_FINGER, anim, 3);
        /* a step by a key */
        r = send(w->s, w->ui, w->ds, 0, 0, CURSOR_SELECT, 1.0);
        CHECK(r.kind == '!' && r.move && strcmp(r.move, "A") == 0, "the key Select gave '%c'", r.kind);
        s1 = make(w->s, w->ui, r.move); drop(&r);
        w->s = s1;
        if (kept_by_key) {
            CHECK(fabs(wb_pose(w->ui, 3) + 1) < 1e-12 && wb_pose(w->ui, 0) == 0 && wb_settling(w->ui), "view %d anim %d: after a step by a key the pose is walk %.4f (settling %d)", view3d, anim, wb_pose(w->ui, 3), wb_settling(w->ui));
        } else
            CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "view %d anim %d: a step by a key left a pose %.3f", view3d, anim, wb_pose(w->ui, 3));
        wb_set_pose(w->ui, 0, 0, 0, 0);
        /* a turn by a key */
        r = send(w->s, w->ui, w->ds, 0, 0, CURSOR_RIGHT, 2.0);
        CHECK(r.kind == '!' && r.move && r.move[0] == L_RIGHT, "the key Right gave '%c'", r.kind);
        s1 = make(w->s, w->ui, r.move); drop(&r);
        w->s = s1;
        if (kept_by_key)
            CHECK(fabs(wb_pose(w->ui, 0) + 1) < 1e-9 && fabs(wb_pose(w->ui, 1)) < 1e-9 && fabs(wb_pose(w->ui, 2)) < 1e-9 && wb_settling(w->ui),
                  "view %d anim %d: after a turn by a key the pose is %.4f %.4f %.4f", view3d, anim, wb_pose(w->ui, 0), wb_pose(w->ui, 1), wb_pose(w->ui, 2));
        else
            CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "view %d anim %d: a turn by a key left a pose", view3d, anim);
        wb_set_pose(w->ui, 0, 0, 0, 0);
        stand_in_passage(w->s, w->xx, w->yy, w->zz, 3);

        if (view3d) {
            /* the end of a drag that looks (1.3 quarters of a turn: a turn, and what is left of it) */
            r = drag_by(w, 0, 208, 0, 3.0);
            CHECK(r.kind == '!' && r.move && strcmp(r.move, "D") == 0, "a drag of 1.3 quarters gave '%c' \"%s\"", r.kind, r.move ? r.move : "");
            if (r.kind == '!') {
                s1 = make(w->s, w->ui, r.move); w->s = s1;
                if (kept_by_drag)
                    CHECK(fabs(wb_pose(w->ui, 0) - 0.3) < 1e-9 && wb_settling(w->ui), "view %d anim %d: after the end of a look the pose is yaw %.4f (settling %d), not 0.3", view3d, anim, wb_pose(w->ui, 0), wb_settling(w->ui));
                else
                    CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "view %d anim %d: the end of a look left a pose", view3d, anim);
            }
            drop(&r);
            wb_set_pose(w->ui, 0, 0, 0, 0);
            stand_in_passage(w->s, w->xx, w->yy, w->zz, 3);
            /* the end of a walk of 1.3 rooms */
            r = drag_by(w, 1, 0, -143, 4.0);
            CHECK(r.kind == '!' && r.move && strcmp(r.move, "A") == 0, "a drag of 1.3 rooms gave '%c' \"%s\"", r.kind, r.move ? r.move : "");
            if (r.kind == '!') {
                s1 = make(w->s, w->ui, r.move); w->s = s1;
                if (kept_by_drag)
                    CHECK(fabs(wb_pose(w->ui, 3) - 0.3) < 1e-9 && wb_settling(w->ui), "view %d anim %d: after the end of a walk the pose is %.4f (settling %d), not 0.3", view3d, anim, wb_pose(w->ui, 3), wb_settling(w->ui));
                else
                    CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "view %d anim %d: the end of a walk left a pose", view3d, anim);
            }
            drop(&r);
            wb_set_pose(w->ui, 0, 0, 0, 0);
            stand_in_passage(w->s, w->xx, w->yy, w->zz, 3);
            /* a drag that makes no move (0.3 of a turn) goes back: at once with Animation off */
            r = drag_by(w, 0, 48, 0, 5.0);
            CHECK(r.kind == '~', "a drag of 0.3 quarters gave '%c'", r.kind);
            if (anim == A_OFF) CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "anim off: the picture did not go back at once");
            else CHECK(!pose_is_zero(w->ui) && wb_settling(w->ui) && fabs(wb_pose(w->ui, 0) - 0.3) < 1e-9, "anim %d: the picture does not settle (yaw %.4f, settling %d)", anim, wb_pose(w->ui, 0), wb_settling(w->ui));
            drop(&r);
            wb_set_pose(w->ui, 0, 0, 0, 0);
        }

        /* undo: the state before the one that is shown, with no finger: kept with All moves only (and the other way round for a step) */
        {
            game_state *s0 = GAMESYM.dup_game(w->s), *sf;
            stand_in_passage(s0, w->xx, w->yy, w->zz, 3);
            sf = GAMESYM.execute_move(s0, "A");
            CHECK(sf != NULL, "no step");
            if (sf) {
                wb_set_pose(w->ui, 0, 0, 0, 0);
                wb_set_commit(w->ui, 0);
                GAMESYM.changed_state(w->ui, sf, s0);
                if (kept_by_key) CHECK(fabs(wb_pose(w->ui, 3) - 1) < 1e-12 && wb_settling(w->ui), "view %d anim %d: after the undo of a step the pose is %.4f", view3d, anim, wb_pose(w->ui, 3));
                else CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "view %d anim %d: undo left a pose", view3d, anim);
                GAMESYM.free_game(sf);
            }
            GAMESYM.free_game(s0);
        }
        /* a new game, a restart: no old state, or one that is not a move from the new one */
        wb_set_pose(w->ui, 0.3, 0, 0, 0);
        GAMESYM.changed_state(w->ui, NULL, w->s);
        CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "a new game left a pose");
        GAMESYM.changed_state(NULL, NULL, w->s);		/* (no ui at all) */
        GAMESYM.changed_state(NULL, w->s, w->s);
        free_world(w);
        n++;
    }
    printf("animation: %d settings: %d checks, %d failures\n", n, checks, failures);
}

/* a key (a move that is made, or one that is not) while a finger is on the picture; a touch that comes while another goes on */
static void test_key_in_drag(void)
{
    int anim;
    for (anim = 0; anim < 3; anim++) {
        struct world *w = new_world("9x9x9cws", "keydrag", 1, D_LOOK, DIR_FINGER, anim, 3);
        struct result r;
        game_state *s1;
        /* a key that is not a move of the game: the drag goes on */
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 1.0); drop(&r);
        r = send(w->s, w->ui, w->ds, 255, 225, LEFT_DRAG, 1.02); drop(&r);
        r = send(w->s, w->ui, w->ds, 300, 225, LEFT_DRAG, 1.04); drop(&r);
        r = send(w->s, w->ui, w->ds, 0, 0, 'z', 1.05);
        CHECK(r.kind == '-', "an unused key gave '%c'", r.kind);
        drop(&r);
        CHECK(wb_ui_down(w->ui) && wb_ui_dmode(w->ui) == M_LOOK, "an unused key ended the drag");
        r = send(w->s, w->ui, w->ds, 330, 225, LEFT_DRAG, 1.06);
        CHECK(r.kind == '~', "the drag after an unused key gave '%c'", r.kind);
        drop(&r);
        /* a key that makes a move: the drag is over, and the rest of the touch is nothing */
        r = send(w->s, w->ui, w->ds, 0, 0, CURSOR_SELECT, 1.07);
        CHECK(r.kind == '!', "the key Select gave '%c'", r.kind);
        if (r.kind == '!') s1 = make(w->s, w->ui, r.move), w->s = s1;
        drop(&r);
        CHECK(!wb_ui_down(w->ui) && wb_ui_dmode(w->ui) == M_NONE, "a move by a key did not end the drag");
        CHECK(wb_settling(w->ui) == !pose_is_zero(w->ui), "after a move by a key: settling %d, pose zero %d", wb_settling(w->ui), pose_is_zero(w->ui));
        r = send(w->s, w->ui, w->ds, 340, 225, LEFT_DRAG, 1.08);
        CHECK(r.kind == '-', "a drag after the end of the drag by a key gave '%c'", r.kind);
        drop(&r);
        r = send(w->s, w->ui, w->ds, 340, 225, LEFT_RELEASE, 1.09);
        CHECK(r.kind == '-', "the release after the end of the drag by a key gave '%c'", r.kind);
        drop(&r);
        /* a touch that comes down while a drag that was never ended is going on: that drag ends where it is, with no move */
        wb_set_pose(w->ui, 0, 0, 0, 0);
        stand_in_passage(w->s, w->xx, w->yy, w->zz, 3);
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 2.0); drop(&r);
        r = send(w->s, w->ui, w->ds, 255, 225, LEFT_DRAG, 2.02); drop(&r);
        r = send(w->s, w->ui, w->ds, 345, 225, LEFT_DRAG, 2.04); drop(&r);
        CHECK(!pose_is_zero(w->ui), "no pose");
        r = send(w->s, w->ui, w->ds, 50, 225, LEFT_BUTTON, 2.5);
        CHECK(r.kind == '~', "a press in the middle of a drag gave '%c'", r.kind);
        drop(&r);
        CHECK(wb_ui_down(w->ui) && wb_ui_dmode(w->ui) == M_NONE, "the new touch is not down and undecided");
        if (anim == A_OFF) CHECK(pose_is_zero(w->ui) && !wb_settling(w->ui), "anim off: the old drag did not end at once");
        else CHECK(wb_settling(w->ui) && !pose_is_zero(w->ui), "the old drag does not settle");
        r = send(w->s, w->ui, w->ds, 50, 225, LEFT_RELEASE, 2.52);		/* (the new touch is a tap) */
        CHECK(r.kind == '!' && r.move && r.move[0] == L_LEFT, "the tap after the drag that was never ended gave '%c' \"%s\"", r.kind, r.move ? r.move : "");
        drop(&r);
        free_world(w);
    }
    printf("keys in a drag: %d checks, %d failures\n", checks, failures);
}

/*
 * What the game starts with (new_ui, no saved preferences): the Real 3D view, and a finger that only looks around - a
 * drag that goes up and down tilts the view as a sideways one turns it, whatever the way it goes and wherever it comes
 * down, and never walks; the way forward is the tap on the middle (the button Fwd, Back).
 */
static void test_defaults(void)
{
    struct world *w = new_world("7x7x7cws", "defaults", 1, D_WALK, DIR_FINGER, A_ALL, 3);
    config_item *cfg;
    int dirn, start, e, i, v;
    static const int dx[8] = { 1, 0, -1, 0, 1, 1, -1, -1 }, dy[8] = { 0, 1, 0, -1, 1, -1, 1, -1 };
    static const int ys[4] = { 20, 225, 330, 430 };

    GAMESYM.free_ui(w->ui);
    w->ui = GAMESYM.new_ui(w->s);
    cfg = GAMESYM.get_prefs(w->ui);
    CHECK(cfg[0].u.choices.selected == 1, "the view that the game starts with is %d, not Real 3D", cfg[0].u.choices.selected);
    CHECK(cfg[1].u.choices.selected == 0, "the walls that the game starts with are %d, not the colours of the directions", cfg[1].u.choices.selected);
    CHECK(cfg[2].u.choices.selected == 0, "the information that the game starts with is %d, not Automatic", cfg[2].u.choices.selected);
    CHECK(cfg[3].u.choices.selected == D_LOOK, "the drag that the game starts with is %d, not Look", cfg[3].u.choices.selected);
    CHECK(cfg[4].u.choices.selected == DIR_PICTURE && cfg[5].u.choices.selected == A_ALL,
          "the drag direction that the game starts with is %d, not the picture that follows the finger (animation %d)", cfg[4].u.choices.selected, cfg[5].u.choices.selected);
    free_cfg(cfg);

    /*
     * straight up and straight down, from the middle: one quarter turn up or down, no step.  The picture goes with the finger
     * (as in a panorama): a drag down moves the picture down, and the view looks up; a drag up looks down
     */
    for (v = 0; v < 2; v++) {
        struct touch t;
        struct result r;
        char want[8];
        t.x0 = 225; t.y0 = v ? 120 : 330; t.ex = 0; t.ey = v ? 10 : -10; t.n = 20; t.dt = 0.016; t.t0 = 1.0; t.rest = 1.0;
        r = play(w, &t, NULL);
        expect_string(0, v ? 1 : -1, 0, want);
        CHECK(r.kind == '!' && r.move && strcmp(r.move, want) == 0, "a drag %s from the middle made '%c' \"%s\", wanted \"%s\"", v ? "down" : "up", r.kind, r.move ? r.move : "", want);
        drop(&r);
        CHECK(!wb_ui_down(w->ui), "the finger is down");
        wb_set_pose(w->ui, 0, 0, 0, 0);
    }
    /* straight right and straight left: the picture moves with the finger, so a drag to the right turns the view to the left, and a drag to the left to the right */
    for (v = 0; v < 2; v++) {
        struct touch t;
        struct result r;
        char want[8];
        t.x0 = v ? 330 : 120; t.y0 = 225; t.ex = v ? -10 : 10; t.ey = 0; t.n = 20; t.dt = 0.016; t.t0 = 1.0; t.rest = 1.0;
        r = play(w, &t, NULL);
        expect_string(v ? 1 : -1, 0, 0, want);
        CHECK(r.kind == '!' && r.move && strcmp(r.move, want) == 0, "a drag to the %s from the middle made '%c' \"%s\", wanted \"%s\"", v ? "left" : "right", r.kind, r.move ? r.move : "", want);
        drop(&r);
        CHECK(!wb_ui_down(w->ui), "the finger is down");
        wb_set_pose(w->ui, 0, 0, 0, 0);
    }

    /* every way, from the middle and from the edges: the drag looks, it never walks, and what comes of it has no step in it */
    for (dirn = 0; dirn < 8; dirn++) for (start = 0; start < 4; start++) for (e = 1; e <= 40; e += (e < 10 ? 3 : 15)) {
        int x0 = 225, y0 = ys[start], locked_at = -1, k;
        double now = 1.0;
        struct result r;
        char want[8];
        int x = x0, y = y0;
        r = send(w->s, w->ui, w->ds, x0, y0, LEFT_BUTTON, now);
        drop(&r);
        for (i = 1; i <= 120; i++) {
            x = x0 + i * e * dx[dirn]; y = y0 + i * e * dy[dirn];
            now += 0.016;
            r = send(w->s, w->ui, w->ds, x, y, LEFT_DRAG, now);
            drop(&r);
            if (locked_at < 0 && (abs(x - x0) >= SLOP || abs(y - y0) >= SLOP)) locked_at = i;
            if (locked_at >= 0) CHECK(wb_ui_dmode(w->ui) == M_LOOK, "dir %d from y %d e %d: the drag walks (mode %d)", dirn, y0, e, wb_ui_dmode(w->ui));
            CHECK(wb_pose(w->ui, 3) == 0, "dir %d from y %d e %d: a walk of %.4f in the pose", dirn, y0, e, wb_pose(w->ui, 3));
            if (y < -3000 || y > 3000 || x < -3000 || x > 3000) break;
        }
        for (k = 0; k < 3; k++) CHECK(fabs(wb_pose(w->ui, k)) < 1e6, "pose %d is %g", k, wb_pose(w->ui, k));
        /* lifted a long time after the last event: no flick - the nearest whole quarters, turns and tilts only */
        expect_string((int)nearest(wb_pose(w->ui, 0)), (int)nearest(wb_pose(w->ui, 1)), 0, want);
        r = send(w->s, w->ui, w->ds, x, y, LEFT_RELEASE, now + 5.0);
        if (want[0]) CHECK(r.kind == '!' && r.move && strcmp(r.move, want) == 0, "dir %d from y %d e %d: the release made '%c' \"%s\", wanted \"%s\"", dirn, y0, e, r.kind, r.move ? r.move : "", want);
        else CHECK(r.kind == '~', "dir %d from y %d e %d: no move, and the release gave '%c'", dirn, y0, e, r.kind);
        if (r.move) CHECK(strchr(r.move, L_FWD) == NULL && strchr(r.move, L_BACK) == NULL, "a step in the move of a drag that only looks: \"%s\"", r.move);
        drop(&r);
        wb_set_pose(w->ui, 0, 0, 0, 0);
    }

    /* the way forward is the tap on the middle (and the way back the button: Back is a key of its own) */
    {
        struct result a = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 50.0), b = send(w->s, w->ui, w->ds, 225, 225, LEFT_RELEASE, 50.05);
        CHECK(a.kind == '.' && b.kind == '!' && b.move && b.move[0] == L_FWD && b.move[1] == 0, "a tap on the middle gave '%c' '%c' \"%s\"", a.kind, b.kind, b.move ? b.move : "");
        drop(&a); drop(&b);
        {
            struct result k = send(w->s, w->ui, w->ds, 0, 0, 'b', 51.0);
            CHECK(k.kind == '!' && k.move && k.move[0] == L_BACK && k.move[1] == 0, "the key b gave '%c' \"%s\"", k.kind, k.move ? k.move : "");
            drop(&k);
        }
    }
    free_world(w);
    printf("defaults: %d checks, %d failures\n", checks, failures);
}

static void test_prefs(void)
{
    static const char *const names[] = { "View", "Walls (Real 3D)", "Information", "Drag (Real 3D)", "Drag direction", "Animation (Real 3D)" };
    static const char *const kws[] = { "view", "walls", "panel", "dragmode", "dragfollow", "anim" };
    static const int nchoice[] = { 2, 5, 3, 3, 2, 3 };
    enum { C_VIEW, C_WALLS, C_PANEL, C_DRAG, C_DRAGDIR, C_ANIM, NCFG };
    struct world *w = new_world("5x5x5cws", "prefs", 1, D_WALK, DIR_FINGER, A_ALL, 1);
    config_item *cfg = GAMESYM.get_prefs(w->ui);
    int i, v;
    for (i = 0; cfg[i].type != C_END; i++) {
        CHECK(i < NCFG && strcmp(cfg[i].name, names[i]) == 0 && strcmp(cfg[i].kw, kws[i]) == 0, "preference %d is \"%s\" (%s)", i, cfg[i].name, cfg[i].kw);
        CHECK(cfg[i].type == C_CHOICES, "preference %d is not a choice", i);
        {
            /* the names and the keywords are lists (the first character of each is the separator) with as many items as there are choices */
            const char *a = cfg[i].u.choices.choicenames, *b = cfg[i].u.choices.choicekws;
            int na = 0, nb = 0;
            for (; *a; a++) na += *a == ':';
            for (; *b; b++) nb += *b == ':';
            CHECK(na == nchoice[i] && nb == nchoice[i], "preference %s: %d names, %d keywords, wanted %d", names[i], na, nb, nchoice[i]);
        }
    }
    CHECK(i == NCFG, "%d preferences", i);
    /* every value of every preference goes in and comes out; a touch that was going on, and a pose, are over */
    for (i = 0; i < NCFG; i++) for (v = 0; v < nchoice[i]; v++) {
        config_item *c2;
        struct result r;
        wb_ui(w->ui, 1, D_WALK, DIR_FINGER, A_ALL);
        r = send(w->s, w->ui, w->ds, 225, 225, LEFT_BUTTON, 1.0); drop(&r);
        r = send(w->s, w->ui, w->ds, 225, 195, LEFT_DRAG, 1.02); drop(&r);
        r = send(w->s, w->ui, w->ds, 225, 150, LEFT_DRAG, 1.04); drop(&r);
        CHECK(!pose_is_zero(w->ui) && wb_ui_down(w->ui), "no drag");
        free_cfg(cfg);
        cfg = GAMESYM.get_prefs(w->ui);
        cfg[i].u.choices.selected = v;
        GAMESYM.set_prefs(w->ui, cfg);
        CHECK(!wb_ui_down(w->ui) && wb_ui_dmode(w->ui) == M_NONE && pose_is_zero(w->ui) && !wb_settling(w->ui), "setting a preference left a touch or a pose");
        c2 = GAMESYM.get_prefs(w->ui);
        CHECK(c2[i].u.choices.selected == v, "preference %s: set %d, got %d", names[i], v, c2[i].u.choices.selected);
        free_cfg(c2);
    }
    /* a value that is not one of the choices is taken as the default (the finger looks and the picture goes with it, the walls have the colours of their directions) */
    cfg[C_ANIM].u.choices.selected = 9;
    cfg[C_DRAGDIR].u.choices.selected = 9;
    cfg[C_DRAG].u.choices.selected = 9;
    cfg[C_WALLS].u.choices.selected = 9;
    cfg[C_PANEL].u.choices.selected = -3;
    GAMESYM.set_prefs(w->ui, cfg);
    free_cfg(cfg);
    cfg = GAMESYM.get_prefs(w->ui);
    CHECK(cfg[C_ANIM].u.choices.selected == A_ALL && cfg[C_DRAG].u.choices.selected == D_LOOK && cfg[C_WALLS].u.choices.selected == 0 && cfg[C_PANEL].u.choices.selected == 0 &&
          cfg[C_DRAGDIR].u.choices.selected == DIR_PICTURE,
          "garbage in the preferences: %d %d %d %d %d", cfg[C_ANIM].u.choices.selected, cfg[C_DRAG].u.choices.selected, cfg[C_WALLS].u.choices.selected, cfg[C_PANEL].u.choices.selected, cfg[C_DRAGDIR].u.choices.selected);
    free_cfg(cfg);
    free_world(w);
    printf("preferences: %d checks, %d failures\n", checks, failures);
}

/*
 * Random touches, keys and ticks of the timer, with random preferences, in the order that the midend has them: what has
 * to be true all the time is checked after every event (the pose is of one kind and not past the walls, the timer wants
 * to go on exactly when the picture settles, a finger that is up leaves a pose that settles, the maze is where the state is).
 */
static void test_random(long ntouch)
{
    random_state *rs = random_new("random touches", 14);
    long t, nmoves = 0, nturn = 0, nstep = 0, nmulti = 0, nticks = 0, nkeys = 0, ntap = 0, ncommit = 0, nrevert = 0;
    game_state *s;
    game_ui *ui;
    game_drawstate *ds;
    char *aux = NULL, *desc;
    game_params *gp = GAMESYM.default_params();
    double now = 1.0;
    int view3d = 1, drag = 2, dd = 0, anim = 2;
    static const int keys[] = { '5', '-', 't', 'c', 'a', 'm', 'h', CURSOR_UP, CURSOR_DOWN, CURSOR_LEFT, CURSOR_RIGHT, CURSOR_SELECT, CURSOR_SELECT2 };

    GAMESYM.decode_params(gp, "5x5x5cws");
    desc = GAMESYM.new_desc(gp, rs, &aux, false);
    s = GAMESYM.new_game(NULL, gp, desc);
    ui = GAMESYM.new_ui(s);
    ds = wb_ds();
    wb_ui(ui, view3d, drag, dd, anim);

#define INVARIANTS(where) do { \
        double yw = wb_pose(ui, 0), pt = wb_pose(ui, 1), rl = wb_pose(ui, 2), wk = wb_pose(ui, 3); \
        int nf0, nb0, px, py, pz, pd, mx, my, mz, md, mm, mt; long mmv, mrt; \
        CHECK(!(wk != 0 && (yw != 0 || pt != 0 || rl != 0)), "%s: a pose of both kinds: yaw %.3f pitch %.3f roll %.3f walk %.3f", where, yw, pt, rl, wk); \
        wb_limits(s, 0, &nf0, &nb0); \
        CHECK(wk <= nf0 + BUMP_ + 1e-9 && wk >= -nb0 - BUMP_ - 1e-9, "%s: walk %.4f where one can go %d forward, %d back", where, wk, nf0, nb0); \
        CHECK(wb_settling(ui) == (GAMESYM.ui_timer(ui, 0) ? 1 : 0), "%s: the timer and the settling disagree", where); \
        CHECK(wb_ui_down(ui) || wb_settling(ui) || pose_is_zero(ui), "%s: the finger is up, the pose is not zero, and it does not settle", where); \
        CHECK(!wb_settling(ui) || !pose_is_zero(ui), "%s: it settles and there is no pose", where); \
        wb_pos(s, &px, &py, &pz, &pd); \
        m3d_getpos(wb_maze(s), &mx, &my, &mz, &md, &mm, &mt, &mmv, &mrt); \
        CHECK(mx == px && my == py && mz == pz && md == pd, "%s: the maze is at (%d,%d,%d) %02x, the state at (%d,%d,%d) %02x", where, mx, my, mz, md, px, py, pz, pd); \
    } while (0)

    for (t = 0; t < ntouch; t++) {
        int len, k, tile, x0, y0, shape, vx, vy, cx, cy, press_inside = 0, down_expected = 0, revert, keymid, keyat, cancelled = 0;
        if (t % 40 == 0) {
            view3d = (int)random_upto(rs, 5) != 0; drag = (int)random_upto(rs, 3); dd = (int)random_upto(rs, 2); anim = (int)random_upto(rs, 3);
            wb_ui(ui, view3d, drag, dd, anim);
        }
        len = 2 + (int)random_upto(rs, 40);
        tile = 200 + (int)random_upto(rs, 700);
        x0 = (int)random_upto(rs, 560) - 55; y0 = (int)random_upto(rs, 560) - 55;
        shape = (int)random_upto(rs, 4);	/* a line, a curve, a zigzag, jumps */
        vx = (int)random_upto(rs, 41) - 20; vy = (int)random_upto(rs, 41) - 20;
        cx = x0; cy = y0;
        revert = random_upto(rs, 12) == 0;
        keymid = random_upto(rs, 15) == 0;
        keyat = 1 + (int)random_upto(rs, len > 2 ? len - 2 : 1);
        wb_ds_size(ds, tile);

        /* a key now and then, before a touch (a move of the keyboard, with a pose that may be settling) */
        if (random_upto(rs, 8) == 0) {
            int key = keys[random_upto(rs, sizeof keys / sizeof *keys)];
            struct result r = send(s, ui, ds, 0, 0, key, now);
            nkeys++;
            if (r.kind == '!') { s = make(s, ui, r.move); nmoves++; }
            drop(&r);
            INVARIANTS("key");
        }

        for (k = 0; k < len; k++) {
            int button = k == 0 ? LEFT_BUTTON : k == len - 1 ? LEFT_RELEASE : LEFT_DRAG;
            int px, py;
            double dt = random_upto(rs, 10) == 0 ? 0.1 + 0.4 * rnd(rs) : 0.004 + 0.036 * rnd(rs);
            struct result r;
            /* the time goes by, with the timer of the midend while it is wanted */
            now += dt;
            while (dt > 0 && GAMESYM.ui_timer(ui, 0)) {
                double tick = dt > 0.017 ? 0.017 : dt;
                GAMESYM.ui_timer(ui, (float)tick);
                nticks++;
                dt -= tick;
                INVARIANTS("tick");
            }
            if (revert && k == len - 1) {
                /* the front end takes the touch back to where it came down (a pinch), and lets go */
                cx = x0; cy = y0;
                px = (int)((long)cx * tile / 450); py = (int)((long)cy * tile / 450);
                r = send(s, ui, ds, px, py, LEFT_DRAG, now);
                CHECK(r.kind != '!', "the drag back to the start made a move");
                drop(&r);
                nrevert++;
            } else {
                switch (shape) {
                case 0: break;
                case 1: vx += (int)random_upto(rs, 7) - 3; vy += (int)random_upto(rs, 7) - 3; break;
                case 2: vx = -vx; vy += (int)random_upto(rs, 5) - 2; break;
                case 3: vx = (int)random_upto(rs, 201) - 100; vy = (int)random_upto(rs, 201) - 100; break;
                }
                if (k > 0) { cx += vx; cy += vy; }
                px = (int)((long)cx * tile / 450); py = (int)((long)cy * tile / 450);
            }
            if (k == 0) {
                /* (the game scales the pixels back to units the way it does) */
                int ux = (int)((long)px * 450 / tile), uy = (int)((long)py * 450 / tile);
                press_inside = (ux >= 0 && ux < 450 && uy >= 0 && uy < 450);
                down_expected = view3d && drag != 0 && press_inside;
                cancelled = 0;
            }
            r = send(s, ui, ds, px, py, button, now);
            if (button == LEFT_BUTTON && down_expected)
                CHECK(r.kind == '.', "the press with a drag on gave '%c'", r.kind);
            if (button == LEFT_DRAG) {
                if (down_expected && !cancelled) CHECK(r.kind == '.' || r.kind == '~', "a drag event gave '%c'", r.kind);
                else CHECK(r.kind == '-', "a drag event with no finger down (Classic, Drag off, off the picture, after a key) gave '%c'", r.kind);
            }
            if (button == LEFT_RELEASE) {
                if (down_expected && !cancelled) CHECK(r.kind == '!' || r.kind == '~' || r.kind == '.', "the release gave '%c'", r.kind);
                else if (!view3d || drag == 0 || !press_inside || cancelled) CHECK(r.kind == '-', "a release with no finger down gave '%c'", r.kind);
                CHECK(!wb_ui_down(ui), "the finger is down after the release");
                if (revert && down_expected && !cancelled) CHECK(r.kind != '!', "a touch taken back to the start made the move \"%s\"", r.move ? r.move : "");
            }
            if (r.kind == '!') {
                const char *p;
                int turns = 0, steps = 0, len2 = (int)strlen(r.move);
                for (p = r.move; *p; p++) { turns += is_turn(*p); steps += is_step(*p); }
                CHECK(turns + steps + (strchr(r.move, L_MARK) != NULL) == len2, "a move with a letter that is not a move: \"%s\"", r.move);
                if (len2 > 1) {
                    int nf0, nb0;
                    CHECK(button == LEFT_RELEASE, "a move of %d letters that does not come at the release of a drag: \"%s\"", len2, r.move);
                    CHECK(!(turns && steps), "a drag made turns and steps: \"%s\"", r.move);
                    wb_limits(s, 1, &nf0, &nb0);
                    CHECK(steps <= (r.move[0] == L_FWD ? nf0 : nb0) && turns <= 3, "the drag made \"%s\" where one can walk %d forward, %d back", r.move, nf0, nb0);
                    nmulti++;
                }
                if (button == LEFT_RELEASE && wb_ui_commit(ui)) ncommit++;
                else if (button == LEFT_RELEASE) ntap++;
                nturn += turns; nstep += steps; nmoves++;
                s = make(s, ui, r.move);
            }
            drop(&r);
            INVARIANTS("event");
            /* a key in the middle of a touch: the move that it makes ends the drag */
            if (keymid && k == keyat && k < len - 1) {
                int key = keys[random_upto(rs, sizeof keys / sizeof *keys)];
                struct result kr = send(s, ui, ds, 0, 0, key, now);
                nkeys++;
                if (kr.kind == '!') { s = make(s, ui, kr.move); nmoves++; cancelled = 1; }
                drop(&kr);
                INVARIANTS("key in a touch");
                if (cancelled) CHECK(!wb_ui_down(ui), "the finger is down after a move of a key");
            }
        }
    }
    /* the timer runs the settling out */
    {
        int guard = 0;
        while (GAMESYM.ui_timer(ui, 0) && guard++ < 1000) GAMESYM.ui_timer(ui, 0.017f);
        CHECK(!GAMESYM.ui_timer(ui, 0) && pose_is_zero(ui), "the settling did not end");
    }
    printf("random touches: %ld, moves %ld (%ld letters of turns, %ld of steps, %ld of more than one letter, %ld taps, %ld drags that made a move), keys %ld, ticks %ld, touches taken back %ld\n",
           ntouch, nmoves, nturn, nstep, nmulti, ntap, ncommit, nkeys, nticks, nrevert);
    GAMESYM.free_game(s);
    GAMESYM.free_ui(ui);
    wb_free_ds(ds);
    sfree(desc);
    sfree(aux);
    GAMESYM.free_params(gp);
    random_free(rs);
}

int main(int argc, char **argv)
{
    long nrandom = argc > 1 ? atol(argv[1]) : 20000;

    TURN = wb_const(0); WALK = wb_const(1); SLOP = wb_const(2); EDGE = wb_const(3);
    D_OFF = (int)wb_const(4); D_LOOK = (int)wb_const(5); D_WALK = (int)wb_const(6); DIR_FINGER = (int)wb_const(7); DIR_PICTURE = (int)wb_const(8);
    A_OFF = (int)wb_const(9); A_DRAG = (int)wb_const(10); A_ALL = (int)wb_const(11);
    F_TIME = wb_const(12); F_MAX = wb_const(13); F_AGE = wb_const(14); BUMP_ = wb_const(15); S_MIN = wb_const(16); S_PER = wb_const(17); S_MAX = wb_const(18);
    M_NONE = (int)wb_const(19); M_LOOK = (int)wb_const(20); M_WALK = (int)wb_const(21);
    P_YAW = (int)wb_const(22); P_PITCH = (int)wb_const(23); P_ROLL = (int)wb_const(24); P_WALK = (int)wb_const(25);
    (void)F_TIME; (void)F_MAX; (void)A_DRAG; (void)DIR_PICTURE; (void)P_YAW; (void)P_PITCH; (void)P_ROLL; (void)P_WALK; (void)M_WALK; (void)A_OFF;
    printf("a quarter turn is %g units of the finger, a room %g; tap slop %g; edge %g; the picture can be pulled %g rooms past the end\n", TURN, WALK, SLOP, EDGE, BUMP_);

    test_taps();
    test_nodrag();
    test_pose();
    test_limits();
    test_commit();
    test_fling();
    test_cancel();
    test_compose(nrandom * 5);
    test_settle();
    test_anim();
    test_key_in_drag();
    test_defaults();
    test_prefs();
    test_random(nrandom);

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
