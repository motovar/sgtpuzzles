/*
 * maze3dr.h - the perspective ("3D") picture of Maze 3D.
 *
 * Written for the Android port of Maze 3D; it is not part of the original.
 *
 * The original draws what is in front of you as a tunnel from a fixed table of
 * rectangles.  This draws what you would see: the eye is a little behind the
 * room you are in (so that the four walls of that room fill the edges of the
 * picture), the rooms are cubes, and every wall is projected the way a camera
 * does it.  The picture is made by "portals": the first room is drawn through
 * the whole picture; where one of its sides is open the room behind it is
 * drawn through the opening (cut to the shape of the opening) and so on, so
 * what is seen through a side opening, or behind a corner, is right and nothing
 * needs sorting - every point of the picture belongs to the one wall that the
 * ray through it meets first.
 *
 * The code does not draw itself: it calls the functions of a m3dr_sink, which
 * lets it be tested without a screen.  The picture is 450 x 450 units.
 */
#ifndef __MAZE3DR_H
#define __MAZE3DR_H

#include "maze3dc.h"

/*
 * The colours of the picture.  The game puts the M3DR_NCOLOURS colours that
 * m3dr_palette() makes (three floats, red, green, blue, for each) in its list
 * and gives the index of the first of them to m3dr_draw() as colbase.
 */
#define M3DR_LEVELS 12
#define M3DR_HUES 7		/* the three of the directions of the walls, and the four of the schemes with one colour */
#define M3DR_NCOLOURS (M3DR_LEVELS * M3DR_HUES * 4 + M3DR_LEVELS + 8 + M3DR_LEVELS * M3DR_HUES * 5)
void m3dr_palette(float *rgb);

/*
 * The colours of the walls: 0 is the colour of the direction that a wall has (green for the walls that go north -
 * south, red for west - east, blue for up - down, as in the original), 1 .. M3DR_WALLS - 1 is one colour for all of
 * them (grey, brick, green, blue; the walls are told apart by how light they are, as the way they face the eye and
 * how far away they are give it).  Any other number is 0.  It is the setting of the renderer, not of a picture: it
 * is read when a picture is made.
 */
#define M3DR_WALLS 5

typedef struct M3DR M3DR;

/* The renderer keeps its lists between pictures; it needs to be made once. */
M3DR *m3dr_new(void);
void m3dr_free(M3DR *r);
void m3dr_set_walls(M3DR *r, int scheme);

/*
 * The eye.  The picture is the room one is in seen from the standard eye (see
 * maze3dr.c: a room and a half behind the room, so that the walls fill the
 * picture), but the eye can be elsewhere on the way to the next picture, so that
 * a turn or a step does not jump: it can go forward (m3dr_cam_walk: the room
 * that is drawn first is then the one the eye is going to, see the callers), or
 * look at the room from another side (m3dr_cam_look: it goes round the middle
 * of the room, nearer where that is needed to see nothing but the room; with a
 * quarter of a turn this is exactly the standard eye of the room after the turn).
 * The numbers are in the space of the room (x right, y up, z forward, the standard
 * eye at the origin); right, up and fwd are the axes of the eye.
 */
typedef struct m3dr_cam {
	double eye[3];
	double right[3], up[3], fwd[3];
} m3dr_cam;

void m3dr_cam_standard(m3dr_cam *cam);
/* the eye is advance rooms forward of the standard one (0 up to 1: past that it is the standard eye of the next room) */
void m3dr_cam_walk(m3dr_cam *cam, double advance);
/*
 * the eye looks at the room turned to the right by yaw, up by pitch and rolled
 * (the head tilted to the right) by roll, all in radians; the turn is done first
 * and the others about the axes it gives, as the turns of the game are.  A quarter
 * of a turn (pi / 2) is the standard eye after Right, Up and Clockwise.
 */
void m3dr_cam_look(m3dr_cam *cam, double yaw, double pitch, double roll);

/*
 * What is drawn goes through these.  "what" says what the polygon is: the
 * wall of the room (x, y, z) on its relative side 0 to 5 (MAZE_D_*), or one of
 * the M3DR_ values below (then x, y, z are the room that it belongs to).
 */
#define M3DR_FOG 6	/* the end of what is shown (an opening far away, or too many rooms) */
#define M3DR_BACKGROUND 7	/* all of the picture, drawn first */
#define M3DR_TARGET 8	/* the target (a ball) */
#define M3DR_THREAD 9	/* a bit of the thread of Solve */
typedef struct m3dr_sink {
	void *ctx;
	void (*polygon)(void *ctx, const double *xy, int n, int fill, int outline,
			int x, int y, int z, int what);
	/* width is 1 for the thinnest line */
	void (*line)(void *ctx, double x1, double y1, double x2, double y2,
		     double width, int colour);
} m3dr_sink;

typedef struct m3dr_info {
	int target_seen;	/* the target is in the picture (the nearest of it) ... */
	double target_x, target_y, target_r;	/* ... and this is where its ball is and how big */
	int visits;		/* the rooms that were drawn (a room that is seen in more ways counts more than once) */
	int truncated;		/* something far away or too much was left out, and filled with the fog */
} m3dr_info;

/*
 * Draws the picture of the room where the maze is (view is what m3d_view() made
 * of it: the position and which way each side of the picture is on the compass).
 * With thread_on the thread of Solve is drawn as well.
 */
void m3dr_draw(M3DR *r, MAZE *maze, const MAZEVIEW *view, int thread_on,
	       int colbase, const m3dr_sink *sink, m3dr_info *info);

/*
 * The same seen from another eye (m3dr_draw is this with the standard eye).  The
 * view is of the room that the picture is made from: the one the eye is in
 * front of, which can be a room ahead of or behind the one the player is in.
 */
void m3dr_draw_cam(M3DR *r, MAZE *maze, const MAZEVIEW *view, const m3dr_cam *cam, int thread_on,
		   int colbase, const m3dr_sink *sink, m3dr_info *info);

#endif
