#!/bin/sh
# Runs the unit test of the "next step" engine (tests/permhint.c) over a matrix of boards of Sixteen (sx),
# Netslide (ns) and Twiddle (tw): prints the summary line of every configuration and everything that failed.
#   sh tests/permhint_all.sh            (BIN=./b/permhint_asan for the sanitizer build)
# Each line of the matrix is the argument list of permhint: <kind> <w> <h> <n> <seeds> [scramble] [first seed] [deviation %] [dups] [cross]
cd "$(dirname "$0")/.." || exit 1
BIN=${BIN:-./b/permhint}
for a in \
 "sx 2 2 2 20" "sx 2 3 2 20" "sx 3 2 2 20" "sx 2 4 2 20" "sx 2 5 2 20" "sx 3 3 2 20" "sx 3 4 2 20" "sx 4 3 2 20" "sx 4 4 2 20" \
 "sx 5 4 2 10" "sx 5 5 2 10" "sx 6 6 2 5" "sx 7 7 2 3" "sx 8 8 2 2" "sx 10 10 2 2" "sx 12 12 2 1" \
 "sx 4 4 2 10 -1 1 3" "sx 5 5 2 10 -1 1 3" "sx 4 4 2 10 -1 1 0 0 1" "sx 5 5 2 6 -1 1 0 0 1" \
 "ns 2 2 2 10" "ns 2 3 2 10" "ns 3 2 2 10" "ns 3 3 2 20" "ns 4 4 2 20" "ns 5 4 2 10" "ns 5 5 2 10" "ns 7 7 2 3" \
 "ns 3 3 2 20 -1 1 0 16" "ns 4 4 2 20 -1 1 0 16" "ns 5 5 2 10 -1 1 0 16" "ns 6 6 2 5 -1 1 0 16" "ns 9 9 2 2 -1 1 0 16" "ns 5 5 2 10 -1 1 3 16" "ns 5 5 2 6 -1 1 0 16 1" \
 "tw 2 2 2 10" "tw 3 2 2 10" "tw 2 3 2 10" "tw 2 5 2 10" "tw 3 3 2 20" "tw 3 3 2 20 -1 1 0 1" "tw 4 4 2 10" "tw 4 4 2 10 -1 1 3" "tw 4 3 2 10" "tw 5 4 2 10" "tw 5 5 2 6" "tw 6 6 2 4" "tw 8 8 2 2" \
 "tw 3 3 3 5" "tw 4 4 3 20" "tw 5 4 3 10" "tw 5 5 3 5" "tw 5 5 3 5 -1 1 3" "tw 6 6 3 4" "tw 7 7 3 2" "tw 4 4 4 5" "tw 5 5 4 5" "tw 6 5 4 5" "tw 6 6 4 3" "tw 7 7 4 2" "tw 7 7 5 2" "tw 6 6 4 2 -1 1 0 1" "tw 4 4 2 10 -1 1 0 0 1" "tw 5 5 3 4 -1 1 0 0 1" \
 ; do
  out=$(timeout 600 $BIN $a 2>&1 | grep -v "^ps_construct")
  echo "$out" | tail -2 | cut -c1-200
  echo "$out" | grep -i "NOT solved\|gave up\|unknown\|ERROR\|runtime error\|cross:" | head -3
done
