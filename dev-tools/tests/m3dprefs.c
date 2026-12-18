/*
 * Maze 3D: the preferences that a phone has saved, read the way the front end reads them (midend_load_prefs), what
 * the game starts with when there are none, and what the preferences do to the picture.
 *
 *   - a game that has no saved preferences starts in the Real 3D view, the colour of a wall goes by its direction
 *     (Walls: By direction), the finger looks around (Drag: Look) and the picture goes with the finger (Drag direction:
 *     the picture follows the finger: a drag to the right turns the view to the left), the information is where the
 *     room says (Automatic), the moves settle (Animation: All moves);
 *   - a file that was saved by the version that started with Look and walk ("drag=walk", and the direction that the
 *     view went where the finger went: "dragdir=finger") is read without a fault: the keywords of Drag and of Drag
 *     direction are "dragmode" and "dragfollow" now, so those lines are skipped (as the keyword of another version is)
 *     and the finger goes on looking, with the picture; all the other lines of it count (a View, an Information, an
 *     Animation that the player chose are kept); a file that was saved before there was a choice of Walls has no line
 *     for it, and the walls keep the colours of their directions;
 *   - what is saved now reads back the same, and "dragmode=walk" is Look and walk;
 *   - a value that is not known is a fault of the whole file (it is the midend that says so, and why the keyword of
 *     the old Drag is not given new values: a phone that has one of those saved would lose all its preferences);
 *   - the picture: with Walls: By direction the walls that are drawn have the three colours of the directions, with
 *     Grey, Brick, Green or Blue they all have the one colour, and the Classic view has nothing to do with it (it is
 *     drawn with its own colours).  What the game draws is recorded (a drawing API of this test) and the colours that
 *     the polygons of the walls have are read back from the palette that the renderer made.
 *
 *   JNI=<jni> XSRC="<jni>/extras-stppc2x/maze3dc.c <jni>/extras-stppc2x/maze3dr.c" \
 *     sh nb.sh prog maze3d <jni>/extras-stppc2x/maze3d.c tests/m3dprefs.c m3dprefs -I<jni>/extras-stppc2x
 *   b/m3dprefs      (ASAN=1 for the sanitizers)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puzzles.h"
#include "maze3dr.h"

extern const game GAMESYM;
extern const drawing_api null_drawing_api;

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (failures++ < 40) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

struct wbuf { char *p; int n; };
static void bwrite(void *ctx, const void *b, int len)
{
    struct wbuf *x = ctx;
    x->p = realloc(x->p, x->n + len + 1);
    memcpy(x->p + x->n, b, len);
    x->n += len;
    x->p[x->n] = 0;
}
struct rbuf { const char *p; int pos, n; };
static bool bread(void *ctx, void *out, int len)
{
    struct rbuf *r = ctx;
    if (r->pos + len > r->n) return false;
    memcpy(out, r->p + r->pos, len);
    r->pos += len;
    return true;
}

static midend *new_midend(void)
{
    midend *me = midend_new(NULL, &GAMESYM, &null_drawing_api, NULL);
    const char *err = midend_game_id(me, "4x4x4cws#prefs");
    CHECK(err == NULL, "game id: %s", err ? err : "");
    midend_new_game(me);
    return me;
}

/* the number of the choice that the preference with this keyword has now (-1: there is no such preference) */
static int pref(midend *me, const char *kw)
{
    char *title;
    config_item *cfg = midend_get_config(me, CFG_PREFS, &title), *it;
    int ret = -1;
    for (it = cfg; it && it->type != C_END; it++)
        if (it->kw && !strcmp(it->kw, kw) && it->type == C_CHOICES) ret = it->u.choices.selected;
    free_cfg(cfg);
    sfree(title);
    return ret;
}

static char *saved(midend *me)
{
    struct wbuf b = { NULL, 0 };
    midend_save_prefs(me, bwrite, &b);
    if (!b.p) b.p = strdup("");
    return b.p;
}

static const char *load(midend *me, const char *text)
{
    struct rbuf r;
    r.p = text; r.pos = 0; r.n = (int)strlen(text);
    return midend_load_prefs(me, bread, &r);
}

/* the choice numbers (the order of the choices in the game) */
enum { V_CLASSIC, V_3D };
enum { W_DIRECTION, W_GREY, W_BRICK, W_GREEN, W_BLUE, N_WALLS };
enum { P_AUTO, P_BESIDE, P_BELOW };
enum { D_OFF, D_LOOK, D_WALK };
enum { DD_FINGER, DD_PICTURE };
enum { A_OFF, A_DRAG, A_ALL };

