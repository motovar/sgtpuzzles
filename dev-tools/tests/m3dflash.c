/*
 * Maze 3D: the flash of the target.  When the target is reached a ball grows and shrinks where the ball of the target
 * was seen last (in the Real 3D view: where the picture had it, in Classic: in the middle).  The eye that looks to the
 * side can have the ball in front of it and not in the picture (and a ball that is partly in the picture can have its
 * middle far outside it), and the flash used to be drawn there: outside the window, or over the information beside the
 * picture.  What is checked, for many places, ways of facing, turns and tilts of the eye and three sizes of the picture:
 *
 *   - the place that is kept for the flash is in the picture (0 .. 450) and its size is 1 .. 224;
 *   - the flash that is drawn over the picture that is already there (the eye is where the state has it: the early
 *     return of game_redraw) is one circle, drawn inside a clip that is the picture (the whole of it, from its corner)
 *     with its middle in the picture, and the one thing that is told to have changed is a rectangle in the picture;
 *   - the flash over the picture that is drawn again for a pose is the same (one circle inside the clip of the picture);
 *   - the flash of the Classic view is in the middle, and the same holds.
 *
 *   JNI=<jni> XSRC="<jni>/extras-stppc2x/maze3dc.c <jni>/extras-stppc2x/maze3dr.c" \
 *     sh nb.sh prog maze3d tests/m3dwb_game.c tests/m3dflash.c m3dflash -I<jni>/extras-stppc2x
 *   b/m3dflash      (ASAN=1 for the sanitizers)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puzzles.h"

extern const game GAMESYM;
extern const drawing_api null_drawing_api;
game_drawstate *wb_real_ds(drawing *dr, const game_state *s, int tilesize);
void wb_free_real_ds(drawing *dr, game_drawstate *ds);
void wb_redraw(drawing *dr, game_drawstate *ds, const game_state *s, const game_ui *ui, double animtime);
int wb_flash(const game_drawstate *ds, int *x, int *y, int *r);
void wb_flash_reset(game_drawstate *ds);
void wb_ui(game_ui *ui, int view3d, int drag, int dragdir, int anim);
void wb_set_pose(game_ui *ui, double yaw, double pitch, double roll, double walk);
int wb_set_pos(game_state *s, int x, int y, int z, int d);

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (failures++ < 40) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static unsigned long long rng = 88172645463325252ULL;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)((rng >> 11) % n); }
static double frnd(double lo, double hi) { return lo + (hi - lo) * (rnd(1000001) / 1000000.0); }

/* what is drawn: the circles (each must be inside the clip of the picture) and what is told to have changed */
static struct {
    int watch;			/* the flash is being drawn: its circles are watched (the Classic picture has circles of its own) */
    int clip, cx, cy, cw, ch;	/* the clip that is on */
    int pic;			/* the size of the picture in pixels */
    int only_flash;		/* the one thing that is drawn is the flash: what is told to have changed is in the picture */
    long circles, circle_faults, updates, update_faults, other_clip_faults;
} fl;

static void f_clip(drawing *dr, int x, int y, int w, int h)
{
    if (fl.clip != 0) fl.other_clip_faults++;
    fl.clip++; fl.cx = x; fl.cy = y; fl.cw = w; fl.ch = h;
}
static void f_unclip(drawing *dr) { if (fl.clip != 1) fl.other_clip_faults++; fl.clip--; }
static void f_circle(drawing *dr, int cx, int cy, int radius, int fill, int outline)
{
    int in_clip = fl.clip == 1 && fl.cx == 0 && fl.cy == 0 && fl.cw == fl.pic && fl.ch == fl.pic;
    if (!fl.watch) return;
    fl.circles++;
    if (!in_clip || cx < 0 || cy < 0 || cx > fl.pic || cy > fl.pic || radius < 0) {
        if (fl.circle_faults++ < 5) printf("  a circle at %d, %d, radius %d, clip %d (%d, %d, %d x %d), the picture is %d\n", cx, cy, radius, fl.clip, fl.cx, fl.cy, fl.cw, fl.ch, fl.pic);
    }
}
static void f_update(drawing *dr, int x, int y, int w, int h)
{
    fl.updates++;
    if (fl.only_flash && (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > fl.pic || y + h > fl.pic)) {
        if (fl.update_faults++ < 5) printf("  the update of %d, %d, %d x %d, the picture is %d\n", x, y, w, h, fl.pic);
    }
}

