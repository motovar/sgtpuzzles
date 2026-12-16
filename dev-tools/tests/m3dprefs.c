/*
 * Maze 3D: the preferences that a phone has saved, read the way the front end reads them (midend_load_prefs), and what
 * the game starts with when there are none.
 *
 *   - a game that has no saved preferences starts in the Real 3D view, the finger looks around (Drag: Look), the picture
 *     follows the finger, the information is where the room says (Automatic), the moves settle (Animation: All moves);
 *   - a file that was saved by the version that started with Look and walk ("drag=walk") is read without a fault: the
 *     keyword Drag is "dragmode" now, so that line is skipped (as the keyword of another version is) and the finger
 *     goes on looking; all the other lines of it count (a View, an Information, a Drag direction, an Animation that
 *     the player chose are kept);
 *   - what is saved now reads back the same, and "dragmode=walk" is Look and walk;
 *   - a value that is not known is a fault of the whole file (it is the midend that says so, and why the keyword of
 *     the old Drag is not given new values: a phone that has one of those saved would lose all its preferences).
 *
 *   JNI=<jni> XSRC="<jni>/extras-stppc2x/maze3dc.c <jni>/extras-stppc2x/maze3dr.c" \
 *     sh nb.sh prog maze3d <jni>/extras-stppc2x/maze3d.c tests/m3dprefs.c m3dprefs -I<jni>/extras-stppc2x
 *   b/m3dprefs      (ASAN=1 for the sanitizers)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puzzles.h"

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
enum { P_AUTO, P_BESIDE, P_BELOW };
enum { D_OFF, D_LOOK, D_WALK };
enum { DD_FINGER, DD_PICTURE };
enum { A_OFF, A_DRAG, A_ALL };

static void test_defaults(void)
{
    midend *me = new_midend();
    char *text = saved(me);
    CHECK(pref(me, "view") == V_3D, "the game does not start in the Real 3D view (view %d)", pref(me, "view"));
    CHECK(pref(me, "dragmode") == D_LOOK, "the finger does not look around by default (dragmode %d)", pref(me, "dragmode"));
    CHECK(pref(me, "dragdir") == DD_FINGER, "dragdir %d", pref(me, "dragdir"));
    CHECK(pref(me, "panel") == P_AUTO, "panel %d", pref(me, "panel"));
    CHECK(pref(me, "anim") == A_ALL, "anim %d", pref(me, "anim"));
    CHECK(pref(me, "drag") == -1, "the old keyword \"drag\" is still a preference");
    CHECK(strstr(text, "view=3d\n") != NULL && strstr(text, "dragmode=look\n") != NULL && strstr(text, "\ndrag=") == NULL && strncmp(text, "drag=", 5) != 0,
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
        CHECK(pref(me, "view") == v && pref(me, "panel") == p && pref(me, "dragdir") == dd && pref(me, "anim") == a,
              "an old file was not read: view %d panel %d dragdir %d anim %d, from\n%s", pref(me, "view"), pref(me, "panel"), pref(me, "dragdir"), pref(me, "anim"), text);
        /* (the keyword of the old Drag counts for nothing: the finger looks, as it does where nothing is saved) */
        CHECK(pref(me, "dragmode") == D_LOOK, "the old Drag \"%s\" went to dragmode %d", drags[d], pref(me, "dragmode"));
        midend_free(me);
        n++;
    }
    /* (a file of the first versions, that has no Drag at all) */
    {
        midend *me = new_midend();
        const char *err = load(me, "view=classic\n");
        CHECK(err == NULL && pref(me, "view") == V_CLASSIC && pref(me, "dragmode") == D_LOOK && pref(me, "anim") == A_ALL, "a file with the View only: %s", err ? err : "");
        midend_free(me);
    }
    printf("old files: %d read\n", n);
}

static void test_roundtrip(void)
{
    static const char *const drags[] = { "off", "look", "walk" };
    int v, d, dd, a;
    for (v = 0; v < 2; v++) for (d = 0; d < 3; d++) for (dd = 0; dd < 2; dd++) for (a = 0; a < 3; a++) {
        char text[300], *back;
        midend *me = new_midend(), *me2 = new_midend();
        const char *err;
        sprintf(text, "view=%s\ndragmode=%s\ndragdir=%s\nanim=%s\n", v ? "3d" : "classic", drags[d], dd ? "picture" : "finger", a == 0 ? "off" : a == 1 ? "drag" : "all");
        err = load(me, text);
        CHECK(err == NULL, "a file of now: %s\n%s", err ? err : "", text);
        CHECK(pref(me, "view") == v && pref(me, "dragmode") == d && pref(me, "dragdir") == dd && pref(me, "anim") == a, "a file of now was not read:\n%s", text);
        back = saved(me);
        err = load(me2, back);
        CHECK(err == NULL, "what the game saved is a fault: %s\n%s", err ? err : "", back);
        CHECK(pref(me2, "view") == v && pref(me2, "dragmode") == d && pref(me2, "dragdir") == dd && pref(me2, "anim") == a, "what the game saved did not read back:\n%s", back);
        free(back);
        midend_free(me);
        midend_free(me2);
    }
}

/* the midend rejects the whole file for a value that it does not know; that is why the old keyword is left alone */
static void test_unknown_value(void)
{
    midend *me = new_midend();
    const char *err = load(me, "view=classic\ndragmode=sideways\nanim=off\n");
    CHECK(err != NULL, "a value that is not known was taken");
    CHECK(pref(me, "view") == V_3D && pref(me, "anim") == A_ALL, "a file that has a fault was used in part (view %d anim %d)", pref(me, "view"), pref(me, "anim"));
    /* a keyword that is not known is skipped, and the lines after it count */
    err = load(me, "colour=green\nview=classic\n");
    CHECK(err == NULL && pref(me, "view") == V_CLASSIC, "a keyword that is not known: %s", err ? err : "");
    midend_free(me);
}

int main(void)
{
    test_defaults();
    test_old_files();
    test_roundtrip();
    test_unknown_value();
    printf("m3dprefs: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
