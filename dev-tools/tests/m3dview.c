/* Maze 3D, the perspective picture (maze3dr.c).
 *
 *   m3dview ray [seeds]       every picture is checked against a ray that is cast through the maze on its own: for
 *                             a grid of points of the picture the wall that the ray meets first (the room and the
 *                             side of it) has to be the wall that the polygons of the picture cover there, and
 *                             each point has to be covered by one of them only.  Mazes of many sizes, all of the
 *                             24 ways to hold the head, places all over the maze, with and without double routes.
 *   m3dview frames            the table of the turns of the original (mve) against turns done with vectors: every
 *                             one of the 24 ways to hold the head, every turn, has to give the head the way a
 *                             rigid turn gives it, and the sides of the picture have to be a right handed frame
 *   m3dview png <dir> <x> <y> <z> <target> <double> <seed> [moves [solve]]
 *                             the picture(s) of a maze as PPM files in <dir>; moves is a string of f (forward),
 *                             b (back), l, r, u, d (turns), c, a (roll), t (turn round), m (mark), h (what the hint says), one picture
 *                             after each move (view_<n>.ppm); "solve" shows the thread
 *   m3dview perf              the time of a picture in the worst places that can be found
 *
 * The test includes maze3dc.c and maze3dr.c itself (for the constants), so build it with tests/empty.c as the game:
 *   sh nb.sh prog maze3d tests/empty.c tests/m3dview.c m3dview -I<app>/app/src/main/jni/extras-stppc2x
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "maze3dc.c"
#include "maze3dr.c"

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; if (fails < 40) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* ---------------------------------------------------------------------- */
/* What the picture is made of, recorded */

struct prim {
    int is_line;
    int n;			/* corners of a polygon */
    double *xy;
    double x1, y1, x2, y2, width;
    int fill, outline, colour;
    int x, y, z, what;
};
static struct prim *prims;
static int nprims, capprims;

static void rec_polygon(void *ctx, const double *xy, int n, int fill, int outline, int x, int y, int z, int what)
{
    struct prim *p;
    if (nprims >= capprims) { capprims = capprims ? capprims * 2 : 256; prims = realloc(prims, capprims * sizeof(struct prim)); }
    p = &prims[nprims++];
    memset(p, 0, sizeof *p);
    p->n = n;
    p->xy = malloc(sizeof(double) * 2 * n);
    memcpy(p->xy, xy, sizeof(double) * 2 * n);
    p->fill = fill; p->outline = outline;
    p->x = x; p->y = y; p->z = z; p->what = what;
}

static void rec_line(void *ctx, double x1, double y1, double x2, double y2, double width, int colour)
{
    struct prim *p;
    if (nprims >= capprims) { capprims = capprims ? capprims * 2 : 256; prims = realloc(prims, capprims * sizeof(struct prim)); }
    p = &prims[nprims++];
    memset(p, 0, sizeof *p);
    p->is_line = 1;
    p->x1 = x1; p->y1 = y1; p->x2 = x2; p->y2 = y2; p->width = width; p->colour = colour;
}

static void clear_prims(void)
{
    int i;
    for (i = 0; i < nprims; i++) free(prims[i].xy);
    nprims = 0;
}

static const m3dr_sink rec_sink = { NULL, rec_polygon, rec_line };

/* ---------------------------------------------------------------------- */
/* A rasteriser for the pictures (SC times the size of the picture) */

#define SC 2
#define W (450 * SC)
static unsigned char img[W * W * 3];
static float pal[3 * M3DR_NCOLOURS];

static void putpix(int x, int y, int col)
{
    if (x < 0 || y < 0 || x >= W || y >= W) return;
    img[(y * W + x) * 3] = (unsigned char)(pal[col * 3] * 255 + 0.5);
    img[(y * W + x) * 3 + 1] = (unsigned char)(pal[col * 3 + 1] * 255 + 0.5);
    img[(y * W + x) * 3 + 2] = (unsigned char)(pal[col * 3 + 2] * 255 + 0.5);
}

