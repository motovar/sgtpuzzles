/* Maze 3D engine (maze3dc.c): the generator against the version before the limit of 20 was lifted, and big mazes.
 *
 *   m3dgen dump [seeds]       one line per maze (sizes up to 20, every option, many seeds): a hash of the rooms, where
 *                             the target, the second room and the start are, and a hash of the answers of the hint
 *                             for every position and direction of the smaller ones.  Build the test against the old
 *                             maze3dc.c (-I<old directory>) and the new one, the two outputs have to be identical.
 *   m3dgen check [seeds]      what has to be true of every maze, up to 20 and above: the walls are seen the same
 *                             from both sides, every room is built, every room can be reached from the target, the
 *                             target is where the option says and has one door, and without double routes the thread
 *                             leads from the start to the target by the shortest way and the start is as far as a room can be
 *   m3dgen big x y z [target [double [seed]]]
 *                             one maze of any size: times, memory, the same checks (also for the sizes that
 *                             m3d_size_error refuses, to see what it says)
 *   m3dgen hint [seeds]       the hint on walks through mazes of every size: following it always reaches the target
 *                             in the number of steps that the breadth first search says (M3D_BIG=1 adds the slow sizes)
 *
 * The test includes maze3dc.c itself (to look into the maze), so build it with tests/empty.c as the game file:
 *   sh nb.sh prog maze3d tests/empty.c tests/m3dgen.c m3dgen -I<app>/app/src/main/jni/extras-stppc2x
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>
#include "maze3dc.c"

#ifdef M3D_OLD      /* the version before the limit was lifted has no m3d_size_error */
static const char *m3d_size_error(int xx, int yy, int zz) { return NULL; }
#endif

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static unsigned long long fnv(unsigned long long h, unsigned long long v)
{
    int i;
    for (i = 0; i < 8; i++) {
        h ^= (v >> (8 * i)) & 0xff;
        h *= 1099511628211ULL;
    }
    return h;
}

static const int DX[6] = { 1, -1, 0, 0, 0, 0 }, DY[6] = { 0, 0, 1, -1, 0, 0 }, DZ[6] = { 0, 0, 0, 0, 1, -1 };

/* ---------------------------------------------------------------------- */

static int valid_dir(int d)
{
    return d >= 0 && d < 0x56 && (d & 0x0f) <= 5 && mve[MV_ELEMENT(d, 0)] >= 0;
}

static void dump(int seeds)
{
    static const int dims[][3] = {
        {3,2,1},{2,3,1},{2,2,3},{1,3,2},{3,1,2},{2,1,3},{3,3,3},{4,4,4},{5,5,5},{6,3,4},{8,8,1},{1,8,8},{8,1,8},
        {10,10,10},{12,7,9},{20,20,1},{1,20,20},{20,1,20},{20,20,20},{17,19,13},{2,20,3},{20,2,3},{7,2,20},{16,16,16},
        {13,11,2}, {19,3,3}, {2,2,19}, {5,5,1}, {6,1,6}, {9,9,9}
    };
    int di, dbl, tgt, s;
    for (di = 0; di < (int)lenof(dims); di++)
        for (dbl = 0; dbl < 2; dbl++)
            for (tgt = 0; tgt < 4; tgt++)
                for (s = 0; s < seeds; s++) {
                    int seed = s == 0 ? 0 : s == 1 ? -77 : s * 7919 + di;
                    MAZE *m = m3d_new(dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed);
                    unsigned long long h = 1469598103934665603ULL, hh = 1469598103934665603ULL;
                    int n, i;
                    if (!m) { printf("%dx%dx%d t%d d%d s%d: NULL\n", dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed); continue; }
                    n = m->xx * m->yy * m->zz;
                    for (i = 0; i < n; i++) h = fnv(h, m->cell[i]);
                    if (n <= 700) {
                        int x, y, z, d;
                        for (x = 0; x < m->xx; x++) for (y = 0; y < m->yy; y++) for (z = 0; z < m->zz; z++)
                            for (d = 0; d < 0x56; d++)
                                if (valid_dir(d)) hh = fnv(hh, (unsigned)(m3d_hint_move(m, x, y, z, d) + 5));
                    }
                    printf("%dx%dx%d t%d d%d s%d: %016llx tar %d,%d,%d sec %d,%d,%d lost %d,%d,%d dir %d hint %016llx\n",
                           dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed, h,
                           m->tar_x, m->tar_y, m->tar_z, m->sec_x, m->sec_y, m->sec_z,
                           m->lost_x, m->lost_y, m->lost_z, m->lost_dir, hh);
                    m3d_free(m);
                }
}

