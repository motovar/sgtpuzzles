/*
 * minorfinder.c: "Minor Finder", a puzzle about graph minors.
 *
 * The puzzle shows a small graph (the minor, drawn with red points) and a big
 * graph (drawn with blue points).  You win when the big graph has been turned
 * into the small one, using the three operations that define a graph minor:
 *
 *  - contract an edge (its two end points are merged into one, which keeps
 *    the edges of both),
 *  - delete an edge,
 *  - delete a point together with all the edges that end in it.
 *
 * Points can also be moved around, to get a clear picture of the graph.
 *
 * The game is by Samuel Holderbach ("Minorensucher", from his bachelor
 * thesis, https://github.com/elsamuray7/Minorfinder); the generator of the
 * games below is his, and makes exactly the same games as before for the
 * sizes that it was made for.  What is new in this version:
 *
 *  - there is no fixed most number of points: the position of a game is
 *    kept as sets of points (arrays of bit masks, as many words as the graph
 *    needs), which makes every move cheap and makes it quick to check whether
 *    the big graph is the minor.  The minor can have any number of points
 *    (from 1; the special mode is for K5 and K3,3), and the big graph at
 *    least twice as many.  What is left of a limit is the memory that the
 *    generator needs for the edges (in proportion to the square of the
 *    points of the big graph), which is why that has at most 2000 points;
 *  - an exact solver replaces the brute force search of the first version.
 *    It looks for a division of the points into connected "branch sets", one
 *    for each point of the minor, such that two sets touch if the
 *    corresponding points of the minor are joined; it uses constraint
 *    propagation and prunes symmetric alternatives.  The work that it does
 *    is counted, so that for a big graph it gives up after about the same
 *    time as for a small one ("not found in time") and does not run on.  It
 *    serves Solve and "Show next step" (which first use the pieces that the
 *    generator made, and so are quick for any size as long as the moves
 *    are in keeping with them), and it says so if no solution can be found
 *    from the position that is on the screen;
 *  - the generator also checks that the game it has made can be solved;
 *  - the game description and the moves are checked completely;
 *  - touch screens: the points are easy to hit, a tap and then a tap on a
 *    neighbouring point contracts the edge between them, a deletion is
 *    carried out when the finger or the mouse is let go on the thing that is
 *    going to be deleted, and the two graphs can be shown one above the other
 *    (a preference);
 *  - a status line tells how many points and edges the big graph has, and
 *    how many it needs to get down to.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <limits.h>

#include "puzzles.h"
#include "tree234.h"

/*
 * Sets of points.  A set is an array of words (bit masks), as many as the graph
 * needs: nw words for a graph of n points.  A point is in a set if its bit is
 * there, so there is no most number of points.  (MF_WORD is another type of
 * word, for tests: with narrow words even a small graph needs several of them.)
 */
#ifndef MF_WORD
#define MF_WORD uint64_t
#endif
typedef MF_WORD word_t;

#define WORD_BITS ((int)(8 * sizeof(word_t)))

static int word_popcount(word_t x) { return __builtin_popcountll((unsigned long long)x); }
static int word_ctz(word_t x) { return __builtin_ctzll((unsigned long long)x); }

/* how many words a set of n points takes (one at least) */
static int set_words(int n)
{
    int w = (int)(((long)n + WORD_BITS - 1) / WORD_BITS);
    return w < 1 ? 1 : w;
}

static bool set_has(const word_t *s, int i)
{
    return (s[i / WORD_BITS] >> (i % WORD_BITS)) & 1;
}

static void set_add(word_t *s, int i)
{
    s[i / WORD_BITS] |= (word_t)((word_t)1 << (i % WORD_BITS));
}

static void set_del(word_t *s, int i)
{
    s[i / WORD_BITS] &= (word_t)~((word_t)1 << (i % WORD_BITS));
}

static void set_clear(word_t *d, int nw)
{
    memset(d, 0, (size_t)nw * sizeof(word_t));
}

static void set_copy(word_t *d, const word_t *s, int nw)
{
    memcpy(d, s, (size_t)nw * sizeof(word_t));
}

static void set_or(word_t *d, const word_t *a, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        d[i] |= a[i];
}

static void set_and(word_t *d, const word_t *a, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        d[i] &= a[i];
}

static void set_andnot(word_t *d, const word_t *a, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        d[i] &= (word_t)~a[i];
}

/* the points 0 to n - 1 */
static void set_fill(word_t *d, int n, int nw)
{
    int i;
    set_clear(d, nw);
    for (i = 0; i < n; i++)
        set_add(d, i);
}

static bool set_empty(const word_t *s, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        if (s[i])
            return false;
    return true;
}

static bool set_equal(const word_t *a, const word_t *b, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        if (a[i] != b[i])
            return false;
    return true;
}

/* is every point of a in b? */
static bool set_subset(const word_t *a, const word_t *b, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        if (a[i] & (word_t)~b[i])
            return false;
    return true;
}

/* do a and b have a point in common? */
static bool set_meet(const word_t *a, const word_t *b, int nw)
{
    int i;
    for (i = 0; i < nw; i++)
        if (a[i] & b[i])
            return true;
    return false;
}

static int set_count(const word_t *s, int nw)
{
    int i, n = 0;
    for (i = 0; i < nw; i++)
        n += word_popcount(s[i]);
    return n;
}

/* how many points a and b have in common */
static int set_count_and(const word_t *a, const word_t *b, int nw)
{
    int i, n = 0;
    for (i = 0; i < nw; i++)
        n += word_popcount((word_t)(a[i] & b[i]));
    return n;
}

/* the first point of the set that is i or later (or -1), to go through a set:
 * for (v = set_next(s, nw, 0); v >= 0; v = set_next(s, nw, v + 1)) */
static int set_next(const word_t *s, int nw, int i)
{
    int w = i / WORD_BITS;
    word_t x;

    if (w >= nw)
        return -1;
    x = (word_t)(s[w] & (word_t)((word_t)~(word_t)0 << (i % WORD_BITS)));
    for (;;) {
        if (x)
            return w * WORD_BITS + word_ctz(x);
        if (++w >= nw)
            return -1;
        x = s[w];
    }
}

static int set_first(const word_t *s, int nw)
{
    return set_next(s, nw, 0);
}

/*
 * The colours.  The first one is skipped when the night colours are made, as
 * in the other games.
 */
enum {
    COL_SYSBACKGROUND,
    COL_BACKGROUND,
    COL_OUTLINE,
    COL_BASEPOINT,
    COL_MINORPOINT,
    COL_DRAGPOINT,
    COL_DELPOINT,
    COL_HIDEPOINT,
    COL_POINTOUTLINE,
    COL_EDGE,
    COL_DELEDGE,
    COL_HIDEEDGE,
    COL_FLASH,
    COL_FLASH2,
    NCOLOURS
};

/* ----------------------------------------------------------------------
 * The parameters.
 */

enum {
    MODE_DEFAULT,                      /* the minor is a random graph */
    MODE_SPECIAL                       /* the minor is the K5 or the K3,3 */
};

struct game_params {
    int mode;
    int n_base;                        /* points of the big graph */
    int n_min;                         /* points of the minor */
};

static const struct game_params default_presets[] = {
    { MODE_DEFAULT, 15, 4 },
    { MODE_DEFAULT, 19, 5 },
    { MODE_DEFAULT, 23, 6 }
};

static const struct game_params special_presets[] = {
    { MODE_SPECIAL, 19, 5 },
    { MODE_SPECIAL, 23, 6 }
};

/*
 * What a game needs.  Every point of the minor is made of two points of the big
 * graph or more (the generator makes a piece of that many for it), so the big
 * graph needs at least twice as many points.  Apart from that the only limit is
 * the memory of the generator (it takes space in proportion to the square of the
 * number of points of the big graph: about 40 bytes for each pair).
 */
#define MAX_BASE_POINTS 2000
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)

static game_params *default_params(void)
{
    game_params *ret = snew(game_params);
    *ret = default_presets[0];
    return ret;
}

static struct preset_menu *game_preset_menu(void)
{
    char buf[80];
    int i;
    struct preset_menu *ret = preset_menu_new();

    for (i = 0; i < (int)lenof(default_presets); i++) {
        game_params *params = snew(game_params);
        *params = default_presets[i];
        sprintf(buf, "%d points, minor with %d", params->n_base, params->n_min);
        preset_menu_add_preset(ret, dupstr(buf), params);
    }
    for (i = 0; i < (int)lenof(special_presets); i++) {
        game_params *params = snew(game_params);
        *params = special_presets[i];
        sprintf(buf, "%d points, minor K%s", params->n_base,
                params->n_min == 5 ? "5" : "3,3");
        preset_menu_add_preset(ret, dupstr(buf), params);
    }
    return ret;
}

static void free_params(game_params *params)
{
    sfree(params);
}

static game_params *dup_params(const game_params *params)
{
    game_params *ret = snew(game_params);
    *ret = *params;                    /* structure copy */
    return ret;
}

/* A whole number (digits only): it stops growing at a hundred million, which
 * no game can have, and so the checks that come later see that it is too big. */
static bool parse_int(const char **p, int *out)
{
    long v = 0;
    int digits = 0;

    while (isdigit((unsigned char)**p)) {
        if (v < 100000000L)
            v = v * 10 + (**p - '0');
        (*p)++;
        digits++;
    }
    if (!digits)
        return false;
    *out = (int)v;
    return true;
}

static void decode_params(game_params *params, char const *string)
{
    const char *p = string;
    int mode, nb, nm;

    /* mode-basexminor, for example 0-15x4; anything else gives the default */
    if (parse_int(&p, &mode) && *p++ == '-' && parse_int(&p, &nb) &&
        *p++ == 'x' && parse_int(&p, &nm)) {
        params->mode = mode;
        params->n_base = nb;
        params->n_min = nm;
    } else {
        *params = default_presets[0];
    }
}

static char *encode_params(const game_params *params, bool full)
{
    char buf[80];
    sprintf(buf, "%d-%dx%d", params->mode, params->n_base, params->n_min);
    return dupstr(buf);
}

static config_item *game_configure(const game_params *params)
{
    config_item *ret = snewn(4, config_item);
    char buf[80];

    ret[0].name = "Minor";
    ret[0].type = C_CHOICES;
    ret[0].u.choices.choicenames = ":Random graph:K5 or K3,3";
    ret[0].u.choices.selected = params->mode;

    ret[1].name = "Points of the big graph";
    ret[1].type = C_STRING;
    sprintf(buf, "%d", params->n_base);
    ret[1].u.string.sval = dupstr(buf);

    ret[2].name = "Points of the minor";
    ret[2].type = C_STRING;
    sprintf(buf, "%d", params->n_min);
    ret[2].u.string.sval = dupstr(buf);

    ret[3].name = NULL;
    ret[3].type = C_END;
    return ret;
}

/* The number that was typed (a minus sign and spaces are allowed, other
 * things are not: they give 0, which no game has). */
static int config_int(const char *s)
{
    bool neg = false;
    int v = 0;

    while (*s == ' ')
        s++;
    if (*s == '-') {
        neg = true;
        s++;
    }
    if (!parse_int(&s, &v))
        return 0;
    while (*s == ' ')
        s++;
    if (*s)
        return 0;
    return neg ? -v : v;
}

static game_params *custom_params(const config_item *cfg)
{
    game_params *ret = snew(game_params);
    ret->mode = cfg[0].u.choices.selected;
    ret->n_base = config_int(cfg[1].u.string.sval);
    ret->n_min = config_int(cfg[2].u.string.sval);
    return ret;
}

static const char *validate_params(const game_params *params, bool full)
{
    switch (params->mode) {
      case MODE_DEFAULT:
        if (params->n_min < 1)
            return "The minor must have at least 1 point";
        break;
      case MODE_SPECIAL:
        if (params->n_min != 5 && params->n_min != 6)
            return "K5 has 5 points and K3,3 has 6: the minor must have 5 or 6 points";
        break;
      default:
        return "Unknown kind of minor";
    }
    if (params->n_base > MAX_BASE_POINTS)
        return "The big graph can have " STRINGIFY(MAX_BASE_POINTS) " points at the most "
               "(the generator needs memory in proportion to the square of that number)";
    if ((long)params->n_base < 2L * params->n_min)
        return "The big graph must have at least twice as many points as the minor";
    return NULL;
}

/* ----------------------------------------------------------------------
 * The graphs and the state of the game.
 *
 * Points are numbered, and the points of a graph that are still there are a
 * set; the edges are an adjacency matrix of sets.  The coordinates of the points
 * are whole numbers in units of which COORDUNIT make a "cell", and a graph of
 * n points lives on a board of n + 2 cells by n + 2 cells, with a margin of one
 * cell.
 */

#define POINTRADIUS 5
#define COORDMARGIN 1
#define COORDLIMIT(n) ((n) + (2 * COORDMARGIN))
#define COORDUNIT 16

/* A graph with room for n points: the points that are there, then the edges of
 * point 0, of point 1 and so on (every one a set of nw words). */
struct bgraph {
    int n, nw;
    word_t *w;
};
typedef struct bgraph bgraph;

#define BG_ALIVE(g) ((g)->w)
#define BG_ROWS(g) ((g)->w + (g)->nw)
#define BG_ADJ(g, v) ((g)->w + (size_t)((v) + 1) * (g)->nw)

/* the number of words, the number of points, the sets: row v of adj, nw words each */
#define ROW(adj, nw, v) ((adj) + (size_t)(v) * (nw))

static void bg_init(bgraph *g, int n)
{
    g->n = n;
    g->nw = set_words(n);
    g->w = snewn((size_t)(n + 1) * g->nw, word_t);
    memset(g->w, 0, (size_t)(n + 1) * g->nw * sizeof(word_t));
}

static void bg_free(bgraph *g)
{
    sfree(g->w);
    g->w = NULL;
}

/* d is a graph that is not made yet */
static void bg_dup(bgraph *d, const bgraph *s)
{
    d->n = s->n;
    d->nw = s->nw;
    d->w = snewn((size_t)(s->n + 1) * s->nw, word_t);
    memcpy(d->w, s->w, (size_t)(s->n + 1) * s->nw * sizeof(word_t));
}

static bool bg_equal(const bgraph *a, const bgraph *b)
{
    return a->n == b->n &&
        !memcmp(a->w, b->w, (size_t)(a->n + 1) * a->nw * sizeof(word_t));
}

static int bg_points(const bgraph *g)
{
    return set_count(BG_ALIVE(g), g->nw);
}

static int bg_edges(const bgraph *g)
{
    int v, n = 0;
    for (v = set_first(BG_ALIVE(g), g->nw); v >= 0;
         v = set_next(BG_ALIVE(g), g->nw, v + 1))
        n += set_count(BG_ADJ(g, v), g->nw);
    return n / 2;
}

static void bg_delete_edge(bgraph *g, int a, int b)
{
    set_del(BG_ADJ(g, a), b);
    set_del(BG_ADJ(g, b), a);
}

static void bg_delete_vertex(bgraph *g, int v)
{
    word_t *av = BG_ADJ(g, v);
    int w;
    for (w = set_first(av, g->nw); w >= 0; w = set_next(av, g->nw, w + 1))
        set_del(BG_ADJ(g, w), v);
    set_clear(av, g->nw);
    set_del(BG_ALIVE(g), v);
}

/* Merge rec into dom; the edges of rec go to dom (but no loops, no doubles). */
static void bg_contract(bgraph *g, int dom, int rec)
{
    word_t *ar = BG_ADJ(g, rec), *ad = BG_ADJ(g, dom);
    int w;
    for (w = set_first(ar, g->nw); w >= 0; w = set_next(ar, g->nw, w + 1)) {
        set_del(BG_ADJ(g, w), rec);
        if (w != dom) {
            set_add(BG_ADJ(g, w), dom);
            set_add(ad, w);
        }
    }
    set_clear(ar, g->nw);
    set_del(BG_ALIVE(g), rec);
}

/* What does not change in a game, and is shared by all of its states. */
struct shared {
    int refcount;
    int n_base, n_min;
    int kw;                            /* the words of a set of points of the minor */
    long *mx, *my;                     /* the points of the minor */
    word_t *madj;                      /* the edges of the minor: n_min sets of kw words */
    int nmedges;
    int *piece;                        /* the piece of the generator that each point of the big graph is of (a point of the minor), or -1 */
    /* for the check whether the big graph is the minor (see bg_is_minor) */
    uint64_t *mcol, *mcol_sorted;      /* the colours of the points of the minor, as they are and sorted */
    int *mord;                         /* the order in which the points of the minor are taken */
    /* what "Show next step" has found, for the graph that it was found for */
    bool hint_valid;
    bgraph hint_g;
    int *hint_lab;
};