static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static void fillpoly(const double *xy, int n, int col)
{
    double ymin = 1e9, ymax = -1e9;
    int i, y;
    for (i = 0; i < n; i++) { if (xy[2 * i + 1] * SC < ymin) ymin = xy[2 * i + 1] * SC; if (xy[2 * i + 1] * SC > ymax) ymax = xy[2 * i + 1] * SC; }
    for (y = (int)floor(ymin); y <= (int)ceil(ymax); y++) {
        double xs[256]; int nx = 0; double yy = y + 0.5;
        for (i = 0; i < n; i++) {
            double ax = xy[2 * i] * SC, ay = xy[2 * i + 1] * SC, bx = xy[2 * ((i + 1) % n)] * SC, by = xy[2 * ((i + 1) % n) + 1] * SC;
            if ((ay <= yy && by > yy) || (by <= yy && ay > yy)) { if (nx < 256) xs[nx++] = ax + (yy - ay) / (by - ay) * (bx - ax); }
        }
        qsort(xs, nx, sizeof(double), cmpd);
        for (i = 0; i + 1 < nx; i += 2) {
            int x;
            for (x = (int)floor(xs[i] + 0.5); x < (int)floor(xs[i + 1] + 0.5); x++) putpix(x, y, col);
        }
    }
}

static void rline(double x1, double y1, double x2, double y2, double width, int col)
{
    double dx = x2 - x1, dy = y2 - y1, len = sqrt(dx * dx + dy * dy), w = (width < 1 ? 1 : width) * 0.5 / SC * 1.0;
    double q[8];
    if (len < 1e-9) return;
    dx /= len; dy /= len;
    q[0] = x1 - dy * w; q[1] = y1 + dx * w;
    q[2] = x1 + dy * w; q[3] = y1 - dx * w;
    q[4] = x2 + dy * w; q[5] = y2 - dx * w;
    q[6] = x2 - dy * w; q[7] = y2 + dx * w;
    fillpoly(q, 4, col);
}

static void raster(void)
{
    int i;
    for (i = 0; i < nprims; i++) {
        struct prim *p = &prims[i];
        if (p->is_line) rline(p->x1, p->y1, p->x2, p->y2, p->width, p->colour);
        else fillpoly(p->xy, p->n, p->fill);
    }
}

static void write_ppm(const char *name)
{
    FILE *f = fopen(name, "wb");
    if (!f) { perror(name); return; }
    fprintf(f, "P6\n%d %d\n255\n", W, W);
    fwrite(img, 1, sizeof img, f);
    fclose(f);
}

/* ---------------------------------------------------------------------- */
/* The ray */

struct hit { int fog; int x, y, z, rd; int depth; };

static struct hit castray(MAZE *maze, const MAZEVIEW *view, double sx, double sy)
{
    double dx = (sx - CENTRE) / FOCAL, dy = -(sy - CENTRE) / FOCAL;
    int x = view->x, y = view->y, z = view->z, i = 0, j = 0, k = 0, depth = 0;
    struct hit h;

    for (;;) {
        double tz = CAM + k + 1, tx = 1e30, ty = 1e30, t;
        int rd = MAZE_D_F, c, wall;
        if (dx > 0) { tx = (i + 0.5) / dx; } else if (dx < 0) { tx = (i - 0.5) / dx; }
        if (dy > 0) { ty = (j + 0.5) / dy; } else if (dy < 0) { ty = (j - 0.5) / dy; }
        t = tz;
        if (tx < t) { t = tx; rd = dx > 0 ? MAZE_D_R : MAZE_D_L; }
        if (ty < t) { t = ty; rd = dy > 0 ? MAZE_D_U : MAZE_D_D; }
        c = view->compass[rd];
        wall = (m3d_room(maze, x, y, z) >> c) & 1;
        if (!wall) {
            int nr = m3d_room(maze, x + cdx[c], y + cdy[c], z + cdz[c]);
            if (nr < 0 || (nr & MAZE_ROOM_UNBUILT)) wall = 1;
        }
        if (wall) { h.fog = 0; h.x = x; h.y = y; h.z = z; h.rd = rd; h.depth = depth; return h; }
        if (depth + 1 >= MAX_DEPTH) { h.fog = 1; h.x = h.y = h.z = h.rd = -1; h.depth = depth; return h; }
        x += cdx[c]; y += cdy[c]; z += cdz[c];
        i += ri[rd]; j += rj[rd]; k += rk[rd];
        depth++;
    }
}

