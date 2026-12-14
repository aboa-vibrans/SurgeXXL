/* Q-Link turns on option lists (tools/wrap_chunk.py, 4), on the whole plugin: the generated wrapper + the engine.
 * MPC sends a Q-Link event as a whole number of 1/128 of the range from the value it read back (in a spin, from the
 * value it sent last) and a data wheel click as the read-back value on a 0.01 grid, moved 0.01 (mpc-vst-plugins docs/NOTES.md "Input probe";
 * tools/wrap_chunk.py, 4).
 * Run from the staged plugin folder, like host_test (test/run_tests.sh). Exit 1 on failure. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "params.h"
typedef struct AEffect AEffect;
typedef intptr_t (*cb)(AEffect*,int32_t,int32_t,intptr_t,void*,float);
struct AEffect { int32_t magic; intptr_t (*d)(AEffect*,int32_t,int32_t,intptr_t,void*,float);
 void*p; void (*setP)(AEffect*,int32_t,float); float (*getP)(AEffect*,int32_t);
 int32_t np,npar,ni,no,flags; intptr_t r1,r2; int32_t a,b,c; float io; void*obj,*user; int32_t uid,ver;
 void (*pr)(AEffect*,float**,float**,int32_t); void*pdr; char f[56]; };
extern AEffect* VSTPluginMain(cb);
#define SXXL_QL_TICKS 3        /* as tools/wrap_chunk.py builds the wrapper */
#define SXXL_QL_TICKS_LONG 2

static int fails;
static intptr_t host(AEffect*e,int32_t op,int32_t i,intptr_t v,void*p,float o) {
    static double ti[16];
    if (op == 7) { ti[4] = 120.0; ((int32_t*)&ti[8])[5] = 1 << 10; return (intptr_t)ti; }
    return 0;
}
#define CHECK(c, ...) do { printf("%s ", (c) ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)

static AEffect *a;
static int find(const char *key) {
    for (int i = 0; i < NPARAMS; i++) if (!strcmp(PARAMS[i].key, key)) return i;
    printf("FAIL no param %s\n", key); fails++;
    return -1;
}
static int opt(int i) { return (int)lroundf(a->getP(a, i) * (PARAMS[i].nopts - 1)); }
static void pick(int i, int o) { a->setP(a, i, (float)o / (PARAMS[i].nopts - 1)); }
static void qlink(int i, int units) { a->setP(a, i, a->getP(a, i) + units / 128.0f); }   /* from the read-back */
/* a data wheel click: MPC puts the read-back value on a 0.01 grid and moves it 0.01 (a Live III: 0.0909 -> 0.08) */
static void wheel(int i, int dir) { a->setP(a, i, roundf(a->getP(a, i) * 100) / 100 + 0.01f * dir); }

