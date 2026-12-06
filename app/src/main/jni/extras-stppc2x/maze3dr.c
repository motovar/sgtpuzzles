/*
 * maze3dr.c - the perspective picture of Maze 3D (see maze3dr.h).
 *
 * Written for the Android port of Maze 3D; it is not part of the original.
 *
 * The space.  The room you are in is the cube (-0.5 .. 0.5) x (-0.5 .. 0.5) x
 * (CAM .. CAM + 1) with x to the right, y up and z forward, and the eye is at
 * the origin, so it is CAM rooms behind the back wall of the room.  The focal
 * length is such that the back wall (z = CAM) is exactly the picture: the four
 * walls of the room fill the edges of the picture and the front wall is in the
 * middle of it.  A room i rooms to the right, j up and k forward is the same
 * cube moved by (i, j, k).
 *
 * The portals.  A "visit" is a room together with its window: the part of the
 * picture (a convex polygon) in which this room is seen.  The window of the
 * room you are in is the whole picture.  For every side of a visited room that
 * the eye can see from inside (the eye is on the inner side of its plane) the
 * side is projected and cut to the window.  If the side is a wall that is part
 * of the picture; if it is open the room behind it is visited with the cut
 * side as its window.  A ray leaves a (convex) room through one side only, so
 * the walls that are made are not over one another - only the order the
 * visits are drawn in (the far ones first) matters, to cover the seams.
 */
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "maze3dr.h"

#define PIC 450.0
#define CENTRE 225.0
#define CAM 1.5				/* how far the eye is behind the room, in rooms */
#define FOCAL (PIC * CAM)		/* (the back wall of the room has half the width CAM away) */

#define MAX_DEPTH 48			/* the most openings one looks through (more is fog) */
#define MAX_VISITS 4000			/* the most rooms a picture is made of (more is fog) */
#define MAX_WIN 40			/* the most corners of a window that is kept */
#define MAX_PT 200			/* the most corners of a polygon while it is cut */
#define MIN_AREA 0.15			/* a part of the picture that is less than this is left out */

#define THREAD_W 0.11			/* how thick the thread is (a room is 1 wide) */
#define THREAD_DROP 0.30		/* the thread lies this far below the middle of the rooms */
#define THREAD_EDGE 0.9			/* its dark edge (the picture is 450 wide) */
#define TARGET_R 0.40			/* the radius of the ball of the target */
#define TARGET_BIG 213.0		/* ... and in the room one is in it fills the picture, as in the original */

/*
 * An opening has to look like an opening, not like a window that is painted on
 * a wall (the rooms behind it have the same colours as the walls of the room one
 * is in, and from the side a corridor is easily taken for a wall).  So the edge
 * of every opening is drawn as a light line (RIM_W of a room wide where it is
 * near, between RIM_MIN and RIM_MAX units of the picture) on a dark one that is
 * RIM_HALO wider - the light one stands out of a light wall and the dark one of a
 * dark wall - and what is seen through an opening is up to BEHIND_DARK shades
 * darker than a wall that is as far away in the room one is in (see level_of).
 */
#define RIM_W 0.03
#define RIM_MIN 1.0
#define RIM_MAX 2.0
#define RIM_HALO 1.5
#define BEHIND_DARK 3.0

/*
 * The colours: M3DR_LEVELS shades of 3 hues (green for north-south walls, red
 * for west-east and blue for up-down, as in the original) in 4 roles (a wall in
 * front, a wall at the side, the ceiling, the floor) - from near to far they
 * fade into the fog - and then the lines, the fog and the other things, and
 * last the light edges of the openings (M3DR_LEVELS shades as well).
 */
#define PAL_EDGES (M3DR_LEVELS * 12)
#define PAL_FOG (PAL_EDGES + M3DR_LEVELS)
#define PAL_MARK (PAL_FOG + 1)
#define PAL_THREAD (PAL_FOG + 2)
#define PAL_THREAD_EDGE (PAL_FOG + 3)
#define PAL_TARGET (PAL_FOG + 4)
#define PAL_TARGET_HI (PAL_FOG + 5)
#define PAL_TARGET_EDGE (PAL_FOG + 6)
#define PAL_RIM (PAL_FOG + 8)

