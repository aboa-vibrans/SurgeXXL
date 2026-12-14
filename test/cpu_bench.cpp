// SPDX-License-Identifier: GPL-3.0-or-later
// CPU benchmark of the engine on one patch, as MPC drives it: 128-frame blocks, a fast run of notes.
//
//   cpu_bench <stage dir> <patch name> [category part] [--seconds S] [--rate notes/s] [--len note s] [--poly N] [--fx-off] [--wt-every N] [--osc-wt]
// Prints the time per block (mean, 99th percentile, worst) as a share of the block's real time (2.9 ms at 44.1 kHz),
// each second, and the voices playing. --wt-every N: the OSC page's TABLE one step on every N blocks (a Q-Link turn);
// --osc-wt: oscillator 1 of scene A a Wavetable one first.
// <stage dir> as for engine_test (tools/stage_data.sh).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>
extern "C" {
#include "engine.h"
}

static const mpc_engine_t *E;
static std::string get(void *s, const char *k) {
  static char buf[1 << 16];
  int n = E->get_param(s, k, buf, sizeof buf);
  return n > 0 ? std::string(buf) : std::string();
}
static void set(void *s, const char *k, const char *v) { E->set_param(s, k, v); }
static void seti(void *s, const char *k, int v) {
  char b[32];
  snprintf(b, sizeof b, "%d", v);
  set(s, k, b);
}
static double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec * 1e-9;
}
static void note(void *s, int key, int vel) {
  uint8_t m[3] = {(uint8_t)(vel ? 0x90 : 0x80), (uint8_t)key, (uint8_t)(vel ? vel : 64)};
  E->midi(s, m, 3);
}
static void block(void *s) {
  int16_t buf[256];
  E->render(s, buf, 128);
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: cpu_bench <stage dir> <patch name> [category part] [--seconds S] [--rate N] [--len S] [--poly N] [--fx-off] [--wt-every N] [--osc-wt]\n");
    return 2;
  }
  std::string stage = argv[1], name = argv[2], cat;
  double seconds = 20, rate = 8, len = 0.1;
  int poly = 0;
  bool fxOff = false;
  int wtEvery = 0;
  bool oscWt = false;
  for (int i = 3; i < argc; ++i) {
    if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
    else if (!strcmp(argv[i], "--rate") && i + 1 < argc) rate = atof(argv[++i]);
    else if (!strcmp(argv[i], "--len") && i + 1 < argc) len = atof(argv[++i]);
    else if (!strcmp(argv[i], "--poly") && i + 1 < argc) poly = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--fx-off")) fxOff = true;
    else if (!strcmp(argv[i], "--osc-wt")) oscWt = true;
    else if (!strcmp(argv[i], "--wt-every") && i + 1 < argc) wtEvery = atoi(argv[++i]);
    else cat = argv[i];
  }
  mkdir((stage + "/SurgeXXL").c_str(), 0755);
  E = mpc_engine();
  void *s = E->create((stage + "/Synths/plugin/data").c_str());
  if (!s) return 1;
  int total = atoi(get(s, "test_num_patches").c_str()), found = -1;
  for (int i = 0; i < total && found < 0; ++i) {
    seti(s, "patch", i);
    if (get(s, "patch_browse") == name && get(s, "patch_cat").find(cat) != std::string::npos) found = i;
  }
  if (found < 0) {
    fprintf(stderr, "no patch \"%s\" in a category with \"%s\"\n", name.c_str(), cat.c_str());
    return 1;
  }
  printf("patch %d: %s (%s)\n", found, name.c_str(), get(s, "patch_cat").c_str());
  set(s, "patch_load", "0"), set(s, "patch_load", "1"), block(s), set(s, "patch_load", "0");
  for (int i = 0; i < 5000 && get(s, "patch_name") == "Loading..."; ++i) block(s), usleep(1000);
  for (int i = 0; i < 200; ++i) block(s);
  if (poly > 0) seti(s, "poly_limit", poly);
  for (int f = 0; f < 16; ++f) {             // the patch's effects
    seti(s, "fx_sel", f);
    std::string ty = get(s, "fx_type_display");
    if (ty != "Off") printf("fx slot %s: %s\n", get(s, "fx_sel_display").c_str(), ty.c_str());
  }
  if (oscWt) set(s, "scene", "0"), set(s, "osc_sel", "0"), set(s, "osc_type", "2"), printf("osc 1: %s\n", get(s, "osc_type_display").c_str());
  if (fxOff) set(s, "fx_bypass", "3"), printf("FX chain: %s\n", get(s, "fx_bypass_display").c_str());
  printf("poly limit %s, %g notes/s of %g s\n", get(s, "poly_limit_display").c_str(), rate, len);

  const double sr = 44100, period = 128 / sr;
  const int blocks = (int)(seconds / period);
  std::vector<double> t, all;
  double setWorst = 0, byAge[64] = {0};
  double nextOn = 0, off = -1;
  int key = 0;
  for (int b = 0; b < blocks; ++b) {
    double tb = b * period;
    if (off >= 0 && tb >= off) note(s, 38 + key, 0), off = -1;
    if (tb >= nextOn) {
      if (off >= 0) note(s, 38 + key, 0);
      key = (key + 1) % 2;                       // alternate two keys, like a pad roll on two pads
      note(s, 38 + key, 100 + (b % 27));
      off = tb + len, nextOn += 1 / rate;
    }
    if (wtEvery > 0 && b % wtEvery == 0) {     // as MPC calls it: from the screen thread, between blocks; timed apart
      double ts = now();
      seti(s, "wt", 100 + b / wtEvery);
      setWorst = std::max(setWorst, now() - ts);
    }
    double t0 = now();
    block(s);
    double dt = now() - t0;
    t.push_back(dt), all.push_back(dt);
    if (wtEvery > 0) {                          // the worst block by its distance from the last table change
      int k = std::min(b % wtEvery, 63);
      byAge[k] = std::max(byAge[k], dt);
    }
    if ((int)t.size() * period >= 1.0 || b == blocks - 1) {
      std::sort(t.begin(), t.end());
      double mean = 0;
      for (double v : t) mean += v;
      mean /= t.size();
      printf("t=%5.1fs  mean %5.1f%%  p99 %5.1f%%  worst %6.1f%%  voices %s\n", tb, 100 * mean / period,
             100 * t[t.size() * 99 / 100] / period, 100 * t.back() / period, get(s, "test_voices").c_str());
      t.clear();
    }
  }
  std::sort(all.begin(), all.end());
  double mean = 0;
  for (double v : all) mean += v;
  printf("ALL  mean %.1f%%  p99 %.1f%%  worst %.1f%% of real time\n", 100 * mean / all.size() / period,
         100 * all[all.size() * 99 / 100] / period, 100 * all.back() / period);
  if (wtEvery > 0) {
    printf("TABLE set: worst %.1f%% of a block's time; worst block by blocks since the change:", 100 * setWorst / period);
    for (int k = 0; k < std::min(wtEvery, 64); ++k) printf(" %d:%.0f", k, 100 * byAge[k] / period);
    printf("\n");
  }
  E->destroy(s);
  return 0;
}
