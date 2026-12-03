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