static double fogmix(int level)
{
	return 0.88 * pow(level / (M3DR_LEVELS - 1.0), 0.8);
}

void m3dr_palette(float *rgb)
{
	static const double hue[3][3] = {
		{ 0.30, 0.78, 0.36 },	/* north - south */
		{ 0.92, 0.40, 0.43 },	/* west - east */
		{ 0.36, 0.52, 0.96 }	/* up - down */
	};
	static const double role[4] = { 1.00, 0.80, 0.92, 0.66 };
	static const double fog[3] = { 0.17, 0.18, 0.24 };
	static const double line[3] = { 0.04, 0.04, 0.07 };
	static const double rim[3] = { 0.86, 0.88, 0.96 };
	int l, c, r, k;

	for(l = 0; l < M3DR_LEVELS; l++)
	{
		double m = fogmix(l);
		for(c = 0; c < 3; c++)
			for(r = 0; r < 4; r++)
				for(k = 0; k < 3; k++)
					rgb[(((l * 3 + c) * 4 + r) * 3) + k] = (float)(hue[c][k] * role[r] * (1 - m) + fog[k] * m);
		for(k = 0; k < 3; k++)
		{
			rgb[(PAL_EDGES + l) * 3 + k] = (float)(line[k] * (1 - m) + fog[k] * m);
			rgb[(PAL_RIM + l) * 3 + k] = (float)(rim[k] * (1 - m) + fog[k] * m);
		}
	}
	for(k = 0; k < 3; k++)
		rgb[PAL_FOG * 3 + k] = (float)fog[k];
	{
		static const double more[][3] = {
			{ 1.00, 0.95, 0.80 },	/* the marks */
			{ 1.00, 0.82, 0.12 },	/* the thread */
			{ 0.45, 0.30, 0.00 },	/* ... its edge */
			{ 1.00, 0.88, 0.15 },	/* the target */
			{ 1.00, 1.00, 0.65 },	/* ... the shine on it */
			{ 0.55, 0.35, 0.00 },	/* ... its edge */
			{ 0.00, 0.00, 0.00 }	/* (not used) */
		};
		for(r = 0; r < 7; r++)
			for(k = 0; k < 3; k++)
				rgb[(PAL_MARK + r) * 3 + k] = (float)more[r][k];
	}
}

/*
 * How far from the back of the first room (in rooms) gives which shade.  What is
 * seen through an opening (depth > 0) is darker than a wall that is as far away
 * in the room one is in - by BEHIND_DARK shades through two openings, by half of
 * that through one - but the less the nearer it is to the fog, so that how far
 * one sees stays as it was.
 */
static int level_of(double a, int depth)
{
	double t = 1.0 - 1.0 / (1.0 + a / 5.0);
	double top = M3DR_LEVELS - 1, lv = t * top / 0.93;
	int l;

	if(depth > 0)
	{
		if(lv > top) lv = top;
		lv += BEHIND_DARK * (depth > 1 ? 1.0 : 0.5) * (1.0 - lv / top);
	}
	l = (int)(lv + 0.5);
	return l < 0 ? 0 : l >= M3DR_LEVELS ? M3DR_LEVELS - 1 : l;
}


/* ------------------------------------------------------------------------
 * Plain geometry
 */

static void project(double X, double Y, double Z, double *sx, double *sy)
{
	*sx = CENTRE + FOCAL * X / Z;
	*sy = CENTRE - FOCAL * Y / Z;
}

