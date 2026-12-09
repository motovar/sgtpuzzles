#!/usr/bin/env python3
"""Maze 3D: what the picture draws now against what it drew before a change of the renderer.

    cmp3d.py OLD_ICONTOOL NEW_ICONTOOL [--sizes 600] [--cases N] [--unit 1] [--exact]

Both binaries are icontool (icons/icontool.c) built from the game as it was and as it is.  The same events are played
into both (random walks, marks, Solve, both views, the information beside and below the picture) and the recorded drawings are compared:

  * Classic (pref view:0) must be the same drawing, call by call (only the PALETTE line, which has more colours, may differ).
  * Real 3D (pref view:1) may differ in colours and in lines only: every polygon and every other call must be there in
    the same order with the same numbers, a polygon of the picture may have another shade of the same colour (and the
    shade may only be darker), and the lines of the old drawing must be in the new one in the same order; the lines
    that are new (the light edges of the openings and the dark ones under them) are counted.

--exact asks for more: both views must be the very same drawing, call by call and number by number (the palette may
have more colours at its end, the ones it had must be the same; for a change of the program that must not change a
picture: a camera that is not used, say).

--unit is how many pixels a unit of the 450 x 450 picture is in the recordings (1 for icontool with the size 600: the line
of a wall is 1 wide, the dark line under an edge of an opening is 2.5 or more).

Prints a summary and exits with 1 if anything is wrong.
"""
import os
import random
import subprocess
import sys
import tempfile

GAMES = [
    '4x4x4fws:4x4x4fws2286',
    '10x10x10#3',
    '6x6x3cwd#5',
    '12x12x12fws#21',
    '20x20x20#8',
    '3x3x3#1',
    '5x4x3fwd#7',
]
KEYS = [52, 54, 56, 50, 53, 53, 53, 53, 98, 32]
COL_3D = 11            # the first colour of the picture (the game has 11 colours of the classic drawing)
LEVELS = 12


