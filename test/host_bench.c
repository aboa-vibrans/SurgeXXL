/* The whole plugin's audio callback time (the generated wrapper + the engine), as MPC calls it: 128-frame
 * processReplacing blocks, with a parameter set from the "screen" every N blocks. Measures what a change costs the
 * audio thread on top of the engine: the wrapper's housekeeping (a changed display_rev makes it read every parameter).
 *
 *   host_bench <param key> [every N blocks] [seconds]      (run from the staged plugin folder, like host_test)
 * Prints the worst processReplacing time by blocks since the set, as a share of the block's real time (2.9 ms). */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "params.h"
typedef struct AEffect AEffect;
typedef intptr_t (*cb)(AEffect*,int32_t,int32_t,intptr_t,void*,float);
struct AEffect { int32_t magic; intptr_t (*d)(AEffect*,int32_t,int32_t,intptr_t,void*,float);
 void*p; void (*setP)(AEffect*,int32_t,float); float (*getP)(AEffect*,int32_t);
 int32_t np,npar,ni,no,flags; intptr_t r1,r2; int32_t a,b,c; float io; void*obj,*user; int32_t uid,ver;
 void (*pr)(AEffect*,float**,float**,int32_t); void*pdr; char f[56]; };
extern AEffect* VSTPluginMain(cb);

static intptr_t host(AEffect*e,int32_t op,int32_t i,intptr_t v,void*p,float o) {
    static double ti[16];
    if (op == 7) { ti[4] = 120.0; ((int32_t*)&ti[8])[5] = 1 << 10; return (intptr_t)ti; }
    return 0;
}
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: host_bench <param key> [every N blocks] [seconds]\n"); return 2; }
    int every = argc > 2 ? atoi(argv[2]) : 40;
    double seconds = argc > 3 ? atof(argv[3]) : 6;
    int pi = -1;
    for (int i = 0; i < NPARAMS; i++) if (!strcmp(PARAMS[i].key, argv[1])) pi = i;
    if (pi < 0 || every <= 0) { fprintf(stderr, "no param %s\n", argv[1]); return 1; }
    AEffect *a = VSTPluginMain(host);
    if (!a) return 1;
    float L[128], R[128], *o[2] = {L, R};
    for (int b = 0; b < 400; b++) a->pr(a, NULL, o, 128);   /* settle: the first polls, a load */
    const double period = 128 / 44100.0;
    int blocks = (int)(seconds / period), steps = 0;
    double byAge[64] = {0}, sum = 0, worst = 0;
    float span = PARAMS[pi].nopts > 1 ? PARAMS[pi].nopts - 1 : (PARAMS[pi].max > PARAMS[pi].min ? PARAMS[pi].max - PARAMS[pi].min : 100);
    for (int b = 0; b < blocks; b++) {
        if (b % every == 0) a->setP(a, pi, (float)((100 + steps++) % (int)span) / span);
        double t0 = now();
        a->pr(a, NULL, o, 128);
        double dt = now() - t0;
        sum += dt;
        if (dt > worst) worst = dt;
        int k = b % every < 63 ? b % every : 63;
        if (dt > byAge[k]) byAge[k] = dt;
    }
    printf("%s every %d blocks: mean %.1f%%  worst %.1f%%; worst by blocks since the set:", argv[1], every,
           100 * sum / blocks / period, 100 * worst / period);
    for (int k = 0; k < (every < 64 ? every : 64); k++) printf(" %d:%.0f", k, 100 * byAge[k] / period);
    printf("\n");
    a->d(a, 1, 0, 0, 0, 0);
    return 0;
}