/* The corners of a side of the room (i, j, k), on the picture; they go round the side */
static void face_quad(int i, int j, int k, int rd, double q[8])
{
	double x0 = i - 0.5, x1 = i + 0.5, y0 = j - 0.5, y1 = j + 0.5;
	double z0 = CAM + k, z1 = CAM + k + 1;
	double X[4], Y[4], Z[4];
	int t;

	switch(rd) {
	case MAZE_D_F:
		X[0] = x0; X[1] = x1; X[2] = x1; X[3] = x0;
		Y[0] = y1; Y[1] = y1; Y[2] = y0; Y[3] = y0;
		Z[0] = Z[1] = Z[2] = Z[3] = z1;
		break;
	case MAZE_D_L:
	case MAZE_D_R:
		X[0] = X[1] = X[2] = X[3] = (rd == MAZE_D_L ? x0 : x1);
		Y[0] = y1; Y[1] = y1; Y[2] = y0; Y[3] = y0;
		Z[0] = z0; Z[1] = z1; Z[2] = z1; Z[3] = z0;
		break;
	default:	/* up and down */
		Y[0] = Y[1] = Y[2] = Y[3] = (rd == MAZE_D_U ? y1 : y0);
		X[0] = x0; X[1] = x1; X[2] = x1; X[3] = x0;
		Z[0] = z0; Z[1] = z0; Z[2] = z1; Z[3] = z1;
		break;
	}
	for(t = 0; t < 4; t++)
		project(X[t], Y[t], Z[t], &q[2 * t], &q[2 * t + 1]);
}

static double poly_area(const double *p, int n)
{
	double a = 0;
	int i;
	for(i = 0; i < n; i++)
	{
		const double *u = p + 2 * i, *w = p + 2 * ((i + 1) % n);
		a += u[0] * w[1] - w[0] * u[1];
	}
	return a / 2;
}

static void poly_reverse(double *p, int n)
{
	int i;
	for(i = 0; i < n / 2; i++)
	{
		double x = p[2 * i], y = p[2 * i + 1];
		p[2 * i] = p[2 * (n - 1 - i)];
		p[2 * i + 1] = p[2 * (n - 1 - i) + 1];
		p[2 * (n - 1 - i)] = x;
		p[2 * (n - 1 - i) + 1] = y;
	}
}

/*
 * Cuts the polygon sub (any polygon, up to 64 corners) to the window win, a
 * convex polygon of positive area (the inside is on the left of each side, in
 * the numbers of the picture).  The result has room for MAX_PT corners.
 */
static int clip_poly(const double *sub, int ns, const double *win, int nw, double *out)
{
	double bufa[2 * MAX_PT], bufb[2 * MAX_PT];
	double *cur = bufa, *nxt = bufb, *tmp;
	int n = ns, e, s, m;

	if(ns > 64 || nw > MAX_WIN) return 0;
	memcpy(cur, sub, sizeof(double) * 2 * ns);
	for(e = 0; e < nw && n > 0; e++)
	{
		const double *a = win + 2 * e, *b = win + 2 * ((e + 1) % nw);
		double ex = b[0] - a[0], ey = b[1] - a[1];

		m = 0;
		for(s = 0; s < n; s++)
		{
			const double *p = cur + 2 * s, *q = cur + 2 * ((s + 1) % n);
			double dp = ex * (p[1] - a[1]) - ey * (p[0] - a[0]);
			double dq = ex * (q[1] - a[1]) - ey * (q[0] - a[0]);

			if(dp >= 0)
			{
				nxt[2 * m] = p[0];
				nxt[2 * m + 1] = p[1];
				m++;
			}
			if((dp >= 0) != (dq >= 0))
			{
				double t = dp / (dp - dq);
				nxt[2 * m] = p[0] + t * (q[0] - p[0]);
				nxt[2 * m + 1] = p[1] + t * (q[1] - p[1]);
				m++;
			}
		}
		n = m;
		tmp = cur; cur = nxt; nxt = tmp;
	}

	/* (two corners that are the same are one) */
	m = 0;
	for(s = 0; s < n; s++)
	{
		const double *p = cur + 2 * s;
		if(m > 0 && fabs(p[0] - out[2 * (m - 1)]) < 1e-9 && fabs(p[1] - out[2 * (m - 1) + 1]) < 1e-9)
			continue;
		out[2 * m] = p[0];
		out[2 * m + 1] = p[1];
		m++;
	}
	while(m > 1 && fabs(out[0] - out[2 * (m - 1)]) < 1e-9 && fabs(out[1] - out[2 * (m - 1) + 1]) < 1e-9)
		m--;
	return m;
}