/* ---------------------------------------------------------------------- */

/* every check on one maze; returns the number of faults (and says what they are) */
static int check_maze(MAZE *m, int dbl, int tgt, const char *label, int quiet)
{
    int x, y, z, d, faults = 0;
    const int n = m->xx * m->yy * m->zz;
    long long asym = 0, init = 0, adj = 0, nothread = 0;
    int *dist, *queue, head = 0, tail = 0, seen = 0, maxdist = 0, i, nextreme, strict;
    int tx = m->tar_x, ty = m->tar_y, tz = m->tar_z;

#define FAULT(...) do { faults++; if (!quiet || faults < 4) { printf("%s: ", label); printf(__VA_ARGS__); printf("\n"); } } while (0)

    for (x = 0; x < m->xx; x++) for (y = 0; y < m->yy; y++) for (z = 0; z < m->zz; z++) {
        MAZECELL c = *mazecell(m, x, y, z);
        if (c & INIT_BIT) init++;
        if (c & ADJ_BIT) adj++;
        for (d = 0; d < 6; d++) {
            int nx = x + DX[d], ny = y + DY[d], nz = z + DZ[d];
            int w1 = (c >> d) & 1;
            if (nx < 0 || nx >= m->xx || ny < 0 || ny >= m->yy || nz < 0 || nz >= m->zz) {
                if (!w1) asym++;            /* no wall at the edge of the maze */
            } else if (w1 != (int)((*mazecell(m, nx, ny, nz) >> (d ^ 1)) & 1)) asym++;
        }
    }
    /*
     * Rooms that were never built: the original leaves some (a few of a small maze, much of one that is flat or
     * thin), and a maze of up to 20 in each direction is still made as it always was.  A bigger maze is
     * to have none, except a pocket that only the target and the second room are next to.
     */
    strict = m->xx > 20 || m->yy > 20 || m->zz > 20;
    if (init && strict) {
        long long bad = 0;
        for (x = 0; x < m->xx; x++) for (y = 0; y < m->yy; y++) for (z = 0; z < m->zz; z++) {
            if (!(*mazecell(m, x, y, z) & INIT_BIT)) continue;
            for (d = 0; d < 6; d++) {
                int nx = x + DX[d], ny = y + DY[d], nz = z + DZ[d];
                if (nx < 0 || nx >= m->xx || ny < 0 || ny >= m->yy || nz < 0 || nz >= m->zz) continue;
                if (*mazecell(m, nx, ny, nz) & INIT_BIT) continue;
                if (nx == tx && ny == ty && nz == tz) continue;
                if (nx == m->sec_x && ny == m->sec_y && nz == m->sec_z) continue;
                bad++;
            }
        }
        if (bad) FAULT("%lld rooms were never built that are next to a built room", bad);
        else if (!quiet) printf("%s: %lld rooms are in pockets that only the target and the second room are next to\n", label, init);
    } else if (init && !quiet) printf("%s: %lld of %d rooms were never built (as in the original)\n", label, init, n);
    if (adj && !init) FAULT("%lld rooms are still 'next to a built one'", adj);
    if (asym) FAULT("%lld walls are not the same seen from both sides", asym);

    /* flood from the target through the doors (the way a person walks: from a room through a door) */
    dist = (int *)malloc(sizeof(int) * (size_t)n);
    queue = (int *)malloc(sizeof(int) * (size_t)n);
    if (!dist || !queue) { printf("%s: no memory for the test\n", label); free(dist); free(queue); return faults + 1; }
    for (i = 0; i < n; i++) dist[i] = -1;
    i = (tx * m->yy + ty) * m->zz + tz;
    dist[i] = 0; queue[tail++] = i;
    while (head < tail) {
        int c = queue[head++], cz = c % m->zz, cy = (c / m->zz) % m->yy, cx = c / (m->zz * m->yy);
        seen++;
        if (dist[c] > maxdist) maxdist = dist[c];
        for (d = 0; d < 6; d++) {
            int nx = cx + DX[d], ny = cy + DY[d], nz = cz + DZ[d], nb;
            if (nx < 0 || nx >= m->xx || ny < 0 || ny >= m->yy || nz < 0 || nz >= m->zz) continue;
            if ((*mazecell(m, cx, cy, cz) >> d) & 1) continue;
            nb = (nx * m->yy + ny) * m->zz + nz;
            if (dist[nb] < 0) { dist[nb] = dist[c] + 1; queue[tail++] = nb; }
        }
    }
    if (seen != n - init) FAULT("only %d of the %lld rooms that were built can be reached from the target", seen, (long long)n - init);

    /* where the target may be */
    nextreme = (tx == 0 || tx == m->xx - 1) + (ty == 0 || ty == m->yy - 1) + (tz == 0 || tz == m->zz - 1);
    if (tgt == MAZE_CORNER && nextreme < 3) FAULT("target %d,%d,%d is not in a corner", tx, ty, tz);
    if (tgt == MAZE_EDGE && nextreme < 2) FAULT("target %d,%d,%d is not on an edge", tx, ty, tz);
    if (tgt == MAZE_FACE && nextreme < 1) FAULT("target %d,%d,%d is not on a face", tx, ty, tz);
    {
        int doors = 0;
        for (d = 0; d < 6; d++) if (!((*mazecell(m, tx, ty, tz) >> d) & 1)) doors++;
        if (doors != 1) FAULT("the target has %d doors", doors);
        if (abs(m->sec_x - tx) + abs(m->sec_y - ty) + abs(m->sec_z - tz) != 1) FAULT("the second room is not next to the target");
    }

    /* the thread: from the start to the target by the way the walls lead; without doubles that is the only way */
    {
        int cx = m->lost_x, cy = m->lost_y, cz = m->lost_z, steps = 0;
        if (m->lost_dir < 0) FAULT("no start direction");
        while (!(cx == tx && cy == ty && cz == tz) && steps <= n) {
            MAZECELL c = *mazecell(m, cx, cy, cz);
            int dd;
            if (!(c & 0x400)) { nothread++; break; }
            dd = (int)((c & THREAD_BIT) >> 11);
            if (dd > 5 || ((c >> dd) & 1)) { FAULT("the thread runs into a wall at %d,%d,%d", cx, cy, cz); break; }
            cx += DX[dd]; cy += DY[dd]; cz += DZ[dd];
            steps++;
        }
        if (nothread) FAULT("the thread stops at a room that has none (after %d steps)", steps);
        else if (steps > n) FAULT("the thread does not end");
        else if (!dbl) {
            int dl = dist[(m->lost_x * m->yy + m->lost_y) * m->zz + m->lost_z];
            if (steps != dl) FAULT("the thread takes %d steps, the shortest way is %d", steps, dl);
            if (dl != maxdist) FAULT("the start is %d from the target, the farthest room is %d", dl, maxdist);
        }
    }
    /*
     * Without double routes the passages are a tree (one door fewer than there are rooms), and then the thread
     * of every room that was built leads to the target by the shortest way: the hint can read it at once
     * instead of searching.
     */
    if (!dbl) {
        long long doors = 0, badthread = 0;
        for (x = 0; x < m->xx; x++) for (y = 0; y < m->yy; y++) for (z = 0; z < m->zz; z++) {
            MAZECELL c = *mazecell(m, x, y, z);
            int cd = dist[(x * m->yy + y) * m->zz + z], dd;
            if (c & INIT_BIT) continue;
            for (d = 0; d < 6; d++) if (!((c >> d) & 1)) doors++;
            if (x == tx && y == ty && z == tz) continue;
            if (!(c & 0x400)) { badthread++; continue; }
            dd = (int)((c & THREAD_BIT) >> 11);
            if (dd > 5 || ((c >> dd) & 1)) { badthread++; continue; }
            if (dist[((x + DX[dd]) * m->yy + (y + DY[dd])) * m->zz + (z + DZ[dd])] != cd - 1) badthread++;
        }
        doors /= 2;   /* (each door was counted from both rooms) */
        if (doors != (long long)n - init - 1) FAULT("%lld doors for %lld rooms (a tree has one less than the rooms)", doors, (long long)n - init);
        if (badthread) FAULT("%lld rooms have a thread that is missing or does not lead to the target by the shortest way", badthread);
    }
    if (!quiet) printf("%s: %d rooms, deepest %d%s\n", label, n, maxdist, faults ? "  *** FAULTS ***" : "");
    free(dist); free(queue);
    return faults;
}