static int inside(const struct prim *p, double px, double py)
{
    int i, in = 0;
    for (i = 0; i < p->n; i++) {
        double ax = p->xy[2 * i], ay = p->xy[2 * i + 1], bx = p->xy[2 * ((i + 1) % p->n)], by = p->xy[2 * ((i + 1) % p->n) + 1];
        if ((ay <= py && by > py) || (by <= py && ay > py)) {
            double xc = ax + (py - ay) / (by - ay) * (bx - ax);
            if (xc > px) in = !in;
        }
    }
    return in;
}

static int same_hit(const struct hit *a, const struct hit *b)
{
    return a->fog == b->fog && (a->fog || (a->x == b->x && a->y == b->y && a->z == b->z && a->rd == b->rd));
}

static long samples, compared, exact, tolerated, wrong, overlaps, nothing;
static long truncated_pics, pics;

/* Checks one picture against the rays */
static void check_picture(MAZE *maze, const MAZEVIEW *view, M3DR *r, int step, const char *what)
{
    m3dr_info info;
    double px, py;
    int bad = 0;

    clear_prims();
    m3dr_draw(r, maze, view, 0, 0, &rec_sink, &info);
    pics++;
    if (info.truncated) { truncated_pics++; return; }	/* (the rays don't stop where it did) */

    /* (the points are not on the lines of a grid: two polygons of the same room that meet along a line would both
     * have, or both not have, a point that is exactly on it) */
    for (py = step / 2.0 + 0.2113; py < PIC; py += step)
        for (px = step / 2.0 + 0.1371; px < PIC; px += step) {
            static const double off[4][2] = { { 0.45, 0 }, { -0.45, 0 }, { 0, 0.45 }, { 0, -0.45 } };
            struct hit h0 = castray(maze, view, px, py), h;
            int t, boundary = 0, i, count = 0, last = -1;
            samples++;
            for (t = 0; t < 4; t++) {
                h = castray(maze, view, px + off[t][0], py + off[t][1]);
                if (!same_hit(&h, &h0)) boundary = 1;
            }
            if (boundary) continue;
            compared++;
            for (i = 0; i < nprims; i++) {
                const struct prim *p = &prims[i];
                if (p->is_line || p->what > M3DR_FOG) continue;
                if (inside(p, px, py)) { count++; last = i; }
            }
            if (count > 1) { overlaps++; if (bad++ < 3) printf("  %s: %d polygons at (%.1f, %.1f)\n", what, count, px, py); }
            if (count == 0) {
                /* a part so small that it was left out (or the rays went through many openings) is the fog */
                if (h0.fog || h0.depth >= 3) { tolerated++; continue; }
                nothing++;
                if (bad++ < 3) printf("  %s: nothing at (%.1f, %.1f), the ray meets room %d,%d,%d side %d (depth %d)\n", what, px, py, h0.x, h0.y, h0.z, h0.rd, h0.depth);
                continue;
            }
            {
                const struct prim *p = &prims[last];
                struct hit g;
                g.fog = (p->what == M3DR_FOG); g.x = p->x; g.y = p->y; g.z = p->z; g.rd = p->what; g.depth = 0;
                if (same_hit(&g, &h0)) exact++;
                else {
                    wrong++;
                    if (bad++ < 3) printf("  %s: at (%.1f, %.1f) the polygon is %s room %d,%d,%d side %d, the ray meets %s room %d,%d,%d side %d (depth %d)\n",
                                          what, px, py, g.fog ? "fog" : "wall", g.x, g.y, g.z, g.rd, h0.fog ? "fog" : "wall", h0.x, h0.y, h0.z, h0.rd, h0.depth);
                }
            }
        }
    CHECK(bad == 0, "%s: %d bad points", what, bad);
}

/* the 24 ways to hold the head */
static int orientations(int *out)
{
    int f, t, n = 0;
    for (f = 0; f < 6; f++)
        for (t = 0; t < 6; t++) {
            int a = f * 6 + t;
            if (mve[a * 8] != -1) out[n++] = (f << 4) | t;
        }
    return n;
}