/* Cuts a line to the window; 0 if nothing of it is inside */
static int clip_seg(const double *win, int nw, double *x1, double *y1, double *x2, double *y2)
{
	double t0 = 0, t1 = 1, dx = *x2 - *x1, dy = *y2 - *y1;
	int e;

	for(e = 0; e < nw; e++)
	{
		const double *a = win + 2 * e, *b = win + 2 * ((e + 1) % nw);
		double ex = b[0] - a[0], ey = b[1] - a[1];
		double f0 = ex * (*y1 - a[1]) - ey * (*x1 - a[0]);
		double f1 = ex * (*y2 - a[1]) - ey * (*x2 - a[0]);

		if(f0 < 0 && f1 < 0) return 0;
		if(f0 < 0)
		{
			double t = f0 / (f0 - f1);
			if(t > t0) t0 = t;
		}
		else if(f1 < 0)
		{
			double t = f0 / (f0 - f1);
			if(t < t1) t1 = t;
		}
	}
	if(t0 >= t1 - 1e-12) return 0;
	{
		double ax = *x1, ay = *y1;
		*x1 = ax + t0 * dx;
		*y1 = ay + t0 * dy;
		*x2 = ax + t1 * dx;
		*y2 = ay + t1 * dy;
	}
	return 1;
}


/* ------------------------------------------------------------------------
 * The lists
 */

enum { K_WALL, K_FOG, K_PORTAL };

struct face {
	int rd, kind;
	int n, off;		/* the polygon: n corners at pool[off] (not for a portal) */
};

struct visit {
	int x, y, z;		/* the room in the maze */
	int i, j, k;		/* and where it is: to the right, up, forward */
	int depth;		/* openings looked through to get here */
	int nw, woff;		/* the window */
	int f0, nf;		/* its faces, in the list of the faces */
};

struct M3DR {
	struct visit *v;
	int nv, capv;
	struct face *f;
	int nf, capf;
	double *pool;
	int npool, cappool;
	int oom;		/* an allocation failed, so the picture is not complete */
	int truncated;
};

static int reserve(void **p, int *cap, int need, size_t size)
{
	int nc;
	void *np;

	if(need <= *cap) return 1;
	nc = *cap ? *cap : 64;
	while(nc < need) nc *= 2;
	np = realloc(*p, (size_t)nc * size);
	if(!np) return 0;
	*p = np;
	*cap = nc;
	return 1;
}

M3DR *m3dr_new(void)
{
	M3DR *r = (M3DR *)calloc(1, sizeof(M3DR));
	return r;
}

void m3dr_free(M3DR *r)
{
	if(!r) return;
	free(r->v);
	free(r->f);
	free(r->pool);
	free(r);
}

/* A copy of n corners in the pool; the place of it (or -1) */
static int pool_add(M3DR *r, const double *p, int n)
{
	int off = r->npool;
	if(!reserve((void **)&r->pool, &r->cappool, off + 2 * n, sizeof(double)))
	{
		r->oom = 1;
		return -1;
	}
	memcpy(r->pool + off, p, sizeof(double) * 2 * n);
	r->npool = off + 2 * n;
	return off;
}

static void add_face(M3DR *r, int rd, int kind, const double *poly, int n)
{
	struct face *f;
	int off = 0;

	if(!reserve((void **)&r->f, &r->capf, r->nf + 1, sizeof(struct face)))
	{
		r->oom = 1;
		return;
	}
	if(n > 0)
	{
		off = pool_add(r, poly, n);
		if(off < 0) return;
	}
	f = &r->f[r->nf++];
	f->rd = rd;
	f->kind = kind;
	f->n = n;
	f->off = off;
}

