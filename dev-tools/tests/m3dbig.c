/* Maze 3D as a game, for sizes without a limit: the game ID with big numbers, what validate_params says about
 * sizes that can't be made, the sizes typed into the dialog, a game made, saved and played at a big size.
 *   sh nb.sh prog maze3d <app>/.../maze3d.c tests/m3dbig.c m3dbig -I<app>/.../extras-stppc2x   (XSRC=...maze3dc.c)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <time.h>
#include "puzzles.h"

extern const game GAMESYM;

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static const char *validate_text(const char *text)
{
    game_params *p = GAMESYM.default_params();
    const char *err;
    GAMESYM.decode_params(p, text);
    err = GAMESYM.validate_params(p, true);
    GAMESYM.free_params(p);
    return err;
}

static void roundtrip(const char *in, const char *expect)
{
    game_params *p = GAMESYM.default_params();
    char *out;
    GAMESYM.decode_params(p, in);
    out = GAMESYM.encode_params(p, true);
    CHECK(!strcmp(out, expect), "%s came back as %s, wanted %s", in, out, expect);
    sfree(out);
    GAMESYM.free_params(p);
}

/* what the dialog does with a text typed into a size field */
static void typed(const char *w, const char *l, const char *h, int ew, int el, int eh)
{
    game_params *p = GAMESYM.default_params();
    config_item *cfg = GAMESYM.configure(p);
    game_params *q;
    char *s0 = cfg[0].u.string.sval, *s1 = cfg[1].u.string.sval, *s2 = cfg[2].u.string.sval;
    cfg[0].u.string.sval = dupstr(w); cfg[1].u.string.sval = dupstr(l); cfg[2].u.string.sval = dupstr(h);
    q = GAMESYM.custom_params(cfg);
    {
        char *e = GAMESYM.encode_params(q, false);
        char want[100];
        sprintf(want, "%dx%dx%d", ew, el, eh);
        CHECK(!strncmp(e, want, strlen(want)), "typed %s,%s,%s gave %s, wanted it to start with %s", w, l, h, e, want);
        sfree(e);
    }
    GAMESYM.free_params(q);
    sfree(cfg[0].u.string.sval); sfree(cfg[1].u.string.sval); sfree(cfg[2].u.string.sval);
    cfg[0].u.string.sval = s0; cfg[1].u.string.sval = s1; cfg[2].u.string.sval = s2;
    free_cfg(cfg);
    GAMESYM.free_params(p);
}

int main(void)
{
    const char *e;
    double t0;

    /* the numbers of the game ID go as far as the numbers go (the original wrote them modulo 100) */
    roundtrip("20x20x20cws12345", "20x20x20cws12345");
    roundtrip("100x200x300cws5", "100x200x300cws5");
    roundtrip("1000x1000x1cld7", "1000x1000x1cld7");
    roundtrip("2147483647x1x1", "2147483647x1x1cws0");
    roundtrip("99999999999999999999x2x2", "2147483647x2x2cws0");

    /* sizes that can't be made, and what is said; sizes that can are not stopped by a number */
    CHECK(validate_text("3x2x1") == NULL, "3x2x1 is the smallest maze");
    CHECK(validate_text("20x20x20") == NULL, "20x20x20 is allowed");
    CHECK(validate_text("21x20x20") == NULL, "21x20x20 is allowed");
    CHECK(validate_text("100x100x100") == NULL, "100x100x100 is allowed: %s", validate_text("100x100x100"));
    CHECK(validate_text("1000x1000x1") == NULL, "1000x1000x1 is allowed");
    CHECK(validate_text("2x3x100000") == NULL, "2x3x100000 is allowed");
    e = validate_text("1x1x1"); CHECK(e != NULL, "1x1x1 must be refused");
    e = validate_text("2x1x5"); CHECK(e != NULL, "2x1x5 must be refused (length at least 2)");
    e = validate_text("46341x46341x1");
    CHECK(e && strstr(e, "that many rooms"), "46341x46341x1 (more rooms than an int counts) said: %s", e ? e : "(nothing)");
    e = validate_text("2000x2000x2000");
    CHECK(e && strstr(e, "that many rooms"), "2000x2000x2000 said: %s", e ? e : "(nothing)");
    e = validate_text("99999999999999999999x99999999999999999999x99999999999999999999");
    CHECK(e && strstr(e, "that many rooms"), "huge numbers said: %s", e ? e : "(nothing)");
    e = validate_text("1290x1290x1290");
    CHECK(e != NULL, "1290x1290x1290 must be refused");
    printf("(1290x1290x1290 says: %s)\n", e ? e : "(nothing)");
    e = validate_text("1000x1000x1000");
    printf("(1000x1000x1000 says: %s)\n", e ? e : "(nothing: this machine has the memory)");

    /* what is typed into the dialog */
    typed("21", "34", "5", 21, 34, 5);
    typed("1000", "1000", "1", 1000, 1000, 1);
    typed("99999999999", "7", "7", INT_MAX, 7, 7);
    typed("12abc", " 8", "x", 12, 8, 0);
    typed("", "-5", "3", 0, 0, 3);

    /* a game at a big size: made through the functions of the game, saved as a description, played */
    {
        static const char *big[] = { "40x30x25cws", "100x100x1cdw", "200x2x2fsl", "300x300x1cws", "64x64x64cwd" };
        int b;
        for (b = 0; b < (int)lenof(big); b++) {
            game_params *p = GAMESYM.default_params();
            random_state *rs = random_new("abc", 3);
            char *desc, *aux = NULL;
            game_state *st, *st2;
            GAMESYM.decode_params(p, big[b]);
            t0 = now();
            desc = GAMESYM.new_desc(p, rs, &aux, false);
            CHECK(GAMESYM.validate_desc(p, desc) == NULL, "%s: validate_desc says %s", big[b], GAMESYM.validate_desc(p, desc));
            st = GAMESYM.new_game(NULL, p, desc);
            printf("%s: desc %s, made in %.3f s\n", big[b], desc, now() - t0);
            st2 = GAMESYM.dup_game(st);
            GAMESYM.free_game(st2);
            GAMESYM.free_game(st);
            sfree(desc);
            if (aux) sfree(aux);
            GAMESYM.free_params(p);
            random_free(rs);
        }
    }

    printf(fails ? "%d FAILURES\n" : "all fine\n", fails);
    return fails != 0;
}
