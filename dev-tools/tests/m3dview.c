/* Maze 3D, the perspective picture (maze3dr.c).
 *
 *   m3dview ray [seeds]       every picture is checked against a ray that is cast through the maze on its own: for
 *                             a grid of points of the picture the wall that the ray meets first (the room and the
 *                             side of it) has to be the wall that the polygons of the picture cover there, and
 *                             each point has to be covered by one of them only.  Mazes of many sizes, all of the
 *                             24 ways to hold the head, places all over the maze, with and without double routes.
 *   m3dview camray [seeds]    the same for the pictures that are made from other eyes (looking about at any angle, walking
 *                             forward and back, as the drag of a finger does): each of them has to agree with the rays
 *                             that are cast from that eye
 *   m3dview quarter           the eye turned by whole quarters of a turn is the eye of the state that the moves of the game lead to, and
 *                             gives the same picture
 *   m3dview edges             the lines of a picture: a thin (1 unit) dark line round every wall and every opening, in the shades of the
 *                             edges (black, fading into the fog; there is no light line), and the thick ones of the marks; the lines that
 *                             the sides of the room one is in have to be there, as the geometry has them (clipped to the picture)
 *   m3dview walls             the colours of the walls (m3dr_set_walls: by the direction of the wall, or one colour for all of them - grey,
 *                             brick, green, blue): the palette (all colours are colours, the roles of a wall are told apart, the thread, the
 *                             marks and the target stand out from every wall), and the pictures from the standard eye and from other eyes made
 *                             with each of the choices have to be the same pictures but for the hue of the walls (the same polygons and
 *                             lines, the same shades), the hue is the one of the choice (the direction of the wall, or the one colour),
 *                             and a choice that is not one is the colours of the directions
 *   m3dview frames            the table of the turns of the original (mve) against turns done with vectors: every
 *                             one of the 24 ways to hold the head, every turn, has to give the head the way a
 *                             rigid turn gives it, and the sides of the picture have to be a right handed frame
 *   m3dview png <dir> <x> <y> <z> <target> <double> <seed> [moves [solve]]
 *                             the picture(s) of a maze as PPM files in <dir>; moves is a string of f (forward),
 *                             b (back), l, r, u, d (turns), c, a (roll), t (turn round), m (mark), h (what the hint says), one picture
 *                             after each move (view_<n>.ppm); "solve" shows the thread
 *   m3dview cam <dir> <x> <y> <z> <target> <double> <seed> <moves> <poses> [solve]
 *                             the picture seen from other eyes (turned, tilted, rolled or walked on: poses y30p10, w0.4 ...), one PPM each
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

/* the renderer, with the colours of the walls that M3DWALLS says (0 by the direction of the wall, 1 grey, 2 brick, 3 green, 4 blue) */
static M3DR *new_renderer(void)
{
    M3DR *r = m3dr_new();
    if (getenv("M3DWALLS")) m3dr_set_walls(r, atoi(getenv("M3DWALLS")));
    return r;
}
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

/*
 * What the picture says about the target (m3dr_info): the target is "seen" if, and only if, some of its ball is in the picture (a polygon
 * with what == M3DR_TARGET was made), and then its middle and its size are numbers.  (The game keeps where the ball was seen for the flash
 * when the target is reached.  The eye that looks to the side has the ball in front of it and not in the picture, and the renderer used to
 * say that the target was seen, with a middle that was far outside the picture.)  Returns the number of faults.
 */
static long target_faults;
static void check_info(const m3dr_info *info, const char *what)
{
    int i, polygons = 0;
    for (i = 0; i < nprims; i++) if (!prims[i].is_line && prims[i].what == M3DR_TARGET) polygons++;
    if (!!info->target_seen != (polygons > 0)) {
        if (target_faults++ < 5) printf("  %s: the target is %s seen but %d polygons of the ball were made\n", what, info->target_seen ? "" : "not", polygons);
    } else if (info->target_seen && !(isfinite(info->target_x) && isfinite(info->target_y) && isfinite(info->target_r) && info->target_r > 0)) {
        if (target_faults++ < 5) printf("  %s: the ball of the target is at %g, %g with the radius %g\n", what, info->target_x, info->target_y, info->target_r);
    }
}

/* The recorded primitives as lines of text that don't depend on the order of the primitives, of the corners of a polygon,
 * of the two ends of a line, or on the side (what) of the room that a polygon is: sorted */
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int cmp_dbl2(const void *a, const void *b)
{
    const double *x = a, *y = b;
    if (x[0] != y[0]) return x[0] < y[0] ? -1 : 1;
    return x[1] < y[1] ? -1 : x[1] > y[1];
}

static double tidy(double v) { double r = floor(v * 1e4 + 0.5) / 1e4; return r == 0 ? 0.0 : r; }

static int on_border(double x1, double y1, double x2, double y2)
{
    return (x1 == 0 && x2 == 0) || (x1 == PIC && x2 == PIC) || (y1 == 0 && y2 == 0) || (y1 == PIC && y2 == PIC);
}

static char **canon_prims(void)
{
    char **out = malloc(sizeof(char *) * (nprims + 1));
    int i, k, nout = 0;
    for (i = 0; i < nprims; i++) {
        const struct prim *p = &prims[i];
        char buf[4000], *q = buf;
        if (p->is_line) {
            double e[2][2] = { { tidy(p->x1), tidy(p->y1) }, { tidy(p->x2), tidy(p->y2) } };
            /* (a line that lies along the edge of the picture is half out of it and may or may not be left out where it
             * lies on it to the last digit) */
            if (on_border(e[0][0], e[0][1], e[1][0], e[1][1])) continue;
            qsort(e, 2, sizeof e[0], cmp_dbl2);
            q += sprintf(q, "L %.4f %.4f %.4f %.4f w%.4f c%d", e[0][0], e[0][1], e[1][0], e[1][1], p->width, p->colour);
        } else {
            double c[256][2], d[256][2];
            int n = p->n < 256 ? p->n : 256, m = 0;
            for (k = 0; k < n; k++) { c[k][0] = tidy(p->xy[2 * k]); c[k][1] = tidy(p->xy[2 * k + 1]); }
            /* (a corner that lies on the line between the ones next to it is not one) */
            for (k = 0; k < n; k++) {
                const double *a = c[(k + n - 1) % n], *b = c[k], *e2 = c[(k + 1) % n];
                double cr = (b[0] - a[0]) * (e2[1] - b[1]) - (b[1] - a[1]) * (e2[0] - b[0]);
                if (fabs(cr) < 1e-2 || (b[0] == a[0] && b[1] == a[1])) continue;
                d[m][0] = b[0]; d[m][1] = b[1]; m++;
            }
            qsort(d, m, sizeof d[0], cmp_dbl2);
            q += sprintf(q, "P f%d o%d room %d,%d,%d%s:", p->fill, p->outline, p->x, p->y, p->z, p->what > M3DR_FOG ? " other" : "");
            for (k = 0; k < m; k++) q += sprintf(q, " %.4f,%.4f", d[k][0], d[k][1]);
        }
        out[nout++] = strdup(buf);
    }
    out[nout] = NULL;
    qsort(out, nout, sizeof(char *), cmp_str);
    return out;
}