static unsigned long long rng = 88172645463325252ULL;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)((rng >> 11) % n); }

static void do_ray(int argc, char **argv)
{
    static const int sizes[][3] = {
        { 3, 2, 1 }, { 2, 3, 2 }, { 4, 4, 4 }, { 6, 5, 4 }, { 8, 8, 1 }, { 1, 9, 9 }, { 12, 12, 12 }, { 2, 2, 40 }, { 25, 25, 3 }
    };
    int nseeds = argc > 0 ? atoi(argv[0]) : 3;
    int s, z, o, n, ori[36];
    M3DR *r = m3dr_new();
    double t0 = now();

    n = orientations(ori);
    CHECK(n == 24, "%d valid ways to hold the head, expected 24", n);
    for (z = 0; z < (int)(sizeof sizes / sizeof sizes[0]); z++)
        for (s = 0; s < nseeds; s++) {
            int target = (z + s) % 4, dbl = (s + z / 2) % 2;
            MAZE *maze = m3d_new(sizes[z][0], sizes[z][1], sizes[z][2], target, dbl, 1000 + 17 * s + z);
            int tries;
            if (!maze) { printf("no maze\n"); continue; }
            for (tries = 0; tries < 6; tries++) {
                int x, y, zz, room;
                do {
                    x = rnd(maze->xx); y = rnd(maze->yy); zz = rnd(maze->zz);
                    room = m3d_room(maze, x, y, zz);
                } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
                if (tries == 0) { x = maze->tar_x; y = maze->tar_y; zz = maze->tar_z; }
                for (o = 0; o < n; o++) {
                    MAZEVIEW view;
                    char what[100];
                    if (m3d_setpos(maze, x, y, zz, ori[o], 0, -1, -1) != 0) { CHECK(0, "setpos"); continue; }
                    m3d_view(maze, &view);
                    sprintf(what, "%dx%dx%d t%d d%d (%d,%d,%d) ori %02x", sizes[z][0], sizes[z][1], sizes[z][2], target, dbl, x, y, zz, ori[o]);
                    check_picture(maze, &view, r, 5, what);
                }
            }
            m3d_free(maze);
        }
    m3dr_free(r);
    printf("%ld pictures (%ld cut short by the limits), %ld points, %ld compared (the rest is at a border), %ld right, "
           "%ld wrong, %ld covered twice, %ld not covered, %ld left to the fog; %.1f s\n",
           pics, truncated_pics, samples, compared, exact, wrong, overlaps, nothing, tolerated, now() - t0);
    CHECK(wrong == 0 && overlaps == 0 && nothing == 0, "the pictures do not agree with the rays");
    CHECK(compared > 1000, "too few points compared");
}

/* ---------------------------------------------------------------------- */
/* The turns */

static void vec(int compass, int v[3])
{
    v[0] = cdx[compass]; v[1] = cdy[compass]; v[2] = cdz[compass];
}

static void cross(const int a[3], const int b[3], int o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static int veq(const int a[3], const int b[3]) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }
static void vneg(const int a[3], int o[3]) { o[0] = -a[0]; o[1] = -a[1]; o[2] = -a[2]; }
static void vset(int o[3], const int a[3]) { o[0] = a[0]; o[1] = a[1]; o[2] = a[2]; }

struct frame { int f[3], r[3], u[3]; };

static void get_frame(MAZE *maze, struct frame *fr)
{
    MAZEVIEW view;
    m3d_view(maze, &view);
    vec(view.compass[MAZE_D_F], fr->f);
    vec(view.compass[MAZE_D_R], fr->r);
    vec(view.compass[MAZE_D_U], fr->u);
}