static int add_visit(M3DR *r, int x, int y, int z, int i, int j, int k, int depth, const double *win, int nw)
{
	struct visit *v;
	int off;

	if(!reserve((void **)&r->v, &r->capv, r->nv + 1, sizeof(struct visit)))
	{
		r->oom = 1;
		return 0;
	}
	off = pool_add(r, win, nw);
	if(off < 0) return 0;
	v = &r->v[r->nv++];
	v->x = x; v->y = y; v->z = z;
	v->i = i; v->j = j; v->k = k;
	v->depth = depth;
	v->nw = nw;
	v->woff = off;
	v->f0 = v->nf = 0;
	return 1;
}


/* ------------------------------------------------------------------------
 * Where it goes - which rooms are seen
 */

/* the way of a compass direction N S W E U D in the maze, and of a side F B L R U D in the picture */
static const int cdx[6] = { 1, -1, 0, 0, 0, 0 };
static const int cdy[6] = { 0, 0, 1, -1, 0, 0 };
static const int cdz[6] = { 0, 0, 0, 0, 1, -1 };
static const int ri[6] = { 0, 0, -1, 1, 0, 0 };
static const int rj[6] = { 0, 0, 0, 0, 1, -1 };
static const int rk[6] = { 1, -1, 0, 0, 0, 0 };

static void expand(M3DR *r, MAZE *maze, const MAZEVIEW *view, int q)
{
	static const int rds[5] = { MAZE_D_F, MAZE_D_L, MAZE_D_R, MAZE_D_U, MAZE_D_D };
	struct visit v = r->v[q];
	double win[2 * MAX_WIN];
	int room, t;

	memcpy(win, r->pool + v.woff, sizeof(double) * 2 * v.nw);
	room = m3d_room(maze, v.x, v.y, v.z);
	r->v[q].f0 = r->nf;
	for(t = 0; t < 5; t++)
	{
		int rd = rds[t], c, wall, n;
		double quad[8], poly[2 * MAX_PT];

		/* the eye is in the middle of the picture, so it sees the inside of a side only if it is on that side of it */
		if(rd == MAZE_D_L && v.i > 0) continue;
		if(rd == MAZE_D_R && v.i < 0) continue;
		if(rd == MAZE_D_U && v.j < 0) continue;
		if(rd == MAZE_D_D && v.j > 0) continue;

		face_quad(v.i, v.j, v.k, rd, quad);
		n = clip_poly(quad, 4, win, v.nw, poly);
		if(n < 3 || fabs(poly_area(poly, n)) < MIN_AREA) continue;

		c = view->compass[rd];
		wall = (room >> c) & 1;
		if(!wall)
		{
			int nr = m3d_room(maze, v.x + cdx[c], v.y + cdy[c], v.z + cdz[c]);
			if(nr < 0 || (nr & MAZE_ROOM_UNBUILT)) wall = 1;	/* (can't be, but then it is a wall) */
		}
		if(wall)
			add_face(r, rd, K_WALL, poly, n);
		else
		{
			add_face(r, rd, K_PORTAL, NULL, 0);
			if(v.depth + 1 < MAX_DEPTH && r->nv < MAX_VISITS && n <= MAX_WIN && !r->oom)
			{
				if(poly_area(poly, n) < 0) poly_reverse(poly, n);
				add_visit(r, v.x + cdx[c], v.y + cdy[c], v.z + cdz[c],
					  v.i + ri[rd], v.j + rj[rd], v.k + rk[rd], v.depth + 1, poly, n);
			}
			else
			{
				r->truncated = 1;
				add_face(r, rd, K_FOG, poly, n);
			}
		}
	}
	r->v[q].nf = r->nf - r->v[q].f0;
}


/* ------------------------------------------------------------------------
 * Drawing
 */

