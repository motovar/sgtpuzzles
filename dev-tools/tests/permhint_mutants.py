#!/usr/bin/env python3
"""Mutation test of the "next step" engine: puts one deliberate defect at a time into a copy of shiftsearch.h,
builds tests/permhint.c against it and runs a small matrix; a defect that the tests do not notice is reported.

    python3 tests/permhint_mutants.py <shiftsearch.h> [workdir]

The test is a good one when every mutant but the two that only make plans longer or slower ("rotation",
"orbit") is caught (a failed board, a hang or an assertion).  Needs a built core (sh nb.sh core).
"""
import os, shutil, subprocess, sys

MUTANTS = {
 # the word that fixes the parity of an orbit is not applied to the plan
 "noparity": ("            for (i = 0; i < wlen; i++) ps_work_move(&W, word[i]);\n            v = ps_parity_vector(M, W.want);",
              "            v = ps_parity_vector(M, W.want);"),
 # words of plain moves that change the parity of the permutation that is left are allowed
 "cheapparity": ("        if (parity != 0) return 0;\n        if (w[T] != T) return 0;", "        if (w[T] != T) return 0;"),
 # loops of a plan are not cut out
 "noloops": ("        if (found >= 0) {\n            outlen = found;                        /* back to the earlier visit */",
             "        if (0) {\n            outlen = found;                        /* back to the earlier visit */"),
 # the setup moves of a macro are not undone
 "setupundo": ("        for (k = len - 1; k >= 0; k--) word[pos++] = M->inv[setup[k]];",
               "        for (k = len - 1; k >= 0; k--) word[pos++] = setup[k];"),
 # a third cell of a three-cycle may be in another orbit (only slower)
 "orbit": ("        if (i != T && i != P && !W->placed[i] && W->M->orbit[i] == W->M->orbit[T])",
           "        if (i != T && i != P && !W->placed[i])"),
 # words of plain moves may disturb the tiles that are placed
 "placed": ("            if (W->placed[i] && w[i] != i) return 0;", "            if (0) return 0;"),
 # the table of three-cycles keeps one rotation of the three cells less (only longer plans)
 "rotation": ("    ps_lib_put(L, b, c, a, e);\n    ps_lib_put(L, c, a, b, e);\n", "    ps_lib_put(L, b, c, a, e);\n"),
 # the plan that was made is never found again
 "cache": ("    for (k = 0; k < C->len; k++) if (C->h[k] == h) return k;",
           "    for (k = 0; k < C->len; k++) if (C->h[k] == h && k < 0) return k;"),
 # the plan of another target is used
 "keyplan": ("    if (C->key != ps_model_key(M, target)) return -1;", ""),
}
# the arguments of permhint (see its header)
MATRIX = ["sx 4 4 2 10", "sx 5 4 2 10", "sx 5 5 2 6", "ns 5 5 2 6 -1 1 0 16", "tw 4 4 2 10", "tw 4 4 3 6", "tw 5 5 3 4",
          "sx 4 4 2 10 -1 1 0 0 1", "ns 5 5 2 6 -1 1 0 16 1", "tw 4 4 2 10 -1 1 0 0 1"]

def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = os.path.abspath(sys.argv[1])
    work = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "mutants")
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    jni = os.path.dirname(src)
    base = open(src).read()
    survivors = []
    for name, (old, new) in MUTANTS.items():
        if base.count(old) != 1:
            sys.exit("pattern of mutant %s not found exactly once: the engine changed, update this list" % name)
        d = os.path.join(work, name)
        os.makedirs(d, exist_ok=True)
        open(os.path.join(d, "shiftsearch.h"), "w").write(base.replace(old, new, 1))
        shutil.copy(os.path.join(here, "permhint.c"), d)
        env = dict(os.environ, JNI=jni)
        env.pop("XSRC", None)
        r = subprocess.run(["sh", "nb.sh", "prog", "sixteen", "tests/empty.c", os.path.join(d, "permhint.c"),
                            "permhint_" + name, "-I" + d, "-I" + jni], cwd=root, env=env, capture_output=True, text=True)
        if r.returncode:
            sys.exit("build of %s failed:\n%s" % (name, r.stderr[-2000:]))
        caught = False
        for args in MATRIX:
            try:
                p = subprocess.run(["./b/permhint_" + name] + args.split(), cwd=root, capture_output=True, text=True, timeout=40)
            except subprocess.TimeoutExpired:
                caught = True; print("%-12s caught (hang): %s" % (name, args)); break
            if p.returncode:
                caught = True; print("%-12s caught (exit %d): %s" % (name, p.returncode, args)); break
        if not caught:
            survivors.append(name); print("%-12s NOT caught" % name)
        os.remove(os.path.join(root, "b", "permhint_" + name))
    print("not caught: %s" % (", ".join(survivors) or "none"))

main()