static const char *const wall_kw[N_WALLS] = { "direction", "grey", "brick", "green", "blue" };

static void test_defaults(void)
{
    midend *me = new_midend();
    char *text = saved(me);
    CHECK(pref(me, "view") == V_3D, "the game does not start in the Real 3D view (view %d)", pref(me, "view"));
    CHECK(pref(me, "walls") == W_DIRECTION, "the walls do not have the colours of their directions by default (walls %d)", pref(me, "walls"));
    CHECK(pref(me, "dragmode") == D_LOOK, "the finger does not look around by default (dragmode %d)", pref(me, "dragmode"));
    CHECK(pref(me, "dragfollow") == DD_PICTURE, "the picture does not follow the finger by default (dragfollow %d)", pref(me, "dragfollow"));
    CHECK(pref(me, "panel") == P_AUTO, "panel %d", pref(me, "panel"));
    CHECK(pref(me, "anim") == A_ALL, "anim %d", pref(me, "anim"));
    CHECK(pref(me, "drag") == -1 && pref(me, "dragdir") == -1, "an old keyword (\"drag\", \"dragdir\") is still a preference");
    CHECK(strstr(text, "view=3d\n") != NULL && strstr(text, "walls=direction\n") != NULL && strstr(text, "dragmode=look\n") != NULL && strstr(text, "dragfollow=picture\n") != NULL &&
          strstr(text, "\ndrag=") == NULL && strncmp(text, "drag=", 5) != 0 && strstr(text, "dragdir=") == NULL,
          "what is saved by default:\n%s", text);
    free(text);
    midend_free(me);
}

/* a file that the version that started with Look and walk has saved: all the preferences of it, Drag with the old keyword */
static void test_old_files(void)
{
    static const char *const views[] = { "classic", "3d" };
    static const char *const panels[] = { "auto", "beside", "below" };
    static const char *const drags[] = { "off", "look", "walk" };
    static const char *const dirs[] = { "finger", "picture" };
    static const char *const anims[] = { "off", "drag", "all" };
    int v, p, d, dd, a, n = 0;
    for (v = 0; v < 2; v++) for (p = 0; p < 3; p++) for (d = 0; d < 3; d++) for (dd = 0; dd < 2; dd++) for (a = 0; a < 3; a++) {
        char text[300];
        const char *err;
        midend *me = new_midend();
        sprintf(text, "view=%s\npanel=%s\ndrag=%s\ndragdir=%s\nanim=%s\n", views[v], panels[p], drags[d], dirs[dd], anims[a]);
        err = load(me, text);
        CHECK(err == NULL, "an old file is a fault: %s\n%s", err ? err : "", text);
        CHECK(pref(me, "view") == v && pref(me, "panel") == p && pref(me, "anim") == a,
              "an old file was not read: view %d panel %d anim %d, from\n%s", pref(me, "view"), pref(me, "panel"), pref(me, "anim"), text);
        /* (the same for the old Drag direction: the picture goes with the finger, whatever the old file says) */
        CHECK(pref(me, "dragfollow") == DD_PICTURE, "the old Drag direction \"%s\" went to dragfollow %d", dirs[dd], pref(me, "dragfollow"));
        /* (the keyword of the old Drag counts for nothing: the finger looks, as it does where nothing is saved) */
        CHECK(pref(me, "dragmode") == D_LOOK, "the old Drag \"%s\" went to dragmode %d", drags[d], pref(me, "dragmode"));
        /* (there was no choice of Walls: the colours of the directions) */
        CHECK(pref(me, "walls") == W_DIRECTION, "an old file gave the walls %d", pref(me, "walls"));
        midend_free(me);
        n++;
    }
    /* (a file of the first versions, that has no Drag at all) */
    {
        midend *me = new_midend();
        const char *err = load(me, "view=classic\n");
        CHECK(err == NULL && pref(me, "view") == V_CLASSIC && pref(me, "dragmode") == D_LOOK && pref(me, "anim") == A_ALL && pref(me, "walls") == W_DIRECTION,
              "a file with the View only: %s", err ? err : "");
        midend_free(me);
    }
    printf("old files: %d read\n", n);
}

