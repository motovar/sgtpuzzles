/* White-box access to the game for m3drules.c and m3ddrag.c: the game file itself, plus a few accessors. */
#include "maze3d.c"

void wb_pos(const game_state *s, int *x, int *y, int *z, int *d)
{
    *x = s->x; *y = s->y; *z = s->z; *d = s->dir;
}
MAZE *wb_maze(const game_state *s) { return s->maze; }
void wb_view(game_state *s, MAZEVIEW *v)
{
    sync_maze(s);
    m3d_view(s->maze, v);
}
game_drawstate *wb_ds(void)
{
    game_drawstate *ds = snew(game_drawstate);
    memset(ds, 0, sizeof *ds);
    ds->tilesize = 450;
    return ds;
}
void wb_free_ds(game_drawstate *ds) { sfree(ds); }

/* for m3ddrag.c: the ui of the game, and a place to stand */
void wb_ui(game_ui *ui, int view3d, int drag, int dragdir, int anim)
{
    ui->view3d = view3d; ui->drag = drag; ui->dragdir = dragdir; ui->anim = anim;
    ui->down = 0; ui->dmode = DM_NONE; ui->commit = 0; ui->dragged = 0;
    pose_clear(ui);
}
int wb_ui_down(const game_ui *ui) { return ui->down; }
int wb_ui_dmode(const game_ui *ui) { return ui->dmode; }
int wb_ui_commit(const game_ui *ui) { return ui->commit; }
void wb_set_commit(game_ui *ui, int v) { ui->commit = v; }
double wb_pose(const game_ui *ui, int k) { return ui->pose[k]; }
void wb_set_pose(game_ui *ui, double yaw, double pitch, double roll, double walk)
{
    pose_clear(ui);
    ui->commit = 0;
    ui->pose[P_YAW] = yaw; ui->pose[P_PITCH] = pitch; ui->pose[P_ROLL] = roll; ui->pose[P_WALK] = walk;
}
int wb_settling(const game_ui *ui) { return ui->settling; }
void wb_settle_start(game_ui *ui) { settle_start(ui); }
double wb_settle_duration(const game_ui *ui) { return ui->sdur; }
/* stand in a room, facing a way (the facing is a side to the front, in the high four bits, and a side that is up, in the low ones) */
int wb_set_pos(game_state *s, int x, int y, int z, int d)
{
    int f = (d >> 4) & 15, t = d & 15;
    if (f > 5 || t > 5 || (f >> 1) == (t >> 1)) return -1;		/* (not a way of facing: the front and the top are on the same line) */
    if (m3d_setpos(s->maze, x, y, z, d, 0, -1, -1) != 0) return -1;	/* (not a room) */
    s->x = x; s->y = y; s->z = z; s->dir = d;
    sync_maze(s);
    return 0;
}
void wb_ds_size(game_drawstate *ds, int tilesize) { ds->tilesize = tilesize; }
int wb_target(const game_state *s) { return s->target; }
void wb_sync(const game_state *s) { sync_maze(s); }
void wb_counts(const game_state *s, long *moves, long *rots) { *moves = s->moves; *rots = s->rotations; }

/* the clock of the game (for the speed of a finger) is the one that the test sets */
static double wb_now;
static double wb_now_fn(void) { return wb_now; }
void wb_clock(double t) { wb_now = t; now_hook = wb_now_fn; }

/* how far one can walk from here (forward, back); with stop the walk ends in the target */
void wb_limits(const game_state *s, int stop, int *nf, int *nb) { walk_limits(s, stop, nf, nb); }

/*
 * Where the eye is, in the space of the maze (the units are rooms), and the way it looks: eye[3], and the axes
 * right, up and forward each in axes[3][3] - the picture that the game would draw, for a state and the pose of ui.
 * (The middle of the room that is drawn first is 2.0 ahead of the standard eye.)
 */
void wb_camera(game_state *s, const game_ui *ui, double eye[3], double axes[3][3])
{
    MAZEVIEW view, shifted;
    m3dr_cam cam;
    static const int side[3] = { MAZE_D_R, MAZE_D_U, MAZE_D_F };
    static const double middle[3] = { 0, 0, 2.0 };
    double ax[3][3], rel[3], room[3];
    int i, j;

    sync_maze(s);
    m3d_view(s->maze, &view);
    pose_camera(s, ui, &view, &shifted, &cam);
    for (j = 0; j < 3; j++) {
        int c = view.compass[side[j]];
        ax[j][0] = cdx[c]; ax[j][1] = cdy[c]; ax[j][2] = cdz[c];
    }
    room[0] = shifted.x; room[1] = shifted.y; room[2] = shifted.z;
    for (j = 0; j < 3; j++) rel[j] = cam.eye[j] - middle[j];
    for (i = 0; i < 3; i++) {
        eye[i] = room[i];
        for (j = 0; j < 3; j++) eye[i] += rel[j] * ax[j][i];
    }
    for (i = 0; i < 3; i++) {
        const double *src = i == 0 ? cam.right : i == 1 ? cam.up : cam.fwd;
        for (j = 0; j < 3; j++) {
            int k;
            axes[i][j] = 0;
            for (k = 0; k < 3; k++) axes[i][j] += src[k] * ax[k][j];
        }
    }
}

/* for m3dflash.c: a drawstate that has its renderer, the redraw of the game, and where the flash of the target is */
game_drawstate *wb_real_ds(drawing *dr, const game_state *s, int tilesize)
{
    game_drawstate *ds = game_new_drawstate(dr, s);
    game_set_size(dr, ds, NULL, tilesize);
    return ds;
}
void wb_free_real_ds(drawing *dr, game_drawstate *ds) { game_free_drawstate(dr, ds); }
void wb_redraw(drawing *dr, game_drawstate *ds, const game_state *s, const game_ui *ui, double animtime)
{
    game_redraw(dr, ds, NULL, s, 1, ui, (float)animtime, 0.0F);
}
/* where the flash is (in the units of the 450 x 450 picture) and how big; the result is whether there is one */
int wb_flash(const game_drawstate *ds, int *x, int *y, int *r)
{
    *x = ds->targx; *y = ds->targy; *r = 225 - ds->targrad;
    return ds->targrad != 0;
}
void wb_flash_reset(game_drawstate *ds) { ds->targrad = 0; ds->targx = ds->targy = 225; }

/* the numbers of the game that the test has to know (the order is the one that m3ddrag.c reads them in) */
double wb_const(int which)
{
    switch (which) {
    case 0: return DRAG_TURN_UNITS;
    case 1: return DRAG_WALK_UNITS;
    case 2: return DRAG_TAP_SLOP;
    case 3: return DRAG_EDGE;
    case 4: return DRAG_OFF;
    case 5: return DRAG_LOOK;
    case 6: return DRAG_WALK;
    case 7: return DRAGDIR_FINGER;
    case 8: return DRAGDIR_PICTURE;
    case 9: return ANIM_OFF;
    case 10: return ANIM_DRAG;
    case 11: return ANIM_ALL;
    case 12: return FLING_TIME;
    case 13: return FLING_MAX;
    case 14: return FLING_AGE;
    case 15: return BUMP;
    case 16: return SETTLE_MIN;
    case 17: return SETTLE_PER;
    case 18: return SETTLE_MAX;
    case 19: return DM_NONE;
    case 20: return DM_LOOK;
    case 21: return DM_WALK;
    case 22: return P_YAW;
    case 23: return P_PITCH;
    case 24: return P_ROLL;
    case 25: return P_WALK;
    }
    return 0;
}
