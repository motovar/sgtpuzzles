# Test and icon tools used while adding the extra games

Not part of the app. Everything runs on a normal Linux machine with gcc (and ASAN/UBSAN, valgrind, Python 3
with Pillow for the icons).

* `nb.sh core` builds the shared objects (midend, random, malloc, ...) from `app/src/main/jni` into `o/`
  (`ASAN=1` for the sanitizer build in `o_asan/`).
* `nb.sh prog <game> <game.c> <test.c> <out> [flags]` builds one game with a test program into `b/<out>`;
  `XSRC="other.c ..."` adds more source files for games with several (Maze 3D, Binary, ...).
* `stubs.c` - front end stubs, `null_drawing_api`, deterministic random seeds for the midend
  (`STUBSEED=<n>`, or `STUBSEED=time`).
* `tests/smoke.c` - plays each preset and a number of seeds with the hint until the game is solved, also tries Solve (`SMOKE_PARAMS="20x20b20s2d2 30x16n170"` plays these parameter strings instead of the presets; `SMOKE_SLOW=<seconds>` lists the steps that took longer; the window is sized like the app does before it draws, so that the drawing code can run under UBSAN).
* `tests/evfuzz.c` - random key/mouse/undo/redo/restart/serialise/new game events (use with ASAN; the leak in
  `newgame_undo_deserialise_check` of the midend is in `lsan.supp`: `LSAN_OPTIONS=suppressions=$PWD/lsan.supp`).
  `EVPREFS="view:1"` sets preferences of the game after every new game (keyword:number, for a choice the number of the
  choice from 0; they can be put together, `EVPREFS="view:1,walls:3,random"`; a keyword that the game doesn't have or a number
  that is not a choice stops the run) and `EVPREFS=random` switches them at random between the events; `EVCHECK=1` draws through a
  drawing API that checks every call instead of the one that draws nothing (colour numbers of the game, an outline colour for
  polygons and circles, finite numbers, drawing only between start_draw and end_draw, clip and unclip that match),
  `EVCHECK=bounds` also wants everything inside the window (3 pixels for outlines, a thick line may go over by its width).
  `EVSIZE=...` is the size of the window: not set - the smallest that the game can be drawn in (a tile of one pixel; it breaks
  what divides by it, but nobody has that size), `pref` - the size that the game likes, `WxH` - the biggest that fits in W x H pixels
  (`360x640`: a phone held upright, `800x400`: one that lies), and the fingers of `EVDRAG` are in that window; the window is sized
  again after every random preference (a preference can change the size of a game).
  `EVDRAG=n` makes n percent of the events a gesture of the finger (a press, up to 40 drags in a line or wandering with ticks
  of the timer between them, a release - mostly where the finger is, sometimes elsewhere, sometimes none - ticks of the timer
  after it, and undo or redo in between), and gives the other ticks of the timer random lengths (also 0): the animations that
  belong to the game_ui (`ui_timer`, Maze 3D) are played through `midend_timer` that way.
* `tests/orient.c` - does the parameter string of every preset survive the automatic orientation of the app
  (`GamePlay.orientGameType` swaps `<number>x<number>` when the screen has the other orientation)? Build it as
  the game file's test (`nb.sh prog <game> <game.c> tests/orient.c orient_<game>`, without `-include extras-quiet.h`,
  which silences `printf`); `orient -x` is for the one game that is exempt (Decanting, `BackendName.isNotWidthByHeight`).