static void free_canon(char **c)
{
    int i;
    for (i = 0; c[i]; i++) free(c[i]);
    free(c);
}

static void dump_prims(const char *name)
{
    FILE *f = fopen(name, "w");
    int i, k;
    if (!f) return;
    for (i = 0; i < nprims; i++) {
        const struct prim *p = &prims[i];
        if (p->is_line) fprintf(f, "L %.3f %.3f %.3f %.3f w%.3f c%d\n", p->x1, p->y1, p->x2, p->y2, p->width, p->colour);
        else {
            fprintf(f, "P fill%d out%d room %d,%d,%d what%d:", p->fill, p->outline, p->x, p->y, p->z, p->what);
            for (k = 0; k < p->n; k++) fprintf(f, " %.3f,%.3f", p->xy[2 * k], p->xy[2 * k + 1]);
            fprintf(f, "\n");
        }
    }
    fclose(f);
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

/*
 * The first wall that the ray through the point (sx, sy) of the picture meets, from the eye of a camera, in the rooms
 * that the picture is made of: the ray goes into the first room (the cube that the eye looks at; it may enter it through
 * a side that the eye sees from the outside, which is glass) and from there through the rooms, from the inside of each.
 * fog = 2 is a ray that misses the first room (the picture must not have a point like that).
 */
static struct hit castray_cam(MAZE *maze, const MAZEVIEW *view, const m3dr_cam *cam, double sx, double sy)
{
    double dx = (sx - CENTRE) / FOCAL, dy = -(sy - CENTRE) / FOCAL;
    double d[3], e[3];
    int x = view->x, y = view->y, z = view->z, i = 0, j = 0, k = 0, depth = 0, a, first = 1;
    struct hit h;

    for (a = 0; a < 3; a++) {
        d[a] = cam->fwd[a] + dx * cam->right[a] + dy * cam->up[a];
        e[a] = cam->eye[a];
    }
    for (;;) {
        double lo[3], hi[3], t[3], tt, tin = -1e30;
        int rd, c, wall, ax;
        lo[0] = i - 0.5; hi[0] = i + 0.5;
        lo[1] = j - 0.5; hi[1] = j + 0.5;
        lo[2] = CAM + k; hi[2] = CAM + k + 1;
        for (a = 0; a < 3; a++) {
            double ta, tb;
            if (fabs(d[a]) < 1e-15) {
                t[a] = 1e30;
                if (e[a] < lo[a] || e[a] > hi[a]) tin = 1e30;
                continue;
            }
            ta = (lo[a] - e[a]) / d[a];
            tb = (hi[a] - e[a]) / d[a];
            if (d[a] > 0) { t[a] = tb; if (ta > tin) tin = ta; }
            else { t[a] = ta; if (tb > tin) tin = tb; }
        }
        ax = 0; tt = t[0];
        if (t[1] < tt) { tt = t[1]; ax = 1; }
        if (t[2] < tt) { tt = t[2]; ax = 2; }
        if (first && (tin > tt || tt < 0)) { h.fog = 2; h.x = h.y = h.z = h.rd = -1; h.depth = 0; return h; }
        first = 0;
        rd = ax == 0 ? (d[0] > 0 ? MAZE_D_R : MAZE_D_L) : ax == 1 ? (d[1] > 0 ? MAZE_D_U : MAZE_D_D) : (d[2] > 0 ? MAZE_D_F : MAZE_D_B);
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

static struct hit castray(MAZE *maze, const MAZEVIEW *view, double sx, double sy)
{
    m3dr_cam cam;
    m3dr_cam_standard(&cam);
    return castray_cam(maze, view, &cam, sx, sy);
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

static long samples, compared, exact, tolerated, wrong, overlaps, nothing, missed;
static long truncated_pics, pics;

/* Checks one picture (made from the eye of a camera) against the rays */
static void check_picture_cam(MAZE *maze, const MAZEVIEW *view, const m3dr_cam *cam, M3DR *r, int step, const char *what)
{
    m3dr_info info;
    double px, py;
    int bad = 0;

    clear_prims();
    m3dr_draw_cam(r, maze, view, cam, 0, 0, &rec_sink, &info);
    pics++;
    check_info(&info, what);
    if (info.truncated) { truncated_pics++; return; }	/* (the rays don't stop where it did) */

    /* (the points are not on the lines of a grid: two polygons of the same room that meet along a line would both
     * have, or both not have, a point that is exactly on it) */
    for (py = step / 2.0 + 0.2113; py < PIC; py += step)
        for (px = step / 2.0 + 0.1371; px < PIC; px += step) {
            static const double off[4][2] = { { 0.45, 0 }, { -0.45, 0 }, { 0, 0.45 }, { 0, -0.45 } };
            struct hit h0 = castray_cam(maze, view, cam, px, py), h;
            int t, boundary = 0, i, count = 0, last = -1;
            samples++;
            for (t = 0; t < 4; t++) {
                h = castray_cam(maze, view, cam, px + off[t][0], py + off[t][1]);
                if (!same_hit(&h, &h0)) boundary = 1;
            }
            if (boundary) continue;
            if (h0.fog == 2) { missed++; if (bad++ < 3) printf("  %s: the ray at (%.1f, %.1f) misses the first room\n", what, px, py); continue; }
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

static void check_picture(MAZE *maze, const MAZEVIEW *view, M3DR *r, int step, const char *what)
{
    m3dr_cam cam;
    m3dr_cam_standard(&cam);
    check_picture_cam(maze, view, &cam, r, step, what);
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
    M3DR *r = new_renderer();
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
    CHECK(target_faults == 0, "the target of a picture is not what its ball says (%ld times)", target_faults);
    CHECK(compared > 1000, "too few points compared");
}

/* ---------------------------------------------------------------------- */
/* The pictures that are made from other eyes */

static double pose_angle(void)
{
    switch (rnd(7)) {
    case 0: return 0;
    case 1: return 90.0 * ((int)rnd(9) - 4);
    case 2: return 90.0 * ((int)rnd(9) - 4) + ((int)rnd(2001) - 1000) / 100.0;
    case 3: return 90.0 * ((int)rnd(5) - 2) + ((int)rnd(201) - 100) / 100.0;
    default: return (int)rnd(36001) / 100.0 - 180;
    }
}

/* How many steps forward (back = 0) or backward (back = 1) there are from the place, facing d, at most 6 */
static int steps_free(MAZE *maze, int x, int y, int z, int d, int back, int most)
{
    int n = 0;
    MAZEVIEW v;
    if (m3d_setpos(maze, x, y, z, d, 0, -1, -1) != 0) return 0;
    while (n < most && m3d_can_step(maze, x, y, z, d, back)) {
        int c;
        m3d_view(maze, &v);
        c = back ? v.compass[MAZE_D_B] : v.compass[MAZE_D_F];
        x += cdx[c]; y += cdy[c]; z += cdz[c];
        n++;
        if (m3d_setpos(maze, x, y, z, d, 0, -1, -1) != 0) break;
    }
    return n;
}

/*
 * m3dview camray [seeds]: the pictures from the eyes that the drag of the finger gives (looking about, any angles, and
 * walking forward and back) are checked against the rays as the pictures of the standard eye are
 */
static void do_camray(int argc, char **argv)
{
    static const int sizes[][3] = {
        { 3, 2, 1 }, { 2, 3, 2 }, { 4, 4, 4 }, { 6, 5, 4 }, { 8, 8, 1 }, { 1, 9, 9 }, { 12, 12, 12 }, { 2, 2, 40 }, { 25, 25, 3 }
    };
    int nseeds = argc > 0 ? atoi(argv[0]) : 3;
    int s, z, n, ori[36], looks = 0, walks = 0, skipped = 0;
    M3DR *r = new_renderer();
    double t0 = now();

    n = orientations(ori);
    CHECK(n == 24, "%d valid ways to hold the head, expected 24", n);
    for (z = 0; z < (int)(sizeof sizes / sizeof sizes[0]); z++)
        for (s = 0; s < nseeds; s++) {
            int target = (z + s) % 4, dbl = (s + z / 2) % 2;
            MAZE *maze = m3d_new(sizes[z][0], sizes[z][1], sizes[z][2], target, dbl, 2000 + 17 * s + z);
            int tries;
            if (!maze) { printf("no maze\n"); continue; }
            for (tries = 0; tries < 8; tries++) {
                int x, y, zz, room, o, k;
                do {
                    x = rnd(maze->xx); y = rnd(maze->yy); zz = rnd(maze->zz);
                    room = m3d_room(maze, x, y, zz);
                } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
                if (tries == 0) { x = maze->tar_x; y = maze->tar_y; zz = maze->tar_z; }
                o = rnd(24);
                for (k = 0; k < 24; k++) {
                    MAZEVIEW view, v2;
                    m3dr_cam cam;
                    char what[160];
                    if (k % 3 != 2) {
                        /* looking about */
                        double yaw = pose_angle(), pitch = pose_angle(), roll = pose_angle();
                        if (rnd(3) == 0) roll = 0;
                        if (rnd(3) == 0) pitch = 0;
                        if (m3d_setpos(maze, x, y, zz, ori[(o + k) % 24], 0, -1, -1) != 0) { CHECK(0, "setpos"); continue; }
                        m3d_view(maze, &view);
                        m3dr_cam_look(&cam, yaw * M_PI / 180, pitch * M_PI / 180, roll * M_PI / 180);
                        sprintf(what, "%dx%dx%d t%d d%d (%d,%d,%d) ori %02x yaw %.2f pitch %.2f roll %.2f", sizes[z][0], sizes[z][1], sizes[z][2], target, dbl, x, y, zz, ori[(o + k) % 24], yaw, pitch, roll);
                        check_picture_cam(maze, &view, &cam, r, 5, what);
                        looks++;
                    } else {
                        /* walking */
                        int d = ori[(o + k) % 24], nf = steps_free(maze, x, y, zz, d, 0, 6), nb = steps_free(maze, x, y, zz, d, 1, 6), shift;
                        double w = (int)rnd(1001) / 1000.0 * (nf + nb + 1) - nb;
                        if (nf + nb == 0 && rnd(2)) w = (int)rnd(1000) / 1000.0;
                        if (rnd(4) == 0) w = floor(w);
                        if (m3d_setpos(maze, x, y, zz, d, 0, -1, -1) != 0) { CHECK(0, "setpos"); continue; }
                        m3d_view(maze, &view);
                        v2 = view;
                        shift = (int)floor(w);
                        if (shift > nf || shift < -nb) { skipped++; continue; }
                        v2.x += shift * cdx[view.compass[MAZE_D_F]];
                        v2.y += shift * cdy[view.compass[MAZE_D_F]];
                        v2.z += shift * cdz[view.compass[MAZE_D_F]];
                        m3dr_cam_walk(&cam, w - shift);
                        sprintf(what, "%dx%dx%d t%d d%d (%d,%d,%d) ori %02x walk %.3f (steps free: %d forward, %d back)", sizes[z][0], sizes[z][1], sizes[z][2], target, dbl, x, y, zz, d, w, nf, nb);
                        check_picture_cam(maze, &v2, &cam, r, 5, what);
                        walks++;
                    }
                }
            }
            m3d_free(maze);
        }
    m3dr_free(r);
    printf("%ld pictures (%d looking about, %d walking, %d walks that could not be, %ld cut short by the limits), %ld points, %ld compared (the rest is at a border), %ld right, "
           "%ld wrong, %ld covered twice, %ld not covered, %ld missing the first room, %ld left to the fog; %.1f s\n",
           pics, looks, walks, skipped, truncated_pics, samples, compared, exact, wrong, overlaps, nothing, missed, tolerated, now() - t0);
    CHECK(wrong == 0 && overlaps == 0 && nothing == 0 && missed == 0, "the pictures do not agree with the rays");
    CHECK(target_faults == 0, "the target of a picture is not what its ball says (%ld times)", target_faults);
    CHECK(compared > 1000, "too few points compared");
}

/*
 * m3dview quarter: the eye that is turned by whole quarters of a turn (any of the yaw, pitch and roll angles -180, -90, 0,
 * 90, 180, one after the other as the moves of the game turn) is the standard eye of the state that the moves lead to: the
 * axes are the same and so is the place of the eye; and the picture from it is the picture of that state (made of the very
 * same polygons and lines)
 */
static void unit_of(const MAZEVIEW *v0, int compass, double out[3])
{
    int rd;
    for (rd = 0; rd < 6; rd++)
        if (v0->compass[rd] == compass) break;
    out[0] = out[1] = out[2] = 0;
    switch (rd) {
    case MAZE_D_F: out[2] = 1; break;
    case MAZE_D_B: out[2] = -1; break;
    case MAZE_D_L: out[0] = -1; break;
    case MAZE_D_R: out[0] = 1; break;
    case MAZE_D_U: out[1] = 1; break;
    case MAZE_D_D: out[1] = -1; break;
    default: CHECK(0, "compass %d is not a side", compass);
    }
}

static void do_quarter(void)
{
    static const int angles[5] = { -180, -90, 0, 90, 180 };
    int ori[36], n, o, yi, pi, ri, checked = 0, pics_checked = 0, bad = 0;
    double worst_axis = 0, worst_eye = 0;
    MAZE *maze = m3d_new(7, 6, 5, MAZE_ANYWHERE, 1, 4242);
    M3DR *r = new_renderer();
    int x[4], y[4], z[4], t;

    m3dr_palette(pal);
    n = orientations(ori);
    CHECK(n == 24, "%d ways", n);
    for (t = 0; t < 4; t++) {
        int room;
        do {
            x[t] = rnd(maze->xx); y[t] = rnd(maze->yy); z[t] = rnd(maze->zz);
            room = m3d_room(maze, x[t], y[t], z[t]);
        } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
    }
    for (o = 0; o < n; o++)
        for (yi = 0; yi < 5; yi++)
            for (pi = 0; pi < 5; pi++)
                for (ri = 0; ri < 5; ri++) {
                    MAZEVIEW v0, v1;
                    m3dr_cam cam;
                    double fe[3], re[3], ue[3], eye[3], e;
                    int a, k, room = (o + yi + pi + ri) % 4;
                    m3d_setpos(maze, x[room], y[room], z[room], ori[o], 0, -1, -1);
                    m3d_view(maze, &v0);
                    /* the moves */
                    switch (angles[yi]) {
                    case -90: m3d_move(maze, MAZE_LEFT); break;
                    case 90: m3d_move(maze, MAZE_RIGHT); break;
                    case -180: case 180: m3d_move(maze, MAZE_TURN); break;
                    }
                    switch (angles[pi]) {
                    case -90: m3d_move(maze, MAZE_DOWN); break;
                    case 90: m3d_move(maze, MAZE_UP); break;
                    case -180: case 180: m3d_move(maze, MAZE_UP); m3d_move(maze, MAZE_UP); break;
                    }
                    switch (angles[ri]) {
                    case -90: m3d_move(maze, MAZE_ANTICLOCK); break;
                    case 90: m3d_move(maze, MAZE_CLOCK); break;
                    case -180: case 180: m3d_move(maze, MAZE_CLOCK); m3d_move(maze, MAZE_CLOCK); break;
                    }
                    m3d_view(maze, &v1);
                    unit_of(&v0, v1.compass[MAZE_D_F], fe);
                    unit_of(&v0, v1.compass[MAZE_D_R], re);
                    unit_of(&v0, v1.compass[MAZE_D_U], ue);
                    eye[0] = 0 - 2 * fe[0]; eye[1] = 0 - 2 * fe[1]; eye[2] = 2 - 2 * fe[2];
                    m3dr_cam_look(&cam, angles[yi] * M_PI / 180, angles[pi] * M_PI / 180, angles[ri] * M_PI / 180);
                    e = 0;
                    for (k = 0; k < 3; k++) {
                        double d;
                        d = fabs(cam.fwd[k] - fe[k]); if (d > e) e = d;
                        d = fabs(cam.right[k] - re[k]); if (d > e) e = d;
                        d = fabs(cam.up[k] - ue[k]); if (d > e) e = d;
                    }
                    if (e > worst_axis) worst_axis = e;
                    a = 0;
                    for (k = 0; k < 3; k++) { double d = fabs(cam.eye[k] - eye[k]); if (d > a) a = (int)0, worst_eye = worst_eye > d ? worst_eye : d; }
                    checked++;
                    if (e > 1e-9 || worst_eye > 2e-3) {
                        if (bad++ < 10) printf("ori %02x yaw %d pitch %d roll %d: the axes are off by %g, the eye %g\n", ori[o], angles[yi], angles[pi], angles[ri], e, worst_eye);
                        fails++;
                    }
                    /* the pictures: the same primitives (the order they are drawn in may differ: the sides of a room are gone through
                     * in the order of the way the head is held, so where two lines meet it is the other one that is on top) */
                    {
                        m3dr_info info;
                        char **ca, **cb;
                        int i, same = 1, na, nb;
                        clear_prims();
                        m3dr_draw_cam(r, maze, &v0, &cam, 0, 0, &rec_sink, &info);
                        ca = canon_prims();
                        for (na = 0; ca[na]; na++) ;
                        clear_prims();
                        m3dr_draw(r, maze, &v1, 0, 0, &rec_sink, &info);
                        cb = canon_prims();
                        for (nb = 0; cb[nb]; nb++) ;
                        if (na != nb) same = 0;
                        for (i = 0; same && i < na; i++)
                            if (strcmp(ca[i], cb[i])) {
                                same = 0;
                                if (bad++ < 10) printf("ori %02x yaw %d pitch %d roll %d room %d,%d,%d: primitive %d differs:\n   %.150s\n   %.150s\n", ori[o], angles[yi], angles[pi], angles[ri], v0.x, v0.y, v0.z, i, ca[i], cb[i]);
                            }
                        if (na != nb && bad++ < 10) {
                            int ia = 0, ib = 0;
                            printf("ori %02x yaw %d pitch %d roll %d room %d,%d,%d: %d primitives, the state's picture has %d\n", ori[o], angles[yi], angles[pi], angles[ri], v0.x, v0.y, v0.z, na, nb);
                            while (ia < na || ib < nb) {
                                int c = ia >= na ? 1 : ib >= nb ? -1 : strcmp(ca[ia], cb[ib]);
                                if (c == 0) { ia++; ib++; }
                                else if (c < 0) printf("      only in the eye's picture:   %.150s\n", ca[ia++]);
                                else printf("      only in the state's picture: %.150s\n", cb[ib++]);
                            }
                        }
                        if (!same) fails++;
                        free_canon(ca);
                        free_canon(cb);
                        pics_checked++;
                    }
                }
    m3dr_free(r);
    m3d_free(maze);
    printf("%d eyes at whole quarters compared with the state machine (axes off by %g at most, the eye by %g), %d pictures compared with the pictures of the states: %s\n",
           checked, worst_axis, worst_eye, pics_checked, bad ? "DIFFERENT" : "made of the very same polygons and lines");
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
    M3DR *r = new_renderer();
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


/*
 * m3dview cam <dir> <x> <y> <z> <target> <double> <seed> <moves> <poses> [solve]   (the moves are as for png)
 * the picture seen from other eyes, one PPM for each of the poses (a comma separated list, cam_<n>.ppm): in a pose
 * y<degrees> turns to the right, p<degrees> up, r<degrees> rolls clockwise (they can be put together, y30p10), and w<rooms>
 * walks forward (a negative number back; the picture is then made from the room that the eye is in front of)
 */
static void do_cam(int argc, char **argv)
{
    MAZE *maze;
    MAZEVIEW view;
    M3DR *r = new_renderer();
    m3dr_info info;
    const char *dir, *moves, *poses;
    char name[300], *list, *tok;
    int n = 0, solve = 0;
    float *p = pal;

    if (argc < 9) { printf("usage: m3dview cam <dir> <x> <y> <z> <target> <double> <seed> <moves> <poses> [solve]\n"); return; }
    dir = argv[0];
    maze = m3d_new(atoi(argv[1]), atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]));
    if (!maze) { printf("no maze\n"); return; }
    moves = argv[7];
    poses = argv[8];
    if (argc > 9 && !strcmp(argv[9], "solve")) { solve = 1; m3d_setmode(maze, 4); }
    m3dr_palette(p);
    m3d_setpos(maze, maze->lost_x, maze->lost_y, maze->lost_z, maze->lost_dir, 0, -1, -1);
    for (; *moves; moves++)
        switch (*moves) {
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
            long mvs, rots;
            m3d_getpos(maze, &x, &y, &z, &d, &m, &t, &mvs, &rots);
            mv = m3d_hint_move(maze, x, y, z, d);
            if (mv >= 0) m3d_move(maze, (char)mv);
            break;
        }
        }
    list = strdup(poses);
    for (tok = strtok(list, ","); tok; tok = strtok(NULL, ","), n++) {
        double yaw = 0, pitch = 0, roll = 0, walk = 0, t0;
        const char *q = tok;
        m3dr_cam cam;
        MAZEVIEW v2;
        int shift;
        while (*q) {
            char kind = *q++;
            double val = strtod(q, (char **)&q);
            if (kind == 'y') yaw = val * M_PI / 180; else if (kind == 'p') pitch = val * M_PI / 180;
            else if (kind == 'r') roll = val * M_PI / 180; else if (kind == 'w') walk = val;
        }
        m3d_view(maze, &view);
        v2 = view;
        shift = (int)floor(walk);
        v2.x += shift * cdx[view.compass[MAZE_D_F]];
        v2.y += shift * cdy[view.compass[MAZE_D_F]];
        v2.z += shift * cdz[view.compass[MAZE_D_F]];
        if (walk != 0) m3dr_cam_walk(&cam, walk - shift); else m3dr_cam_look(&cam, yaw, pitch, roll);
        clear_prims();
        t0 = now();
        m3dr_draw_cam(r, maze, &v2, &cam, solve && !view.cell[0].target, 0, &rec_sink, &info);
        t0 = now() - t0;
        memset(img, 0, sizeof img);
        raster();
        sprintf(name, "%s/cam_%d.ppm", dir, n);
        write_ppm(name);
        printf("%s: pose %s eye %.3f %.3f %.3f, %d rooms drawn in %.2f ms, %d primitives%s\n", name, tok,
               cam.eye[0], cam.eye[1], cam.eye[2], info.visits, t0 * 1000, nprims, info.truncated ? ", cut short" : "");
    }
    free(list);
    m3dr_free(r);
    m3d_free(maze);
}

/*
 * The lines of a picture.  Every one is either a line of a marked room (PAL_MARK) or a thin dark edge (width 1, PAL_EDGES + the shade): a
 * light line (there were light edges round the openings once) is a fault, and so is a palette whose edges are not dark.  The room one is in
 * is checked line by line: round each of its sides that the eye sees the inside of, wall or opening, that has an area of 8 or more, the four
 * edges of it - cut to the picture - have to be there.
 */
static void do_edges(void)
{
    static const int sides[5] = { MAZE_D_F, MAZE_D_L, MAZE_D_R, MAZE_D_U, MAZE_D_D };
    static const double corners[8] = { 0, 0, PIC, 0, PIC, PIC, 0, PIC };
    M3DR *r = new_renderer();
    int seed, pics = 0, lines = 0, edge_lines = 0, mark_lines = 0, sides_checked = 0, openings_checked = 0, marked_rooms = 0, l, k;

    m3dr_palette(pal);
    for (l = 0; l < M3DR_LEVELS; l++) {
        const float *c = pal + 3 * (PAL_EDGES + l);
        CHECK(c[0] <= 0.25f && c[1] <= 0.25f && c[2] <= 0.25f, "the edge shade %d is not dark: %.2f %.2f %.2f", l, c[0], c[1], c[2]);
        for (k = 0; k < 3; k++) CHECK(c[k] >= 0 && c[k] <= 1, "edge shade %d: %f", l, c[k]);
    }
    for (seed = 1; seed <= 24; seed++) {
        static const int sz[][3] = { { 4, 4, 4 }, { 6, 5, 4 }, { 3, 7, 5 }, { 8, 8, 3 } };
        MAZE *maze = m3d_new(sz[seed % 4][0], sz[seed % 4][1], sz[seed % 4][2], MAZE_ANYWHERE, seed & 1, seed);
        int ori[36], n, t;
        if (!maze) continue;
        n = orientations(ori);
        /* some rooms are marked */
        for (t = 0; t < maze->xx * maze->yy * maze->zz / 4; t++) {
            int x, y, z, room;
            do { x = rnd(maze->xx); y = rnd(maze->yy); z = rnd(maze->zz); room = m3d_room(maze, x, y, z); } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
            m3d_setpos(maze, x, y, z, ori[rnd(n)], 0, -1, -1);
            m3d_move(maze, MAZE_MARK);
        }
        if (seed % 3 == 0) m3d_setmode(maze, 4);
        for (t = 0; t < 300; t++) {
            int x, y, z, room, rd;
            MAZEVIEW view;
            m3dr_info info;
            m3dr_cam cam;
            int i;
            do { x = rnd(maze->xx); y = rnd(maze->yy); z = rnd(maze->zz); room = m3d_room(maze, x, y, z); } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
            m3d_setpos(maze, x, y, z, ori[rnd(n)], 0, -1, -1);
            m3d_view(maze, &view);
            clear_prims();
            m3dr_draw(r, maze, &view, seed % 3 == 0 && !view.cell[0].target, 0, &rec_sink, &info);
            pics++;
            check_info(&info, "edges");
            for (i = 0; i < nprims; i++) {
                const struct prim *p = &prims[i];
                if (!p->is_line) continue;
                lines++;
                if (p->colour == PAL_MARK) { mark_lines++; CHECK(p->width >= 1.5 && p->width <= 4.5, "a mark line %.2f wide", p->width); }
                else {
                    edge_lines++;
                    CHECK(p->colour >= PAL_EDGES && p->colour < PAL_EDGES + M3DR_LEVELS, "a line of colour %d (edges %d..%d, marks %d)", p->colour, PAL_EDGES, PAL_EDGES + M3DR_LEVELS - 1, PAL_MARK);
                    CHECK(p->width == 1.0, "an edge line %.2f wide", p->width);
                }
            }
            /* the room one is in, line by line */
            m3dr_cam_standard(&cam);
            if (room & MAZE_ROOM_MARK) { marked_rooms++; continue; }
            for (rd = 0; rd < 5; rd++) {
                int side = sides[rd], c = view.compass[side], wall = (room >> c) & 1, e;
                double quad[8], zf;
                if (!sees_inside(&cam, 0, 0, 0, side) || !face_quad(&cam, 0, 0, 0, side, quad, &zf)) continue;
                if (fabs(poly_area(quad, 4)) < 8) continue;
                if (!wall) {
                    int nr = m3d_room(maze, view.x + cdx[c], view.y + cdy[c], view.z + cdz[c]);
                    if (nr < 0 || (nr & MAZE_ROOM_UNBUILT)) wall = 1;
                    else if (nr & MAZE_ROOM_MARK) continue;		/* (the thick edge of the marks on its far side) */
                }
                sides_checked++;
                if (!wall) openings_checked++;
                for (e = 0; e < 4; e++) {
                    double x1 = quad[2 * e], y1 = quad[2 * e + 1], x2 = quad[2 * ((e + 1) % 4)], y2 = quad[2 * ((e + 1) % 4) + 1];
                    int found = 0;
                    if (!clip_seg(corners, 4, &x1, &y1, &x2, &y2)) continue;
                    for (i = 0; i < nprims && !found; i++) {
                        const struct prim *p = &prims[i];
                        if (!p->is_line || p->colour < PAL_EDGES || p->colour >= PAL_EDGES + M3DR_LEVELS) continue;
                        if ((fabs(p->x1 - x1) < 1e-6 && fabs(p->y1 - y1) < 1e-6 && fabs(p->x2 - x2) < 1e-6 && fabs(p->y2 - y2) < 1e-6) ||
                            (fabs(p->x1 - x2) < 1e-6 && fabs(p->y1 - y2) < 1e-6 && fabs(p->x2 - x1) < 1e-6 && fabs(p->y2 - y1) < 1e-6)) found = 1;
                    }
                    CHECK(found, "maze %d room %d,%d,%d side %d (%s): no edge line %d (%.2f,%.2f)-(%.2f,%.2f)", seed, view.x, view.y, view.z, side, wall ? "wall" : "opening", e, x1, y1, x2, y2);
                }
            }
        }
        m3d_free(maze);
    }
    printf("%d pictures, %d lines (%d dark edges, %d of marks), the room one is in: %d sides (%d of them openings) with the four edges each, %d marked rooms left out\n",
           pics, lines, edge_lines, mark_lines, sides_checked, openings_checked, marked_rooms);
    CHECK(openings_checked > 100 && edge_lines > 1000 && mark_lines > 100, "too little was seen to say anything");
    m3dr_free(r);
}

/* ---------------------------------------------------------------------- */
/* The colours of the walls */

/* what the colour of a wall is, by its number in the palette (the layout that m3dr_palette makes); 0 if it is not the colour of a wall */
static int decode_wall(int idx, int *level, int *hue, int *role)
{
    int t;
    if (idx >= 0 && idx < PAL_EDGES) { t = idx / 4; *role = idx % 4; }
    else if (idx >= PAL_XROLE && idx < PAL_XROLE + M3DR_LEVELS * M3DR_HUES * (N_ROLES - 4)) {
        t = (idx - PAL_XROLE) / (N_ROLES - 4);
        *role = 4 + (idx - PAL_XROLE) % (N_ROLES - 4);
    } else return 0;
    *hue = t % M3DR_HUES;
    *level = t / M3DR_HUES;
    return 1;
}

static double cdist(const float *a, const float *b)
{
    return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* a copy of the recorded primitives */
static struct prim *snap(void)
{
    struct prim *c = malloc((nprims ? nprims : 1) * sizeof *c);
    int i;
    for (i = 0; i < nprims; i++) {
        c[i] = prims[i];
        if (!prims[i].is_line) {
            c[i].xy = malloc(sizeof(double) * 2 * prims[i].n);
            memcpy(c[i].xy, prims[i].xy, sizeof(double) * 2 * prims[i].n);
        }
    }
    return c;
}

static void snap_free(struct prim *c, int n)
{
    int i;
    for (i = 0; i < n; i++) if (!c[i].is_line) free(c[i].xy);
    free(c);
}

static int same_geometry(const struct prim *a, const struct prim *b)
{
    int k;
    if (a->is_line != b->is_line) return 0;
    if (a->is_line) return a->x1 == b->x1 && a->y1 == b->y1 && a->x2 == b->x2 && a->y2 == b->y2 && a->width == b->width;
    if (a->n != b->n || a->x != b->x || a->y != b->y || a->z != b->z || a->what != b->what) return 0;
    for (k = 0; k < 2 * a->n; k++) if (a->xy[k] != b->xy[k]) return 0;
    return 1;
}

#define N_SCHEMES 5
static long walls_pictures, walls_polys, walls_between, walls_other;

/*
 * One picture, made with every choice of the walls.  eye is NULL for the standard one.  The roles (the shades) that the walls of the
 * standard eye have are the ones of the way they face: in front 0, at a side 1, the ceiling 2, the floor 3.
 */
static void walls_picture(M3DR *r, MAZE *maze, const MAZEVIEW *view, const m3dr_cam *eye, int thread_on, const char *what)
{
    static const int not_schemes[] = { -1, N_SCHEMES, N_SCHEMES + 2, 1000 };
    struct prim *pic[N_SCHEMES];
    int npic[N_SCHEMES], s, i, standard = eye == NULL;
    m3dr_cam cam;
    m3dr_info info;

    if (standard) m3dr_cam_standard(&cam); else cam = *eye;
    for (s = 0; s < N_SCHEMES; s++) {
        m3dr_set_walls(r, s);
        clear_prims();
        m3dr_draw_cam(r, maze, view, &cam, thread_on, 0, &rec_sink, &info);
        check_info(&info, what);
        pic[s] = snap();
        npic[s] = nprims;
    }
    walls_pictures++;
    for (s = 1; s < N_SCHEMES; s++) {
        CHECK(npic[s] == npic[0], "%s: scheme %d has %d primitives, the colours of the directions %d", what, s, npic[s], npic[0]);
        if (npic[s] != npic[0]) continue;
        for (i = 0; i < npic[0]; i++) {
            const struct prim *a = &pic[0][i], *b = &pic[s][i], *o = &pic[1][i];
            CHECK(same_geometry(a, b), "%s: scheme %d: primitive %d is not where it is with the colours of the directions", what, s, i);
            if (a->is_line) {
                CHECK(a->colour == b->colour, "%s: scheme %d: the line %d has colour %d, not %d", what, s, i, b->colour, a->colour);
            } else if (a->what > 5) {
                CHECK(a->fill == b->fill && a->outline == b->outline, "%s: scheme %d: a polygon that is not a wall (%d) has other colours (%d/%d, not %d/%d)", what, s, a->what, b->fill, b->outline, a->fill, a->outline);
                walls_other++;
            } else {
                int l0, h0, r0, ls, hs, rs, l1, h1, r1;
                CHECK(a->fill == a->outline && b->fill == b->outline, "%s: a wall has an outline of another colour", what);
                if (!decode_wall(a->fill, &l0, &h0, &r0) || !decode_wall(b->fill, &ls, &hs, &rs) || !decode_wall(o->fill, &l1, &h1, &r1)) {
                    CHECK(0, "%s: scheme %d: a wall has colour %d / %d, which is not the colour of a wall", what, s, a->fill, b->fill);
                    continue;
                }
                CHECK(h0 == view->compass[a->what] / 2, "%s: the wall %d of room %d,%d,%d has the hue %d, its direction is %d", what, a->what, a->x, a->y, a->z, h0, view->compass[a->what] / 2);
                CHECK(hs == 2 + s, "%s: scheme %d: the wall %d has the hue %d, not %d", what, s, a->what, hs, 2 + s);
                CHECK(ls == l0, "%s: scheme %d: the wall %d has the shade of fog %d, not %d", what, s, a->what, ls, l0);
                CHECK(rs == r1, "%s: scheme %d: the wall %d has the role %d, not %d (as with scheme 1)", what, s, a->what, rs, r1);
                if (standard) {
                    static const int role_of_side[6] = { 0, 0, 1, 1, 2, 3 };	/* F, B, L, R, U, D (the back is not seen from the standard eye) */
                    int want = role_of_side[a->what];
                    CHECK(a->what == MAZE_D_B || (r0 == want && rs == want), "%s: the wall %d of the standard eye has the roles %d and %d, not %d", what, a->what, r0, rs, want);
                    CHECK(r0 < 4 && rs < 4, "%s: a wall of the standard eye has a role between the four (%d, %d)", what, r0, rs);
                }
                if (rs >= 4) walls_between++;
                walls_polys++;
            }
        }
    }
    for (i = 0; i < (int)(sizeof not_schemes / sizeof *not_schemes); i++) {
        int k;
        m3dr_set_walls(r, not_schemes[i]);
        clear_prims();
        m3dr_draw_cam(r, maze, view, &cam, thread_on, 0, &rec_sink, &info);
        CHECK(nprims == npic[0], "%s: the choice %d has %d primitives, the colours of the directions %d", what, not_schemes[i], nprims, npic[0]);
        for (k = 0; k < nprims && nprims == npic[0]; k++) {
            const struct prim *a = &pic[0][k], *b = &prims[k];
            CHECK(same_geometry(a, b) && (a->is_line ? a->colour == b->colour : (a->fill == b->fill && a->outline == b->outline)),
                  "%s: the choice %d (it is not one) does not give the colours of the directions (primitive %d)", what, not_schemes[i], k);
        }
    }
    for (s = 0; s < N_SCHEMES; s++) snap_free(pic[s], npic[s]);
    clear_prims();
}

static void do_walls(void)
{
    static const int sizes[][3] = { { 4, 4, 4 }, { 6, 5, 4 }, { 3, 7, 5 }, { 8, 8, 3 }, { 12, 12, 12 }, { 5, 5, 1 } };
    static const int specials[] = { PAL_MARK, PAL_THREAD, PAL_TARGET, PAL_TARGET_HI };
    M3DR *r = m3dr_new();
    double min_roles[M3DR_HUES], min_special = 1e9, min_between[M3DR_HUES];
    int h, l, a, b, k, z, seed, n, ori[36], looks = 0, walks = 0;

    m3dr_palette(pal);
    for (k = 0; k < 3 * M3DR_NCOLOURS; k++) CHECK(pal[k] >= 0 && pal[k] <= 1, "the palette entry %d is %f", k, pal[k]);

    /* The walls of one colour are told apart by how light they are: the four shades of the standard picture (and the ones between
     * them, that the eye on its way from one state to the next sees) are different colours for every hue, and the thread, the marks
     * and the target are not the colour of any wall. */
    for (h = 0; h < M3DR_HUES; h++) {
        min_roles[h] = min_between[h] = 1e9;
        for (l = 0; l < M3DR_LEVELS; l++) {
            for (a = 0; a < N_ROLES; a++) {
                const float *ca = pal + 3 * wall_colour(l, h, a);
                for (b = a + 1; b < N_ROLES; b++) {
                    double d = cdist(ca, pal + 3 * wall_colour(l, h, b)) / (1 - fogmix(l));
                    if (b < 4 && d < min_roles[h]) min_roles[h] = d;
                    if (d < min_between[h]) min_between[h] = d;
                }
                for (k = 0; k < 4; k++) {
                    double d = cdist(ca, pal + 3 * specials[k]);
                    if (d < min_special) min_special = d;
                }
            }
        }
        /* (the fog makes the roles of a far wall alike; it is the same for every choice and so it is left out: the distance is
         * counted as if there were none) */
        CHECK(min_roles[h] >= (h < 3 ? 0.06 : 0.08), "hue %d: two of the four shades of a wall are only %.3f apart", h, min_roles[h]);
        CHECK(min_between[h] >= 0.02, "hue %d: two shades of a wall are only %.3f apart", h, min_between[h]);
    }
    CHECK(min_special >= 0.25, "the thread, the marks or the target are only %.3f from the colour of a wall", min_special);
    printf("palette: the four shades of a wall are at least %.3f apart (colours of the directions) and %.3f (one colour), the shades between them %.3f; the thread, the marks and the target are at least %.3f from any wall\n",
           fmin(fmin(min_roles[0], min_roles[1]), min_roles[2]), fmin(fmin(min_roles[3], min_roles[4]), fmin(min_roles[5], min_roles[6])),
           fmin(fmin(fmin(min_between[0], min_between[1]), fmin(min_between[2], min_between[3])), fmin(fmin(min_between[4], min_between[5]), min_between[6])), min_special);

    n = orientations(ori);
    for (z = 0; z < (int)(sizeof sizes / sizeof sizes[0]); z++)
        for (seed = 1; seed <= 4; seed++) {
            MAZE *maze = m3d_new(sizes[z][0], sizes[z][1], sizes[z][2], MAZE_ANYWHERE, seed & 1, 300 + 7 * seed + z);
            int t;
            if (!maze) continue;
            /* some rooms are marked, and the thread is on in some of the pictures */
            for (t = 0; t < maze->xx * maze->yy * maze->zz / 5; t++) {
                int x, y, zz, room;
                do { x = rnd(maze->xx); y = rnd(maze->yy); zz = rnd(maze->zz); room = m3d_room(maze, x, y, zz); } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
                m3d_setpos(maze, x, y, zz, ori[rnd(n)], 0, -1, -1);
                m3d_move(maze, MAZE_MARK);
            }
            if (seed % 2 == 0) m3d_setmode(maze, 4);
            for (t = 0; t < 14; t++) {
                int x, y, zz, room, d;
                MAZEVIEW view;
                m3dr_cam cam;
                char what[160];
                do { x = rnd(maze->xx); y = rnd(maze->yy); zz = rnd(maze->zz); room = m3d_room(maze, x, y, zz); } while (room < 0 || (room & MAZE_ROOM_UNBUILT));
                d = ori[rnd(n)];
                if (m3d_setpos(maze, x, y, zz, d, 0, -1, -1) != 0) { CHECK(0, "setpos"); continue; }
                m3d_view(maze, &view);
                sprintf(what, "%dx%dx%d seed %d (%d,%d,%d) ori %02x", sizes[z][0], sizes[z][1], sizes[z][2], seed, x, y, zz, d);
                /* the standard eye */
                walls_picture(r, maze, &view, NULL, seed % 2 == 0, what);
                /* an eye that looks about */
                {
                    double yaw = pose_angle(), pitch = pose_angle(), roll = pose_angle();
                    if (rnd(3) == 0) roll = 0;
                    if (rnd(3) == 0) pitch = 0;
                    m3dr_cam_look(&cam, yaw * M_PI / 180, pitch * M_PI / 180, roll * M_PI / 180);
                    sprintf(what + strlen(what), " yaw %.2f pitch %.2f roll %.2f", yaw, pitch, roll);
                    walls_picture(r, maze, &view, &cam, seed % 2 == 0, what);
                    looks++;
                }
                /* an eye that walks on */
                {
                    int nf = steps_free(maze, x, y, zz, d, 0, 6);
                    double w = nf > 0 ? (int)rnd(1000) / 1000.0 * nf : (int)rnd(1000) / 1000.0;
                    int shift = (int)floor(w);
                    MAZEVIEW v2;
                    if (m3d_setpos(maze, x, y, zz, d, 0, -1, -1) != 0) { CHECK(0, "setpos"); continue; }
                    m3d_view(maze, &view);
                    v2 = view;
                    if (shift > nf) continue;
                    v2.x += shift * cdx[view.compass[MAZE_D_F]];
                    v2.y += shift * cdy[view.compass[MAZE_D_F]];
                    v2.z += shift * cdz[view.compass[MAZE_D_F]];
                    m3dr_cam_walk(&cam, w - shift);
                    sprintf(what, "%dx%dx%d seed %d (%d,%d,%d) ori %02x walk %.3f", sizes[z][0], sizes[z][1], sizes[z][2], seed, x, y, zz, d, w);
                    walls_picture(r, maze, &v2, &cam, seed % 2 == 0, what);
                    walks++;
                }
            }
            m3d_free(maze);
        }
    printf("%ld pictures (each with the %d choices; %d from an eye that looks about, %d from one that walks), %ld polygons of walls (%ld of them with a shade between the four roles), %ld others\n",
           walls_pictures, N_SCHEMES, looks, walks, walls_polys, walls_between, walls_other);
    CHECK(walls_polys > 5000 && walls_between > 500 && walls_other > 500, "too little was seen to say anything");
    CHECK(target_faults == 0, "the target of a picture is not what its ball says (%ld times)", target_faults);
    m3dr_free(r);
}

static void do_perf(void)
{
    static const int sizes[][3] = { { 20, 20, 20 }, { 60, 60, 60 }, { 200, 200, 4 }, { 100, 100, 100 } };
    M3DR *r = new_renderer();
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
    if (argc < 2) { printf("usage: m3dview ray|camray|quarter|edges|walls|frames|png|cam|perf ...\n"); return 2; }
    if (!strcmp(argv[1], "ray")) do_ray(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "frames")) do_frames();
    else if (!strcmp(argv[1], "edges")) do_edges();
    else if (!strcmp(argv[1], "walls")) do_walls();
    else if (!strcmp(argv[1], "png")) do_png(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "cam")) do_cam(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "camray")) do_camray(argc - 2, argv + 2);
    else if (!strcmp(argv[1], "quarter")) do_quarter();
    else if (!strcmp(argv[1], "perf")) do_perf();
    else { printf("what?\n"); return 2; }
    printf(fails ? "%d FAILURES\n" : "all fine\n", fails);
    return fails != 0;
}