/* SXXL_QL_TICKS events (one way) per option; a turn back starts over; the wheel steps one option per click */
static void list_checks(const char *key, int ticks) {
    int i = find(key);
    if (i < 0) return;
    int n = PARAMS[i].nopts;
    pick(i, 0);
    for (int k = 0; k < ticks - 1; k++) qlink(i, 1);
    CHECK(opt(i) == 0, "%s: %d Q-Link events stay on option 0 (%d)", key, ticks - 1, opt(i));
    qlink(i, 1);
    CHECK(opt(i) == 1, "%s: event %d steps to option 1 (%d)", key, ticks, opt(i));
    int ok = 1;
    for (int k = 2; k <= 4; k++) {   /* a turn with MPC's acceleration: 1, 2, 3 units per event, still one option per ticks */
        for (int e = 0; e < ticks; e++) qlink(i, 1 + (e + k) % 3);
        if (opt(i) != k) ok = 0;
    }
    CHECK(ok, "%s: %d events per option whatever their size (at %d, want 4)", key, ticks, opt(i));
    if (ticks > 1) {
        qlink(i, 1);
        for (int k = 0; k < ticks - 1; k++) qlink(i, -1);
        CHECK(opt(i) == 4, "%s: a turn back starts the count over (%d)", key, opt(i));
        qlink(i, -1);
        CHECK(opt(i) == 3, "%s: and steps down after %d (%d)", key, ticks, opt(i));
    }
    pick(i, 3);
    wheel(i, 1);
    CHECK(opt(i) == 4, "%s: a data wheel click steps one up (%d)", key, opt(i));
    wheel(i, 1); wheel(i, 1);
    CHECK(opt(i) == 6, "%s: two more, two more (%d)", key, opt(i));
    wheel(i, -1);
    CHECK(opt(i) == 5, "%s: and one back (%d)", key, opt(i));
    qlink(i, 1); wheel(i, 1);
    CHECK(opt(i) == 6, "%s: a wheel click after a Q-Link event still steps one (%d)", key, opt(i));
    pick(i, 2);
    CHECK(opt(i) == 2, "%s: a tap picks option 2 (%d)", key, opt(i));
    pick(i, n - 1);
    for (int k = 0; k < 3 * ticks; k++) qlink(i, 2);   /* MPC clamps at the top */
    CHECK(opt(i) == n - 1, "%s: turning on past the last option stays there (%d)", key, opt(i));
    pick(i, 0);
    for (int k = 0; k < 3 * ticks; k++) qlink(i, -2);
    CHECK(opt(i) == 0, "%s: turning down past the first stays there (%d)", key, opt(i));
    /* a spin: MPC sends from its own running value, not reading back; the list must only go up, one option at a time */
    pick(i, 0);
    float s = a->getP(a, i);
    int prev = 0, steady = 1, events = 0;
    for (int k = 0; k < 40 && s < 1; k++, events++) {
        s = fminf(1.0f, s + (1 + k % 3) / 128.0f);
        a->setP(a, i, s);
        int o = opt(i);
        if (o < prev || o > prev + 1) steady = 0;
        prev = o;
    }
    CHECK(steady && prev > 0, "%s: a spin of %d events from MPC's running value goes up one at a time (to %d)", key, events, prev);
    /* a drag: positions from where it started, 0.3 of an option per event, up and back (settle()) */
    pick(i, 0);
    steady = 1; prev = 0;
    for (int k = 1; k <= 10; k++) {
        a->setP(a, i, 0.3f * k / (n - 1));
        if (opt(i) < prev) steady = 0;
        prev = opt(i);
    }
    CHECK(steady && prev == 3, "%s: a drag up goes steadily to option 3 (%d)", key, prev);
    pick(i, 0);
}

int main(void) {
    a = VSTPluginMain(host);
    if (!a) { printf("FAIL no instance\n"); return 1; }
    list_checks("lfo_sel", SXXL_QL_TICKS);     /* the LFO buttons: 12 options */
    list_checks("osc_type", SXXL_QL_TICKS);
    list_checks("ws_type", SXXL_QL_TICKS_LONG); /* 43 options (the FX type takes effect on the audio thread) */
    list_checks("f1_type", SXXL_QL_TICKS_LONG); /* 34 options: a step is 3.88/128, no whole number */
    int t = find("lfo_uni");                   /* a switch: a wobble no longer flips it */
    if (t >= 0) {
        pick(t, 0);
        for (int k = 0; k < SXXL_QL_TICKS - 1; k++) qlink(t, 1);
        CHECK(opt(t) == 0, "lfo_uni: %d Q-Link events leave it off", SXXL_QL_TICKS - 1);
        qlink(t, 1);
        CHECK(opt(t) == 1, "lfo_uni: event %d turns it on", SXXL_QL_TICKS);
        wheel(t, -1);
        CHECK(opt(t) == 0, "lfo_uni: one wheel click turns it off");
        pick(t, 1);
        CHECK(opt(t) == 1, "lfo_uni: a tap turns it on");
        pick(t, 0);
    }
    a->d(a, 1, 0, 0, 0, 0);   /* effClose */
    printf("%s (%d failed)\n", fails ? "QLINK TEST FAILED" : "QLINK TEST PASSED", fails);
    return fails ? 1 : 0;
}