static int check_all(int seeds)
{
    static const int dims[][3] = {
        {3,2,1},{2,3,1},{3,3,3},{4,4,4},{5,5,5},{8,8,1},{1,8,8},{10,10,10},{20,20,20},
        {21,21,21},{25,3,4},{2,3,50},{40,40,1},{1,2,300},{3,300,2},{60,60,60},{100,100,1},{1,100,100},
        {130,17,9},{255,3,3},{256,2,2},{257,2,5},{500,500,1},{2,3,2000},{3,2,5000},{1000,2,1}
    };
    int di, dbl, tgt, s, faults = 0, mazes = 0;
    char label[120];
    for (di = 0; di < (int)lenof(dims); di++)
        for (dbl = 0; dbl < 2; dbl++)
            for (tgt = 0; tgt < 4; tgt++)
                for (s = 0; s < seeds; s++) {
                    int seed = 1 + s * 104729 + di * 31 + tgt;
                    MAZE *m = m3d_new(dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed);
                    sprintf(label, "%dx%dx%d target %d double %d seed %d", dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed);
                    if (!m) { printf("%s: NULL\n", label); faults++; continue; }
                    mazes++;
                    faults += check_maze(m, dbl, tgt, label, 1);
                    m3d_free(m);
                }
    printf("%d mazes checked, %d faults\n", mazes, faults);
    return faults != 0;
}

