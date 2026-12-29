/*
 * The unchanged sokoban.c of upstream (the snapshot puzzles-20260923.616da16, file
 * unfinished/sokoban.c), as a unit of its own, so that tests/sokogen.c can ask it for a level.
 * The path of that file comes from -DSOKOUP_SRC=\"...\" (see tests/sokogen.c).
 *
 * "COMBINED" is switched off here: then the file keeps the name "thegame" for its game and does
 * not collide with the game of the app, which is called "sokoban" in the test build.
 */
#undef COMBINED
#include SOKOUP_SRC

char *sokoup_new_game_desc(int w, int h, random_state *rs)
{
    game_params p;
    p.w = w;
    p.h = h;
    return new_game_desc(&p, rs, NULL, false);
}