static void do_frames(void)
{
    static const char *names[] = { "forward", "turn round", "left", "right", "up", "down", "clockwise", "anticlockwise" };
    static const int moves[] = { MAZE_TURN, MAZE_LEFT, MAZE_RIGHT, MAZE_UP, MAZE_DOWN, MAZE_CLOCK, MAZE_ANTICLOCK };
    int ori[36], n, o, m, bad = 0;
    MAZE *maze = m3d_new(5, 5, 5, MAZE_ANYWHERE, 0, 77);

    n = orientations(ori);
    CHECK(n == 24, "%d ways", n);
    for (o = 0; o < n; o++) {
        struct frame a, b, e;
        int cr[3], l[3], nr[3];
        for (m = 0; m < (int)(sizeof moves / sizeof moves[0]); m++) {
            MAZEVIEW view;
            m3d_setpos(maze, 2, 2, 2, ori[o], 0, -1, -1);
            get_frame(maze, &a);
            m3d_view(maze, &view);
            /* the sides of the picture are a right handed frame: right = forward x up */
            cross(a.f, a.u, cr);
            if (!veq(cr, a.r)) { if (m == 0 && bad++ < 20) printf("ori %02x: right is not forward x up\n", ori[o]); fails++; }
            /* ... and the six sides are six different directions */
            {
                int seen = 0, i;
                for (i = 0; i < 6; i++) seen |= 1 << view.compass[i];
                CHECK(seen == 0x3f, "ori %02x: the sides are not six directions", ori[o]);
            }
            m3d_move(maze, (char)moves[m]);
            get_frame(maze, &b);
            e = a;
            vneg(a.r, l);
            vneg(a.r, nr);
            switch (moves[m]) {
            case MAZE_TURN: vneg(a.f, e.f); vneg(a.r, e.r); break;
            case MAZE_LEFT: vneg(a.r, e.f); vset(e.r, a.f); break;
            case MAZE_RIGHT: vset(e.f, a.r); vneg(a.f, e.r); break;
            case MAZE_UP: vset(e.f, a.u); vneg(a.f, e.u); break;
            case MAZE_DOWN: vneg(a.u, e.f); vset(e.u, a.f); break;
            case MAZE_CLOCK: vset(e.u, a.r); vneg(a.u, e.r); break;
            case MAZE_ANTICLOCK: vneg(a.r, e.u); vset(e.r, a.u); break;
            }
            if (!veq(b.f, e.f) || !veq(b.r, e.r) || !veq(b.u, e.u)) {
                if (bad++ < 20)
                    printf("ori %02x, %s: forward %d%d%d right %d%d%d up %d%d%d, the turn gives forward %d%d%d right %d%d%d up %d%d%d, expected forward %d%d%d right %d%d%d up %d%d%d\n",
                           ori[o], names[moves[m] == MAZE_TURN ? 1 : moves[m]],
                           a.f[0], a.f[1], a.f[2], a.r[0], a.r[1], a.r[2], a.u[0], a.u[1], a.u[2],
                           b.f[0], b.f[1], b.f[2], b.r[0], b.r[1], b.r[2], b.u[0], b.u[1], b.u[2],
                           e.f[0], e.f[1], e.f[2], e.r[0], e.r[1], e.r[2], e.u[0], e.u[1], e.u[2]);
                fails++;
            }
        }
    }
    m3d_free(maze);
    printf("%d ways to hold the head, %d turns each: %s\n", n, (int)(sizeof moves / sizeof moves[0]), bad ? "PROBLEMS" : "all agree with turns done with vectors");
}

/* ---------------------------------------------------------------------- */