/* ---------------------------------------------------------------------- */

static long maxrss_mb(void)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss / 1024;
}

static int big(int argc, char **argv)
{
    int xx = atoi(argv[0]), yy = atoi(argv[1]), zz = atoi(argv[2]);
    int target = argc > 3 ? atoi(argv[3]) : 0, dbl = argc > 4 ? atoi(argv[4]) : 0, seed = argc > 5 ? atoi(argv[5]) : 12345;
    const char *err = m3d_size_error(xx, yy, zz);
    double t0 = now(), t1, t2;
    MAZE *m;
    int x, y, z, d, mk, t, h, faults;
    long mv, rt;
    char label[120];

    printf("%dx%dx%d: m3d_size_error: %s\n", xx, yy, zz, err ? err : "(none)");
    m = m3d_new(xx, yy, zz, target, dbl, seed);
    t1 = now();
    if (!m) { printf("m3d_new gave NULL\n"); return err ? 0 : 1; }
    printf("generate %.3f s, memory %ld MB\n", t1 - t0, maxrss_mb());
    m3d_getpos(m, &x, &y, &z, &d, &mk, &t, &mv, &rt);
    h = m3d_hint_move(m, x, y, z, d);
    t2 = now();
    printf("hint %.3f s (move %d), start (%d,%d,%d), target (%d,%d,%d), memory %ld MB\n", t2 - t1, h, x, y, z,
           m->tar_x, m->tar_y, m->tar_z, maxrss_mb());
    sprintf(label, "%dx%dx%d", xx, yy, zz);
    faults = check_maze(m, dbl, target, label, 0);
    m3d_free(m);
    return faults != 0;
}

/* ---------------------------------------------------------------------- */