def run(binary, out, size, game, events):
    subprocess.run([binary, out, str(size), game] + events, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    with open(out) as f:
        return [l.rstrip('\n') for l in f]


def split(lines):
    """-> (palette, calls); the calls are tuples of the words"""
    pal = [l for l in lines if l.startswith('PALETTE')]
    calls = [l.split(' ') for l in lines if not l.startswith('PALETTE')]
    return pal, calls


def same_hue(a, b, strict_level=False):
    """two colours of the picture: the same hue and role, and b may be a darker shade (a higher level) than a"""
    if a == b:
        return True
    if a < COL_3D or b < COL_3D:
        return False
    a -= COL_3D
    b -= COL_3D
    edges = LEVELS * 12
    if a < edges and b < edges:
        return a % 12 == b % 12 and b // 12 >= a // 12 and b // 12 - a // 12 <= 4
    if edges <= a < edges + LEVELS and edges <= b < edges + LEVELS:      # the lines
        return b >= a and b - a <= 4
    return False


def compare_classic(old, new):
    po, co = split(old)
    pn, cn = split(new)
    if co != cn:
        for i, (x, y) in enumerate(zip(co, cn)):
            if x != y:
                return 'call %d differs: %s | %s' % (i, ' '.join(x)[:100], ' '.join(y)[:100])
        return 'the number of calls differs: %d / %d' % (len(co), len(cn))
    return None


def is_new_line(c, sz):
    """a call that the new picture has and the old one had not: a line of an edge of an opening"""
    if c[0] != 'TL':
        return False
    col = int(c[6])
    if col < COL_3D:
        return False
    k = col - COL_3D
    edges = LEVELS * 12
    rim = edges + LEVELS + 8
    if rim <= k < rim + LEVELS:
        return True
    if edges <= k < edges + LEVELS and float(c[1]) > 1.5 * sz:
        return True
    return False


def compare_real(old, new, sz):
    po, co = split(old)
    pn, cn = split(new)
    # the calls that are new
    added = 0
    cn2 = []
    for c in cn:
        if is_new_line(c, sz):
            added += 1
        else:
            cn2.append(c)
    if len(co) != len(cn2):
        # find the first place that differs
        for i, (x, y) in enumerate(zip(co, cn2)):
            if x[0] != y[0]:
                return 'call %d: %s | %s (%d old, %d new without the added lines)' % (i, ' '.join(x)[:80], ' '.join(y)[:80], len(co), len(cn2)), 0
        return 'the number of calls differs: %d old, %d new without the added lines' % (len(co), len(cn2)), 0
    for i, (x, y) in enumerate(zip(co, cn2)):
        if x == y:
            continue
        if x[0] != y[0]:
            return 'call %d: %s | %s' % (i, ' '.join(x)[:80], ' '.join(y)[:80]), 0
        if x[0] in ('P', 'PL'):            # polygon: tag th fill outline n coordinates
            if x[1] != y[1] or x[4:] != y[4:]:
                return 'polygon %d: another shape' % i, 0
            if not (same_hue(int(x[2]), int(y[2])) and same_hue(int(x[3]), int(y[3]))):
                return 'polygon %d: colours %s %s -> %s %s' % (i, x[2], x[3], y[2], y[3]), 0
        elif x[0] == 'TL':                 # th x1 y1 x2 y2 colour
            if x[1:6] != y[1:6] or not same_hue(int(x[6]), int(y[6])):
                return 'line %d: %s -> %s' % (i, ' '.join(x), ' '.join(y)), 0
        else:
            return 'call %d differs: %s | %s' % (i, ' '.join(x)[:100], ' '.join(y)[:100]), 0
    return None, added


def palette_extends(x, y):
    """is the PALETTE line y the palette x with more colours at its end?"""
    a = x.split(' ')
    b = y.split(' ')
    if len(a) < 2 or len(b) < 2 or a[0] != 'PALETTE' or b[0] != 'PALETTE':
        return False
    return b[2:2 + len(a) - 2] == a[2:] and int(b[1]) >= int(a[1])


def compare_exact(old, new):
    if old == new:
        return None
    for i, (x, y) in enumerate(zip(old, new)):
        if x != y:
            if x.startswith('PALETTE') and palette_extends(x, y):
                continue
            return 'line %d differs: %s | %s' % (i, x[:100], y[:100])
    if len(old) != len(new):
        return 'the number of lines differs: %d / %d' % (len(old), len(new))
    return None


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 2
    old_bin, new_bin = args[0], args[1]
    size = 600
    ncases = 4
    unit = 1.0
    exact = '--exact' in args
    i = 2
    while i < len(args):
        if args[i] == '--sizes':
            size = int(args[i + 1]); i += 2
        elif args[i] == '--cases':
            ncases = int(args[i + 1]); i += 2
        elif args[i] == '--unit':
            unit = float(args[i + 1]); i += 2
        else:
            i += 1
    tmp = tempfile.mkdtemp()
    rnd = random.Random(20261206)
    bad = 0
    ncl = nre = 0
    total_added = 0
    for game in GAMES:
        for case in range(ncases):
            n = 10 + 20 * case
            keys = ['key:%d' % rnd.choice(KEYS) for _ in range(n)]
            for panel in (1, 2):
                for solve in (0, 1):
                    for view in (0, 1):
                        ev = ['pref:view:%d' % view, 'pref:panel:%d' % panel] + keys
                        if solve:
                            ev += ['solve']
                        o = run(old_bin, os.path.join(tmp, 'o.txt'), size, game, ev)
                        nw = run(new_bin, os.path.join(tmp, 'n.txt'), size, game, ev)
                        if exact:
                            r = compare_exact(o, nw)
                            added = 0
                            if view == 0:
                                ncl += 1
                            else:
                                nre += 1
                        elif view == 0:
                            r = compare_classic(o, nw)
                            ncl += 1
                            added = 0
                        else:
                            r, added = compare_real(o, nw, unit)
                            nre += 1
                        total_added += added
                        if r:
                            bad += 1
                            print('DIFFERENT  %s  view %d panel %d solve %d keys %d: %s' % (game, view, panel, solve, n, r))
    print('Classic: %d cases, Real 3D: %d cases; lines added in all: %d; %s' % (ncl, nre, total_added, 'ALL FINE' if not bad else '%d WRONG' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
