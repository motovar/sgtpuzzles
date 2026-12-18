/* evfuzz.c: random events through the midend with a drawing API that does nothing,
 * to be run under ASAN/UBSAN.
 *   evfuzz <nseeds> <nevents> [first seed]
 * For every preset and seed: new game, then nevents random mouse events, keys, undo, redo,
 * restart, Solve, next step, text format, serialise/deserialise, new game from the same id.
 *   EVPREFS="view:1"   sets these preferences of the game (keyword:number, for a choice the number of the choice
 *                      from 0, for a boolean 0 or 1) after every new game, and EVPREFS="random" toggles preferences
 *                      at random in between the events, so that both pictures of Maze 3D are played
 *                      (EVPREFS="view:1,walls:3,random": the keywords may be put together).  A keyword that the game
 *                      does not have, or a number that is not one of the choices, stops the run.
 *   EVDRAG=n           n percent of the events are a gesture of the finger instead: a press, up to 40 drags (a straight
 *                      line or a wander) with ticks of the timer in between, a release (mostly where the finger is, sometimes
 *                      somewhere else, sometimes none, so that the next touch comes with this one still down) and ticks of the
 *                      timer after it (sometimes enough to finish every animation, sometimes not), and undo and redo in
 *                      between; the ticks of the timer of the other events are of random lengths too (also 0).  The
 *                      animations that belong to the game_ui (Maze 3D: the way back of the picture after a drag) are
 *                      played through midend_timer this way.
 *   EVSIZE=...         the size of the window: not set - the smallest that the game can be drawn in (a tile of one pixel, a window
 *                      of a few: the case that breaks games that divide by it, but not the size that anybody has),
 *                      "pref" - the size that the game likes (its preferred tile size), "WxH" - the biggest that fits in
 *                      W x H pixels (EVSIZE=360x640 is a phone held upright, 800x400 one that lies); the presses and drags
 *                      of the finger are in the window.
 *   EVCHECK=1          draws through a drawing API that checks every call instead of the one that draws nothing:
 *                      the colour numbers have to be those of the game (polygons and circles need an outline colour),
 *                      the numbers have to be finite, drawing has to be between start_draw and end_draw, clip and
 *                      unclip have to match.  EVCHECK=bounds also wants everything to be in the window (with a margin
 *                      of 3 pixels for the outlines; the ends of a thick line are allowed to go over by its width). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puzzles.h"

extern const game GAMESYM;

extern const drawing_api null_drawing_api;

/* ---- the drawing API that checks (EVCHECK) ---- */
static int chk_ncol, chk_w, chk_h, chk_bounds, chk_in_draw, chk_clip_depth, chk_calls;
static void chk_fail(const char *what, int a, int b)
{
    fprintf(stderr, "EVCHECK FAILED: %s (%d, %d)\n", what, a, b);
    abort();
}
static void chk_colour(int c, int allow_none, const char *what)
{
    if (!(c >= (allow_none ? -1 : 0) && c < chk_ncol)) chk_fail(what, c, chk_ncol);
}
static void chk_in(const char *what, double x, double y, double slack)
{
    if (!(x == x && y == y)) chk_fail("not a number in", 0, 0);
    if (chk_bounds && (x < -slack || y < -slack || x > chk_w + slack || y > chk_h + slack)) {
        fprintf(stderr, "   %s at %g, %g, the window is %d x %d\n", what, x, y, chk_w, chk_h);
        chk_fail("outside the window", (int)x, (int)y);
    }
}
static void chk_draw(void) { if (!chk_in_draw) chk_fail("drawing outside start_draw/end_draw", 0, 0); chk_calls++; }
static void c_text(drawing *dr, int x, int y, int ft, int fs, int al, int c, const char *t)
{ chk_draw(); chk_colour(c, 0, "text colour"); if (!t) chk_fail("text is NULL", 0, 0); chk_in("text", x, y, 3); if (fs < 0 || fs > 100000) chk_fail("font size", fs, 0); }
static void c_rect(drawing *dr, int x, int y, int w, int h, int c)
{ chk_draw(); chk_colour(c, 0, "rect colour"); chk_in("rect", x, y, 3); chk_in("rect end", x + w, y + h, 3); if (w < 0 || h < 0) chk_fail("negative rect", w, h); }
static void c_line(drawing *dr, int x1, int y1, int x2, int y2, int c)
{ chk_draw(); chk_colour(c, 0, "line colour"); chk_in("line", x1, y1, 3); chk_in("line end", x2, y2, 3); }
static void c_poly(drawing *dr, const int *co, int n, int f, int o)
{
    int i;
    chk_draw(); chk_colour(f, 1, "polygon fill"); chk_colour(o, 0, "polygon outline");
    if (n < 1 || n > 10000) chk_fail("number of corners", n, 0);
    for (i = 0; i < n; i++) chk_in("polygon", co[2 * i], co[2 * i + 1], 3);
}
static void c_tpoly(drawing *dr, float t, const int *co, int n, int f, int o)
{ c_poly(dr, co, n, f, o); if (!(t >= 0 && t < 10000)) chk_fail("thickness of a polygon", (int)t, 0); }
static void c_circle(drawing *dr, int x, int y, int r, int f, int o)
{
    chk_draw(); chk_colour(f, 1, "circle fill"); chk_colour(o, 0, "circle outline");
    if (r < 0) chk_fail("negative radius", r, 0);
    chk_in("circle", x, y, r + 3);
}
static void c_tcircle(drawing *dr, float t, float x, float y, float r, int f, int o)
{ chk_draw(); chk_colour(f, 1, "circle fill"); chk_colour(o, 0, "circle outline"); if (!(r >= 0)) chk_fail("radius", (int)r, 0); chk_in("circle", x, y, r + 3); }
static void c_update(drawing *dr, int x, int y, int w, int h) { if (!chk_in_draw) chk_fail("draw_update outside start_draw/end_draw", 0, 0); }
static void c_clip(drawing *dr, int x, int y, int w, int h)
{
    chk_draw();
    if (chk_clip_depth != 0) chk_fail("clip inside clip", chk_clip_depth, 0);
    if (w < 0 || h < 0) chk_fail("negative clip", w, h);
    chk_clip_depth++;
}
static void c_unclip(drawing *dr) { chk_draw(); if (chk_clip_depth != 1) chk_fail("unclip without clip", chk_clip_depth, 0); chk_clip_depth--; }
static void c_start(drawing *dr) { if (chk_in_draw) chk_fail("start_draw inside start_draw", 0, 0); chk_in_draw = 1; }
static void c_end(drawing *dr)
{
    if (!chk_in_draw) chk_fail("end_draw without start_draw", 0, 0);
    if (chk_clip_depth) chk_fail("clip is still on at end_draw", chk_clip_depth, 0);
    chk_in_draw = 0;
}
static void c_status(drawing *dr, const char *t) { volatile size_t n = strlen(t); (void)n; }
static blitter *c_bnew(drawing *dr, int w, int h) { return (blitter *)snew(int); }
static void c_bfree(drawing *dr, blitter *b) { sfree(b); }
static void c_bsave(drawing *dr, blitter *b, int x, int y) { chk_draw(); }
static void c_bload(drawing *dr, blitter *b, int x, int y) { chk_draw(); }
static void c_lw(drawing *dr, float w) {}
static void c_ld(drawing *dr, bool d) {}
static char *c_fallback(drawing *dr, const char *const *s, int n) { return dupstr(s[0]); }
static void c_changed(drawing *dr, int u, int r) {}
static void c_purging(drawing *dr) {}
static void c_tline(drawing *dr, float t, float x1, float y1, float x2, float y2, int c)
{
    chk_draw(); chk_colour(c, 0, "thick line colour");
    if (!(t >= 0 && t < 10000)) chk_fail("thickness of a line", (int)t, 0);
    chk_in("thick line", x1, y1, t + 3); chk_in("thick line end", x2, y2, t + 3);
}
static void c_inertia(drawing *dr, bool s) {}
static const drawing_api chk_api = {
    1, c_text, c_rect, c_line, c_poly, c_tpoly, c_circle, c_tcircle, c_update, c_clip, c_unclip,
    c_start, c_end, c_status, c_bnew, c_bfree, c_bsave, c_bload,
    NULL, NULL, NULL, NULL, NULL, NULL,
    c_lw, c_ld, c_fallback, c_changed, c_purging, c_tline, c_inertia, NULL
};