/* walk to the target by the hint, doing what it says to the real position (m3d_move) */
static int hint_walks(int seeds)
{
    static const int dims[][3] = { {3,2,1},{4,4,4},{5,5,5},{8,8,1},{20,20,20},{30,30,3},{22,2,1},{100,100,1},{3,2,500},
                                   /* these take minutes (a hint for every step, each a search through the maze): */
                                   {60,60,60},{200,200,1},{3,2,3000} };
    int di, dbl, tgt, s, faults = 0, walks = 0, ndims = (int)lenof(dims) - (getenv("M3D_BIG") ? 0 : 3);
    for (di = 0; di < ndims; di++)
        for (dbl = 0; dbl < 2; dbl++)
            for (tgt = 0; tgt < 4; tgt++)
                for (s = 0; s < seeds; s++) {
                    int seed = 5 + s * 7 + di * 101;
                    MAZE *m = m3d_new(dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed);
                    int x, y, z, d, mk, t, steps = 0, moves = 0, bad = 0;
                    long mv, rt;
                    int dl, n, *dist, *queue, head = 0, tail = 0, i, dd;
                    if (!m) { printf("NULL maze\n"); faults++; continue; }
                    n = m->xx * m->yy * m->zz;
                    /* the number of steps (moves forward and back) by the breadth first search of the test */
                    dist = (int *)malloc(sizeof(int) * (size_t)n); queue = (int *)malloc(sizeof(int) * (size_t)n);
                    for (i = 0; i < n; i++) dist[i] = -1;
                    i = (m->tar_x * m->yy + m->tar_y) * m->zz + m->tar_z; dist[i] = 0; queue[tail++] = i;
                    while (head < tail) {
                        int c = queue[head++], cz = c % m->zz, cy = (c / m->zz) % m->yy, cx = c / (m->zz * m->yy);
                        for (dd = 0; dd < 6; dd++) {
                            int nx = cx + DX[dd], ny = cy + DY[dd], nz = cz + DZ[dd], nb;
                            if (nx < 0 || nx >= m->xx || ny < 0 || ny >= m->yy || nz < 0 || nz >= m->zz) continue;
                            if ((*mazecell(m, cx, cy, cz) >> dd) & 1) continue;
                            nb = (nx * m->yy + ny) * m->zz + nz;
                            if (dist[nb] < 0) { dist[nb] = dist[c] + 1; queue[tail++] = nb; }
                        }
                    }
                    m3d_getpos(m, &x, &y, &z, &d, &mk, &t, &mv, &rt);
                    dl = dist[(x * m->yy + y) * m->zz + z];
                    while (!(x == m->tar_x && y == m->tar_y && z == m->tar_z) && steps < 4 * n + 100) {
                        int h = m3d_hint_move(m, x, y, z, d);
                        if (h < 0) { bad = 1; break; }
                        if (m3d_move(m, (char)h)) { bad = 2; break; }
                        if (h == MAZE_FORWARD || h == MAZE_BACK) moves++;
                        m3d_getpos(m, &x, &y, &z, &d, &mk, &t, &mv, &rt);
                        steps++;
                    }
                    walks++;
                    if (bad || moves != dl) {
                        printf("%dx%dx%d t%d d%d s%d: hint walk %s (%d steps taken, %d moves, shortest %d)\n",
                               dims[di][0], dims[di][1], dims[di][2], tgt, dbl, seed,
                               bad == 1 ? "stopped: no hint" : bad == 2 ? "stopped: move refused" : "is not the shortest", steps, moves, dl);
                        faults++;
                    }
                    free(dist); free(queue);
                    m3d_free(m);
                }
    printf("%d walks, %d faults\n", walks, faults);
    return faults != 0;
}

/* every answer of the hint for one maze, one per line (to see where two versions differ) */
static void hints_of(int argc, char **argv)
{
    int xx = atoi(argv[0]), yy = atoi(argv[1]), zz = atoi(argv[2]), tgt = atoi(argv[3]), dbl = atoi(argv[4]), seed = atoi(argv[5]);
    MAZE *m = m3d_new(xx, yy, zz, tgt, dbl, seed);
    int x, y, z, d;
    if (!m) { printf("NULL\n"); return; }
    for (x = 0; x < m->xx; x++) for (y = 0; y < m->yy; y++) for (z = 0; z < m->zz; z++)
        for (d = 0; d < 0x56; d++)
            if (valid_dir(d)) printf("%d,%d,%d d%02x: %d\n", x, y, z, d, m3d_hint_move(m, x, y, z, d));
    m3d_free(m);
}

int main(int argc, char **argv)
{
    if (argc >= 8 && !strcmp(argv[1], "hints")) { hints_of(argc - 2, argv + 2); return 0; }
    if (argc < 2) { printf("usage: m3dgen dump|check|big|hint ...\n"); return 2; }
    if (!strcmp(argv[1], "dump")) { dump(argc > 2 ? atoi(argv[2]) : 12); return 0; }
    if (!strcmp(argv[1], "check")) return check_all(argc > 2 ? atoi(argv[2]) : 3);
    if (!strcmp(argv[1], "hint")) return hint_walks(argc > 2 ? atoi(argv[2]) : 2);
    if (!strcmp(argv[1], "big") && argc >= 5) return big(argc - 2, argv + 2);
    printf("usage: m3dgen dump|check|big|hint ...\n");
    return 2;
}