#define MADJ(sh, i) ((sh)->madj + (size_t)(i) * (sh)->kw)

struct game_state {
    game_params params;
    struct shared *sh;
    bgraph g;                          /* the big graph as it is now */
    long *x, *y;                       /* where its points are */
    bool solved, cheated;
};

/*
 * Is the graph the minor?  (Is there a bijection of the points that keeps
 * the edges and the non-edges?)  The graphs are first told apart as far as
 * possible by colours: a point has the colour of its degree, and then again
 * and again a colour that is made of its own colour and those of its
 * neighbours (the same function for every graph, so that the colours of
 * two graphs can be compared).  Graphs that have not the same colours are not the
 * same; a point of the minor can only go to a point of the same colour, and
 * as these are mostly all different the search is short.  (It would be
 * long for graphs that colours cannot tell apart and that are not the same, a
 * thing which is not made by anything in this game.)
 */
#define REFINE_ROUNDS 5

static uint64_t mix64(uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

/* the colours (col[v] for a point v of alive) of a graph of n points with the edges rows */
static void iso_colours(const word_t *alive, const word_t *rows, int nw, int n,
                        uint64_t *col)
{
    uint64_t *tmp = snewn(n > 0 ? n : 1, uint64_t);
    int v, u, r;

    for (v = set_first(alive, nw); v >= 0; v = set_next(alive, nw, v + 1))
        col[v] = (uint64_t)set_count(ROW(rows, nw, v), nw);
    for (r = 0; r < REFINE_ROUNDS; r++) {
        for (v = set_first(alive, nw); v >= 0; v = set_next(alive, nw, v + 1)) {
            const word_t *av = ROW(rows, nw, v);
            uint64_t sum = 0;
            for (u = set_first(av, nw); u >= 0; u = set_next(av, nw, u + 1))
                sum += mix64(col[u]);
            tmp[v] = mix64(col[v] * 0x100000001b3ULL + sum);
        }
        for (v = set_first(alive, nw); v >= 0; v = set_next(alive, nw, v + 1))
            col[v] = tmp[v];
    }
    sfree(tmp);
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* what the check needs to know about the minor: colours, and the order for the search */
static void shared_prepare(struct shared *sh)
{
    int k = sh->n_min, kw = sh->kw, i, j, pos;
    word_t *all = snewn(kw, word_t);
    int *cs = snewn(k, int), *deg = snewn(k, int), *conn = snewn(k, int);
    bool *placed = snewn(k, bool);

    set_fill(all, k, kw);
    sh->mcol = snewn(k, uint64_t);
    sh->mcol_sorted = snewn(k, uint64_t);
    sh->mord = snewn(k, int);
    iso_colours(all, sh->madj, kw, k, sh->mcol);
    memcpy(sh->mcol_sorted, sh->mcol, (size_t)k * sizeof(uint64_t));
    qsort(sh->mcol_sorted, k, sizeof(uint64_t), cmp_u64);
    for (i = 0; i < k; i++) {
        cs[i] = 0;
        for (j = 0; j < k; j++)
            if (sh->mcol[j] == sh->mcol[i])
                cs[i]++;
        deg[i] = set_count(MADJ(sh, i), kw);
        conn[i] = 0;
        placed[i] = false;
    }
    /* the points with the fewest of their colour first, and of those the ones
     * that are joined to the points that are taken already */
    for (pos = 0; pos < k; pos++) {
        int best = -1;
        for (j = 0; j < k; j++) {
            if (placed[j])
                continue;
            if (best < 0 || cs[j] < cs[best] ||
                (cs[j] == cs[best] && (conn[j] > conn[best] ||
                 (conn[j] == conn[best] && deg[j] > deg[best]))))
                best = j;
        }
        sh->mord[pos] = best;
        placed[best] = true;
        for (j = set_first(MADJ(sh, best), kw); j >= 0;
             j = set_next(MADJ(sh, best), kw, j + 1))
            conn[j]++;
    }
    sfree(all);
    sfree(cs);
    sfree(deg);
    sfree(conn);
    sfree(placed);
}

struct iso {
    const bgraph *g;
    const struct shared *sh;
    int k;
    const int *vs;                     /* the points of the graph */
    const uint64_t *cg;                /* their colours (by the number of the point) */
    int *img;                          /* where the points of the minor have gone: an index in vs */
    bool *used;
};

static bool iso_search(struct iso *I, int pos)
{
    const bgraph *g = I->g;
    int c, i, k = I->k, j;

    if (pos == k)
        return true;
    j = I->sh->mord[pos];
    for (c = 0; c < k; c++) {
        bool ok = true;
        if (I->used[c] || I->cg[I->vs[c]] != I->sh->mcol[j])
            continue;
        for (i = 0; i < pos && ok; i++) {
            int jj = I->sh->mord[i];
            if (set_has(BG_ADJ(g, I->vs[c]), I->vs[I->img[jj]]) !=
                set_has(MADJ(I->sh, j), jj))
                ok = false;
        }
        if (!ok)
            continue;
        I->img[j] = c;
        I->used[c] = true;
        if (iso_search(I, pos + 1))
            return true;
        I->used[c] = false;
    }
    return false;
}

static bool bg_is_minor(const bgraph *g, const struct shared *sh)
{
    struct iso I;
    int k = sh->n_min, i, v, n = 0;
    uint64_t *cg, *sorted;
    int *vs;
    bool ret = false;

    if (bg_points(g) != k)
        return false;
    cg = snewn(g->n > 0 ? g->n : 1, uint64_t);
    sorted = snewn(k, uint64_t);
    iso_colours(BG_ALIVE(g), BG_ROWS(g), g->nw, g->n, cg);
    vs = snewn(k, int);
    I.vs = vs;
    for (v = set_first(BG_ALIVE(g), g->nw); v >= 0;
         v = set_next(BG_ALIVE(g), g->nw, v + 1)) {
        vs[n] = v;
        sorted[n++] = cg[v];
    }
    qsort(sorted, k, sizeof(uint64_t), cmp_u64);
    if (!memcmp(sorted, sh->mcol_sorted, (size_t)k * sizeof(uint64_t))) {
        I.g = g;
        I.sh = sh;
        I.k = k;
        I.cg = cg;
        I.img = snewn(k, int);
        I.used = snewn(k, bool);
        for (i = 0; i < k; i++)
            I.used[i] = false;
        ret = iso_search(&I, 0);
        sfree(I.img);
        sfree(I.used);
    }
    sfree(vs);
    sfree(cg);
    sfree(sorted);
    return ret;
}

/* ---- the description of a game ----
 *
 * The description has five parts, each of which ends in a semicolon:
 *
 *   the points of the minor:   index-degree-x-y,index-degree-x-y,...;
 *   the edges of the minor:    a-b,a-b,...;
 *   the points of the big graph, and then its edges, the same way;
 *   the sizes of the pieces that the generator made the big graph of, one
 *   piece for each point of the minor:   index-size,index-size,...;
 *
 * (the generator makes a piece for each point of the minor, joins the pieces
 * as the minor says, adds some points, and then some more edges).  A graph
 * without edges has nothing before the semicolon of its edges.
 */

static bool scan_num(const char **p, long maxv, long *out)
{
    const char *q = *p;
    long v = 0;
    int digits = 0;

    while (isdigit((unsigned char)*q)) {
        if (++digits > 9)
            return false;
        v = v * 10 + (*q++ - '0');
    }
    if (!digits || v > maxv)
        return false;
    *p = q;
    *out = v;
    return true;
}

static bool scan_char(const char **p, char c)
{
    if (**p != c)
        return false;
    (*p)++;
    return true;
}

/* the separator after an item: ',' if more items follow, ';' after the last */
static bool scan_sep(const char **p, bool last)
{
    return scan_char(p, last ? ';' : ',');
}

static const char *scan_points(const char **p, int n, long lo, long hi,
                               long *xs, long *ys, int *degs)
{
    int i;
    bool *seen = snewn(n, bool);
    const char *err = NULL;

    for (i = 0; i < n; i++)
        seen[i] = false;
    for (i = 0; i < n && !err; i++) {
        long idx, deg, x, y;
        if (!scan_num(p, n - 1, &idx))
            err = "Point index out of range in game description";
        else if (seen[idx])
            err = "Point index repeated in game description";
        else {
            seen[idx] = true;
            if (!scan_char(p, '-') || !scan_num(p, n - 1, &deg))
                err = "Bad degree of a point in game description";
            else if (!scan_char(p, '-') || !scan_num(p, hi, &x) || x < lo)
                err = "X-coordinate out of range in game description";
            else if (!scan_char(p, '-') || !scan_num(p, hi, &y) || y < lo)
                err = "Y-coordinate out of range in game description";
            else if (!scan_sep(p, i == n - 1))
                err = "Expected ',' or ';' after a point in game description";
            else {
                xs[idx] = x;
                ys[idx] = y;
                degs[idx] = (int)deg;
            }
        }
    }
    sfree(seen);
    return err;
}

/* the edges of a graph of n points go into adj (rows of nw words) */
static const char *scan_edges(const char **p, int n, word_t *adj, int nw, int *nedges)
{
    *nedges = 0;
    if (scan_char(p, ';'))
        return NULL;                   /* no edges */
    for (;;) {
        long a, b;
        if (!scan_num(p, n - 1, &a))
            return "Edge end point out of range in game description";
        if (!scan_char(p, '-') || !scan_num(p, n - 1, &b))
            return "Edge end point out of range in game description";
        if (a == b)
            return "An edge from a point to itself in game description";
        if (set_has(ROW(adj, nw, a), (int)b))
            return "Edge repeated in game description";
        set_add(ROW(adj, nw, a), (int)b);
        set_add(ROW(adj, nw, b), (int)a);
        (*nedges)++;
        if (scan_char(p, ';'))
            break;
        if (!scan_char(p, ','))
            return "Expected ',' or ';' after an edge in game description";
    }
    return NULL;
}

/*
 * Read a description.  On success, *out is a new state (unless out is NULL)
 * and subsizes (unless NULL, else room for n_min numbers) the sizes of the pieces.
 */
static const char *parse_desc(const game_params *params, const char *desc,
                              game_state **out, int *subsizes)
{
    const char *p = desc;
    const char *err = NULL;
    int nb = params->n_base, nm = params->n_min, i;
    long lim, mar = COORDMARGIN * COORDUNIT;
    int nbw, nmw;
    long *mx, *my, *bx, *by;
    int *mdeg, *bdeg, *sizes, mnedges, bnedges, total = 0;
    word_t *madj, *badj;
    bool *seen;

    if (nb < 1 || nb > MAX_BASE_POINTS || nm < 1 || nm > nb)
        return "Invalid parameters";
    lim = COORDLIMIT(nb) * COORDUNIT - COORDMARGIN * COORDUNIT;
    nbw = set_words(nb);
    nmw = set_words(nm);

    mx = snewn(nm, long);
    my = snewn(nm, long);
    bx = snewn(nb, long);
    by = snewn(nb, long);
    mdeg = snewn(nm, int);
    bdeg = snewn(nb, int);
    sizes = snewn(nm, int);
    seen = snewn(nm, bool);
    madj = snewn((size_t)nm * nmw, word_t);
    badj = snewn((size_t)nb * nbw, word_t);
    memset(madj, 0, (size_t)nm * nmw * sizeof(word_t));
    memset(badj, 0, (size_t)nb * nbw * sizeof(word_t));
    for (i = 0; i < nm; i++)
        seen[i] = false;

    if ((err = scan_points(&p, nm, mar, lim, mx, my, mdeg)) != NULL)
        goto done;
    if ((err = scan_edges(&p, nm, madj, nmw, &mnedges)) != NULL)
        goto done;
    if ((err = scan_points(&p, nb, mar, lim, bx, by, bdeg)) != NULL)
        goto done;
    if ((err = scan_edges(&p, nb, badj, nbw, &bnedges)) != NULL)
        goto done;
    for (i = 0; i < nm; i++) {
        long idx, size;
        if (!scan_num(&p, nm - 1, &idx)) {
            err = "Subgraph index out of range in game description";
            goto done;
        }
        if (seen[idx]) {
            err = "Subgraph index repeated in game description";
            goto done;
        }
        seen[idx] = true;
        if (!scan_char(&p, '-') || !scan_num(&p, nb, &size)) {
            err = "Subgraph size out of range in game description";
            goto done;
        }
        if (!scan_sep(&p, i == nm - 1)) {
            err = "Expected ',' or ';' after a subgraph size in game description";
            goto done;
        }
        sizes[idx] = (int)size;
        total += (int)size;
    }
    if (*p) {
        err = "Unexpected text at the end of the game description";
        goto done;
    }
    if (total > nb) {
        err = "The subgraphs are bigger than the graph in game description";
        goto done;
    }
    for (i = 0; i < nm; i++)
        if (mdeg[i] != set_count(ROW(madj, nmw, i), nmw)) {
            err = "Degree of a point of the minor does not match its edges";
            goto done;
        }
    for (i = 0; i < nb; i++)
        if (bdeg[i] != set_count(ROW(badj, nbw, i), nbw)) {
            err = "Degree of a point does not match its edges";
            goto done;
        }

    if (subsizes)
        for (i = 0; i < nm; i++)
            subsizes[i] = sizes[i];
    if (out) {
        game_state *s = snew(game_state);
        struct shared *sh = snew(struct shared);
        int v, off = 0;
        s->params = *params;
        s->sh = sh;
        sh->refcount = 1;
        sh->n_base = nb;
        sh->n_min = nm;
        sh->kw = nmw;
        sh->nmedges = mnedges;
        sh->mx = snewn(nm, long);
        sh->my = snewn(nm, long);
        sh->madj = snewn((size_t)nm * nmw, word_t);
        for (i = 0; i < nm; i++) {
            sh->mx[i] = mx[i];
            sh->my[i] = my[i];
        }
        memcpy(sh->madj, madj, (size_t)nm * nmw * sizeof(word_t));
        /* the pieces: the points of the big graph in the order of their numbers */
        sh->piece = snewn(nb, int);
        for (v = 0; v < nb; v++)
            sh->piece[v] = -1;
        for (i = 0; i < nm; i++) {
            for (v = off; v < off + sizes[i]; v++)
                sh->piece[v] = i;
            off += sizes[i];
        }
        shared_prepare(sh);
        sh->hint_valid = false;
        sh->hint_lab = snewn(nb, int);
        memset(&sh->hint_g, 0, sizeof(sh->hint_g));
        bg_init(&s->g, nb);
        s->x = snewn(nb, long);
        s->y = snewn(nb, long);
        set_fill(BG_ALIVE(&s->g), nb, s->g.nw);
        for (i = 0; i < nb; i++) {
            set_copy(BG_ADJ(&s->g, i), ROW(badj, nbw, i), nbw);
            s->x[i] = bx[i];
            s->y[i] = by[i];
        }
        s->solved = false;
        s->cheated = false;
        *out = s;
    }

  done:
    sfree(mx);
    sfree(my);
    sfree(bx);
    sfree(by);
    sfree(mdeg);
    sfree(bdeg);
    sfree(sizes);
    sfree(seen);
    sfree(madj);
    sfree(badj);
    return err;
}

static const char *validate_desc(const game_params *params, const char *desc)
{
    return parse_desc(params, desc, NULL, NULL);
}

static game_state *new_game(midend *me, const game_params *params,
                            const char *desc)
{
    game_state *s = NULL;
    const char *err = parse_desc(params, desc, &s, NULL);
    assert(!err);
    (void)err;
    return s;
}

static game_state *dup_game(const game_state *state)
{
    game_state *ret = snew(game_state);
    int n = state->params.n_base;
    *ret = *state;
    bg_dup(&ret->g, &state->g);
    ret->x = snewn(n, long);
    ret->y = snewn(n, long);
    memcpy(ret->x, state->x, (size_t)n * sizeof(long));
    memcpy(ret->y, state->y, (size_t)n * sizeof(long));
    ret->sh->refcount++;
    return ret;
}

static void free_game(game_state *state)
{
    struct shared *sh = state->sh;
    bg_free(&state->g);
    sfree(state->x);
    sfree(state->y);
    if (--sh->refcount <= 0) {
        if (sh->hint_valid)
            bg_free(&sh->hint_g);
        sfree(sh->hint_lab);
        sfree(sh->piece);
        sfree(sh->mcol);
        sfree(sh->mcol_sorted);
        sfree(sh->mord);
        sfree(sh->madj);
        sfree(sh->mx);
        sfree(sh->my);
        sfree(sh);
    }
    sfree(state);
}

/* ----------------------------------------------------------------------
 * The solver.
 *
 * H is a minor of the graph G if the points of G can be put in disjoint
 * "branch sets", one for each point of H, such that every branch set is
 * connected and two of the sets have an edge between them whenever the
 * corresponding points of H are joined.  (Contract every set to a point,
 * delete the points that are in no set and the edges that H does not have.)
 *
 * We look for such sets.  Every point gets a label, a point of H or "unused".
 * A point of a connected piece of G with a set in it can be given to a
 * neighbouring set, so only whole pieces of G are left out, and the search
 * labels every other point.  For each label, the set of the points that may
 * still get it is kept, and these sets are narrowed by
 *
 *  - connection: the points that have to get a label must be joined, by
 *    points that may get it;
 *  - the edges of H: the sets of two joined points must be able to touch;
 *  - a piece of G is used or it is not.
 *
 * Then the search takes a point and tries its labels, and it only tries one
 * of the labels that are equivalent (the automorphisms of H that leave the
 * labels that are in use alone).
 */

/* out = the points that are joined to a point of the set (out is no set that is read) */
static void bg_nbrs(word_t *out, const word_t *adj, int nw, const word_t *set)
{
    int v;
    set_clear(out, nw);
    for (v = set_first(set, nw); v >= 0; v = set_next(set, nw, v + 1))
        set_or(out, ROW(adj, nw, v), nw);
}

/* c = the points of "within" that are joined to the point "seed" (which is in
 * it); scr is room for two sets */
static void bg_comp(word_t *c, const word_t *adj, int nw, const word_t *within,
                    int seed, word_t *scr)
{
    word_t *front = scr, *nb = scr + nw;

    set_clear(c, nw);
    set_add(c, seed);
    set_clear(front, nw);
    set_add(front, seed);
    for (;;) {
        bg_nbrs(nb, adj, nw, front);
        set_and(nb, within, nw);
        set_andnot(nb, c, nw);
        if (set_empty(nb, nw))
            break;
        set_or(c, nb, nw);
        set_copy(front, nb, nw);
    }
}

/*
 * The automorphisms of H (the ways to number its points again that keep its
 * edges) are listed, as many as is worth it: a few are enough to prune
 * with, and it is safe to know fewer of them (the search is only a little
 * longer then).  For the labels that are in use the automorphisms that leave
 * them alone decide which labels are the same; that is worked out when it is
 * asked for, and kept.
 */
#define AUTO_MAX 20000                 /* the most automorphisms that are kept */
#define AUTO_STEPS 2000000L            /* the most steps to look for them */

struct repent {
    word_t *key;                       /* the labels in use: kw words, or NULL if the entry is free */
    int *val;                          /* for every label the first one that is like it */
};

struct msolver {
    int k;                             /* points of the minor */
    int n, nw, kw;
    const bgraph *g;
    const word_t *adj;                 /* the edges of g */
    const word_t *alive;               /* its points */
    word_t *hadj;                      /* the edges of H: k sets of kw words */
    int nhe;                           /* the edges of H as pairs */
    int *hea, *heb;
    bool hconnected;
    int *hdeg;
    int nauto;
    int *autos;                        /* nauto permutations of k labels, one after the other */
    struct repent *reps;
    int nreps, repcap;
    long nodes, limit;                 /* the nodes that were tried, and the most that are */
    long work, work_limit;             /* the work that was done (see ms_nbrs), and the most that is */
    long run_end;                      /* the node at which this try is given up */
    bool limit_hit, cut;               /* ran into the limit; ran into the end of this try */
    unsigned rng;                      /* nonzero: break ties at random */
    int *lab;                          /* the result: a label, or -1 */
    const int *prefer;                 /* NULL, or for every point the label to try first (k: unused) */
    word_t *scr;                       /* room for the propagation */
    unsigned char *pflags;             /* and what it knows of each label (k flags) */
    word_t **lev;                      /* room for each level of the search */
    int nlev;
    int *tmpint;                       /* room for the search of the automorphisms */
};

#define HROW(S, i) ((S)->hadj + (size_t)(i) * (S)->kw)

static unsigned ms_rand(struct msolver *S)
{
    unsigned x = S->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return S->rng = x;
}

static void ms_find_autos(struct msolver *S, int *perm, bool *used, int pos,
                          long *steps, int *cap)
{
    int k = S->k, c, i;

    if (pos == k) {
        if (S->nauto >= *cap) {
            if (*cap >= AUTO_MAX)
                return;
            *cap *= 2;
            S->autos = sresize(S->autos, (size_t)*cap * k, int);
        }
        memcpy(S->autos + (size_t)S->nauto * k, perm, (size_t)k * sizeof(int));
        S->nauto++;
        return;
    }
    for (c = 0; c < k; c++) {
        bool ok = true;
        if (used[c] || S->hdeg[c] != S->hdeg[pos])
            continue;
        if (*steps <= 0 || S->nauto >= AUTO_MAX)
            return;
        for (i = 0; i < pos && ok; i++)
            if (set_has(HROW(S, pos), i) != set_has(HROW(S, c), perm[i]))
                ok = false;
        if (!ok)
            continue;
        (*steps)--;
        perm[pos] = c;
        used[c] = true;
        ms_find_autos(S, perm, used, pos + 1, steps, cap);
        used[c] = false;
    }
}

/* for the labels in use: for every label the first label that is like it (it
 * is the smallest that an automorphism which leaves the labels in use alone
 * makes of it) */
static const int *ms_rep(struct msolver *S, const word_t *used)
{
    int k = S->k, kw = S->kw, a, l, i;
    unsigned long long h = 1469598103934665603ULL;
    struct repent *e;
    int slot;

    for (i = 0; i < kw; i++) {
        h ^= (unsigned long long)used[i];
        h *= 1099511628211ULL;
    }
    slot = (int)(h % (unsigned long long)S->repcap);
    while (S->reps[slot].key) {
        if (!memcmp(S->reps[slot].key, used, (size_t)kw * sizeof(word_t)))
            return S->reps[slot].val;
        if (++slot == S->repcap)
            slot = 0;
    }
    if (2 * (S->nreps + 1) > S->repcap) {
        /* a bigger table, and all the entries into it again */
        struct repent *old = S->reps;
        int oldcap = S->repcap, j;
        S->repcap *= 2;
        S->reps = snewn(S->repcap, struct repent);
        for (j = 0; j < S->repcap; j++)
            S->reps[j].key = NULL;
        for (j = 0; j < oldcap; j++) {
            unsigned long long hh = 1469598103934665603ULL;
            int sl;
            if (!old[j].key)
                continue;
            for (i = 0; i < kw; i++) {
                hh ^= (unsigned long long)old[j].key[i];
                hh *= 1099511628211ULL;
            }
            sl = (int)(hh % (unsigned long long)S->repcap);
            while (S->reps[sl].key)
                if (++sl == S->repcap)
                    sl = 0;
            S->reps[sl] = old[j];
        }
        sfree(old);
        return ms_rep(S, used);
    }
    e = &S->reps[slot];
    e->key = snewn(kw, word_t);
    memcpy(e->key, used, (size_t)kw * sizeof(word_t));
    e->val = snewn(k > 0 ? k : 1, int);
    for (l = 0; l < k; l++)
        e->val[l] = l;
    S->work += (long)S->nauto * (k + 1);
    for (a = 0; a < S->nauto; a++) {
        const int *perm = S->autos + (size_t)a * k;
        bool ok = true;
        for (i = set_first(used, kw); i >= 0 && ok; i = set_next(used, kw, i + 1))
            if (perm[i] != i)
                ok = false;
        if (!ok)
            continue;
        for (l = 0; l < k; l++)
            if (perm[l] < e->val[l])
                e->val[l] = perm[l];
    }
    S->nreps++;
    return e->val;
}

/* The words that the propagation needs. */
#define PS_COVER 0
#define PS_MUST 1
#define PS_UNUSED 2
#define PS_BAD 3
#define PS_ONE 4
#define PS_FORCED 5
#define PS_COMP 6
#define PS_BFS 7                       /* two sets */
#define PS_TWO 9
#define PS_NBRS 10                     /* k sets for the points that are joined to the set of a label,
                                        * and then k sets for the points that were settled on it */
#define PS_SETS(k) (PS_NBRS + 2 * (k) + 1)

/* What is known of a label while the sets are narrowed (so that what has not
 * changed is not worked out again): */
#define PF_NBRS 1                      /* the points joined to its set are not those of the set as it is */
#define PF_EDGES 2                     /* its set has changed since its edges in H were looked at */
#define PF_CONN 4                      /* its set has changed since it was looked at whether it is joined */
#define PF_ALL 7

/* Work is counted (in words that are handled), so that a search has a time that
 * is as long for all sizes and does not depend on the machine. */
static void ms_nbrs(struct msolver *S, word_t *out, const word_t *set)
{
    S->work += (long)S->nw * (set_count(set, S->nw) + 1);
    bg_nbrs(out, S->adj, S->nw, set);
}

static void ms_comp(struct msolver *S, word_t *c, const word_t *within, int seed, word_t *scr)
{
    bg_comp(c, S->adj, S->nw, within, seed, scr);
    S->work += (long)S->nw * (set_count(c, S->nw) + 2);
}

/* a (the label l) of the sets that are in M */
#define MSET(M, nw, l) ((M) + (size_t)(l) * (nw))

/* The sets of a level of the search: the "at least c masks" sets (k + 4 of them),
 * the forced points (k), the sets of the next try (k + 1), three more, the labels
 * in use (kw words) and two lists of k + 1 numbers. */
static size_t ms_level_words(const struct msolver *S)
{
    size_t k = (size_t)S->k, nw = (size_t)S->nw;
    return ((k + 4) + k + (k + 1) + 4) * nw + (size_t)S->kw +
        (2 * (k + 1) * sizeof(int) + sizeof(int) + sizeof(word_t) - 1) / sizeof(word_t);
}

/* the first place at or after p that is right for an int (with words that are
 * as wide as an int or wider it is p) */
static int *ms_ints(word_t *p)
{
    uintptr_t a = (uintptr_t)p;
    a = (a + sizeof(int) - 1) & ~(uintptr_t)(sizeof(int) - 1);
    return (int *)a;
}

/* limit: the nodes of the search that are allowed in all */
static void ms_init(struct msolver *S, const bgraph *g, const word_t *hadj,
                    int k, long limit)
{
    int i, j, kw = set_words(k), nw = g->nw, cap, nh = 0;
    long steps;
    int *perm;
    bool *used;
    word_t *seen, *nb;

    memset(S, 0, sizeof(*S));
    S->k = k;
    S->n = g->n;
    S->nw = nw;
    S->kw = kw;
    S->g = g;
    S->adj = BG_ROWS(g);
    S->alive = BG_ALIVE(g);
    S->hadj = snewn((size_t)(k > 0 ? k : 1) * kw, word_t);
    memcpy(S->hadj, hadj, (size_t)k * kw * sizeof(word_t));
    S->hdeg = snewn(k > 0 ? k : 1, int);
    for (i = 0; i < k; i++) {
        S->hdeg[i] = set_count(HROW(S, i), kw);
        nh += S->hdeg[i];
    }
    S->hea = snewn(nh / 2 + 1, int);
    S->heb = snewn(nh / 2 + 1, int);
    for (i = 0; i < k; i++)
        for (j = i + 1; j < k; j++)
            if (set_has(HROW(S, i), j)) {
                S->hea[S->nhe] = i;
                S->heb[S->nhe++] = j;
            }
    /* is H in one piece? */
    seen = snewn(kw, word_t);
    nb = snewn(kw, word_t);
    set_clear(seen, kw);
    if (k)
        set_add(seen, 0);
    for (;;) {
        bool grew = false;
        set_clear(nb, kw);
        for (i = set_first(seen, kw); i >= 0; i = set_next(seen, kw, i + 1))
            set_or(nb, HROW(S, i), kw);
        for (i = 0; i < kw; i++)
            if (nb[i] & (word_t)~seen[i])
                grew = true;
        if (!grew)
            break;
        set_or(seen, nb, kw);
    }
    set_fill(nb, k, kw);
    S->hconnected = set_equal(seen, nb, kw);
    sfree(seen);
    sfree(nb);

    /* its automorphisms */
    cap = 16;
    S->autos = snewn((size_t)cap * (k > 0 ? k : 1), int);
    perm = snewn(k > 0 ? k : 1, int);
    used = snewn(k > 0 ? k : 1, bool);
    for (i = 0; i < k; i++)
        used[i] = false;
    steps = AUTO_STEPS;
    ms_find_autos(S, perm, used, 0, &steps, &cap);
    sfree(perm);
    sfree(used);
    S->repcap = 64;
    S->reps = snewn(S->repcap, struct repent);
    for (i = 0; i < S->repcap; i++)
        S->reps[i].key = NULL;
    S->nreps = 0;

    S->limit = limit;
    S->work = 0;
    S->work_limit = LONG_MAX;
    S->lab = snewn(g->n > 0 ? g->n : 1, int);
    S->scr = snewn((size_t)PS_SETS(k) * nw, word_t);
    S->pflags = snewn(k > 0 ? k : 1, unsigned char);
    S->nlev = g->n + 2;
    S->lev = snewn(S->nlev, word_t *);
    for (i = 0; i < S->nlev; i++)
        S->lev[i] = NULL;
}

static void ms_free(struct msolver *S)
{
    int i;
    for (i = 0; i < S->repcap; i++)
        if (S->reps[i].key) {
            sfree(S->reps[i].key);
            sfree(S->reps[i].val);
        }
    sfree(S->reps);
    for (i = 0; i < S->nlev; i++)
        sfree(S->lev[i]);
    sfree(S->lev);
    sfree(S->pflags);
    sfree(S->scr);
    sfree(S->lab);
    sfree(S->autos);
    sfree(S->hea);
    sfree(S->heb);
    sfree(S->hdeg);
    sfree(S->hadj);
}

/* two = the points that are in two or more of the k + 1 sets (one: that are in one or more) */
static void ms_count2(const struct msolver *S, const word_t *M, word_t *one, word_t *two)
{
    int nw = S->nw, k = S->k, l, m;

    set_clear(one, nw);
    set_clear(two, nw);
    for (l = 0; l <= k; l++) {
        const word_t *Ml = MSET(M, nw, l);
        for (m = 0; m < nw; m++) {
            two[m] |= (word_t)(one[m] & Ml[m]);
            one[m] |= Ml[m];
        }
    }
}

/*
 * Narrow the sets (M[l] for the label l < k, M[k] for "unused") as far as
 * the rules above go.  Returns false if some point has no label left, or a
 * label no point, or the sets cannot be connected, or two cannot touch.
 *
 * The rules are used again and again until nothing changes.  What a rule
 * has worked out for a label (the points that are joined to its set, that it
 * is joined, that its edges in H are all right) is only worked out again when
 * the set of the label has changed, which is all that makes a difference.
 */
static bool ms_propagate(struct msolver *S, word_t *M)
{
    int nw = S->nw, k = S->k, l, e;
    word_t *sc = S->scr;
    word_t *cover = sc + PS_COVER * nw, *must_use = sc + PS_MUST * nw;
    word_t *unused_for_sure = sc + PS_UNUSED * nw, *bad = sc + PS_BAD * nw;
    word_t *one = sc + PS_ONE * nw, *two = sc + PS_TWO * nw, *forced = sc + PS_FORCED * nw;
    word_t *comp = sc + PS_COMP * nw, *bfs = sc + PS_BFS * nw;
    word_t *nbrs = sc + PS_NBRS * nw;
    word_t *prevf = nbrs + (size_t)k * nw;
    unsigned char *fl = S->pflags;
    bool changed, two_stale;

    for (l = 0; l < k; l++)
        fl[l] = PF_ALL;
    do {
        changed = false;
        S->work += (long)nw * (4 * (long)k + 16);
        set_clear(cover, nw);
        for (l = 0; l <= k; l++)
            set_or(cover, MSET(M, nw, l), nw);
        if (!set_subset(S->alive, cover, nw))
            return false;

        /* a piece of the graph is used as a whole, or not at all */
        set_copy(must_use, S->alive, nw);
        set_andnot(must_use, MSET(M, nw, k), nw);
        ms_nbrs(S, bad, must_use);
        set_and(bad, MSET(M, nw, k), nw);
        if (!set_empty(bad, nw)) {
            set_andnot(MSET(M, nw, k), bad, nw);
            changed = true;
        }
        set_copy(unused_for_sure, MSET(M, nw, k), nw);
        for (l = 0; l < k; l++)
            set_andnot(unused_for_sure, MSET(M, nw, l), nw);
        ms_nbrs(S, bad, unused_for_sure);
        for (l = 0; l < k; l++)
            if (set_meet(MSET(M, nw, l), bad, nw)) {
                set_andnot(MSET(M, nw, l), bad, nw);
                fl[l] = PF_ALL;
                changed = true;
            }

        /* the points that have to get a label l must be joined (the points
         * that only the label l can get are those that are in no other set:
         * of two or more sets is "two") */
        two_stale = true;
        for (l = 0; l < k; l++) {
            word_t *Ml = MSET(M, nw, l);
            if (set_empty(Ml, nw))
                return false;
            if (two_stale) {
                ms_count2(S, M, one, two);
                two_stale = false;
            }
            set_copy(forced, Ml, nw);
            set_andnot(forced, two, nw);
            if (set_empty(forced, nw))
                continue;
            if (!(fl[l] & PF_CONN) && set_equal(forced, prevf + (size_t)l * nw, nw))
                continue;
            ms_comp(S, comp, Ml, set_first(forced, nw), bfs);
            if (!set_subset(forced, comp, nw))
                return false;
            if (!set_equal(comp, Ml, nw)) {
                set_copy(Ml, comp, nw);
                fl[l] = PF_ALL;
                changed = true;
                two_stale = true;
            } else {
                set_copy(prevf + (size_t)l * nw, forced, nw);
                fl[l] &= (unsigned char)~PF_CONN;
            }
        }

        /* the sets of two points that are joined in H have to touch */
        for (e = 0; e < S->nhe; e++) {
            int a = S->hea[e], b = S->heb[e];
            if (!((fl[a] | fl[b]) & PF_EDGES))
                continue;
            if (fl[a] & PF_NBRS) {
                ms_nbrs(S, nbrs + (size_t)a * nw, MSET(M, nw, a));
                fl[a] &= (unsigned char)~PF_NBRS;
            }
            if (!set_meet(nbrs + (size_t)a * nw, MSET(M, nw, b), nw))
                return false;
        }
        for (l = 0; l < k; l++)
            fl[l] &= (unsigned char)~PF_EDGES;
    } while (changed);
    return true;
}

/* How the labels are tried on a point: the number is the order. */
static bool ms_search(struct msolver *S, int depth, const word_t *M)
{
    const word_t *adj = S->adj;
    int nw = S->nw, kw = S->kw, k = S->k, c, l, j, v, nc, i;
    long bests, score, mult;
    word_t *B, *ge, *forced, *M2, *others, *open, *cand, *det, *used;
    int *cl, *cs;
    const int *rep;
    int m;

    if (S->nodes >= S->limit || S->work >= S->work_limit) {
        S->limit_hit = true;
        return false;
    }
    if (S->nodes >= S->run_end || depth >= S->nlev) {
        S->cut = true;
        return false;
    }
    S->nodes++;
    S->work += (long)nw * ((long)k * k / 2 + 8 * (long)k + 40);

    if (!S->lev[depth])
        S->lev[depth] = snewn(ms_level_words(S), word_t);
    B = S->lev[depth];
    ge = B;                                    /* k + 4 sets */
    forced = ge + (size_t)(k + 4) * nw;        /* k sets */
    M2 = forced + (size_t)k * nw;              /* k + 1 sets */
    others = M2 + (size_t)(k + 1) * nw;
    open = others + nw;
    cand = open + nw;
    det = cand + nw;
    used = det + nw;                           /* kw words */
    cl = ms_ints(used + kw);                   /* k + 1 numbers, and k + 1 more */
    cs = cl + (k + 1);

    /* ge[c]: the points that are in at least c of the sets */
    for (c = 0; c < k + 4; c++)
        set_clear(ge + (size_t)c * nw, nw);
    for (l = 0; l <= k; l++) {
        const word_t *Ml = MSET(M, nw, l);
        for (c = l + 1 < k + 1 ? l + 1 : k + 1; c >= 2; c--) {
            word_t *gc = ge + (size_t)c * nw;
            const word_t *gp = ge + (size_t)(c - 1) * nw;
            for (m = 0; m < nw; m++)
                gc[m] |= gp[m] & Ml[m];
        }
        set_or(ge + nw, Ml, nw);
    }
    set_copy(open, ge + (size_t)2 * nw, nw);
    if (set_empty(open, nw)) {
        for (v = 0; v < S->n; v++)
            S->lab[v] = -1;
        for (l = 0; l < k; l++) {
            const word_t *Ml = MSET(M, nw, l);
            for (v = set_first(Ml, nw); v >= 0; v = set_next(Ml, nw, v + 1))
                S->lab[v] = l;
        }
        return true;
    }

    /* the labels that have a point that can only get that label */
    set_clear(used, kw);
    for (l = 0; l < k; l++) {
        word_t *fl = forced + (size_t)l * nw;
        set_copy(fl, MSET(M, nw, l), nw);
        set_andnot(fl, open, nw);
        if (!set_empty(fl, nw))
            set_add(used, l);
    }

    /* the open point with the fewest labels, and of those the one with the
     * most points that are settled next to it */
    for (c = 2; c <= k + 1; c++) {
        const word_t *gc = ge + (size_t)c * nw, *gn = ge + (size_t)(c + 1) * nw;
        bool any = false;
        for (m = 0; m < nw; m++)
            if (gc[m] & (word_t)~gn[m])
                any = true;
        if (any)
            break;
    }
    set_copy(cand, ge + (size_t)c * nw, nw);
    set_andnot(cand, ge + (size_t)(c + 1) * nw, nw);
    set_copy(det, S->alive, nw);
    set_andnot(det, open, nw);
    v = -1;
    bests = -1;
    mult = S->n < 32 ? 32 : (long)S->n + 1;
    for (i = set_first(cand, nw); i >= 0; i = set_next(cand, nw, i + 1)) {
        const word_t *ai = ROW(adj, nw, i);
        score = set_count_and(ai, det, nw) * mult + set_count(ai, nw);
        if (S->rng)
            score = score * 8 + (long)(ms_rand(S) & 7);
        if (score > bests) {
            bests = score;
            v = i;
        }
    }

    /* the labels to try */
    rep = ms_rep(S, used);
    nc = 0;
    for (l = 0; l < k; l++) {
        if (!set_has(MSET(M, nw, l), v))
            continue;
        if (!set_has(used, l) && rep[l] != l)
            continue;
        cl[nc] = l;
        if (set_has(used, l)) {
            int nbc = set_count_and(ROW(adj, nw, v), forced + (size_t)l * nw, nw);
            cs[nc] = nbc ? 1000 + nbc : 1;
        } else {
            cs[nc] = 500;
        }
        if (S->prefer && S->prefer[v] == l)
            cs[nc] += 100000;
        nc++;
    }
    if (set_has(MSET(M, nw, k), v)) {
        cl[nc] = k;
        cs[nc] = S->prefer && S->prefer[v] == k ? 100000 : 0;
        nc++;
    }
    for (i = 1; i < nc; i++) {         /* insertion sort, best first */
        int tl = cl[i], ts = cs[i];
        for (j = i - 1; j >= 0 && cs[j] < ts; j--) {
            cl[j + 1] = cl[j];
            cs[j + 1] = cs[j];
        }
        cl[j + 1] = tl;
        cs[j + 1] = ts;
    }

    for (i = 0; i < nc; i++) {
        for (j = 0; j <= k; j++) {
            word_t *dst = MSET(M2, nw, j);
            set_copy(dst, MSET(M, nw, j), nw);
            if (j != cl[i])
                set_del(dst, v);
        }
        if (ms_propagate(S, M2) && ms_search(S, depth + 1, M2))
            return true;
        if (S->limit_hit || S->cut)
            return false;
    }
    return false;
}

/* One try.  1: the labels are in S->lab;  0: there is no way;  -1: gave up
 * (S->cut or S->limit_hit tell why) */
static int ms_solve_once(struct msolver *S)
{
    int k = S->k, nw = S->nw, i, nc = 0, hedges = S->nhe, ret = 0, l;
    word_t *M = snewn((size_t)(k + 1) * nw, word_t);
    word_t *rest = snewn(nw, word_t), *comp = snewn(nw, word_t), *bfs = snewn(2 * (size_t)nw, word_t);
    word_t *comps = NULL;
    int *csize = NULL, v;

    if (bg_points(S->g) < k || bg_edges(S->g) < hedges) {
        ret = 0;
        goto done;
    }

    if (S->hconnected) {
        /* all of the minor is in one piece of the graph: try the pieces,
         * the biggest first */
        comps = snewn((size_t)(S->n / (k > 0 ? k : 1) + 1) * nw, word_t);
        csize = snewn(S->n / (k > 0 ? k : 1) + 1, int);
        set_copy(rest, S->alive, nw);
        while (!set_empty(rest, nw)) {
            int edges = 0, size;
            bg_comp(comp, S->adj, nw, S->alive, set_first(rest, nw), bfs);
            set_andnot(rest, comp, nw);
            for (v = set_first(comp, nw); v >= 0; v = set_next(comp, nw, v + 1))
                edges += set_count(ROW(S->adj, nw, v), nw);
            size = set_count(comp, nw);
            if (size >= k && edges / 2 >= hedges) {
                set_copy(comps + (size_t)nc * nw, comp, nw);
                csize[nc++] = size;
            }
        }
        for (i = 1; i < nc; i++) {
            int ts = csize[i], j;
            word_t *tc = snewn(nw, word_t);
            set_copy(tc, comps + (size_t)i * nw, nw);
            for (j = i - 1; j >= 0 && csize[j] < ts; j--) {
                set_copy(comps + (size_t)(j + 1) * nw, comps + (size_t)j * nw, nw);
                csize[j + 1] = csize[j];
            }
            set_copy(comps + (size_t)(j + 1) * nw, tc, nw);
            csize[j + 1] = ts;
            sfree(tc);
        }
        for (i = 0; i < nc; i++) {
            for (l = 0; l < k; l++)
                set_copy(MSET(M, nw, l), comps + (size_t)i * nw, nw);
            set_copy(MSET(M, nw, k), S->alive, nw);
            set_andnot(MSET(M, nw, k), comps + (size_t)i * nw, nw);
            if (ms_propagate(S, M) && ms_search(S, 0, M)) {
                ret = 1;
                goto done;
            }
            if (S->limit_hit || S->cut) {
                ret = -1;
                goto done;
            }
        }
        ret = 0;
    } else {
        for (l = 0; l <= k; l++)
            set_copy(MSET(M, nw, l), S->alive, nw);
        if (ms_propagate(S, M) && ms_search(S, 0, M))
            ret = 1;
        else
            ret = S->limit_hit || S->cut ? -1 : 0;
    }
  done:
    sfree(M);
    sfree(rest);
    sfree(comp);
    sfree(bfs);
    sfree(comps);
    sfree(csize);
    return ret;
}

/*
 * The search can get lost in a bad corner for a long time, so a try is given
 * up after a number of nodes, and the search is started again with the ties
 * broken in another way and twice as many nodes to use (so that a search that
 * has to go through everything still gets there).  Returns 1: the labels are
 * in S->lab;  0: there is no way;  -1: gave up, S->limit nodes were not enough.
 */
enum { FIRST_TRY = 20000 };

static int ms_solve(struct msolver *S)
{
    long budget = FIRST_TRY;
    int round = 0;

    for (;;) {
        int rc;
        S->cut = false;
        S->rng = round ? 2463534242u + 0x9e3779b9u * (unsigned)round : 0;
        S->run_end = S->limit - S->nodes < budget ? S->limit : S->nodes + budget;
        rc = ms_solve_once(S);
        if (rc >= 0)
            return rc;
        if (S->limit_hit)
            return -1;
        budget *= 2;
        round++;
    }
}

/* Is lab[] (a label for each point of g, or -1) a way to the minor? */
static bool model_valid(const bgraph *g, const word_t *hadj, int k, const int *lab)
{
    int nw = g->nw, kw = set_words(k), v, i, j;
    word_t *part = snewn((size_t)(k > 0 ? k : 1) * nw, word_t);
    word_t *comp = snewn(nw, word_t), *nb = snewn(nw, word_t);
    word_t *bfs = snewn(2 * (size_t)nw, word_t);
    bool ok = true;

    memset(part, 0, (size_t)(k > 0 ? k : 1) * nw * sizeof(word_t));
    for (v = set_first(BG_ALIVE(g), nw); v >= 0 && ok;
         v = set_next(BG_ALIVE(g), nw, v + 1)) {
        if (lab[v] >= k)
            ok = false;
        else if (lab[v] >= 0)
            set_add(ROW(part, nw, lab[v]), v);
    }
    for (i = 0; i < k && ok; i++) {
        word_t *pi = ROW(part, nw, i);
        if (set_empty(pi, nw)) {
            ok = false;
            break;
        }
        bg_comp(comp, BG_ROWS(g), nw, pi, set_first(pi, nw), bfs);
        if (!set_equal(comp, pi, nw)) {
            ok = false;
            break;
        }
        bg_nbrs(nb, BG_ROWS(g), nw, pi);
        for (j = i + 1; j < k; j++)
            if (set_has(ROW(hadj, kw, i), j) && !set_meet(nb, ROW(part, nw, j), nw)) {
                ok = false;
                break;
            }
    }
    sfree(part);
    sfree(comp);
    sfree(nb);
    sfree(bfs);
    return ok;
}

/*
 * From a model to moves.  The unused points are deleted; the sets are
 * contracted to a point each (the leaves of a spanning tree first, so that
 * the edge that is contracted is always there), and then the edges that the
 * minor does not have are deleted.
 */

struct plan {
    int n, cap;
    char *kind;                        /* 'v' delete a point, 'c' contract, 'e' delete an edge */
    int *a, *b;
    int *root;                         /* the point that is left of each set */
};

/* Give up the points that no set needs. */
static void prune_model(const bgraph *g, const word_t *hadj, int k, int *lab)
{
    int nw = g->nw, kw = set_words(k), n = g->n;
    word_t *part = snewn((size_t)(k > 0 ? k : 1) * nw, word_t);
    word_t *rest = snewn(nw, word_t), *comp = snewn(nw, word_t), *nb = snewn(nw, word_t);
    word_t *bfs = snewn(2 * (size_t)nw, word_t);
    bool progress;
    int v;

    memset(part, 0, (size_t)(k > 0 ? k : 1) * nw * sizeof(word_t));
    for (v = 0; v < n; v++)
        if (set_has(BG_ALIVE(g), v) && lab[v] >= 0)
            set_add(ROW(part, nw, lab[v]), v);
    do {
        int j;
        progress = false;
        for (v = n - 1; v >= 0; v--) {
            int l = lab[v];
            bool ok = true;
            if (!set_has(BG_ALIVE(g), v) || l < 0)
                continue;
            set_copy(rest, ROW(part, nw, l), nw);
            set_del(rest, v);
            if (set_empty(rest, nw))
                continue;
            bg_comp(comp, BG_ROWS(g), nw, rest, set_first(rest, nw), bfs);
            if (!set_equal(comp, rest, nw))
                continue;
            bg_nbrs(nb, BG_ROWS(g), nw, rest);
            for (j = 0; j < k && ok; j++) {
                if (j == l || !set_has(ROW(hadj, kw, l), j))
                    continue;
                if (!set_meet(nb, ROW(part, nw, j), nw))
                    ok = false;
            }
            if (ok) {
                set_del(ROW(part, nw, l), v);
                lab[v] = -1;
                progress = true;
            }
        }
    } while (progress);
    sfree(part);
    sfree(rest);
    sfree(comp);
    sfree(nb);
    sfree(bfs);
}

static void plan_free(struct plan *pl)
{
    sfree(pl->kind);
    sfree(pl->a);
    sfree(pl->b);
    sfree(pl->root);
}

static bool make_plan(const bgraph *g, const word_t *hadj, int k, int *lab,
                      struct plan *pl)
{
    bgraph sim;
    int n = g->n, nw = g->nw, kw = set_words(k);
    int v, l, i, j;
    word_t *part = snewn(nw, word_t), *seen = snewn(nw, word_t), *nb = snewn(nw, word_t);
    word_t *roots = snewn(nw, word_t);
    int *order = snewn(n > 0 ? n : 1, int), *parent = snewn(n > 0 ? n : 1, int);
    bool ok = false;

    /* the steps that there can be: points to delete, edges to contract, and
     * edges between the sets to delete */
    pl->n = 0;
    pl->cap = 2 * n + (int)((long)k * (k - 1) / 2) + 8;
    pl->kind = snewn(pl->cap, char);
    pl->a = snewn(pl->cap, int);
    pl->b = snewn(pl->cap, int);
    pl->root = snewn(k > 0 ? k : 1, int);

    bg_dup(&sim, g);
    prune_model(g, hadj, k, lab);
    for (v = 0; v < n; v++)
        if (set_has(BG_ALIVE(g), v) && lab[v] < 0) {
            pl->kind[pl->n] = 'v';
            pl->a[pl->n] = v;
            pl->b[pl->n++] = -1;
            bg_delete_vertex(&sim, v);
        }
    for (l = 0; l < k; l++) {
        int no = 0, root = -1, best = -1;
        set_clear(part, nw);
        for (v = 0; v < n; v++)
            if (set_has(BG_ALIVE(g), v) && lab[v] == l)
                set_add(part, v);
        if (set_empty(part, nw))
            goto done;
        for (v = set_first(part, nw); v >= 0; v = set_next(part, nw, v + 1)) {
            /* the root: the point with most edges */
            int d = set_count(BG_ADJ(g, v), nw);
            if (d > best) {
                best = d;
                root = v;
            }
        }
        pl->root[l] = root;
        order[no] = root;
        parent[no++] = -1;
        set_clear(seen, nw);
        set_add(seen, root);
        for (i = 0; i < no; i++) {
            const word_t *ai = BG_ADJ(g, order[i]);
            int w;
            set_copy(nb, ai, nw);
            set_and(nb, part, nw);
            set_andnot(nb, seen, nw);
            for (w = set_first(nb, nw); w >= 0; w = set_next(nb, nw, w + 1)) {
                order[no] = w;
                parent[no++] = order[i];
            }
            for (w = 0; w < nw; w++)
                seen[w] |= ai[w] & part[w];
        }
        if (!set_equal(seen, part, nw) || no != set_count(part, nw))
            goto done;
        for (i = no - 1; i >= 1; i--) {
            if (pl->n >= pl->cap)
                goto done;
            pl->kind[pl->n] = 'c';
            pl->a[pl->n] = parent[i];     /* stays */
            pl->b[pl->n++] = order[i];    /* goes into it */
            bg_contract(&sim, parent[i], order[i]);
        }
    }
    for (i = 0; i < k; i++)
        for (j = i + 1; j < k; j++) {
            bool has = set_has(BG_ADJ(&sim, pl->root[i]), pl->root[j]);
            if (has && !set_has(ROW(hadj, kw, i), j)) {
                if (pl->n >= pl->cap)
                    goto done;
                pl->kind[pl->n] = 'e';
                pl->a[pl->n] = pl->root[i];
                pl->b[pl->n++] = pl->root[j];
                bg_delete_edge(&sim, pl->root[i], pl->root[j]);
            }
        }
    /* did that work? */
    set_clear(roots, nw);
    for (i = 0; i < k; i++)
        set_add(roots, pl->root[i]);
    if (!set_equal(BG_ALIVE(&sim), roots, nw))
        goto done;
    for (i = 0; i < k; i++)
        for (j = i + 1; j < k; j++)
            if (set_has(BG_ADJ(&sim, pl->root[i]), pl->root[j]) !=
                set_has(ROW(hadj, kw, i), j))
                goto done;
    ok = true;
  done:
    bg_free(&sim);
    sfree(part);
    sfree(seen);
    sfree(nb);
    sfree(roots);
    sfree(order);
    sfree(parent);
    return ok;
}

/* ----------------------------------------------------------------------
 * The generator, by Samuel Holderbach.
 *
 * It makes a piece of the big graph for each point of the minor (two points
 * or more, joined in a way that does not matter), joins two pieces by an edge
 * where the minor has an edge, adds the points that are left over (up to
 * three edges each), and then more edges to confuse the player.  The points
 * are put at places such that no edge goes through a point.  The minor is
 * drawn as a circle (or the K3,3 in two rows) in the same way.
 *
 * Only some tidying up is new here: no debugging code, no timing code, no
 * (never used) description of a solution, and where the points that are left
 * over could not be put anywhere the board is searched for a place.
 */

typedef unsigned long ulong;

typedef struct point {
    long x, y;
    long d;                            /* always 1 */
} point;

typedef struct vertex {
    int idx;
    int deg;
} vertex;

typedef struct edge {
    int src, tgt;
} edge;

static ulong squarert(ulong n) {
    ulong d, a, b, di;

    d = n;
    a = 0;
    b = 1L << 30;		       /* largest available power of 4 */
    do {
        a >>= 1;
        di = 2*a + b;
        if (di <= d) {
            d -= di;
            a += b;
        }
        b >>= 2;
    } while (b);

    return a;
}

static void addedge(tree234 *edges, int s, int t)
{
    edge *e = snew(edge);


    e->src = min(s, t);
    e->tgt = max(s, t);

    add234(edges, e);
}

static bool isedge(tree234 *edges, int s, int t)
{
    edge e;


    e.src = min(s, t);
    e.tgt = max(s, t);

    return find234(edges, &e, NULL) != NULL;
}

static int edgecmpC(const void *av, const void *bv)
{
    const edge *a = (const edge *)av;
    const edge *b = (const edge *)bv;

    if (a->src < b->src)
	return -1;
    else if (a->src > b->src)
	return +1;
    else if (a->tgt < b->tgt)
	return -1;
    else if (a->tgt > b->tgt)
	return +1;
    return 0;
}

static int edgecmp(void *av, void *bv)
{
    return edgecmpC(av, bv);
}

static int vertcmpC(const void *av, const void *bv)
{
    const vertex *a = (vertex *)av;
    const vertex *b = (vertex *)bv;
    
    if (a->deg < b->deg)
	return -1;
    else if (a->deg > b->deg)
	return +1;
    else if (a->idx < b->idx)
	return -1;
    else if (a->idx > b->idx)
	return +1;
    return 0;
}

static int vertcmp(void *av, void *bv)
{
    return vertcmpC(av, bv);
}

#define CROSSPOINT_THRESHOLD (POINTRADIUS / 2.0)

#define square(x) ((x) * (x))

/*
 * Check whether the edge between s and t crosses the point p
 */
static bool crosspoint(point s, point t, point p)
{
    double dist_st = sqrt(square(t.x - s.x) + square(t.y - s.y));
    double dist_sp = sqrt(square(p.x - s.x) + square(p.y - s.y));
    double dist_pt = sqrt(square(t.x - p.x) + square(t.y - p.y));

    return dist_sp + dist_pt - dist_st < CROSSPOINT_THRESHOLD;
}

/*
 * Add edges between the vertices in the range [offa, offa + cnta] and vertices
 * in the range [offb, offb + cntb]. Make sure that edges don't cross other edges
 * or points and the degree of the involved vertices doesn't increase beyond max_deg.
 */
static void addedges(tree234* edges, vertex* vertices, point* points, int offa, int cnta,
                    int maxdega, int offb, int cntb, int maxdegb, const int n,random_state* rs)
{
    bool* contains;
    int i;
    vertex* vxa;
    vertex* vxb;
    tree234* vtcs;
    tree234* vtcsa;
    tree234** vtcsb;

    if (cnta < 0) cnta = offb + cntb - offa;
    else if (cntb < 0) cntb = offa + cnta - offb;
    if (cnta < cntb) {
        int tmp = cnta;
        cnta = cntb;
        cntb = tmp;
        tmp = offa;
        offa = offb;
        offb = tmp;
    }
    if (maxdega < 0) maxdega = maxdegb;
    else if (maxdegb < 0) maxdegb = maxdega;

    /* add all vertices in range a to a 234-tree */
    vtcsa = newtree234(vertcmp);
    
    for (i = offa; i < offa + cnta; i++)
    {
        add234(vtcsa, vertices + i);
        
    }
    

    /* for every vertex in range a add all vertices in range b to a 234-tree */
    vtcsb = snewn(cnta, tree234*);
    *vtcsb = newtree234(vertcmp);
    
    for (i = offb; i < offb + cntb; i++)
    {
        add234(*vtcsb, vertices + i);
        
    }
    
    for (i = 1; i < cnta; i++)
    {
        vtcsb[i] = copytree234(*vtcsb, NULL, NULL);
    }
    
    /*
     * Start adding edges. Pick the lowest degree vertex from the range a 234-tree
     * and a random vertex from the range b 234-tree and try to add an edge between
     * them. If the edge can't be added delete the range b vertex from the correspon-
     * ding 234-tree. Otherwise add the edge and update the involved vertices in the
     * range a 234-tree and all range b 234-trees. Repeat until there are no more edges
     * to add.
     */
    while (count234(vtcsa))
    {
        vxa = index234(vtcsa, 0);
        vtcs = vtcsb[vxa->idx - offa];
        if (!count234(vtcs))
        {
            del234(vtcsa, vxa);
            
            continue;
        }

        next_vxb:
        vxb = index234(vtcs, random_upto(rs, count234(vtcs)));
        
        if (vxa->idx == vxb->idx || isedge(edges, vxa->idx, vxb->idx))
        {
            del234(vtcs, vxb);
            
            if (count234(vtcs))
            {
                goto next_vxb;
            }
            else
            {
                del234(vtcsa, vxa);
                
                continue;
            }
        }

        /* check for crossing points */
        for (i = 0; i < n; i++)
        {
            if (i == vxa->idx || i == vxb->idx)
            {
                continue;
            }
            else if (crosspoint(points[vxa->idx], points[vxb->idx], points[i]))
            {
                del234(vtcs, vxb);
                
                if (count234(vtcs))
                {
                    goto next_vxb;
                }
                else
                {
                    del234(vtcsa, vxa);
                    
                    goto next_vxa;
                }
            }
        }

        addedge(edges, vxa->idx, vxb->idx);
        
        contains = snewn(cnta, bool);
        del234(vtcsa, vxa);
        for (i = 0; i < cnta; i++)
        {
            contains[i] = del234(vtcsb[i], vxa);
        }
        vxa->deg++;
        if (vxa->deg < maxdega)
        {
            add234(vtcsa, vxa);
            for (i = 0; i < cnta; i++)
            {
                if (contains[i]) add234(vtcsb[i], vxa);
            }
        }
        contains = sresize(contains, cnta + 1, bool);
        *contains = del234(vtcsa, vxb);
        for (i = 0; i < cnta; i++)
        {
            contains[i+1] = del234(vtcsb[i], vxb);
        }
        vxb->deg++;
        if (vxb->deg < maxdegb)
        {
            if (*contains) add234(vtcsa, vxb);
            for (i = 0; i < cnta; i++)
            {
                if (contains[i+1] && i != vxa->idx - offa)
                    add234(vtcsb[i], vxb);
            }
        }
        sfree(contains);
        

        next_vxa:;
    }

    freetree234(vtcsa);
    for (i = 0; i < cnta; i++) freetree234(vtcsb[i]);
    sfree(vtcsb);
}

/*
 * Add edges to a graph with 5 vertices such that it becomes the K_5
 */
static void make_K_5_edges(tree234* edges, vertex* vertices, int n)
{
    int i, j;


    for (i = 0; i < n - 1; i++)
    {
        for (j = i + 1; j < n; j++)
        {
            addedge(edges, i, j);
            vertices[i].deg++;
            vertices[j].deg++;
        }
    }
}

/*
 * Add edges to a graph with 6 vertices such that it becomes the K_33
 */
static void make_K_33_edges(tree234* edges, vertex* vertices, int n)
{
    int i;


    addedge(edges, 5, 2);
    addedge(edges, 5, 3);
    addedge(edges, 5, 4);

    addedge(edges, 0, 2);
    addedge(edges, 0, 3);
    addedge(edges, 0, 4);

    addedge(edges, 1, 2);
    addedge(edges, 1, 3);
    addedge(edges, 1, 4);

    for (i = 0; i < n; i++)
    {
        vertices[i].deg = 3;
    }
}

/*
 * These parameters are highly sensitive, changing them may cause problems when
 * generating new game descriptions.
 */

#define MINORRADIUS(n) ((n) / 3)
#define SUBGRAPH_DISTANCE (2 * POINTRADIUS) + 1
#define SUBGRAPH_POINTENTROPY 2
#define OVERLAYPOINT_TRESHOLD_GAMEGEN square(4 * POINTRADIUS)

/*
 * Arrange the points of a K_33 in two rows of three points each, such that it
 * becomes the default presentation of the K_33.
 */
static void make_K_33_points(point* points, long clim, int n)
{
    int i;


    for (i = 0; i < n; i++)
    {
        switch (i)
        {
            case 0:
            case 3:
                points[i].x = clim * COORDUNIT / 2;
                break;
            case 1:
            case 2:
                points[i].x = clim * COORDUNIT / 5;
                break;
            case 4:
            case 5:
                points[i].x = clim * COORDUNIT * 4 / 5;
                break;
            default:;
        }
        switch (i)
        {
            case 5:
            case 0:
            case 1:
                points[i].y = clim * COORDUNIT / 4;
                break;
            case 2:
            case 3:
            case 4:
                points[i].y = clim * COORDUNIT * 3 / 4;
                break;
            default:;
        }
    }
}

/*
 * Extended edge. Extends an edge by the degree sum of its incident
 * vertices.
 */
typedef struct edge_ext {
    edge e;
    int degsum;
} edge_ext;

/*
 *  Compares two constant extended edges by their degsum and edge
 */
static int eextcmpC(const void *av, const void  *bv)
{
    const edge_ext *a = (edge_ext *)av;
    const edge_ext *b = (edge_ext *)bv;

    if (a->degsum < b->degsum) return -1;
    else if (a->degsum > b->degsum) return 1;
    else return edgecmpC(&a->e, &b->e);
}

/*
 * Compares two extended edges with eextcmpC
 */
static int eextcmp(void *av, void *bv)
{
    return eextcmpC(av, bv);
}

static char *generate_once(const game_params *params, random_state *rs)
{
    char* ret;
    
    const int n_min = params->n_min;
    const int n_base = params->n_base;

    int* subsizes;
    int* suboffs;

    long i, j, k, l;
    long tmp, tmp2, tmp3;
    long coord_lim = COORDLIMIT(n_base);
    long circle_rad = MINORRADIUS(n_base);
    long* coords_x;
    long* coords_y;
    long* radii;

    point* pt;
    point* pts_min;
    point* pts_base;

    vertex* vx;
    vertex* vtcs_min;
    vertex* vtcs_base;

    edge* e;
    tree234* edges_min_234;
    tree234* edges_base_234;


    subsizes = snewn(n_min, int);
    for (i = 0; i < n_min; i++)
    {
        subsizes[i] = 2;
    }
    tmp = n_min * 2;
    while (tmp < n_base - (n_base % n_min))
    {
        subsizes[random_upto(rs, n_min)]++;
        tmp++;
    }
    suboffs = snewn(n_min+1, int);
    *suboffs = 0;
    for (i = 1; i <= n_min; i++)
    {
        suboffs[i] = suboffs[i-1] + subsizes[i-1];
    }


    /* Arrange the minor points in a circle with radius circle_rad */
    pts_min = snewn(n_min, point);
    tmp = coord_lim - (2 * COORDMARGIN);
    for (i = 0; i < n_min; i++)
    {
        double angle = ((double) i * 2.0 * PI) / (double) n_min;
        pt = pts_min + i;
        pt->x = (((double) tmp / 2.0) + ((double) circle_rad * sin(angle)) + COORDMARGIN)
                * COORDUNIT;
        pt->y = (((double) tmp / 2.0) + ((double) circle_rad * cos(angle)) + COORDMARGIN)
                * COORDUNIT;
        pt->d = 1;
        
    }

    /* Add edges to the minor */
    vtcs_min = snewn(n_min, vertex);
    for (i = 0; i < n_min; i++)
    {
        vx = vtcs_min + i;
        vx->idx = i;
        vx->deg = 0;
    }
    edges_min_234 = newtree234(edgecmp);
    switch (params->mode)
    {
        case MODE_DEFAULT:
            addedges(edges_min_234, vtcs_min, pts_min, 0, n_min, n_min - 2, 0, -1, -1, n_min,
                    rs);
            break;
        case MODE_SPECIAL:
            switch (n_min) {
                case 5:
                    make_K_5_edges(edges_min_234, vtcs_min, n_min);
                    break;
                case 6:
                    make_K_33_edges(edges_min_234, vtcs_min, n_min);
                    break;
                default:;
            }
            break;
        default:;
    }

    /*
     * To create the base graph we need to replace all minor points by subgraphs.
     * Therefore we need to determine the areas in which we can place the subgraphs
     * which depend on the shortest distance between the minor points and their
     * neirest neighbours and the grid border respectively. For every minor point
     * the minimum of these two values is used to calculate the radius of a circular
     * subgraph area around the minor point.
     */
    radii = snewn(n_min, long);
    tmp = COORDMARGIN * COORDUNIT;
    tmp2 = (coord_lim - COORDMARGIN) * COORDUNIT;
    for (i = 0; i < n_min; i++)
    {
        /* (a minor of one point has no neighbour: only the border counts) */
        long half = n_min > 1 ?
            ((long) squarert(square(pts_min[1].x - pts_min[0].x) + square(pts_min[1].y
                            - pts_min[0].y)) / 2) : LONG_MAX;
        pt = pts_min + i;
        radii[i] = min(min(min(pt->x - tmp, pt->y - tmp), min(tmp2 - pt->x, tmp2 - pt->y)),
                        half) - (SUBGRAPH_DISTANCE / 2);
        
    }
    
    /*
     * Assign coordinates to the subgraphs. The coordinates must lie in the previously
     * calculated subgraph areas.
     */
    pts_base = snewn(n_base, point);
    for (i = 0; i < n_min; i++)
    {
        /* (a piece of more than 628 points has no room to be turned by hundredths of a radian) */
        double turns = (100.0 * 2.0 * PI) / (double) subsizes[i];
        double rotation = turns >= 1.0 ?
            (double) random_upto(rs, (unsigned long) turns) / 100.0 : 0.0;
        double* angles;
        tmp = subsizes[i] * SUBGRAPH_POINTENTROPY;
        angles = snewn(tmp, double);
        for (j = 0; j < tmp; j++)
        {
            angles[j] = ((double) j * 2.0 * PI) / (double) tmp;
        }
        shuffle(angles, tmp, sizeof(double), rs);
        for (j = 0; j < subsizes[i]; j++)
        {
            pt = pts_base + suboffs[i] + j;
            pt->x = (double) pts_min[i].x + ((double) radii[i] * sin(angles[j] + rotation));
            pt->y = (double) pts_min[i].y + ((double) radii[i] * cos(angles[j] + rotation));
            pt->d = 1;
            
        }
        sfree(angles);
    }
    sfree(radii);

    /* Arrange the K_33 minor points in two rows of three points each */
    if (params->mode == MODE_SPECIAL && n_min == 6)
    {
        make_K_33_points(pts_min, coord_lim, n_min);
    }

    /* Add edges to the subgraphs */
    vtcs_base = snewn(n_base, vertex);
    for (i = 0; i < n_base; i++)
    {
        vx = vtcs_base + i;
        vx->idx = i;
        vx->deg = 0;
    }
    edges_base_234 = newtree234(edgecmp);
    for (i = 0; i < n_min; i++)
    {
        addedges(edges_base_234, vtcs_base, pts_base,  suboffs[i], subsizes[i],
                2 * subsizes[i] / 3, suboffs[i], -1, -1, suboffs[n_min], rs);
    }

    /*
     * For every minor edge add an edge between random points of the subgraphs that
     * correspond to the adjacent minor points.
     */
    for (i = 0; (e = index234(edges_min_234, i)) != NULL; i++)
    {
        bool added = false;
        edge beste;
        edge_ext* eext;
        tree234* eexts = newtree234(eextcmp);
        beste.src = beste.tgt = -1;
        for (j = suboffs[e->src]; j < suboffs[e->src+1]; j++)
        {
            for (k = suboffs[e->tgt]; k < suboffs[e->tgt+1]; k++)
            {
                eext = snew(edge_ext);
                eext->e = (edge) { j, k };
                eext->degsum = vtcs_base[j].deg + vtcs_base[k].deg;
                add234(eexts, eext);
            }
        }
        for (j = 0; (eext = index234(eexts, j)) != NULL; j++)
        {
            beste = eext->e;
            /* check for crossing points */
            for (l = 0; l < suboffs[n_min]; l++)
            {
                if (l == beste.src || l == beste.tgt)
                    continue;
                else if (crosspoint(pts_base[beste.src], pts_base[beste.tgt], pts_base[l]))
                    goto next_subedge; /* this edge crosses a point => next target */
            }
            addedge(edges_base_234, beste.src, beste.tgt);
            added = true;
            goto next_minedge;
            next_subedge:;
        }
        next_minedge:
        if (!added)
        {
            beste = ((edge_ext*) index234(eexts, 0))->e;
            addedge(edges_base_234, beste.src, beste.tgt);
        }
        
        vtcs_base[beste.src].deg++;
        vtcs_base[beste.tgt].deg++;
        
        while ((eext = delpos234(eexts, 0)) != NULL) sfree(eext);
        freetree234(eexts);
    }

    /*
     * Assign coordinates to the remaining points. The coordinates may not overlay
     * other points or edges.
     */
    tmp = coord_lim - (2 * COORDMARGIN) + 1;
    coords_x = snewn(tmp, long);
    coords_y = snewn(tmp, long);
    for (i = 0; i < tmp; i++)
    {
        coords_x[i] = (i + COORDMARGIN) * COORDUNIT;
        coords_y[i] = (i + COORDMARGIN) * COORDUNIT;
    }
    shuffle(coords_x, tmp, sizeof(long), rs);
    shuffle(coords_y, tmp, sizeof(long), rs);
    tmp2 = suboffs[n_min];
    tmp3 = 0;
    for (i = 0; i < tmp && tmp2 < n_base; i++)
    {
        point p;
        p.d = 1;
        p.x = coords_x[i];
        p.y = coords_y[i];
        /* check for a crossing with an edge */
        for (k = 0; (e = index234(edges_base_234, k)) != NULL; k++)
        {
            if (crosspoint(pts_base[e->src], pts_base[e->tgt], p))
                goto next_coords; /* an edge crosses the point => next coords */
        }
        /* check for an overlaying with a point */
        for (k = 0; k < tmp2 + tmp3; k++)
        {
            pt = pts_base + k;
            if (square(pt->x - p.x) + square(pt->y - p.y) < OVERLAYPOINT_TRESHOLD_GAMEGEN)
                goto next_coords; /* the point overlays another point => next coords */
        }
        pt = pts_base + tmp2 + tmp3;
        *pt = p;
        
        if (tmp2 + ++tmp3 >= n_base) break;
        next_coords:;
    }
    sfree(coords_x);
    sfree(coords_y);

    /*
     * The loop above tries a few positions only, and it may fail to place all
     * the remaining points on a crowded board. Look at every position of the grid
     * then, and in the worst case settle for any position that is free.
     */
    for (l = 0; tmp2 + tmp3 < n_base && l < 2; l++)
    {
        long cx, cy;
        for (cx = COORDMARGIN; cx <= coord_lim - COORDMARGIN && tmp2 + tmp3 < n_base; cx++)
        {
            for (cy = COORDMARGIN; cy <= coord_lim - COORDMARGIN && tmp2 + tmp3 < n_base; cy++)
            {
                point p;
                p.d = 1;
                p.x = cx * COORDUNIT;
                p.y = cy * COORDUNIT;
                if (l == 0)
                {
                    for (k = 0; (e = index234(edges_base_234, k)) != NULL; k++)
                        if (crosspoint(pts_base[e->src], pts_base[e->tgt], p))
                            goto next_cell;
                }
                for (k = 0; k < tmp2 + tmp3; k++)
                {
                    pt = pts_base + k;
                    if (l == 0 ? (square(pt->x - p.x) + square(pt->y - p.y)
                                    < OVERLAYPOINT_TRESHOLD_GAMEGEN)
                               : (pt->x == p.x && pt->y == p.y))
                        goto next_cell;
                }
                pts_base[tmp2 + tmp3++] = p;
                next_cell:;
            }
        }
    }

    /* Add edges to the remaining points */
    addedges(edges_base_234, vtcs_base, pts_base, 0, n_base, n_base - 1, suboffs[n_min],
            -1, 3, n_base, rs);
    
    /* Add more edges to confuse the player */
    addedges(edges_base_234, vtcs_base, pts_base, 0, n_base, 5, 0, -1, -1, n_base, rs);



    /*
     * The generation of a new game description is finished. Now we need to encode
     * the description in a dynamically allocated string and connect this string to
     * the return value.
     */
    ret = NULL;
    {
    const char* sep = ",";
    char buf[80];
    int len = 0;
    int off = 0;
    long count_min = count234(edges_min_234);
    long count_base = count234(edges_base_234);
    edge* edges_min = snewn(count_min + 1, edge);
    edge* edges_base = snewn(count_base + 1, edge);

    /*
     * Calculate the length of the game description. It contains information about
     * the points and edges of the minor and base graph. Points, edges and subgraph
     * sizes are encoded in the following way:
     * 
     * (1) point: <index> - <degree> - <x coordinate> - <y coordinate>
     * (2) edge: <source index> - <target index>
     * (3) subgraph size: <subgraph index> - <subgraph size>
     * 
     * Single points, edges or subgraph sizes are separated by a comma while sets of
     * points, edges or subgraph sizes are separated by a semicolon:
     * 
     * (1),...,(1);(2),...,(2);(1),...,(1);(2),...,(2);(3),...,(3);
     */
    for (i = 0; i < n_min; i++)
    {
        pt = pts_min + i;
        len += (sprintf(buf, "%d-%d-%ld-%ld", vtcs_min[i].idx, vtcs_min[i].deg,
                        pt->x, pt->y) + 1);
    }
    for (i = 0; (e = index234(edges_min_234, i)) != NULL; i++)
    {
        edges_min[i] = *e;
        len += (sprintf(buf, "%d-%d", e->src, e->tgt) + 1);
    }
    if (count_min == 0)
        len++;
    for (i = 0; i < n_base; i++)
    {
        pt = pts_base + i;
        len += (sprintf(buf, "%d-%d-%ld-%ld", vtcs_base[i].idx, vtcs_base[i].deg,
                        pt->x, pt->y) + 1);
    }
    for (i = 0; (e = index234(edges_base_234, i)) != NULL; i++)
    {
        edges_base[i] = *e;
        len += (sprintf(buf, "%d-%d", e->src, e->tgt) + 1);
    }
    if (count_base == 0)
        len++;
    for (i = 0; i < n_min; i++)
    {
        vx = vtcs_min + i;
        len += (sprintf(buf, "%d-%d", vx->idx, subsizes[vx->idx]) + 1);
    }

    /*
     * Allocate memory for len+1 chars, that is exactly the length of the game
     * description including a trailing '\0'.
     */
    ret = snewn(++len, char);
    
    /*
     * Now encode the game description and write it into the allocated string
     * that will be connected to the return value.
     */
    for (i = 0; i < n_min - 1; i++)
    {
        pt = pts_min + vtcs_min[i].idx;
        off += sprintf(ret + off, "%d-%d-%ld-%ld%s", vtcs_min[i].idx, vtcs_min[i].deg,
                        pt->x, pt->y, sep);
    }
    sep = ";";
    pt = pts_min + vtcs_min[n_min-1].idx;
    off += sprintf(ret + off, "%d-%d-%ld-%ld%s", vtcs_min[n_min-1].idx,
                vtcs_min[n_min-1].deg, pt->x, pt->y, sep);
    sep = ",";
    for (i = 0; i < count_min - 1; i++)
    {
        e = edges_min + i;
        off += sprintf(ret + off, "%d-%d%s",e->src, e->tgt, sep);
    }
    sep = ";";
    if (count_min == 0)
    {
        off += sprintf(ret + off, ";");
    }
    else
    {
        e = edges_min + count_min - 1;
        off += sprintf(ret + off, "%d-%d%s", e->src, e->tgt, sep);
    }
    sep = ",";
    for (i = 0; i < n_base - 1; i++)
    {
        pt = pts_base + vtcs_base[i].idx;
        off += sprintf(ret + off, "%d-%d-%ld-%ld%s", vtcs_base[i].idx, vtcs_base[i].deg,
                        pt->x, pt->y, sep);
    }
    sep = ";";
    pt = pts_base + vtcs_base[n_base-1].idx;
    off += sprintf(ret + off, "%d-%d-%ld-%ld%s", vtcs_base[n_base-1].idx,
                vtcs_base[n_base-1].deg, pt->x, pt->y, sep);
    sep = ",";
    for (i = 0; i < count_base - 1; i++)
    {
        e = edges_base + i;
        off += sprintf(ret + off, "%d-%d%s", e->src, e->tgt, sep);
    }
    sep = ";";
    if (count_base == 0)
    {
        off += sprintf(ret + off, ";");
    }
    else
    {
        e = edges_base + count_base - 1;
        off += sprintf(ret + off, "%d-%d%s", e->src, e->tgt, sep);
    }
    sep = ",";
    for (i = 0; i < n_min - 1; i++)
    {
        vx = vtcs_min + i;
        off += sprintf(ret + off, "%d-%d%s", vx->idx, subsizes[vx->idx], sep);
    }
    sep = ";";
    vx = vtcs_min + n_min - 1;
    sprintf(ret + off, "%d-%d%s", vx->idx, subsizes[vx->idx], sep);

    sfree(edges_min);
    sfree(edges_base);
    }

    sfree(vtcs_min);
    sfree(pts_min);
    while ((e = delpos234(edges_min_234, 0)) != NULL) sfree(e);
    freetree234(edges_min_234);

    sfree(vtcs_base);
    sfree(subsizes);
    sfree(suboffs);
    sfree(pts_base);
    while ((e = delpos234(edges_base_234, 0)) != NULL) sfree(e);
    freetree234(edges_base_234);
    return ret;
}

/*
 * Can the game be solved?  The pieces that the generator made are a solution if
 * they are connected, but they might not be (the pieces are made at
 * random); then the solver has to be asked, and if it can say that there is no
 * solution the game is not used.
 */
#define GEN_ATTEMPTS 1000
#define GEN_NODES 30000L

/* What a search may use: nodes, and work (the words that are handled, see
 * ms_nbrs).  A node of a small graph costs a few hundred words, so there the
 * nodes are what ends the search, as they always did; for a big graph and a
 * big minor the work is, and so the time that the search takes does not
 * grow with the size. */
#define GEN_WORK 1000000000L

static bool desc_is_good(const game_params *params, const char *desc)
{
    game_state *s = NULL;
    int *sizes, *lab, i, v, off = 0, n = params->n_base;
    bool good;

    sizes = snewn(params->n_min, int);
    if (parse_desc(params, desc, &s, sizes) != NULL) {
        sfree(sizes);
        return false;
    }
    lab = snewn(n, int);
    for (v = 0; v < n; v++)
        lab[v] = -1;
    for (i = 0; i < params->n_min; i++) {
        for (v = off; v < off + sizes[i]; v++)
            lab[v] = i;
        off += sizes[i];
    }
    good = model_valid(&s->g, s->sh->madj, params->n_min, lab);
    if (!good) {
        struct msolver S;
        ms_init(&S, &s->g, s->sh->madj, params->n_min, GEN_NODES);
        S.work_limit = GEN_WORK;
        good = ms_solve(&S) != 0;
        ms_free(&S);
    }
    sfree(sizes);
    sfree(lab);
    free_game(s);
    return good;
}

static char *new_game_desc(const game_params *params, random_state *rs,
                           char **aux, bool interactive)
{
    char *desc = NULL;
    int attempt;

    for (attempt = 0; attempt < GEN_ATTEMPTS; attempt++) {
        sfree(desc);
        desc = generate_once(params, rs);
        if (desc_is_good(params, desc))
            break;
    }
    *aux = NULL;
    return desc;
}

/* ----------------------------------------------------------------------
 * Moves.
 *
 * A move is one or more of these, one after the other (and "S" in front if
 * the move comes from Solve):
 *
 *   1:i-x-y;      move the point i to x, y
 *   2:a-b;        contract the edge a-b, the point a stays
 *   4:i;          delete the point i (and all of its edges)
 *   8:a-b;        delete the edge a-b
 */

enum {
    MOVE_DRAG = 1,
    MOVE_CONTRACT = 2,
    MOVE_DELPOINT = 4,
    MOVE_DELEDGE = 8
};

static game_state *execute_move(const game_state *state, const char *move)
{
    game_state *ret = dup_game(state);
    const char *p = move;
    bool solve = false, any = false;
    int nb = state->params.n_base;
    long lim = COORDLIMIT(nb) * COORDUNIT;

    if (*p == 'S') {
        solve = true;
        p++;
    }
    while (*p) {
        long t, a, b, x, y;

        if (!scan_num(&p, 8, &t) || !scan_char(&p, ':'))
            goto bad;
        switch (t) {
          case MOVE_DRAG:
            if (!scan_num(&p, nb - 1, &a) || !scan_char(&p, '-') ||
                !scan_num(&p, lim, &x) || !scan_char(&p, '-') ||
                !scan_num(&p, lim, &y) || !scan_char(&p, ';'))
                goto bad;
            if (!set_has(BG_ALIVE(&ret->g), (int)a))
                goto bad;
            ret->x[a] = x;
            ret->y[a] = y;
            break;
          case MOVE_CONTRACT:
          case MOVE_DELEDGE:
            if (!scan_num(&p, nb - 1, &a) || !scan_char(&p, '-') ||
                !scan_num(&p, nb - 1, &b) || !scan_char(&p, ';'))
                goto bad;
            if (a == b || !set_has(BG_ALIVE(&ret->g), (int)a) ||
                !set_has(BG_ALIVE(&ret->g), (int)b) ||
                !set_has(BG_ADJ(&ret->g, (int)a), (int)b))
                goto bad;
            if (t == MOVE_CONTRACT)
                bg_contract(&ret->g, (int)a, (int)b);
            else
                bg_delete_edge(&ret->g, (int)a, (int)b);
            break;
          case MOVE_DELPOINT:
            if (!scan_num(&p, nb - 1, &a) || !scan_char(&p, ';'))
                goto bad;
            if (!set_has(BG_ALIVE(&ret->g), (int)a))
                goto bad;
            bg_delete_vertex(&ret->g, (int)a);
            break;
          default:
            goto bad;
        }
        any = true;
    }
    if (!any)
        goto bad;

    if (solve && !state->solved)
        ret->cheated = true;
    ret->solved = bg_is_minor(&ret->g, ret->sh);
    return ret;

  bad:
    free_game(ret);
    return NULL;
}

/* ----------------------------------------------------------------------
 * Solve, and "Show next step".
 */

#define SOLVE_NODES 400000L
#ifndef SOLVE_WORK
#define SOLVE_WORK 200000000L
#endif

/*
 * A solution that was found for a "Show next step" is kept (in the game, see
 * struct shared), so that the next step can be taken from it (which is
 * quicker, and does not change the mind of the solver halfway).  It is only
 * used for the very graph that it was made for.
 */

/*
 * The first thing that is tried is the pieces that the generator made the graph
 * of (so that a big graph is no problem as long as the moves have been in
 * keeping with them), then the search.  Tests can ask for the search only.
 */
#ifdef MF_NO_PIECES
static bool use_pieces = false;
#else
static bool use_pieces = true;
#endif

/* 1: the labels are in lab[];  0: no solution;  -1: not found in time */
static int find_model(const game_state *s, int *lab, bool use_cache)
{
    struct shared *sh = s->sh;
    int k = sh->n_min, n = sh->n_base, v;
    struct msolver S;
    int r, *prefer = NULL;

    if (use_cache && sh->hint_valid && bg_equal(&sh->hint_g, &s->g) &&
        model_valid(&s->g, sh->madj, k, sh->hint_lab)) {
        memcpy(lab, sh->hint_lab, (size_t)n * sizeof(int));
        return 1;
    }
    if (use_pieces) {
        for (v = 0; v < n; v++)
            lab[v] = set_has(BG_ALIVE(&s->g), v) ? sh->piece[v] : -1;
        if (model_valid(&s->g, sh->madj, k, lab))
            return 1;
    }
    ms_init(&S, &s->g, sh->madj, k, SOLVE_NODES);
    S.work_limit = SOLVE_WORK;
    if (use_pieces) {
        /* the moves that were made are mostly in keeping with the pieces, so
         * the search tries them first: it is then only the places where they
         * are not that it has to look at */
        prefer = snewn(n, int);
        for (v = 0; v < n; v++)
            prefer[v] = sh->piece[v] >= 0 ? sh->piece[v] : k;
        S.prefer = prefer;
    }
    r = ms_solve(&S);
    for (v = 0; v < n; v++)
        lab[v] = r == 1 ? S.lab[v] : -1;
    ms_free(&S);
    sfree(prefer);
    return r;
}

static const char *no_model_message(int r, const game_state *orig,
                                    const game_state *cur)
{
    if (r < 0)
        return "No solution was found in time (there may be none: undo a move)";
    if (orig && bg_equal(&orig->g, &cur->g))
        return "This puzzle has no solution";
    return "This position cannot be solved; undo some moves";
}

static char *solve_game(const game_state *state, const game_state *currstate,
                        const char *aux, const char **error)
{
    const struct shared *sh = currstate->sh;
    int *lab, r, i, k = sh->n_min;
    struct plan pl;
    char *ret, *q;

    if (currstate->solved) {
        *error = "The puzzle is solved already";
        return NULL;
    }
    lab = snewn(sh->n_base, int);
    r = find_model(currstate, lab, true);
    if (r != 1) {
        *error = no_model_message(r, state, currstate);
        sfree(lab);
        return NULL;
    }
    if (!make_plan(&currstate->g, sh->madj, k, lab, &pl)) {
        *error = "No solution was found; undo some moves";
        plan_free(&pl);
        sfree(lab);
        return NULL;
    }
    ret = snewn((size_t)pl.n * 32 + (size_t)k * 64 + 8, char);
    q = ret;
    *q++ = 'S';
    for (i = 0; i < pl.n; i++) {
        switch (pl.kind[i]) {
          case 'v': q += sprintf(q, "%d:%d;", MOVE_DELPOINT, pl.a[i]); break;
          case 'c': q += sprintf(q, "%d:%d-%d;", MOVE_CONTRACT, pl.a[i], pl.b[i]); break;
          default:  q += sprintf(q, "%d:%d-%d;", MOVE_DELEDGE, pl.a[i], pl.b[i]); break;
        }
    }
    /* and the points that are left go to the places of the points of the minor */
    for (i = 0; i < k; i++)
        q += sprintf(q, "%d:%d-%ld-%ld;", MOVE_DRAG, pl.root[i], sh->mx[i], sh->my[i]);
    plan_free(&pl);
    sfree(lab);
    return ret;
}

static char *hint_game(const game_state *orig, const game_state *curr, const char **error)
{
    struct shared *sh = curr->sh;
    int *lab, r, k = sh->n_min, n = sh->n_base;
    struct plan pl;
    char buf[80];

    if (curr->solved) {
        *error = "The puzzle is solved already";
        return NULL;
    }
    lab = snewn(n, int);
    r = find_model(curr, lab, true);
    if (r != 1) {
        *error = no_model_message(r, orig, curr);
        sfree(lab);
        return NULL;
    }
    if (!make_plan(&curr->g, sh->madj, k, lab, &pl) || pl.n == 0) {
        *error = "No next step was found; undo some moves";
        plan_free(&pl);
        sfree(lab);
        return NULL;
    }

    /* keep the solution for the graph that comes of this step */
    if (sh->hint_valid)
        bg_free(&sh->hint_g);
    bg_dup(&sh->hint_g, &curr->g);
    switch (pl.kind[0]) {
      case 'v':
        sprintf(buf, "%d:%d;", MOVE_DELPOINT, pl.a[0]);
        bg_delete_vertex(&sh->hint_g, pl.a[0]);
        lab[pl.a[0]] = -1;
        break;
      case 'c':
        sprintf(buf, "%d:%d-%d;", MOVE_CONTRACT, pl.a[0], pl.b[0]);
        bg_contract(&sh->hint_g, pl.a[0], pl.b[0]);
        lab[pl.b[0]] = -1;
        break;
      default:
        sprintf(buf, "%d:%d-%d;", MOVE_DELEDGE, pl.a[0], pl.b[0]);
        bg_delete_edge(&sh->hint_g, pl.a[0], pl.b[0]);
        break;
    }
    sh->hint_valid = true;
    memcpy(sh->hint_lab, lab, (size_t)n * sizeof(int));
    plan_free(&pl);
    sfree(lab);
    return dupstr(buf);
}

/* ----------------------------------------------------------------------
 * The user interface.
 *
 * Left button (or a finger), on a point:
 *   - drag it to move it; drop it on a point that it has an edge to (the
 *     point that is dropped on gets bigger) to contract that edge, the
 *     dropped point is merged into the one that it is dropped on;
 *   - or tap it, and then tap a neighbour: the first point goes into the
 *     second one (tap on another point that is no neighbour to select that
 *     one instead, or tap beside the points to let go of the selection).
 * Right button (a long press): on a point or on an edge, to delete it; it
 * is deleted when the button is let go with the pointer still on it.
 */

enum {
    LAYOUT_SIDE,                       /* the minor on the left */
    LAYOUT_STACKED                     /* the minor above the big graph */
};

enum {
    UI_NONE,
    UI_PRESS,                          /* a point is pressed, but not moved */
    UI_DRAG,                           /* a point is being moved */
    UI_CONTRACT,                       /* ... and it is above a neighbour */
    UI_DELPOINT,                       /* a point is to be deleted */
    UI_DELEDGE                         /* an edge is to be deleted */
};

#define HIT_RADIUS 12                  /* how near to a point to press it */
#define OVERLAP_RADIUS (2 * POINTRADIUS)
#define HOVER_RADIUS (POINTRADIUS + 4)
#define MOVE_THRESHOLD 4               /* how far to go to drag a point */
#define EDGE_THRESHOLD 2.5             /* how near to an edge, see edge_excess */

struct game_ui {
    int layout;
    int mode;
    int pt;                            /* the point that is pressed, moved or to be deleted */
    int hover;                         /* UI_CONTRACT: the point that it is dropped on */
    int ea, eb;                        /* UI_DELEDGE: the edge */
    bool armed;                        /* UI_DEL...: the pointer is still on it */
    long sx, sy;                       /* where the press began */
    long ox, oy;                       /* the place of the point minus that of the pointer, when pressed */
    long dx, dy;                       /* where the dragged point is */
    int selected;                      /* the point that was tapped, or -1 */
};

static game_ui *new_ui(const game_state *state)
{
    game_ui *ui = snew(game_ui);
    memset(ui, 0, sizeof(*ui));
    ui->layout = LAYOUT_STACKED;
    ui->mode = UI_NONE;
    ui->pt = ui->hover = ui->ea = ui->eb = ui->selected = -1;
    return ui;
}

static void free_ui(game_ui *ui)
{
    sfree(ui);
}

enum { PREF_LAYOUT, N_PREF_ITEMS };

static config_item *get_prefs(game_ui *ui)
{
    config_item *ret = snewn(N_PREF_ITEMS + 1, config_item);

    ret[PREF_LAYOUT].name = "Position of the minor";
    ret[PREF_LAYOUT].kw = "layout";
    ret[PREF_LAYOUT].type = C_CHOICES;
    ret[PREF_LAYOUT].u.choices.choicenames = ":Beside the big graph:Above the big graph";
    ret[PREF_LAYOUT].u.choices.choicekws = ":beside:above";
    ret[PREF_LAYOUT].u.choices.selected = ui->layout;

    ret[N_PREF_ITEMS].name = NULL;
    ret[N_PREF_ITEMS].type = C_END;
    return ret;
}

static void set_prefs(game_ui *ui, const config_item *cfg)
{
    ui->layout = cfg[PREF_LAYOUT].u.choices.selected;
}

static bool game_changed_state(game_ui *ui, const game_state *oldstate,
                               const game_state *newstate)
{
    ui->mode = UI_NONE;
    ui->pt = ui->hover = ui->ea = ui->eb = ui->selected = -1;
    ui->armed = false;
    return newstate->solved && !newstate->cheated && oldstate && !oldstate->solved;
}

struct game_drawstate {
    int tilesize;
    int n;
    float *px, *py;                    /* where the points are drawn */
};

/* ---- the layout ---- */

struct geom {
    int W, H;                          /* the size of the window */
    int bx, by, Wb;                    /* the big graph: corner and side of its square */
    int mx, my, Wm;                    /* and the minor */
};

static void geometry(const game_params *p, int layout, int ts, struct geom *g)
{
    int nb = p->n_base, nm = p->n_min;

    if (ts < 1)
        ts = 1;
    g->Wb = (nb + COORDMARGIN * 2) * ts;
    if (layout == LAYOUT_STACKED) {
        int gap = ts / 2;
        g->Wm = g->Wb / 2;
        g->W = g->Wb;
        g->H = g->Wm + gap + g->Wb;
        g->mx = (g->W - g->Wm) / 2;
        g->my = 0;
        g->bx = 0;
        g->by = g->Wm + gap;
    } else {
        g->Wm = (nm + COORDMARGIN * 2) * ts;
        g->W = g->Wm + g->Wb;
        g->H = g->Wb;
        g->mx = 0;
        g->my = 0;
        g->bx = g->Wm;
        g->by = 0;
    }
}

static void game_compute_size(const game_params *params, int tilesize,
                              const game_ui *ui, int *x, int *y)
{
    struct geom g;
    geometry(params, ui ? ui->layout : LAYOUT_STACKED, tilesize, &g);
    *x = g.W;
    *y = g.H;
}

static void game_set_size(drawing *dr, game_drawstate *ds,
                          const game_params *params, int tilesize)
{
    ds->tilesize = tilesize;
}

/* from a position in pixels to units of the big graph, and back */
static long to_units(int px, int org, int side, long lim)
{
    long a = (long)(px - org) * lim, b = side > 0 ? side : 1;
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

static float from_units(float u, int org, int side, long lim)
{
    return org + u * side / lim;
}

/* ---- finding the things that were pressed ---- */

/* the point that is nearest to x, y, but not further than the radius; it
 * is one of the points of "among" (any point if that is NULL), but not "except" */
static int nearest_point(const game_state *s, long x, long y, long radius,
                         const word_t *among, int except)
{
    int best = -1, v, nw = s->g.nw;
    long bd = radius * radius + 1;

    for (v = set_first(BG_ALIVE(&s->g), nw); v >= 0;
         v = set_next(BG_ALIVE(&s->g), nw, v + 1)) {
        long dx, dy, d;
        if (v == except || (among && !set_has(among, v)))
            continue;
        dx = s->x[v] - x;
        dy = s->y[v] - y;
        d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = v;
        }
    }
    return best;
}

/*
 * How much longer is the way from one end of the edge to the point and on to
 * the other end than the edge itself?  (It is nothing if the point is on the
 * edge, and small if it is near.)
 */
static double edge_excess(const game_state *s, int a, int b, long x, long y)
{
    double ab = hypot((double)(s->x[b] - s->x[a]), (double)(s->y[b] - s->y[a]));
    double ac = hypot((double)(x - s->x[a]), (double)(y - s->y[a]));
    double cb = hypot((double)(s->x[b] - x), (double)(s->y[b] - y));
    return ac + cb - ab;
}

static bool nearest_edge(const game_state *s, long x, long y, double limit,
                         int *ea, int *eb)
{
    int a, b, nw = s->g.nw;
    double best = limit;
    bool found = false;

    for (a = set_first(BG_ALIVE(&s->g), nw); a >= 0;
         a = set_next(BG_ALIVE(&s->g), nw, a + 1)) {
        const word_t *aa = BG_ADJ(&s->g, a);
        for (b = set_next(aa, nw, a + 1); b >= 0; b = set_next(aa, nw, b + 1)) {
            double e = edge_excess(s, a, b, x, y);
            if (e < best) {
                best = e;
                *ea = a;
                *eb = b;
                found = true;
            }
        }
    }
    return found;
}

static bool in_panel(const struct geom *g, int x, int y)
{
    return x >= g->bx && x < g->bx + g->Wb && y >= g->by && y < g->by + g->Wb;
}

static char *interpret_move(const game_state *state, game_ui *ui,
                            const game_drawstate *ds, int x, int y, int button)
{
    const game_params *p = &state->params;
    long lim = COORDLIMIT(p->n_base) * COORDUNIT;
    struct geom g;
    long ux, uy;
    int v, w;
    char buf[64];

    if (button != LEFT_BUTTON && button != LEFT_DRAG && button != LEFT_RELEASE &&
        button != RIGHT_BUTTON && button != RIGHT_DRAG && button != RIGHT_RELEASE)
        return MOVE_UNUSED;

    geometry(p, ui->layout, ds->tilesize, &g);
    ux = to_units(x - g.bx, 0, g.Wb, lim);
    uy = to_units(y - g.by, 0, g.Wb, lim);

    if (button == LEFT_BUTTON) {
        ui->mode = UI_NONE;
        ui->pt = ui->hover = -1;
        v = nearest_point(state, ux, uy, HIT_RADIUS, NULL, -1);
        if (v >= 0) {
            ui->mode = UI_PRESS;
            ui->pt = v;
            ui->sx = ux;
            ui->sy = uy;
            ui->ox = state->x[v] - ux;
            ui->oy = state->y[v] - uy;
            ui->dx = state->x[v];
            ui->dy = state->y[v];
            return MOVE_UI_UPDATE;
        }
        if (ui->selected >= 0) {
            ui->selected = -1;
            return MOVE_UI_UPDATE;
        }
        return MOVE_NO_EFFECT;
    }

    if (button == RIGHT_BUTTON) {
        ui->mode = UI_NONE;
        ui->pt = ui->hover = -1;
        ui->selected = -1;
        v = nearest_point(state, ux, uy, HIT_RADIUS, NULL, -1);
        if (v >= 0) {
            ui->mode = UI_DELPOINT;
            ui->pt = v;
            ui->armed = true;
        } else if (nearest_edge(state, ux, uy, EDGE_THRESHOLD, &ui->ea, &ui->eb)) {
            ui->mode = UI_DELEDGE;
            ui->armed = true;
        }
        return MOVE_UI_UPDATE;
    }

    if (button == LEFT_DRAG) {
        if (ui->mode != UI_PRESS && ui->mode != UI_DRAG && ui->mode != UI_CONTRACT)
            return MOVE_NO_EFFECT;
        if (ui->mode == UI_PRESS) {
            long dx = ux - ui->sx, dy = uy - ui->sy;
            if (dx * dx + dy * dy < (long)MOVE_THRESHOLD * MOVE_THRESHOLD)
                return MOVE_NO_EFFECT;
        }
        ui->dx = ux + ui->ox;
        ui->dy = uy + ui->oy;
        w = nearest_point(state, ui->dx, ui->dy, OVERLAP_RADIUS,
                          BG_ADJ(&state->g, ui->pt), -1);
        if (w >= 0) {
            ui->mode = UI_CONTRACT;
            ui->hover = w;
        } else {
            ui->mode = UI_DRAG;
            ui->hover = -1;
        }
        return MOVE_UI_UPDATE;
    }

    if (button == LEFT_RELEASE) {
        int mode = ui->mode;
        int pt = ui->pt;

        if (mode != UI_PRESS && mode != UI_DRAG && mode != UI_CONTRACT)
            return MOVE_NO_EFFECT;
        ui->mode = UI_NONE;
        ui->pt = ui->hover = -1;

        if (mode == UI_PRESS) {
            /* a tap */
            if (ui->selected < 0) {
                ui->selected = pt;
            } else if (ui->selected == pt) {
                ui->selected = -1;
            } else if (set_has(BG_ADJ(&state->g, pt), ui->selected)) {
                sprintf(buf, "%d:%d-%d;", MOVE_CONTRACT, pt, ui->selected);
                ui->selected = -1;
                return dupstr(buf);
            } else {
                ui->selected = pt;
            }
            return MOVE_UI_UPDATE;
        }

        if (!in_panel(&g, x, y))
            return MOVE_UI_UPDATE;     /* let go outside: nothing happens */

        ui->dx = ux + ui->ox;
        ui->dy = uy + ui->oy;
        w = nearest_point(state, ui->dx, ui->dy, OVERLAP_RADIUS,
                          BG_ADJ(&state->g, pt), -1);
        if (w >= 0) {
            sprintf(buf, "%d:%d-%d;", MOVE_CONTRACT, w, pt);
            return dupstr(buf);
        }
        if (nearest_point(state, ui->dx, ui->dy, OVERLAP_RADIUS, NULL, pt) >= 0)
            return MOVE_UI_UPDATE;     /* on top of a point that is no neighbour */
        if (ui->dx < 2 * POINTRADIUS || ui->dx > lim - 2 * POINTRADIUS ||
            ui->dy < 2 * POINTRADIUS || ui->dy > lim - 2 * POINTRADIUS)
            return MOVE_UI_UPDATE;     /* too near to the border */
        if (ui->dx == state->x[pt] && ui->dy == state->y[pt])
            return MOVE_UI_UPDATE;
        sprintf(buf, "%d:%d-%ld-%ld;", MOVE_DRAG, pt, ui->dx, ui->dy);
        return dupstr(buf);
    }

    if (button == RIGHT_DRAG || button == RIGHT_RELEASE) {
        bool armed;
        int mode = ui->mode;

        if (mode != UI_DELPOINT && mode != UI_DELEDGE)
            return MOVE_NO_EFFECT;
        if (mode == UI_DELPOINT) {
            long dx = state->x[ui->pt] - ux, dy = state->y[ui->pt] - uy;
            armed = dx * dx + dy * dy < 4 * (long)HIT_RADIUS * HIT_RADIUS;
        } else {
            armed = edge_excess(state, ui->ea, ui->eb, ux, uy) < 2 * EDGE_THRESHOLD;
        }
        if (button == RIGHT_DRAG) {
            if (armed == ui->armed)
                return MOVE_NO_EFFECT;
            ui->armed = armed;
            return MOVE_UI_UPDATE;
        }
        armed = armed && in_panel(&g, x, y);
        ui->mode = UI_NONE;
        ui->armed = false;
        if (!armed)
            return MOVE_UI_UPDATE;
        if (mode == UI_DELPOINT)
            sprintf(buf, "%d:%d;", MOVE_DELPOINT, ui->pt);
        else
            sprintf(buf, "%d:%d-%d;", MOVE_DELEDGE, ui->ea, ui->eb);
        ui->pt = ui->ea = ui->eb = -1;
        return dupstr(buf);
    }

    return MOVE_UNUSED;
}

/* ----------------------------------------------------------------------
 * Drawing.
 */

#define ANIM_LENGTH 0.7F
#define FLASH_LENGTH 0.3F

static float *game_colours(frontend *fe, int *ncolours)
{
    float *ret = snewn(3 * NCOLOURS, float);

    game_mkhighlight(fe, ret, COL_BACKGROUND, -1, COL_SYSBACKGROUND);

#define COLOUR(c, r, g, b) do { \
        ret[(c) * 3 + 0] = (r); ret[(c) * 3 + 1] = (g); ret[(c) * 3 + 2] = (b); \
    } while (0)
    COLOUR(COL_OUTLINE, 0.3F, 0.3F, 0.3F);        /* dark grey */
    COLOUR(COL_BASEPOINT, 0.0F, 0.0F, 1.0F);      /* blue */
    COLOUR(COL_MINORPOINT, 1.0F, 0.0F, 0.0F);     /* red */
    COLOUR(COL_DRAGPOINT, 0.0F, 1.0F, 0.0F);      /* green */
    COLOUR(COL_DELPOINT, 1.0F, 0.5F, 0.0F);       /* orange */
    COLOUR(COL_HIDEPOINT, 0.3F, 0.7F, 1.0F);      /* light blue */
    COLOUR(COL_POINTOUTLINE, 0.0F, 0.0F, 0.0F);   /* black */
    COLOUR(COL_EDGE, 0.0F, 0.0F, 0.0F);           /* black */
    COLOUR(COL_DELEDGE, 1.0F, 0.5F, 0.0F);        /* orange */
    COLOUR(COL_HIDEEDGE, 0.4F, 0.4F, 0.4F);       /* grey */
    COLOUR(COL_FLASH, 1.0F, 1.0F, 1.0F);          /* white */
    COLOUR(COL_FLASH2, 0.5F, 0.5F, 0.5F);         /* grey */
#undef COLOUR

    *ncolours = NCOLOURS;
    return ret;
}

static game_drawstate *game_new_drawstate(drawing *dr, const game_state *state)
{
    game_drawstate *ds = snew(game_drawstate);
    ds->tilesize = 0;
    ds->n = state->params.n_base;
    ds->px = snewn(ds->n, float);
    ds->py = snewn(ds->n, float);
    return ds;
}

static void game_free_drawstate(drawing *dr, game_drawstate *ds)
{
    sfree(ds->px);
    sfree(ds->py);
    sfree(ds);
}

static float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

static void game_redraw(drawing *dr, game_drawstate *ds,
                        const game_state *oldstate, const game_state *state,
                        int dir, const game_ui *ui,
                        float animtime, float flashtime)
{
    const game_params *p = &state->params;
    const struct shared *sh = state->sh;
    long lim = COORDLIMIT(p->n_base) * COORDUNIT;
    int ts = ds->tilesize, bg, a, b, v;
    struct geom g;
    float r_anim, thick;
    int radius;
    /* what is drawn, and what it is compared with, to see what is going away */
    const game_state *from = (dir > 0 && oldstate) ? oldstate : state;
    const game_state *other = (dir < 0 && oldstate) ? oldstate : state;
    float *px = ds->px, *py = ds->py;
    int nw = state->g.nw;
    char status[128];
    bool dragging = ui->mode == UI_DRAG || ui->mode == UI_CONTRACT;
    int del_pt = ui->mode == UI_DELPOINT && ui->armed ? ui->pt : -1;
    int dea = ui->mode == UI_DELEDGE && ui->armed ? ui->ea : -1;
    int deb = ui->mode == UI_DELEDGE && ui->armed ? ui->eb : -1;

    geometry(p, ui->layout, ts, &g);

    if (!flashtime)
        bg = COL_BACKGROUND;
    else if (flashtime < FLASH_LENGTH / 3.0F || flashtime > 2.0F * FLASH_LENGTH / 3.0F)
        bg = COL_FLASH;
    else
        bg = COL_FLASH2;

    r_anim = oldstate ? animtime / ANIM_LENGTH : 1.0F;
    if (r_anim > 1.0F)
        r_anim = 1.0F;
    thick = ts / 12.0F;
    if (thick < 1.0F)
        thick = 1.0F;
    radius = POINTRADIUS * ts / COORDUNIT;
    if (radius < 2)
        radius = 2;

    /* the background, and the two squares */
    draw_rect(dr, 0, 0, g.W, g.H, COL_SYSBACKGROUND);
    draw_rect(dr, g.mx, g.my, g.Wm, g.Wm, bg);
    draw_rect(dr, g.bx, g.by, g.Wb, g.Wb, bg);
    draw_rect_outline(dr, g.mx, g.my, g.Wm, g.Wm, COL_OUTLINE);
    draw_rect_outline(dr, g.bx, g.by, g.Wb, g.Wb, COL_OUTLINE);

    /* the minor */
    for (a = 0; a < sh->n_min; a++)
        for (b = a + 1; b < sh->n_min; b++)
            if (set_has(MADJ(sh, a), b))
                draw_thick_line(dr, thick,
                                from_units((float)sh->mx[a], g.mx, g.Wm, lim),
                                from_units((float)sh->my[a], g.my, g.Wm, lim),
                                from_units((float)sh->mx[b], g.mx, g.Wm, lim),
                                from_units((float)sh->my[b], g.my, g.Wm, lim),
                                COL_EDGE);
    for (a = 0; a < sh->n_min; a++)
        draw_circle(dr, (int)(from_units((float)sh->mx[a], g.mx, g.Wm, lim) + 0.5F),
                    (int)(from_units((float)sh->my[a], g.my, g.Wm, lim) + 0.5F),
                    radius, COL_MINORPOINT, COL_POINTOUTLINE);

    /* where the points of the big graph are */
    for (v = set_first(BG_ALIVE(&from->g), nw); v >= 0;
         v = set_next(BG_ALIVE(&from->g), nw, v + 1)) {
        float ux, uy;
        if (dragging && ui->pt == v) {
            ux = (float)ui->dx;
            uy = (float)ui->dy;
        } else if (oldstate) {
            ux = lerp((float)oldstate->x[v], (float)state->x[v], r_anim);
            uy = lerp((float)oldstate->y[v], (float)state->y[v], r_anim);
        } else {
            ux = (float)state->x[v];
            uy = (float)state->y[v];
        }
        px[v] = from_units(ux, g.bx, g.Wb, lim);
        py[v] = from_units(uy, g.by, g.Wb, lim);
    }

    /* its edges */
    for (a = set_first(BG_ALIVE(&from->g), nw); a >= 0;
         a = set_next(BG_ALIVE(&from->g), nw, a + 1)) {
        const word_t *fa = BG_ADJ(&from->g, a);
        for (b = set_next(fa, nw, a + 1); b >= 0; b = set_next(fa, nw, b + 1)) {
            bool going;
            if ((a == dea && b == deb) || a == del_pt || b == del_pt)
                continue;              /* drawn below */
            going = !set_has(BG_ADJ(&other->g, a), b);
            draw_thick_line(dr, thick, px[a], py[a], px[b], py[b],
                            going ? COL_HIDEEDGE : COL_EDGE);
        }
    }
    if (dea >= 0)
        draw_thick_line(dr, thick, px[dea], py[dea], px[deb], py[deb], COL_DELEDGE);
    if (del_pt >= 0) {
        const word_t *fd = BG_ADJ(&from->g, del_pt);
        for (b = set_first(fd, nw); b >= 0; b = set_next(fd, nw, b + 1))
            draw_thick_line(dr, thick, px[del_pt], py[del_pt], px[b], py[b],
                            COL_DELEDGE);
    }

    /* and its points: the selected point, the one to drop on and the dragged
     * one stand out, and the neighbours of the selected point have a halo */
    for (v = set_first(BG_ALIVE(&from->g), nw); v >= 0;
         v = set_next(BG_ALIVE(&from->g), nw, v + 1)) {
        int rad = radius, col;
        if (dragging && ui->pt == v)
            continue;
        if (ui->selected >= 0 && ui->selected != v &&
            set_has(BG_ADJ(&from->g, ui->selected), v) && !oldstate)
            draw_circle(dr, (int)(px[v] + 0.5F), (int)(py[v] + 0.5F),
                        radius + ts / 6 + 2, COL_HIDEPOINT, COL_HIDEPOINT);
        if (dragging && ui->mode == UI_CONTRACT && ui->hover == v)
            rad = HOVER_RADIUS * ts / COORDUNIT;
        if (v == del_pt)
            col = COL_DELPOINT;
        else if (v == ui->selected || (ui->mode == UI_PRESS && ui->pt == v))
            col = COL_DRAGPOINT;
        else if (!set_has(BG_ALIVE(&other->g), v))
            col = COL_HIDEPOINT;
        else
            col = COL_BASEPOINT;
        draw_circle(dr, (int)(px[v] + 0.5F), (int)(py[v] + 0.5F), rad, col,
                    COL_POINTOUTLINE);
    }
    if (dragging && set_has(BG_ALIVE(&from->g), ui->pt))
        draw_circle(dr, (int)(px[ui->pt] + 0.5F), (int)(py[ui->pt] + 0.5F), radius,
                    COL_DRAGPOINT, COL_POINTOUTLINE);

    if (state->solved)
        strcpy(status, state->cheated ? "Auto-solved" : "COMPLETED!");
    else
        sprintf(status, "Points: %d (need %d)   Edges: %d (need %d)",
                bg_points(&state->g), sh->n_min, bg_edges(&state->g), sh->nmedges);
    status_bar(dr, status);

    draw_update(dr, 0, 0, g.W, g.H);
}

static float game_anim_length(const game_state *oldstate,
                              const game_state *newstate, int dir, game_ui *ui)
{
    if (((dir < 0) ? oldstate : newstate)->solved &&
        !((dir > 0) ? oldstate : newstate)->solved &&
        ((dir < 0) ? oldstate : newstate)->cheated)
        return ANIM_LENGTH;
    return 0.0F;
}

static float game_flash_length(const game_state *oldstate,
                               const game_state *newstate, int dir, game_ui *ui)
{
    if (dir > 0 && newstate->solved && !oldstate->solved && !newstate->cheated)
        return FLASH_LENGTH;
    return 0.0F;
}

static int game_status(const game_state *state)
{
    return state->solved ? +1 : 0;
}

static key_label *game_request_keys(const game_params *params, int *nkeys, int *arrow_mode)
{
    *nkeys = 0;
    *arrow_mode = ANDROID_NO_ARROWS;
    return NULL;
}

#ifdef COMBINED
#define thegame minorfinder
#endif

const struct game thegame = {
    "Minor Finder", "games.minorfinder", "minorfinder",
    default_params,
    NULL, game_preset_menu,
    decode_params,
    encode_params,
    free_params,
    dup_params,
    true, game_configure, custom_params,
    validate_params,
    new_game_desc,
    validate_desc,
    new_game,
    NULL, /* set_public_desc */
    dup_game,
    free_game,
    true, solve_game,
    false, NULL, NULL, /* can_format_as_text_now, text_format */
    get_prefs, set_prefs,
    new_ui,
    free_ui,
    NULL, /* encode_ui */
    NULL, /* decode_ui */
    game_request_keys,
    NULL, /* android_cursor_visibility */
    game_changed_state,
    NULL, /* current_key_label */
    interpret_move,
    execute_move,
    24, game_compute_size, game_set_size,
    game_colours,
    game_new_drawstate,
    game_free_drawstate,
    game_redraw,
    game_anim_length,
    game_flash_length,
    NULL, /* get_cursor_location */
    game_status,
#ifndef NO_PRINTING
    false, false, NULL, NULL,          /* print_size, print */
#endif
    true,                              /* wants_statusbar */
    false, NULL,                       /* timing_state */
    SOLVE_ANIMATES | REQUIRE_RBUTTON,  /* flags */
    hint_game,
};