static unsigned long long rng = 88172645463325252ULL;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)((rng >> 11) % n); }

struct ent { char *title; game_params *params; };
static struct ent ents[200]; static int nents;
static void flatten(struct preset_menu *m)
{
    int i;
    for (i = 0; i < m->n_entries; i++) {
        if (m->entries[i].params) { ents[nents].title = m->entries[i].title; ents[nents].params = m->entries[i].params; nents++; }
        else flatten(m->entries[i].submenu);
    }
}

struct buf { char *p; size_t n, cap; };
static void bwrite(void *ctx, const void *b, int len)
{
    struct buf *bb = ctx;
    if (bb->n + len > bb->cap) { bb->cap = (bb->n + len) * 2 + 64; bb->p = realloc(bb->p, bb->cap); }
    memcpy(bb->p + bb->n, b, len); bb->n += len;
}
struct rd { struct buf *b; size_t pos; };
static bool bread(void *ctx, void *out, int len)
{
    struct rd *r = ctx;
    if (r->pos + len > r->b->n) return false;
    memcpy(out, r->b->p + r->pos, len); r->pos += len; return true;
}

/* the size of the window (EVSIZE, see the top of the file); *w and *h are what the game makes of it */
static void size_window(midend *me, int *w, int *h)
{
    const char *sz = getenv("EVSIZE");
    bool user = false;
    *w = *h = 0;
    if (sz && !strcmp(sz, "pref")) *w = *h = 100000;
    else if (sz && sscanf(sz, "%dx%d", w, h) == 2) user = true;
    midend_size(me, w, h, user, 1.0);
    chk_w = *w; chk_h = *h;
}