static void test_roundtrip(void)
{
    static const char *const drags[] = { "off", "look", "walk" };
    int v, w, d, dd, a, n = 0;
    for (v = 0; v < 2; v++) for (w = 0; w < N_WALLS; w++) for (d = 0; d < 3; d++) for (dd = 0; dd < 2; dd++) for (a = 0; a < 3; a++) {
        char text[300], *back;
        midend *me = new_midend(), *me2 = new_midend();
        const char *err;
        sprintf(text, "view=%s\nwalls=%s\ndragmode=%s\ndragfollow=%s\nanim=%s\n", v ? "3d" : "classic", wall_kw[w], drags[d], dd ? "picture" : "finger", a == 0 ? "off" : a == 1 ? "drag" : "all");
        err = load(me, text);
        CHECK(err == NULL, "a file of now: %s\n%s", err ? err : "", text);
        CHECK(pref(me, "view") == v && pref(me, "walls") == w && pref(me, "dragmode") == d && pref(me, "dragfollow") == dd && pref(me, "anim") == a, "a file of now was not read:\n%s", text);
        back = saved(me);
        err = load(me2, back);
        CHECK(err == NULL, "what the game saved is a fault: %s\n%s", err ? err : "", back);
        CHECK(pref(me2, "view") == v && pref(me2, "walls") == w && pref(me2, "dragmode") == d && pref(me2, "dragfollow") == dd && pref(me2, "anim") == a, "what the game saved did not read back:\n%s", back);
        free(back);
        midend_free(me);
        midend_free(me2);
        n++;
    }
    printf("round trips: %d\n", n);
}

/* the midend rejects the whole file for a value that it does not know; that is why the old keyword is left alone */
static void test_unknown_value(void)
{
    midend *me = new_midend();
    const char *err = load(me, "view=classic\ndragmode=sideways\nanim=off\n");
    CHECK(err != NULL, "a value that is not known was taken");
    CHECK(pref(me, "view") == V_3D && pref(me, "anim") == A_ALL, "a file that has a fault was used in part (view %d anim %d)", pref(me, "view"), pref(me, "anim"));
    err = load(me, "anim=off\ndragfollow=sideways\n");
    CHECK(err != NULL && pref(me, "anim") == A_ALL, "a direction of the drag that is not known was taken (anim %d)", pref(me, "anim"));
    /* ... and the same for the walls: a colour that is not known, and the lines of the file before it do not count either */
    err = load(me, "walls=blue\nwalls=pink\n");
    CHECK(err != NULL, "a colour of the walls that is not known was taken");
    CHECK(pref(me, "walls") == W_DIRECTION, "a file that has a fault was used in part (walls %d)", pref(me, "walls"));
    err = load(me, "walls=green\nanim=sideways\n");
    CHECK(err != NULL && pref(me, "walls") == W_DIRECTION, "a file that has a fault was used in part (walls %d)", pref(me, "walls"));
    /* a keyword that is not known is skipped, and the lines after it count */
    err = load(me, "colour=green\nview=classic\n");
    CHECK(err == NULL && pref(me, "view") == V_CLASSIC, "a keyword that is not known: %s", err ? err : "");
    /* a file without the line of the walls leaves what the player has chosen */
    err = load(me, "walls=brick\n");
    CHECK(err == NULL && pref(me, "walls") == W_BRICK, "walls=brick: %s", err ? err : "");
    err = load(me, "view=3d\n");
    CHECK(err == NULL && pref(me, "walls") == W_BRICK, "a file without Walls changed them (walls %d)", pref(me, "walls"));
    midend_free(me);
}

/*
 * What the game draws.  The polygons are recorded (their fill colours): the walls of the Real 3D picture are the ones
 * that have the colours of the walls in the palette of the renderer.  The palette is laid out as maze3dr.c says: the
 * colours of the four roles of a wall for each level of the fog and each hue (hue 0, 1, 2: the directions; 3 .. 6:
 * grey, brick, green, blue), then the lines, the fog and the other colours, and last the shades between the roles.
 */
static int *rec_fill, rec_n, rec_cap;
static void rec_poly(drawing *dr, const int *coords, int npoints, int fillcolour, int outlinecolour)
{
    (void)dr; (void)coords; (void)npoints; (void)outlinecolour;
    if (rec_n == rec_cap) {
        rec_cap = rec_cap ? 2 * rec_cap : 4096;
        rec_fill = realloc(rec_fill, rec_cap * sizeof *rec_fill);
    }
    rec_fill[rec_n++] = fillcolour;
}

/* the hue of a colour (from the first colour of the picture) if it is the colour of a wall, else -1 */
static int wall_hue(int idx)
{
    const int main_n = M3DR_LEVELS * M3DR_HUES * 4;
    const int xbase = main_n + M3DR_LEVELS + 8;
    if (idx >= 0 && idx < main_n) return (idx / 4) % M3DR_HUES;
    if (idx >= xbase && idx < xbase + M3DR_LEVELS * M3DR_HUES * 5) return ((idx - xbase) / 5) % M3DR_HUES;
    return -1;
}