static void do_png(int argc, char **argv)
{
    MAZE *maze;
    MAZEVIEW view;
    M3DR *r = m3dr_new();
    m3dr_info info;
    const char *dir, *moves = "";
    int n = 0, solve = 0;
    char name[300];
    float *p = pal;

    if (argc < 7) { printf("usage: m3dview png <dir> <x> <y> <z> <target> <double> <seed> [moves [solve]]\n"); return; }
    dir = argv[0];
    maze = m3d_new(atoi(argv[1]), atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]));
    if (!maze) { printf("no maze\n"); return; }
    if (argc > 7) moves = argv[7];
    if (argc > 8 && !strcmp(argv[8], "solve")) { solve = 1; m3d_setmode(maze, 4); }
    m3dr_palette(p);
    m3d_setpos(maze, maze->lost_x, maze->lost_y, maze->lost_z, maze->lost_dir, 0, -1, -1);

    for (;; n++) {
        double t0;
        m3d_view(maze, &view);
        clear_prims();
        t0 = now();
        m3dr_draw(r, maze, &view, solve && !view.cell[0].target, 0, &rec_sink, &info);
        t0 = now() - t0;
        memset(img, 0, sizeof img);
        raster();
        sprintf(name, "%s/view_%d.ppm", dir, n);
        write_ppm(name);
        printf("%s: position %d,%d,%d facing %c%c%s, %d rooms drawn in %.2f ms, %d primitives%s%s\n", name, view.x, view.y, view.z,
               "NSWEUD"[view.compass[MAZE_D_F]], "NSWEUD"[view.compass[MAZE_D_U]], view.cell[0].target ? " (the target)" : "",
               info.visits, t0 * 1000, nprims, info.truncated ? ", cut short" : "", info.target_seen ? ", target seen" : "");
        if (!moves[n]) break;
        switch (moves[n]) {
        case 'f': m3d_move(maze, MAZE_FORWARD); break;
        case 'b': m3d_move(maze, MAZE_BACK); break;
        case 'l': m3d_move(maze, MAZE_LEFT); break;
        case 'r': m3d_move(maze, MAZE_RIGHT); break;
        case 'u': m3d_move(maze, MAZE_UP); break;
        case 'd': m3d_move(maze, MAZE_DOWN); break;
        case 'c': m3d_move(maze, MAZE_CLOCK); break;
        case 'a': m3d_move(maze, MAZE_ANTICLOCK); break;
        case 't': m3d_move(maze, MAZE_TURN); break;
        case 'm': m3d_move(maze, MAZE_MARK); break;
        case 'h': {		/* the move that the hint gives */
            int x, y, z, d, m, t, mv;
            long moves, rots;
            m3d_getpos(maze, &x, &y, &z, &d, &m, &t, &moves, &rots);
            mv = m3d_hint_move(maze, x, y, z, d);
            if (mv >= 0) m3d_move(maze, (char)mv);
            break;
        }
        }
    }
    m3dr_free(r);
    m3d_free(maze);
}

static void do_perf(void)
{
    static const int sizes[][3] = { { 20, 20, 20 }, { 60, 60, 60 }, { 200, 200, 4 }, { 100, 100, 100 } };
    M3DR *r = m3dr_new();
    int z, dbl;
    for (z = 0; z < 4; z++)
        for (dbl = 0; dbl < 2; dbl++) {
            MAZE *maze = m3d_new(sizes[z][0], sizes[z][1], sizes[z][2], MAZE_ANYWHERE, dbl, 5);
            double worst = 0, total = 0; int maxv = 0, i, cnt = 0, trunc = 0;
            if (!maze) continue;
            for (i = 0; i < 300; i++) {
                int x, y, zz, room, o, ori[36], n;
                MAZEVIEW view; m3dr_info info; double t0;
                do { x = rnd(maze->xx); y = rnd(maze->yy); zz = rnd(maze->zz); room = m3d_room(maze, x, y, zz); } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
                n = orientations(ori);
                o = rnd(n);
                m3d_setpos(maze, x, y, zz, ori[o], 0, -1, -1);
                m3d_view(maze, &view);
                clear_prims();
                t0 = now();
                m3dr_draw(r, maze, &view, 1, 0, &rec_sink, &info);
                t0 = now() - t0;
                if (t0 > worst) worst = t0;
                total += t0; cnt++;
                if (info.visits > maxv) maxv = info.visits;
                trunc += info.truncated;
            }
            printf("%dx%dx%d double %d: mean %.3f ms, worst %.3f ms (recording the polygons), most rooms in a picture %d, %d cut short\n",
                   sizes[z][0], sizes[z][1], sizes[z][2], dbl, total / cnt * 1000, worst * 1000, maxv, trunc);
            m3d_free(maze);
        }
    m3dr_free(r);
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: m3dview ray|frames|png|perf ...\n"); return 2; }
    if (!strcmp(argv[1], "ray")) do_ray(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "frames")) do_frames();
    else if (!strcmp(argv[1], "png")) do_png(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "perf")) do_perf();
    else { printf("what?\n"); return 2; }
    printf(fails ? "%d FAILURES\n" : "all fine\n", fails);
    return fails != 0;
}