static void edges(const m3dr_sink *s, const double *quad, const double *win, int nw, double width, int colour)
{
	int e;
	for(e = 0; e < 4; e++)
	{
		double x1 = quad[2 * e], y1 = quad[2 * e + 1];
		double x2 = quad[2 * ((e + 1) % 4)], y2 = quad[2 * ((e + 1) % 4) + 1];
		if(clip_seg(win, nw, &x1, &y1, &x2, &y2))
			s->line(s->ctx, x1, y1, x2, y2, width, colour);
	}
}

static void disc(const m3dr_sink *s, const double *win, int nw, double cx, double cy, double rad,
		 int fill, int outline, const struct visit *v, int what)
{
	double xy[2 * 64], out[2 * MAX_PT];
	int n = 12 + (int)(rad / 4), t, m;

	if(n > 64) n = 64;
	for(t = 0; t < n; t++)
	{
		double an = 2 * 3.14159265358979323846 * t / n;
		xy[2 * t] = cx + rad * cos(an);
		xy[2 * t + 1] = cy + rad * sin(an);
	}
	m = clip_poly(xy, n, win, nw, out);
	if(m >= 3)
		s->polygon(s->ctx, out, m, fill, outline, v->x, v->y, v->z, what);
}

/*
 * A piece of the thread from the middle of a room (c) to the middle of one of
 * its sides (m): a tube that is as thick as the thread is at each end, round at
 * the end in the room (where the thread turns) and cut flat at the other (the
 * next room goes on from there).  pass 0 draws it a little wider in the colour of
 * the edge, pass 1 draws it; all the pieces of a room are done with pass 0 first,
 * so that an edge never covers another piece.
 */
static void tube(const m3dr_sink *s, const double *win, int nw, const double *c, const double *m,
		 int pass, int colbase, const struct visit *v)
{
	double cx, cy, mx, my, wc = THREAD_W * FOCAL / c[2], wm = THREAD_W * FOCAL / m[2];
	double dx, dy, len, grow = (pass == 0) ? THREAD_EDGE : 0;
	double rc = wc / 2 + grow, rm = wm / 2 + grow;
	int col = colbase + (pass == 0 ? PAL_THREAD_EDGE : PAL_THREAD);

	if(pass == 0 && wm < 3) return;		/* (too far away for an edge) */
	project(c[0], c[1], c[2], &cx, &cy);
	project(m[0], m[1], m[2], &mx, &my);
	dx = mx - cx;
	dy = my - cy;
	len = sqrt(dx * dx + dy * dy);
	if(len > 1e-6)
	{
		double nx = -dy / len, ny = dx / len, q[8], out[2 * MAX_PT];
		int k;
		q[0] = cx + nx * rc; q[1] = cy + ny * rc;
		q[2] = mx + nx * rm; q[3] = my + ny * rm;
		q[4] = mx - nx * rm; q[5] = my - ny * rm;
		q[6] = cx - nx * rc; q[7] = cy - ny * rc;
		k = clip_poly(q, 4, win, nw, out);
		if(k >= 3)
			s->polygon(s->ctx, out, k, col, col, v->x, v->y, v->z, M3DR_THREAD);
	}
	disc(s, win, nw, cx, cy, rc, col, col, v, M3DR_THREAD);
}