* The "next step" of Sixteen, Netslide and Twiddle (the engine `shiftsearch.h` of the app):
  - `tests/permhint.c` tests the engine alone, without the games (build it with `tests/empty.c` as the game file and `-I$JNI`:
    `sh nb.sh prog sixteen tests/empty.c tests/permhint.c permhint -I$JNI`): `permhint <sx|ns|tw> <w> <h> <n> <nseeds> [scramble
    moves] [first seed] [deviation %] [dups] [cross]` builds the permutation of every move itself (`sx` Sixteen, `ns` Netslide whose
    centre row and column do not slide, `tw` Twiddle with blocks of n x n), scrambles a board with random moves (every second one by an odd
    number of them, so that both parities of the permutation to undo are met), asks for hints and follows them until the board is solved, and
    prints the number of hints, the time of the first hint and the worst hint (exit status 1 if a board was not solved). `deviation` is the
    percentage of steps in which the player plays a random move instead of the hint (a few percent; with 30 the walk is nearly random),
    `dups` k makes the target of k kinds of tile (like Netslide; Twiddle: rows of equal tiles), `cross` 1 asks for a hint for another
    target with the plan cache of the first (a plan of another target must not be used). `sh tests/permhint_all.sh` runs about sixty
    configurations (Sixteen 2x2 to 12x12, Netslide 2x2 to 9x9 also with 16 kinds of tile, Twiddle 2x2 to 8x8 and blocks of 2 to 5, with
    deviations); `BIN=./b/permhint_asan` for the sanitizer build.
  - `tests/permhint_mutants.py <shiftsearch.h> [workdir]` puts nine deliberate defects into the engine one at a time (no parity word, cheap
    words that change the parity, no loop cutting, setup moves not undone, tiles that are placed disturbed, a plan cache that finds nothing or
    ignores the target, ...) and runs a small matrix against each; all are caught except `rotation` and `orbit`, which only make plans longer
    or the search slower.
  - `tests/nshint.c` (game file `netslide.c`): `nshint <params, e.g. 5x5b1> <nseeds> [first seed] [deviation %]` plays real Netslide games
    (with the aux info of the generator, as the app has it) through `game->hint` and checks that every move is `R<row>,+-1` or `C<col>,+-1`,
    never on the centre row or column, and that the game is won. All presets and sizes from 2x2 to 8x8 with barriers and wrapping pass.
  - `tests/smoke.c` for `sixteen`, `netslide` and `twiddle` does the same through the whole midend, preset by preset (Twiddle with orientable
    tiles has no next step: those presets report "not available").
* Next step of Sokoban (`unfinished/sokosolve.h`). The test `#include`s `sokoban.c`, so build it with `tests/empty.c` as the game file:
  `XSRC="tests/sokostub.c <app>/app/src/main/jni/unfinished/sokoban-yasgen/yasgen150.c" sh nb.sh prog sokoban tests/empty.c tests/sokohint.c sokohint -I<app>/app/src/main/jni/unfinished`
  (`tests/sokostub.c` stands in for the C++ generator MCTS, which then makes no level).
  - `tests/sokohint.c`: `sokohint rand <count> [seed0] [maxside=6] [maxbox=3] [mode]` makes small random levels (mode 0: as many boxes as goals, 1: spare boxes
    and goals, pits and deep pits, 2: both), searches them and compares the answer with a breadth-first search over every position of the real game
    (`execute_move`): solvable levels must be solved (and the way must really end the level), unsolvable ones must be proved so, a level that is
    complete at the start is counted apart (the game notices only after a step). `sokohint gen <params, e.g. 12x10> <count> [seed0] [seconds=2]` plays
    the levels of the generators, checks every way with the real rules and prints how many were solved, how many steps and how long it took
    (`V=1` lists the failures with the numbers of the search, `V=2` prints the levels); `sokohint file <level.xsb> [seconds]` solves a level of a file.
    Environment: `SKS_W` (weight of the estimate in quarters of a push, 16), `SKS_M` (0 = no matching), `SKS_MB` (memory in MB, 96), `SKS_UNIT_MS` (unit of the
    restarts, 20), `SKS_SHORT` (percent of the time for the short searches, 35; the rest is one long search), `SKS_NOISE` (the largest random number added to a key in the short searches, in quarters of a push, 128), `SKS_SEED0` (added to the number of every search; with 1 the first search is random too, which is how the exactness test `rand` reaches the noise), `SKS_STUCKP` (what a box without a helpful push costs, in quarters of a push, 16), `SKS_NOFREEZE=1`, `SKS_NODEAD=1`
    (switch a cut off: the answers must stay right). Build with `-DSKS_DEBUG` and run with `V=3` to see the best state of a search that gave up. `tests/smoke.c` with `sokoban.c` as the game file plays the three presets through the whole midend.