/* the number of choices of a choice preference (its choicenames start with the separator) */
static int count_choices(const char *p)
{
    int count = 0;
    if (*p) { char d = *p; for (; *p; p++) if (*p == d) count++; }
    return count;
}

/*
 * the preferences of the game (EVPREFS): "kw:n,kw:n" are set, "random" sets one of them to a random value now and then.
 * A keyword that the game does not have, a number that is not one of its choices and a setting that is not understood
 * are mistakes of the run (the run stops: a preference that is not set would be a run that tests something else).
 */
static int evprefs_random;
static void set_prefs_from(midend *me, const char *list)
{
    char *title, *copy = strdup(list), *tok = copy, *comma;
    while (tok && *tok) {
        char kw[64]; int val;
        comma = strchr(tok, ',');
        if (comma) *comma = 0;
        if (!strcmp(tok, "random")) evprefs_random = 1;
        else if (sscanf(tok, "%63[^:]:%d", kw, &val) == 2) {
            config_item *cfg = midend_get_config(me, CFG_PREFS, &title), *it;
            int found = 0;
            for (it = cfg; it && it->type != C_END; it++)
                if (it->kw && !strcmp(it->kw, kw)) {
                    found = 1;
                    if (it->type == C_CHOICES) {
                        if (val < 0 || val >= count_choices(it->u.choices.choicenames)) {
                            fprintf(stderr, "EVPREFS: %s:%d - the preference has %d choices (0 .. %d)\n", kw, val, count_choices(it->u.choices.choicenames), count_choices(it->u.choices.choicenames) - 1);
                            exit(2);
                        }
                        it->u.choices.selected = val;
                    } else if (it->type == C_BOOLEAN) it->u.boolean.bval = val != 0;
                }
            if (!found) { fprintf(stderr, "EVPREFS: the game has no preference with the keyword \"%s\"\n", kw); exit(2); }
            if (cfg) { midend_set_config(me, CFG_PREFS, cfg); free_cfg(cfg); sfree(title); }
        } else { fprintf(stderr, "EVPREFS: \"%s\" is not keyword:number or random\n", tok); exit(2); }
        tok = comma ? comma + 1 : NULL;
    }
    free(copy);
}
static void random_pref(midend *me)
{
    char *title;
    config_item *cfg = midend_get_config(me, CFG_PREFS, &title), *it;
    int n = 0;
    if (!cfg) return;
    for (it = cfg; it->type != C_END; it++) n++;
    if (n) {
        it = &cfg[rnd(n)];
        if (it->type == C_CHOICES) {
            int count = count_choices(it->u.choices.choicenames);
            if (count) it->u.choices.selected = rnd(count);
        } else if (it->type == C_BOOLEAN) it->u.boolean.bval = rnd(2);
        midend_set_config(me, CFG_PREFS, cfg);
    }
    free_cfg(cfg);
    sfree(title);
}