static void paint_visit(M3DR *r, MAZE *maze, const MAZEVIEW *view, int q, int thread_on, int colbase,
			const m3dr_sink *s, m3dr_info *info, int *target_q)
{
	struct visit v = r->v[q];
	const double *win = r->pool + v.woff;
	int room = m3d_room(maze, v.x, v.y, v.z);
	int marked = (room & MAZE_ROOM_MARK) != 0;
	int f, rd, c, side_pass;
	double mid[3], zc;

	/*
	 * The sides: the polygons of all of them first, then the lines (a polygon
	 * of a drawing that has an outline, as the one of the app, would take half
	 * of the line of the side that was drawn before it), and last the light
	 * edges of the openings (pass 2) on the dark ones (pass 1), so that none of
	 * the edges of an opening is covered by another one.
	 */
	for(side_pass = 0; side_pass < 3; side_pass++)
	for(f = v.f0; f < v.f0 + v.nf; f++)
	{
		const struct face *fc = &r->f[f];
		double quad[8], a, area;
		int level, cls, role, fill;

		rd = fc->rd;
		c = view->compass[rd];
		a = (rd == MAZE_D_F) ? v.k + 1 : v.k + 0.5;
		level = level_of(a, v.depth);

		if(side_pass == 0)
		{
			if(fc->kind == K_FOG)
				s->polygon(s->ctx, r->pool + fc->off, fc->n, colbase + PAL_FOG, colbase + PAL_FOG, v.x, v.y, v.z, M3DR_FOG);
			else if(fc->kind == K_WALL)
			{
				cls = c / 2;
				role = rd == MAZE_D_F ? 0 : rd == MAZE_D_U ? 2 : rd == MAZE_D_D ? 3 : 1;
				fill = colbase + (level * 3 + cls) * 4 + role;
				s->polygon(s->ctx, r->pool + fc->off, fc->n, fill, fill, v.x, v.y, v.z, rd);
			}
			continue;
		}

		if(fc->kind == K_FOG) continue;
		face_quad(v.i, v.j, v.k, rd, quad);
		area = fabs(poly_area(quad, 4));
		/* the lines: round a wall, and round an opening of a room that is marked */
		if(marked)
		{
			/* (thick near, and not thinner than 1.5 far away) */
			double w = FOCAL * 0.035 / (CAM + a);
			if(side_pass == 2) continue;
			if(w < 1.5) w = 1.5;
			if(w > 4.5) w = 4.5;
			edges(s, quad, win, v.nw, w, colbase + PAL_MARK);
			if(fc->kind == K_WALL)
			{
				/* ... and a cross on it */
				double x1 = quad[0], y1 = quad[1], x2 = quad[4], y2 = quad[5];
				if(clip_seg(win, v.nw, &x1, &y1, &x2, &y2))
					s->line(s->ctx, x1, y1, x2, y2, w, colbase + PAL_MARK);
				x1 = quad[2]; y1 = quad[3]; x2 = quad[6]; y2 = quad[7];
				if(clip_seg(win, v.nw, &x1, &y1, &x2, &y2))
					s->line(s->ctx, x1, y1, x2, y2, w, colbase + PAL_MARK);
			}
		}
		else if(fc->kind == K_WALL)
		{
			if(side_pass == 1 && area >= 8)
				edges(s, quad, win, v.nw, 1, colbase + PAL_EDGES + level);
		}
		else if(area >= 8)
		{
			/*
			 * The edge of an opening: light on dark.  (An opening into a room that
			 * is marked has the thick edge of the marks on its far side already.)
			 */
			int nr = m3d_room(maze, v.x + cdx[c], v.y + cdy[c], v.z + cdz[c]);
			if(nr >= 0 && !(nr & MAZE_ROOM_MARK))
			{
				double w = FOCAL * RIM_W / (CAM + a);
				if(w < RIM_MIN) w = RIM_MIN;
				if(w > RIM_MAX) w = RIM_MAX;
				if(side_pass == 1)
					edges(s, quad, win, v.nw, w + RIM_HALO, colbase + PAL_EDGES + level);
				else
					edges(s, quad, win, v.nw, w, colbase + PAL_RIM + level);
			}
		}
	}

	/* the thread of Solve: it goes from the middle of a room to the middle of the next, a little below */
	mid[0] = v.i;
	mid[1] = v.j - THREAD_DROP;
	mid[2] = CAM + v.k + 0.5;
	zc = mid[2];
	if(thread_on)
	{
		double piece[7][2][3];		/* the middle of the room and the middle of a side of it */
		int np = 0, pass;

		if(room & MAZE_ROOM_THREAD)
		{
			int tc = MAZE_ROOM_THREAD_DIR(room);
			for(rd = 0; rd < 6; rd++)
				if(view->compass[rd] == tc && np < 7)
				{
					piece[np][0][0] = mid[0]; piece[np][0][1] = mid[1]; piece[np][0][2] = mid[2];
					piece[np][1][0] = mid[0] + 0.5 * ri[rd];
					piece[np][1][1] = mid[1] + 0.5 * rj[rd];
					piece[np][1][2] = mid[2] + 0.5 * rk[rd];
					np++;
				}
		}
		/* ... and the half of it that comes in from a room next to this one */
		for(rd = 0; rd < 6; rd++)
		{
			int nr;
			c = view->compass[rd];
			nr = m3d_room(maze, v.x + cdx[c], v.y + cdy[c], v.z + cdz[c]);
			if(nr >= 0 && (nr & MAZE_ROOM_THREAD) && MAZE_ROOM_THREAD_DIR(nr) == (c ^ 1) && !((room >> c) & 1) && np < 7)
			{
				piece[np][0][0] = mid[0]; piece[np][0][1] = mid[1]; piece[np][0][2] = mid[2];
				piece[np][1][0] = mid[0] + 0.5 * ri[rd];
				piece[np][1][1] = mid[1] + 0.5 * rj[rd];
				piece[np][1][2] = mid[2] + 0.5 * rk[rd];
				np++;
			}
		}
		for(pass = 0; pass < 2; pass++)
			for(f = 0; f < np; f++)
				tube(s, win, v.nw, piece[f][0], piece[f][1], pass, colbase, &v);
	}

	/* the target: a ball in the middle of its room */
	if(room & MAZE_ROOM_TARGET)
	{
		double cx, cy, rad;
		if(q == 0)
		{
			cx = cy = CENTRE;
			rad = TARGET_BIG;
		}
		else
		{
			project(v.i, v.j, zc, &cx, &cy);
			rad = TARGET_R * FOCAL / zc;
		}
		disc(s, win, v.nw, cx, cy, rad, colbase + PAL_TARGET, colbase + PAL_TARGET_EDGE, &v, M3DR_TARGET);
		disc(s, win, v.nw, cx - 0.32 * rad, cy - 0.32 * rad, 0.36 * rad, colbase + PAL_TARGET_HI, colbase + PAL_TARGET_HI, &v, M3DR_TARGET);
		if(!info->target_seen || q < *target_q)
		{
			info->target_seen = 1;
			info->target_x = cx;
			info->target_y = cy;
			info->target_r = rad;
			*target_q = q;
		}
	}
}