* The generator "Original" of Sokoban is upstream's (`tests/sokogen.c` and `tests/sokoup.c`). `tests/sokoup.c` includes the unchanged upstream file `unfinished/sokoban.c`
  (the snapshot puzzles-20260923.616da16) as a unit of its own; only the table `const struct game thegame = {...}` at the end is cut off, because the `struct game` of the app has another
  layout: `awk '/^const struct game thegame = \{/ {exit} {print}' <snapshot>/unfinished/sokoban.c > sokoban_up.c`. `tests/sokogen.c` makes levels with the same random seed with that
  file and with the app (generator g0), compares the descriptions (the `,M` suffix of the app is cut off) and prints the share of walls, all and inside the board. Build:
  `XSRC="tests/sokoup.c tests/sokostub.c <app>/app/src/main/jni/unfinished/sokoban-yasgen/yasgen150.c" sh nb.sh prog sokoban tests/empty.c tests/sokogen.c sokogen -I<app>/app/src/main/jni/unfinished "-DSOKOUP_SRC=\"<path of sokoban_up.c>\""`;
  `sokogen [games per size=100] [first seed]` ends with status 1 when a level differs (the sizes: the presets and some more up to 40x30). On the code of before the fix (the app chose
  the best of four candidates and opened up the unused floor) it finds 924 of 1100 levels different, with 0.6 % instead of 11.9 % walls inside a 12x10 board.
* Next step of Light Up (Hard) and Mines. `tests/smoke.c` with `lightup.c` or `mines.c` as the game file plays every preset to the end with the hint
  (Mines needs `XSRC="<app>/app/src/main/jni/grid.c .../penrose.c .../penrose-legacy.c .../hat.c .../spectre.c .../tdq.c .../loopgen.c .../matching.c"`;
  its Solve says "Game has not been started yet" in this test, as it does in the game before the first click).
  - `tests/minehint.c` (game file `tests/empty.c`, it `#include`s `mines.c`; same `XSRC`): `minehint rand <games> [first seed] [max tiles=44] [grid type]` plays small random boards
    of every grid type (`minehint list`) with the hint and, before every hint, enumerates all the arrangements of the mines that fit the numbers, the flags and
    the total number of mines (the covered squares next to numbers by search, the others with binomial coefficients). Every move must be certain in all of them
    (a square that is opened is safe in all, a flag is on a mine in all, "clear around" opens no mine), when the hint finds no move nothing may be certain, and the
    advice to guess must name a square with the least risk (on a square grid) and give the right percentage. A few squares are opened, flagged or marked with a
    question mark at random in between (always correctly), and after a guess the advised square is opened. Environment: `MH_MAXSIDE` (largest width and height, 7),
    `MH_PCTLO` and `MH_PCTHI` (share of mines in percent, 10 and 40), `MH_NODES` (size of the enumeration, 30000000; a position that needs more is skipped and counted).
    `MH_MAXSIDE=26 MH_PCTLO=25 MH_PCTHI=50 MH_NODES=2000000 minehint rand 150 1 700 0` plays boards of up to 650 squares with up to 293 hidden mines
    (the bit sets of the mine counts then have several words). `minehint sumset <count> [first seed]` tests `mh_sumset` against a plain sum of sets.
* `tests/bintest.c`, `tests/moscotest.c`, `tests/dectest.c` - white-box tests of Binary,
  Mosco and Decanting: they `#include` the game source (build with `tests/empty.c` as the game file and
  `-I<game directory>`). `bintest <n> unit` also checks the geometry of the picture at every tile size and, with a
  drawing API that records what is drawn, that nothing is drawn beyond the picture (or beyond the clip) in any step
  of any animation, forwards and backwards, for both sets of rules and all backgrounds. `dectest <scale> [mode]` compares the Decanting solver with an exhaustive search, replays
  backward scrambles, fuzzes descriptions and moves, and checks generator and hint times.