/* EVDRAG: a gesture of the finger (see the top of the file) */
static const float evdts[] = { 0.0F, 0.004F, 0.016F, 0.05F, 0.2F, 1.0F };
static void gesture(midend *me, int w, int h)
{
    int button = rnd(5) == 0 ? RIGHT_BUTTON : LEFT_BUTTON;
    int drag = button == LEFT_BUTTON ? LEFT_DRAG : RIGHT_DRAG;
    int release = button == LEFT_BUTTON ? LEFT_RELEASE : RIGHT_RELEASE;
    int x = rnd(w + 40) - 20, y = rnd(h + 40) - 20;
    int n = rnd(4) == 0 ? (int)rnd(4) : 1 + (int)rnd(40);
    int dx = (int)rnd(7) - 3, dy = (int)rnd(7) - 3;
    int straight = (int)rnd(2), i, r;
    midend_process_key(me, x, y, button);
    for (i = 0; i < n; i++) {
        if (!straight) { dx = (int)rnd(21) - 10; dy = (int)rnd(21) - 10; }
        else { dx += (int)rnd(3) - 1; dy += (int)rnd(3) - 1; }
        x += dx * (1 + (int)rnd(8)); y += dy * (1 + (int)rnd(8));
        midend_process_key(me, x, y, drag);
        if (rnd(3) == 0) midend_timer(me, evdts[rnd(6)]);
        if (rnd(10) == 0) midend_redraw(me);
        if (rnd(60) == 0) midend_process_key(me, 0, 0, rnd(2) ? 'u' : 'r');   /* a key while the finger is down */
    }
    r = (int)rnd(20);
    if (r < 17) midend_process_key(me, x, y, release);
    else if (r < 19) midend_process_key(me, (int)rnd(w + 40) - 20, (int)rnd(h + 40) - 20, release);
    /* else no release: the next touch finds this one still down */
    if (rnd(3) == 0) {
        int t;     /* the animations run out: 1.5 seconds of 16 ms (and one of 0.7 s at the end) */
        for (t = 0; t < 94; t++) midend_timer(me, 0.016F);
        midend_timer(me, 0.7F);
    } else {
        int t;
        for (t = (int)rnd(6); t > 0; t--) midend_timer(me, evdts[rnd(6)]);
    }
    if (rnd(5) == 0) midend_process_key(me, 0, 0, rnd(2) ? 'u' : 'r');
}