void m3dr_draw(M3DR *r, MAZE *maze, const MAZEVIEW *view, int thread_on,
	       int colbase, const m3dr_sink *s, m3dr_info *info)
{
	double corners[8] = { 0, 0, PIC, 0, PIC, PIC, 0, PIC };
	int q, i, seen = 0, target_q = 0;

	memset(info, 0, sizeof(*info));

	/* all of the picture is the fog to begin with */
	s->polygon(s->ctx, corners, 4, colbase + PAL_FOG, colbase + PAL_FOG, view->x, view->y, view->z, M3DR_BACKGROUND);

	if(!r)			/* (m3dr_new() found no memory: the fog is all there is) */
	{
		info->truncated = 1;
		return;
	}
	r->nv = r->nf = r->npool = 0;
	r->oom = r->truncated = 0;

	/* the six sides must be the six compass directions, each one once */
	for(i = 0; i < 6; i++)
	{
		if(view->compass[i] < 0 || view->compass[i] > 5) return;
		seen |= 1 << view->compass[i];
	}
	if(seen != 0x3f) return;
	if(m3d_room(maze, view->x, view->y, view->z) < 0) return;

	if(!add_visit(r, view->x, view->y, view->z, 0, 0, 0, 0, corners, 4)) return;
	for(q = 0; q < r->nv; q++)
		expand(r, maze, view, q);
	/* the far ones first, so that what is near covers the seams */
	for(q = r->nv - 1; q >= 0; q--)
		paint_visit(r, maze, view, q, thread_on, colbase, s, info, &target_q);
	info->visits = r->nv;
	info->truncated = r->truncated || r->oom;
}