* `tests/moscotest.c [seeds]` checks every level on 19 shapes (2x4 ... 32x32): the reasoning of the level solves the puzzle,
  the one of the level below does not, the same seed gives the same puzzle, exactly one solution (plain backtracking up to
  24 tiles, the search up to 40), hints are right and finish a game, boards with wrong arrows are called wrong, Solve,
  descriptions typed in, parameters (sides below 2, overflow, garbage) and the numbers of the clues from 1024 up (2x8192).
  `tests/moscogen.c <w> <h> <level 0|1|2> <seeds> [count]` times the generator and checks each puzzle with a solver of its
  own (env `CORE_HARD`, `CORE_EASY`, `CORE_ITERS`, `CORE_GOES` tune the cores, `SEARCH_ITERS` the swaps of the search for a
  small board (per tile), `NOCHAIN=1` leaves out the chain and `CHAIN_SQUARES` is the number of clue squares that the chain needs;
  they work because the test defines `MOSCO_DEBUG`); `tests/moscobench.c` times one annealing
  step. Build them with `tests/empty.c` as the game file.
* Maze 3D (they `#include` the engine, so build them with `tests/empty.c` as the game file and
  `-I<app>/app/src/main/jni/extras-stppc2x`; `m3dbig` has the game itself as game file and `XSRC=...maze3dc.c`):
  - `tests/m3dgen.c`: `m3dgen dump [seeds]` prints a line for each maze of up to 20 (all options): a hash of the rooms, the
    places of the target, the second room and the start, and a hash of the answers of the hint at every position and
    orientation. Build it against the engine as it was before the size limit was lifted (commit 1082ac4: `git show
    1082ac4:<path>` for `maze3dc.c`, `maze3dc.h` into a directory, `-I<that> -DM3D_OLD`) and against the new one: the
    two outputs must be identical (3360 mazes are). `m3dgen check [seeds]` checks mazes from 3x2x1 to 3x2x5000 and
    1000x1000x1: walls the same from both sides, every built room reachable, only pockets next to the target and the
    second room left unbuilt in mazes bigger than 20, the target where the option says and with one door, and without
    double routes a tree of passages whose thread leads from every room to the target by the shortest way (which is what
    "Show next step" reads there). `m3dgen hint [seeds]` follows the hint to the target in mazes of every size and counts
    the steps against a breadth first search (`M3D_BIG=1` adds the slow sizes). `m3dgen big x y z [target [double
    [seed]]]` makes one maze of any size and times it (also for sizes that `m3d_size_error` refuses, to see the message).
  - `tests/m3dbig.c`: the game ID with big numbers, what `validate_params` says about sizes that can't be made, what the
    dialog does with a typed size (overflow, garbage), games of 300x300x1 and 64x64x64 made and checked.
  - `evfuzz` with `EVPARAMS="100x100x1,60x60x60,37x41x5cws"` plays big mazes through the midend under ASAN.
  - `tests/m3dview.c` (build it with `tests/empty.c` as the game file, it includes `maze3dc.c` and `maze3dr.c`): the
    perspective view of `maze3dr.c`, drawn into a recording sink and a small software rasteriser (900 x 900).
    `m3dview ray [seeds]` is the proof: for every picture (9 sizes from 3x2x1 to 12x12x12, 25x25x3 and 2x2x40, 3 mazes of
    each by default with other targets and with and without double routes, 6 places each, all 24 orientations) a ray is cast through a grid of points of the picture (with an offset, so that no
    point is exactly on the line between two windows) by a plain walk through the rooms that has nothing of the renderer,
    and the wall that it meets first - its room and its side - must be the one polygon that covers the point (and no
    point may be left to the fog); `m3dview frames` checks the table of the 24 orientations of the original against turns
    done with vectors (and that right = forward x up); `m3dview quarter` checks that the eye turned by whole quarters is the
    eye of the state that the moves of the game lead to (3000 eyes, same picture); `m3dview edges` checks the lines of 7200 pictures (every
    line is a thin dark edge of the palette or a line of a marked room, no light one, the edges of the palette are dark) and that every
    wall and every opening of the room one is in has its four edges, cut to the picture (it fails on a picture with light rims round the
    openings, and on one with no lines round them); `m3dview walls` checks the colours of the walls (`m3dr_set_walls`): the palette (no colour
    outside 0..1, the four shades of a wall told apart, the thread, the marks and the target at least 0.25 from every wall) and 1008 pictures
    - from the standard eye, from eyes that look about and from eyes that walk - each made with all 5 choices and with numbers that are not
    choices: the same polygons and lines in the same places, a wall has the hue of its direction (By direction) or of the choice (one colour), the
    same fog level and the same shade with every one-colour choice, everything that is not a wall is the same, and a number that is not a choice
    is By direction (a renderer that ignores the choice, one that has the wrong stride for the shades between the four, a palette that has two shades
    alike or a thread of the colour of a wall fail it); the other tests of `m3dview` take `M3DWALLS=n` (0 By direction, 1 grey, 2 brick, 3 green,
    4 blue) for the renderer they make; `m3dview camray [seeds]` is `ray` for pictures from
    other eyes (looking about at any angle, walking on up to a room, as the drag of a finger gives them: `m3dr_draw_cam`; 5183 pictures,
    42 million points: covered once, by the right wall, the first room there, none left to the fog); `m3dview cam <dir> ...` writes such
    pictures to look at (poses `y30p10`, `w0.4`, ...); `m3dview perf` finds the worst places in 8 mazes and times them
    (and how many rooms are drawn); every picture of `ray`, `camray`, `edges` and `walls` is also checked for the place of the target that the
    renderer reports in `m3dr_info` (`target_seen` exactly when a polygon of the ball was made, a finite middle, a radius above zero: with
    the eye turned away the ball can be in front of it and not in the picture, and the game kept a place for the flash that was not in it);
    `m3dview png <dir> <x> <y> <z> <target> <double> <seed> [moves [solve]]` writes
    pictures (`PPM`, convert them) after moves f,b,l,r,u,d,c,a,t,m,h(hint). Of the whole game, in both views, look with
    `icons/icontool OUT.txt 600 8x8x8#7 pref:view:1 step step step` and `python3 icons/frame.py --zoom 1 OUT.png OUT.txt`
    (a space is the key that marks in this game, `5` walks forward; `pref:<keyword>:<number>` is an event of icontool).
    To see that the classic view draws what it drew, build `icontool` from the game as it was (`git show <commit>:<path>`
    into a directory, `XSRC=<that>/maze3dc.c`) and compare the recorded files without the `PALETTE` line.
  - `tests/m3ddrag.c` (game file `tests/m3dwb_game.c`, which includes `maze3d.c`; `-I<jni>/extras-stppc2x`, `JNI`, `XSRC` as for
    `m3drules`): the finger on the picture of the Real 3D view, sent to `interpret_move` the way the Android front end and the
    midend send it (press where the finger came down, a drag for every place, a release; a tap is a press and a release),
    and what the picture does about it: the pose of the eye (turn, look up and down, walk) against the finger for every
    preference (Classic, Drag off, Look, Look and walk, both directions of the drag), taps at every point of a grid with jitter
    and at four sizes of the picture, a finger that comes down off the picture, the limits of the walk (every place and way of
    facing in 5 mazes: the pose stops where the passage ends and the move that is made never goes past it), the move string that
    the end of a drag makes (turns, walks, flicks, a finger lifted where it came down or taken back by `REVERT_TO_START`),
    `pose_compose` (after a move the eye is where it was: 100000 random moves with a pose on the picture, the jump is below
    1e-12 wherever the pose follows the move), the settling with a clock of the test, the three settings of Animation, keys and
    preferences during a drag, and `b/m3ddrag [n]` random touches with random preferences whose moves are made
    (4.9 million checks for 20000; `ASAN=1` for the sanitizers); what the game starts with (Real 3D, a drag that only looks and the picture that follows the finger - a drag to the right turns the view to the left,
    a drag up looks down - taps and buttons that walk) is checked in every direction of a drag from the middle and the edges.  `evfuzz` with
    `EVPREFS="view:1,dragmode:2,anim:2"` (or `random`), `EVSIZE=360x640` and `EVDRAG=50` plays the settings and gestures through the midend
    (the keywords are `dragmode` for Drag and `dragfollow` for Drag direction: `drag` was the one that a version that started with Look and walk saved, and
    `dragdir` the one of a version in which the view went where the finger goes).
  - `tests/m3dprefs.c` (build it with the game file `maze3d.c` like `evfuzz`: `sh nb.sh prog maze3d $JNI/extras-stppc2x/maze3d.c tests/m3dprefs.c m3dprefs
    -I$JNI/extras-stppc2x`, `XSRC` as for `m3drules`): the saved preferences read the way the front end reads them (`midend_load_prefs`): a game with
    none starts in the Real 3D view with a finger that looks, a picture that follows it and walls that have the colours of their directions; the files of the earlier version (all 108
    combinations of its values, the old `drag=` and `dragdir=` lines in them, no `walls=`) are read without a fault, the old lines are skipped (the picture follows the finger
    whatever they said) and all the others count; what
    the game saves reads back (180 combinations, all five choices of Walls); a value that is not
    known (`walls=pink`) makes the midend refuse the whole file (the reason why no value of a saved preference may be taken away, and a new keyword is how a
    default is changed); and the pictures that the game draws are recorded through a drawing API of the test (`draw_polygon` of the polygons): with Walls: By direction
    the walls have the three hues of the directions, with Grey, Brick, Green or Blue they have the one hue of the choice (6 games, 5 choices, found in the numbers of
    the palette that the renderer made), and the Classic view uses no colour of the 3D palette whatever the choice is.
  - `tests/m3dflash.c` (built like `m3ddrag`: `sh nb.sh prog maze3d tests/m3dwb_game.c tests/m3dflash.c m3dflash -I$JNI/extras-stppc2x`, `XSRC` as for
    `m3drules`): the flash of the target, drawn through the game with a drawing API of the test: Real 3D at three sizes of the picture (450, 300, 701) in 4
    mazes, 24 ways of facing in random rooms, random turns, tilts and rolls of the eye (1689 pictures with the target seen, in 698 of them the middle of the ball is
    outside the picture), and Classic: the place that the game keeps (0 to 450, the radius 1 to 224), the flash over the picture that is there and the one over a
    picture that is drawn again for a pose (one circle, inside a clip that is the whole picture, the middle in the picture) and what is told to have changed
    (a rectangle inside the picture): 11374 checks, none failed (`ASAN=1` for the sanitizers). It fails on the game as it was - no limit of the place 660
    times, no clip 3837 circles outside it, no cut of the rectangle 898 - which is how it was tried.
  - `tests/m3dpath.c` (build it like `m3dview`): the keys that take one from the start of a game to a given room and way of
    facing - for looking at a picture that somebody saw: `m3dpath x y z target double seed px py pz ori` prints the game ID
    and `key:NN ...` for `icons/icontool` (a shortest way, by a breadth first search over rooms and orientations).
  - `icons/cmp3d.py OLD_ICONTOOL NEW_ICONTOOL`: the drawing of Maze 3D before and after a change of the renderer. The two
    `icontool`s are built from the game as it was (`git show <commit>:<path>` of `maze3d.c`, `maze3dc.c/.h`, `maze3dr.c/.h`
    into a directory, `XSRC=<that>/maze3dc.c <that>/maze3dr.c`, `-I<that>`) and as it is; the same random walks, marks, Solve,
    both views and the information beside the picture and below it are played into both (7 mazes up to 20x20x20, 168 runs
    of each view by default, `--cases N`).  Classic has to be the same drawing call by call, Real 3D may differ in colours
    (only to a darker shade of the same colour) and in lines (the lines of the old drawing must all be there in the same
    order; the new ones are counted) - every polygon has to have the same shape in the same place of the order.