/*
 * The hues of the walls that a game draws (a bit for each hue), how many polygons of walls there were (*nwalls: the
 * colours from col3d on are the ones of the Real 3D picture; the fog and the thread have colours there too, but they
 * are not walls and are not counted), and how many polygons had a colour of the Classic picture (*below).
 */
static unsigned hues_drawn(midend *me, int col3d, int *nwalls, int *below)
{
    unsigned hues = 0;
    int i;
    rec_n = 0;
    midend_force_redraw(me);
    *nwalls = *below = 0;
    for (i = 0; i < rec_n; i++) {
        int idx = rec_fill[i] - col3d, h;
        if (idx < 0) { (*below)++; continue; }
        h = wall_hue(idx);
        if (h >= 0) { hues |= 1u << h; (*nwalls)++; }
    }
    return hues;
}

static void test_drawn_walls(void)
{
    drawing_api api = null_drawing_api;
    static const char *const seeds[] = { "s1", "s2", "s3", "s4", "s5", "s6" };
    unsigned direction_all = 0;
    int si, w, shown = 0, classic_polygons = 0;

    api.draw_polygon = rec_poly;
    for (si = 0; si < (int)(sizeof seeds / sizeof *seeds); si++) {
        midend *me = midend_new(NULL, &GAMESYM, &api, NULL);
        char id[64];
        const char *err;
        int ncol, col3d, wd = 100000, ht = 100000;
        float *cols;

        sprintf(id, "4x4x4cws#%s", seeds[si]);
        err = midend_game_id(me, id);
        CHECK(err == NULL, "game id: %s", err ? err : "");
        midend_new_game(me);
        midend_size(me, &wd, &ht, false, 1.0);
        cols = midend_colours(me, &ncol);
        col3d = ncol - M3DR_NCOLOURS;
        sfree(cols);
        CHECK(col3d > 0, "the colours of the picture are not at the end of the list (%d colours)", ncol);

        for (w = 0; w < N_WALLS; w++) {
            char text[100];
            unsigned hues;
            int nwalls, below;
            sprintf(text, "view=3d\nwalls=%s\n", wall_kw[w]);
            err = load(me, text);
            CHECK(err == NULL, "%s: %s", text, err ? err : "");
            hues = hues_drawn(me, col3d, &nwalls, &below);
            CHECK(nwalls > 0, "%s: no walls were drawn (seed %s)", wall_kw[w], seeds[si]);
            CHECK(below == 0, "%s: %d polygons have colours of the Classic picture in the Real 3D view", wall_kw[w], below);
            if (w == W_DIRECTION) {
                CHECK((hues & ~7u) == 0, "walls by direction: the hues are %#x (only the three of the directions are right; seed %s)", hues, seeds[si]);
                direction_all |= hues;
            } else {
                CHECK(hues == 1u << (2 + w), "walls %s: the hues are %#x, all of them must be the hue %d (seed %s)", wall_kw[w], hues, 2 + w, seeds[si]);
            }
            shown++;
        }
        /* the Classic view is drawn with its own colours, whatever the choice of the walls is */
        for (w = 0; w < N_WALLS; w++) {
            char text[100];
            int nwalls, below;
            sprintf(text, "view=classic\nwalls=%s\n", wall_kw[w]);
            err = load(me, text);
            CHECK(err == NULL, "%s: %s", text, err ? err : "");
            (void)hues_drawn(me, col3d, &nwalls, &below);
            CHECK(nwalls == 0 && below == rec_n, "the Classic view drew %d polygons, %d of them with colours of the Real 3D picture (walls %s)", rec_n, rec_n - below, wall_kw[w]);
            classic_polygons += below;
        }
        midend_free(me);
    }
    /* (by direction all three colours are in use; the pictures of the six games have walls that go every way) */
    CHECK(direction_all == 7u, "walls by direction: the hues that were drawn are %#x, not all three", direction_all);
    CHECK(classic_polygons > 0, "the Classic view drew no polygons at all (the recording does not work)");
    free(rec_fill);
    rec_fill = NULL; rec_n = rec_cap = 0;
    printf("drawn walls: %d pictures\n", shown);
}

int main(void)
{
    test_defaults();
    test_old_files();
    test_roundtrip();
    test_unknown_value();
    test_drawn_walls();
    printf("m3dprefs: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
