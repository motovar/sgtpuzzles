/* White-box access to the game for m3drules.c: the game file itself, plus a few accessors. */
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
void wb_ui(game_ui *ui, int view3d, int drag, int dragdir)
{
    ui->view3d = view3d; ui->drag = drag; ui->dragdir = dragdir;
}
int wb_ui_down(const game_ui *ui) { return ui->down; }
int wb_set_pos(game_state *s, int x, int y, int z, int d)
{
    if (m3d_setpos(s->maze, x, y, z, d, 0, -1, -1) != 0) return -1;	/* (not a place or a way of facing) */
    s->x = x; s->y = y; s->z = z; s->dir = d;
    sync_maze(s);
    return 0;
}
void wb_ds_size(game_drawstate *ds, int tilesize) { ds->tilesize = tilesize; }
/* the constants of the game, so that the test follows them */
int wb_const(int which)
{
    switch (which) {
    case 0: return DRAG_TURN_STEP;
    case 1: return DRAG_WALK_STEP;
    case 2: return DRAG_TAP_SLOP;
    case 3: return DRAG_EDGE;
    case 4: return DRAG_OFF;
    case 5: return DRAG_LOOK;
    case 6: return DRAG_WALK;
    case 7: return DRAGDIR_FINGER;
    case 8: return DRAGDIR_PICTURE;
    }
    return -1;
}