static void run(const char *pstr, int tilesize, int classic, long *seen, long *clamped, long *flashes)
{
    drawing_api api = null_drawing_api;
    int dims[3] = { 1, 1, 1 }, facing[24], nf = 0, f, t, seed;
    game_params *p = GAMESYM.default_params();

    api.draw_circle = f_circle;
    api.clip = f_clip;
    api.unclip = f_unclip;
    api.draw_update = f_update;
    GAMESYM.decode_params(p, pstr);
    sscanf(pstr, "%dx%dx%d", &dims[0], &dims[1], &dims[2]);
    for (f = 0; f < 6; f++) for (t = 0; t < 6; t++) if ((f >> 1) != (t >> 1)) facing[nf++] = (f << 4) | t;
    fl.pic = (int)(450 * ((double)tilesize / 450.0));

    for (seed = 1; seed <= 4; seed++) {
        char sd[64];
        random_state *rs;
        char *aux = NULL, *desc;
        game_state *s;
        game_ui *ui;
        drawing *dr = drawing_new(&api, NULL, NULL);
        game_drawstate *ds;
        int k;

        sprintf(sd, "%s#flash%d", pstr, seed);
        rs = random_new(sd, (int)strlen(sd));
        desc = GAMESYM.new_desc(p, rs, &aux, false);
        random_free(rs);
        s = GAMESYM.new_game(NULL, p, desc);
        ui = GAMESYM.new_ui(s);
        wb_ui(ui, classic ? 0 : 1, 2, 1, 2);
        ds = wb_real_ds(dr, s, tilesize);
        for (k = 0; k < 400; k++) {
            int x = (int)rnd(dims[0]), y = (int)rnd(dims[1]), z = (int)rnd(dims[2]), d = facing[rnd(nf)];
            double yaw = frnd(-1.7, 1.7), pitch = frnd(-1.2, 1.2), roll = rnd(4) ? 0 : frnd(-0.4, 0.4);
            int fx, fy, fr;
            if (wb_set_pos(s, x, y, z, d) != 0) continue;
            if (classic || rnd(5) == 0) yaw = pitch = roll = 0;
            wb_set_pose(ui, yaw, pitch, roll, 0);
            wb_flash_reset(ds);
            fl.circles = 0; fl.only_flash = 0; fl.clip = 0; fl.watch = 0;
            wb_redraw(dr, ds, s, ui, 0.0);
            if (!wb_flash(ds, &fx, &fy, &fr)) continue;
            (*seen)++;
            CHECK(fx >= 0 && fx <= 450 && fy >= 0 && fy <= 450 && fr >= 1 && fr <= 224, "%s tile %d: the flash is kept at %d, %d with the radius %d (the pose %.2f %.2f %.2f)", pstr, tilesize, fx, fy, fr, yaw, pitch, roll);
            if (fx == 0 || fx == 450 || fy == 0 || fy == 450) (*clamped)++;
            /* the flash over the picture that is drawn again for the pose (or, with no pose, over the one that is there) */
            fl.circles = 0; fl.updates = 0; fl.only_flash = (yaw == 0 && pitch == 0 && roll == 0); fl.watch = 1;
            wb_redraw(dr, ds, s, ui, 0.3);
            fl.watch = 0;
            CHECK(fl.circles == 1, "%s tile %d: the flash with the pose %.2f %.2f %.2f is %ld circles", pstr, tilesize, yaw, pitch, roll, fl.circles);
            CHECK(!fl.only_flash || fl.updates == 1, "%s tile %d: the flash over the picture that is there told %ld updates", pstr, tilesize, fl.updates);
            (*flashes)++;
            /* the flash over the picture that is there (no pose) */
            if (!fl.only_flash) {
                wb_set_pose(ui, 0, 0, 0, 0);
                fl.circles = 0; fl.updates = 0; fl.only_flash = 1; fl.watch = 1;
                wb_redraw(dr, ds, s, ui, 0.3);
                fl.watch = 0;
                CHECK(fl.circles == 1 && fl.updates == 1, "%s tile %d: the flash over the picture that is there: %ld circles, %ld updates", pstr, tilesize, fl.circles, fl.updates);
                (*flashes)++;
            }
            fl.only_flash = 0;
            CHECK(fl.clip == 0, "a clip is still on");
        }
        wb_free_real_ds(dr, ds);
        drawing_free(dr);
        GAMESYM.free_ui(ui);
        GAMESYM.free_game(s);
        sfree(desc);
        sfree(aux);
    }
    GAMESYM.free_params(p);
}

int main(void)
{
    static const char *const params[] = { "3x3x3cws", "5x5x5cws", "7x4x6cws", "2x2x2cws" };
    static const int tiles[] = { 450, 300, 701 };
    long seen = 0, clamped = 0, flashes = 0, classic_seen = 0, classic_clamped = 0, classic_flashes = 0;
    unsigned i, j;

    for (i = 0; i < sizeof params / sizeof *params; i++)
        for (j = 0; j < sizeof tiles / sizeof *tiles; j++) {
            run(params[i], tiles[j], 0, &seen, &clamped, &flashes);
            run(params[i], tiles[j], 1, &classic_seen, &classic_clamped, &classic_flashes);
        }
    CHECK(fl.circle_faults == 0, "%ld circles were not in the clip of the picture or not in the picture", fl.circle_faults);
    CHECK(fl.update_faults == 0, "%ld updates were not in the picture", fl.update_faults);
    CHECK(fl.other_clip_faults == 0, "%ld clips were not as they must be", fl.other_clip_faults);
    printf("Real 3D: %ld pictures with the target seen (%ld with the flash at the edge of the picture), %ld flashes drawn; Classic: %ld seen, %ld flashes\n",
           seen, clamped, flashes, classic_seen, classic_flashes);
    CHECK(seen > 500 && clamped > 20 && flashes > 500 && classic_seen > 50, "too little was seen to say anything");
    printf("m3dflash: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