* `icons/icontool.c` + `icons/render.py` - records what a game draws and renders the day and night icons;
  `icons/frame.py` renders the whole last frame (any shape, clips honoured, `--strip` puts several side by side,
  `--night --keep <colour indices>`), to look at a game at a point of an animation (`... key:523 timer:0.1`).
* Minor Finder (`tests/mf*.c`; they `#include` the game, so build them with `tests/empty.c` as the game file and
  `-I<app>/app/src/main/jni/extras-holderbach`; `JNI=<app>/app/src/main/jni` if this directory is not inside the app).
  The game has no fixed limit on the sizes (the points are sets of `word_t`), so the tests are written for any size, and
  `-DMF_WORD=uint8_t` (or `uint16_t`) builds the game with words so narrow that every set of more than 8 (16) points
  has several of them, which is how the multiword code is tested on small graphs.
  - `mftest [what [rounds]]` - what: `all ops sets brute semantic planted hints iso params range descfuzz moves play sym
    bigk pieces`.  Sets against plain arrays, graph operations against a plain adjacency matrix, the solver against brute
    force over all labellings and against the rules of the game themselves (contract an edge, delete an edge, delete a
    point), planted instances (a minor that is known to be there), the hints of the generated games (every sequence must
    end in a win), isomorphism, parameters and descriptions typed in (also garbage), moves and whole games, minors with many
    automorphisms (`sym`: K6,6, K10, ...), big complete graphs (`bigk`), and the pieces of the generator
    as a guide for the search (`pieces`).  Build it three ways: as it is, with `-DMF_WORD=uint8_t` (and `uint16_t`),
    and with `ASAN=1` (ASAN + UBSAN + LSan).  `MF_VERBOSE=1` also re-solves the instances that the solver gave up on with
    300 million nodes.
  - `mfgen <seeds> [first seed]` - the generator against the original one, game by game and for every combination of
    parameters of the old range (the descriptions must be identical), and the check that every game it makes is valid
    and good.  Needs `orig_gen.c`: `sh tests/mkorig.sh <original minorfinder.c> > orig_gen.c`, then
    `XSRC=orig_gen.c sh nb.sh prog minorfinder tests/empty.c tests/mfgen.c mfgen -I<...>/extras-holderbach -DUI_UPDATE=MOVE_UI_UPDATE`.
    135000 games (`mfgen 1000 ...`, every mode and size) came out identical.
  - `mfdiff solver|game <n> <seed>` - the rewrite against the version before it (commit 1557052: sets of 32 bits, plan of
    at most 96 steps): both print one line for each instance (result, number of nodes, labels, steps of the plan) or each
    step of a game (descriptions, moves, hints, solutions), and the two outputs have to be identical.  Build the old one
    from the old file with `-DMF_OLD` and the new one with `-DMF_NO_PIECES` (the old one never tried the pieces of the
    generator first):
    `git show 1557052:app/src/main/jni/extras-holderbach/minorfinder.c > b/old/minorfinder.c`,
    `sh nb.sh prog minorfinder tests/empty.c tests/mfdiff.c mfdiff_old -Ib/old -DMF_OLD`,
    `sh nb.sh prog minorfinder tests/empty.c tests/mfdiff.c mfdiff_new -I<...>/extras-holderbach -DMF_NO_PIECES`,
    then `b/mfdiff_old solver 9000 7 > old.txt; b/mfdiff_new solver 9000 7 > new.txt; cmp old.txt new.txt`.
  - `mfperf <seeds> [node limit] [damage] [only n_base]` - how hard the first hint of a game is (nodes, work, time), also
    for positions after random damage; `mfdev <n> [steps]` - the solver on positions after moves that are not in keeping
    with the pieces of the generator; `mfgood` - how often the pieces of the generator are no solution and what the search
    says then; `mfstat [seeds]` - how many edges the minor and the big graph have, for minors of 3 to 40 points (the
    generator makes them dense: from 8 points up nearly every edge that could be there is); `mfext <n_base> <n_min> <seeds> [mode [first seed]]` - games of any size (to 2000 points):
    make, check, play to the end with hints, Solve (times, steps); `mfsymdbg` - the search for minors with many
    automorphisms.
  - `mfui [rounds]` - gestures in pixels through `interpret_move` (a drag, two taps, long press, release outside the
    window, ...): what comes out has to be what the player meant, and always a move that `execute_move` accepts (also
    on big games); `mfconn` - the minors of the generated games are connected; `mfspecial` - the K5 / K3,3 modes.
* `icons/mf_search.py`, `mf_icon.py`, `mf_staged.py` - pick a good game and make the ten icons of Minor Finder
  (`mf_staged.py make <res directory>`); they run `b/icontool_minorfinder` (or `$ICONTOOL`).