int main(int argc, char **argv)
{
    int nseeds = argc > 1 ? atoi(argv[1]) : 3;
    int nevents = argc > 2 ? atoi(argv[2]) : 300;
    int seed0 = argc > 3 ? atoi(argv[3]) : 1;
    const game *g = &GAMESYM;
    const drawing_api *apip = getenv("EVCHECK") ? &chk_api : &null_drawing_api;
    midend *me = midend_new(NULL, g, apip, NULL);
    int id, limit;
    long total = 0;
    int evdrag = getenv("EVDRAG") ? atoi(getenv("EVDRAG")) : 0;
    if (getenv("EVDRAG") && evdrag < 1) evdrag = 25;     /* EVDRAG=yes */

    if (getenv("EVCHECK")) {
        float *cols = midend_colours(me, &chk_ncol);
        sfree(cols);
        chk_bounds = !strcmp(getenv("EVCHECK"), "bounds");
    }
    flatten(midend_get_presets(me, &limit));
    /* EVPARAMS="9x4w7,40x4w45h" fuzzes these parameters instead of the presets */
    if (getenv("EVPARAMS")) {
        char *copy = strdup(getenv("EVPARAMS")), *tok = copy, *comma;
        nents = 0;
        while (tok && *tok) {
            comma = strchr(tok, ',');
            if (comma) *comma = 0;
            ents[nents].title = strdup(tok);
            ents[nents].params = NULL;
            nents++;
            tok = comma ? comma + 1 : NULL;
        }
        free(copy);
    }
    for (id = 0; id < nents; id++) {
        char *pstr = ents[id].params ? g->encode_params(ents[id].params, true) : dupstr(ents[id].title);
        int s;
        for (s = 0; s < nseeds; s++) {
            char idbuf[400];
            int w, h, e;
            snprintf(idbuf, sizeof idbuf, "%s#%d", pstr, seed0 + s);
            if (midend_game_id(me, idbuf)) continue;
            midend_new_game(me);
            if (getenv("EVPREFS")) set_prefs_from(me, getenv("EVPREFS"));
            size_window(me, &w, &h);
            midend_redraw(me);
            for (e = 0; e < nevents; e++) {
                int k = rnd(100), x = rnd(w + 40) - 20, y = rnd(h + 40) - 20, b;
                /* (a preference can change the size of the game - Maze 3D puts the information below the picture - and then the front end sizes it again) */
                if (evprefs_random && rnd(40) == 0) { random_pref(me); size_window(me, &w, &h); midend_redraw(me); }
                if (evdrag && (int)rnd(100) < evdrag) { gesture(me, w, h); midend_redraw(me); total++; continue; }
                if (getenv("EVTRACE")) { fprintf(stderr, "[%s seed %d ev %d] k=%d x=%d y=%d\n", idbuf, seed0 + s, e, k, x, y); }
                if (k < 55) {
                    static const int mb[] = { LEFT_BUTTON, LEFT_DRAG, LEFT_RELEASE, RIGHT_BUTTON, RIGHT_DRAG, RIGHT_RELEASE, MIDDLE_BUTTON, MIDDLE_DRAG, MIDDLE_RELEASE };
                    b = mb[rnd(9)];
                    if (getenv("EVTRACE")) fprintf(stderr, "   mouse b=%d\n", b);
                    midend_process_key(me, x, y, b);
                } else if (k < 70) {
                    static const int kb[] = { CURSOR_UP, CURSOR_DOWN, CURSOR_LEFT, CURSOR_RIGHT, CURSOR_SELECT, CURSOR_SELECT2, '\b', ' ', '\r', '+', '-', 'h', 'H', 'x', 'u', 'l', 'r', 'd' };
                    b = kb[rnd(sizeof kb / sizeof *kb)];
                    if (rnd(4) == 0) b = '0' + rnd(10);
                    if (rnd(5) == 0) b |= MOD_CTRL;
                    if (rnd(5) == 0) b |= MOD_SHFT;
                    if (getenv("EVTRACE")) fprintf(stderr, "   key b=%d\n", b);
                    midend_process_key(me, x, y, b);
                } else if (k < 76) midend_process_key(me, 0, 0, 'u');      /* undo */
                else if (k < 80) midend_process_key(me, 0, 0, 'r');         /* redo */
                else if (k < 82) midend_restart_game(me);
                else if (k < 85) { if (g->can_solve) midend_solve(me); }
                else if (k < 91) midend_solve_step(me);
                else if (k < 93) { if (midend_can_format_as_text_now(me)) { char *t = midend_text_format(me); sfree(t); } }
                else if (k < 95) {
                    struct buf bb = { NULL, 0, 0 };
                    struct rd r;
                    midend_stop_anim(me);   /* midend_deserialise forgets a pending animation without freeing it */
                    midend_serialise(me, bwrite, &bb);
                    r.b = &bb; r.pos = 0;
                    { const char *er = midend_deserialise(me, bread, &r); if (er) { printf("%s: deserialise: %s\n", idbuf, er); } }
                    free(bb.p);
                    size_window(me, &w, &h);
                } else if (k < 96) { char *gid = midend_get_game_id(me); sfree(gid); }
                else if (k < 97) { midend_force_redraw(me); }
                else if (k < 98) { midend_timer(me, evdrag ? evdts[rnd(6)] : 0.05F); }
                else { midend_new_game(me); if (getenv("EVPREFS")) set_prefs_from(me, getenv("EVPREFS")); size_window(me, &w, &h); }
                midend_redraw(me);
                total++;
            }
        }
        sfree(pstr);
    }
    printf("evfuzz %s: %ld events, no crash%s\n", GAMENAME, total, getenv("EVCHECK") ? " (all drawing calls checked)" : "");
    if (getenv("EVCHECK")) printf("   %d drawing calls checked\n", chk_calls);
    midend_free(me);
    return 0;
}
