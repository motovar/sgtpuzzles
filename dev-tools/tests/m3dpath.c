/*
 * Maze 3D: the keys that take one from the start of a game to a given place and way of facing (to look at a place of a
 * maze with icons/icontool).  Build it like m3dview (it includes maze3dc.c):
 *   JNI=<jni> sh nb.sh prog maze3d tests/empty.c tests/m3dpath.c m3dpath -I<jni>/extras-stppc2x
 *   m3dpath <x> <y> <z> <target> <double> <seed> <px> <py> <pz> <orientation (hex)>
 * It prints the key codes (as icontool wants them: key:52 key:53 ...) of a shortest way, and the game id.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "maze3dc.c"

#define MAXS (64 * 64 * 64 * 64)

int main(int argc, char **argv)
{
    int xx, yy, zz, target, dbl, seed, px, py, pz, po;
    MAZE *M;
    int sx, sy, sz, sd, sm, st;
    long mv0, ro0;
    static const int keys[] = { MAZE_FORWARD, MAZE_BACK, MAZE_LEFT, MAZE_RIGHT, MAZE_UP, MAZE_DOWN, MAZE_CLOCK, MAZE_ANTICLOCK, MAZE_TURN };
    static const int keycode[] = { '5', 'b', '4', '6', '8', '2', 'c', 'a', 't' };
    int nkeys = 9;
    int *prev, *how;
    int head = 0, tail = 0, *queue, goal, i;
    int nstates;

    if (argc < 11) { fprintf(stderr, "usage: m3dpath x y z target double seed px py pz ori\n"); return 2; }
    xx = atoi(argv[1]); yy = atoi(argv[2]); zz = atoi(argv[3]); target = atoi(argv[4]); dbl = atoi(argv[5]); seed = atoi(argv[6]);
    px = atoi(argv[7]); py = atoi(argv[8]); pz = atoi(argv[9]); po = (int)strtol(argv[10], NULL, 16);
    M = m3d_new(xx, yy, zz, target, dbl, seed);
    if (!M) return 1;
    m3d_getpos(M, &sx, &sy, &sz, &sd, &sm, &st, &mv0, &ro0);
    /* a state is (x, y, z, d) with d = (f << 4) | t, f and t up to 5: 64 values of d (some of which don't exist) */
    nstates = xx * yy * zz * 96;
    prev = malloc(nstates * sizeof *prev); how = malloc(nstates * sizeof *how); queue = malloc(nstates * sizeof *queue);
    for (i = 0; i < nstates; i++) prev[i] = -2;
#define ID(x, y, z, d) ((((x) * yy + (y)) * zz + (z)) * 96 + ((d) >> 4) * 6 + ((d) & 15))
    prev[ID(sx, sy, sz, sd)] = -1;
    queue[tail++] = ID(sx, sy, sz, sd);
    goal = ID(px, py, pz, po);
    while (head < tail && prev[goal] == -2) {
        int cur = queue[head++], k;
        int d6 = cur % 96, rest = cur / 96;
        int z = rest % zz, y = (rest / zz) % yy, x = rest / zz / yy;
        int d = (d6 / 6) << 4 | (d6 % 6);
        for (k = 0; k < nkeys; k++) {
            int nx, ny, nz, nd, nm, nt;
            long a, b;
            if (m3d_setpos(M, x, y, z, d, 0, -1, -1) != 0) continue;
            if (keys[k] == MAZE_FORWARD || keys[k] == MAZE_BACK) {
                if (!m3d_can_step(M, x, y, z, d, keys[k] == MAZE_BACK)) continue;
            }
            m3d_move(M, keys[k]);
            m3d_getpos(M, &nx, &ny, &nz, &nd, &nm, &nt, &a, &b);
            if (prev[ID(nx, ny, nz, nd)] == -2) {
                prev[ID(nx, ny, nz, nd)] = cur; how[ID(nx, ny, nz, nd)] = k;
                queue[tail++] = ID(nx, ny, nz, nd);
            }
        }
    }
    if (prev[goal] == -2) { fprintf(stderr, "not reachable\n"); return 1; }
    {
        int path[4096], n = 0, c = goal;
        while (prev[c] != -1) { path[n++] = how[c]; c = prev[c]; }
        printf("%dx%dx%d%c%c%c:%dx%dx%d%c%c%c%d\n", xx, yy, zz, "cefa"[target], 'w', dbl ? 'd' : 's', xx, yy, zz, "cefa"[target], 'w', dbl ? 'd' : 's', seed);
        for (i = n - 1; i >= 0; i--) printf("key:%d ", keycode[path[i]]);
        printf("\n");
    }
    return 0;
}
