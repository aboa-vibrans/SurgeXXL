// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL's offline engine test: the engine (src/engine.cpp, with Surge) driven through the mpc-vst-plugins engine
// interface, as the wrapper drives it. Built for x86 (ASan/UBSan) and for the Force (run under qemu-arm), by
// test/run_tests.sh. Exit status 1 on any failure.
//
//   engine_test <stage dir> [--patches all|N] [--fx] [--quick]
// <stage dir> holds Synths/<plugin>/data (tools/stage_data.sh), like a Force's card; the user folder is made beside
// it (<stage>/SurgeXXL), so the test starts from an empty one.
//
// Checks: every parameter answers (value and value text); continuous and option round trips; every patch (or every
// Nth) loads and plays notes with finite, bounded output (and how many patches had a removed FX turned off); every FX
// type plays; wavetables (factory picture numbers, a user wavetable added and rescanned); SAVE writes a patch the
// browser then lists; the state chunk restores a second instance exactly; LEARN routes a modulation; the OSC page's
// waveform follows every oscillator type and its parameters, swept a few columns a block, quiet at rest.
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "audio_link.h"
#include "param_ids.h"
#include "filmstrip_purge.h"
extern "C" {
#include "engine.h"
}

namespace {
enum Bind { B_CONT, B_INT, B_BOOL, B_INTR, B_ENGINE };
struct KeyDef {
  const char *key;
  Bind bind;
  const char *pat;
  int nvals;
  int vals[64];
  float lo, hi;
};
const KeyDef kKeys[] = {
#include "param_table.inc"
};

const mpc_engine_t *E;
int fails = 0;

#define CHECK(c, ...)                         \
  do {                                        \
    if (!(c)) {                               \
      printf("FAIL ");                        \
      printf(__VA_ARGS__);                    \
      printf("\n");                           \
      ++fails;                                \
    }                                         \
  } while (0)

std::string get(void *s, const char *k) {
  static char buf[1 << 22];
  int n = E->get_param(s, k, buf, sizeof buf);
  return n > 0 ? std::string(buf) : std::string();
}
void set(void *s, const char *k, const char *v) { E->set_param(s, k, v); }
void setf(void *s, const char *k, double v) {
  char b[32];
  snprintf(b, sizeof b, "%.6f", v);
  set(s, k, b);
}
void seti(void *s, const char *k, int v) {
  char b[32];
  snprintf(b, sizeof b, "%d", v);
  set(s, k, b);
}

struct Audio {
  double peak = 0, sumsq = 0;
  long n = 0;
  bool finite = true;
};
void render(void *s, int frames, Audio *a = nullptr) {
  int16_t buf[256];
  while (frames > 0) {
    int n = frames > 128 ? 128 : frames;
    E->render(s, buf, n);
    if (a)
      for (int i = 0; i < 2 * n; ++i) {
        double v = buf[i] / 32768.0;
        if (fabs(v) > a->peak) a->peak = fabs(v);
        a->sumsq += v * v;
        ++a->n;
      }
    frames -= n;
  }
}
// sound check on the float side is the engine's job (it zeroes NaN/inf before int16); here: did anything play, and
// did the engine keep producing blocks (no hang)
void note(void *s, int key, int vel) {
  uint8_t m[3] = {(uint8_t)(vel ? 0x90 : 0x80), (uint8_t)key, (uint8_t)(vel ? vel : 64)};
  E->midi(s, m, 3);
}
void tap(void *s, const char *k) {
  set(s, k, "0");
  set(s, k, "1");
  render(s, 128);
  set(s, k, "0");
}
bool waitLoaded(void *s) {
  // Surge loads on its own thread while process() returns silence: pace the blocks (on the device they come in real time)
  for (int i = 0; i < 5000; ++i) {
    render(s, 128);
    if (i > 2) usleep(1000);
    if (get(s, "patch_name") != "Loading...") return true;
  }
  return false;
}
double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec * 1e-9;
}
bool exists(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0;
}

void testParams(void *s) {
  int n = 0;
  for (const KeyDef &k : kKeys) {
    if (!strcmp(k.key, "state")) continue;
    std::string v = get(s, k.key);
    CHECK(!v.empty() || k.bind == B_ENGINE, "param %s: no value", k.key);
    if (k.bind == B_CONT) {
      std::string d = get(s, (std::string(k.key) + "_display").c_str());
      CHECK(!d.empty(), "param %s: no value text", k.key);
    }
    ++n;
  }
  printf("ok   %d parameters answer\n", n);
}

// "<key>_default" (a double tap: vst.json "double_tap": "reset"): Surge's own default, in the units the control reads in;
// none for the plugin's own controls (the wrapper takes params.json's)
void testDefaults(void *s) {
  int n = 0;
  for (const KeyDef &k : kKeys) {
    std::string def = get(s, (std::string(k.key) + "_default").c_str());
    if (k.bind == B_ENGINE) {
      CHECK(def.empty(), "param %s: a default from the engine (%s)", k.key, def.c_str());
      continue;
    }
    if (get(s, (std::string(k.key) + "_display").c_str()) == " ") continue;   // unused by the current type
    if (!strcmp(k.key, "scene")) continue;
    CHECK(!def.empty(), "param %s: no default", k.key);
    std::string keep = get(s, k.key);
    if (k.bind == B_CONT) setf(s, k.key, atof(def.c_str()) < 0.5 ? 0.9 : 0.1);
    set(s, k.key, def.c_str());
    render(s, 64);
    std::string now = get(s, k.key);
    CHECK(k.bind == B_CONT ? fabs(atof(now.c_str()) - atof(def.c_str())) < 1e-3 : now == def,
          "param %s: reset to %s, reads %s", k.key, def.c_str(), now.c_str());
    set(s, k.key, keep.c_str());
    render(s, 64);
    ++n;
  }
  // one of Surge's own defaults: the amp envelope's sustain at the top
  CHECK(fabs(atof(get(s, "aeg_s_default").c_str()) - 1.0) < 1e-3, "amp EG sustain default %s", get(s, "aeg_s_default").c_str());
  printf("ok   %d controls reset to Surge's defaults\n", n);
}

void testRoundTrips(void *s) {
  int nc = 0, no = 0;
  for (const KeyDef &k : kKeys) {
    if (k.bind == B_CONT) {
      std::string d = get(s, (std::string(k.key) + "_display").c_str());
      if (d == " ") continue;     // a parameter the current type doesn't use
      std::string keep = get(s, k.key);
      setf(s, k.key, 0.3);
      double v = atof(get(s, k.key).c_str());
      CHECK(fabs(v - 0.3) < 0.04,   // whole-number Surge parameters land on their nearest step
             "round trip %s: set 0.3, read %f", k.key, v);
      set(s, k.key, keep.c_str());
      ++nc;
    } else if (k.bind == B_INT || k.bind == B_BOOL) {
      if (!strcmp(k.key, "scene")) continue;
      std::string keep = get(s, k.key);
      int opts = k.bind == B_BOOL ? 2 : k.nvals;
      for (int o = 0; o < opts; ++o) {
        seti(s, k.key, o);
        render(s, 64);
        int r = atoi(get(s, k.key).c_str());
        CHECK(r == o, "option %s: set %d, read %d", k.key, o, r);
      }
      set(s, k.key, keep.c_str());
      render(s, 64);
      ++no;
    }
  }
  printf("ok   round trips: %d continuous, %d option parameters\n", nc, no);
}

// What MPC does around a LOAD: the press bumps display_rev, so the host reads every value and value text again on the
// next poll while the patch is still loading, keeps sending blocks, and the player keeps playing notes (and Q-Links
// keep moving). A load must survive all of that (2026-10-13: a Force crashed on LOAD; the host's reads raced Surge's
// own patch-load thread).
void readAll(void *s) {
  for (const KeyDef &k : kKeys) {
    get(s, k.key);
    std::string d = std::string(k.key) + "_display";
    get(s, d.c_str());
  }
}
void testLoadWhileHostReads(void *s, int stride) {
  int total = atoi(get(s, "test_num_patches").c_str()), loads = 0, hung = 0;
  if (stride <= 0) stride = 97;
  for (int i = 0; i < total; i += stride) {
    seti(s, "patch", i);
    note(s, 60, 100);
    render(s, 256);
    set(s, "patch_load", "0");
    set(s, "patch_load", "1");
    bool done = false;
    for (int b = 0; b < 3000 && !done; ++b) {
      readAll(s);                                  // the host re-reads every page
      note(s, 62 + (b & 7), b & 1 ? 0 : 90);       // and the pads keep playing
      setf(s, "macro_1", (b % 10) / 10.0);         // and a Q-Link moves
      seti(s, "osc_sel", b % 3);
      render(s, 128);
      if (b > 2) usleep(500);
      done = get(s, "patch_name") != "Loading...";
    }
    set(s, "patch_load", "0");
    if (!done) ++hung;
    ++loads;
    readAll(s);
  }
  note(s, 60, 0);
  printf("ok   %d loads with the host reading every value and text, playing notes and moving Q-Links meanwhile\n", loads);
  CHECK(hung == 0, "%d loads never finished", hung);
}

void testPatches(void *s, int stride) {
  int total = atoi(get(s, "test_num_patches").c_str());
  int loaded = 0, silent = 0, removed = 0, hung = 0;
  double worst = 0;
  std::string worstName;
  std::vector<std::string> silentNames;
  for (int i = 0; i < total; i += stride) {
    seti(s, "patch", i);
    std::string name = get(s, "patch_browse"), cat = get(s, "patch_cat");
    tap(s, "patch_load");
    if (!waitLoaded(s)) {
      CHECK(false, "patch %d %s: never finished loading", i, name.c_str());
      ++hung;
      continue;
    }
    ++loaded;
    if (atoi(get(s, "test_removed_fx").c_str()) > 0) {
      ++removed;
      printf("     removed FX turned off: %s / %s\n", cat.c_str(), name.c_str());
    }
    Audio a;
    double t0 = now();
    note(s, 48, 100);
    note(s, 60, 100);
    note(s, 64, 90);
    render(s, 22050, &a);
    note(s, 48, 0);
    note(s, 60, 0);
    note(s, 64, 0);
    render(s, 8820, &a);
    double dt = now() - t0;
    if (dt > worst) worst = dt, worstName = cat + " / " + name;
    if (a.peak < 1e-4) ++silent, silentNames.push_back(cat + " / " + name);
    // let it ring out so the next patch starts clean
    E->set_param(s, "panic", "0");
    E->set_param(s, "panic", "1");
    render(s, 4410);
    E->set_param(s, "panic", "0");
  }
  printf("ok   patches: %d of %d loaded and played (every %d), %d with a removed FX turned off, %d silent with "
         "a held C chord, slowest %.1f ms for 0.7 s of audio (%s)\n",
         loaded, total, stride, removed, silent, worst * 1000, worstName.c_str());
  for (auto &n : silentNames) printf("     silent: %s\n", n.c_str());
  CHECK(hung == 0, "%d patches hung", hung);
}

void testFx(void *s) {
  const KeyDef *ft = nullptr;
  for (const KeyDef &k : kKeys)
    if (!strcmp(k.key, "fx_type")) ft = &k;
  seti(s, "fx_sel", 0);
  for (int o = 1; o < ft->nvals; ++o) {
    seti(s, "fx_type", o);
    render(s, 256);
    for (int p = 1; p <= 12; ++p) {     // the type's parameters at their middle
      char k[16];
      snprintf(k, sizeof k, "fx_p%d", p);
      if (get(s, (std::string(k) + "_display").c_str()) != " ") setf(s, k, 0.5);
    }
    Audio a;
    note(s, 60, 110);
    render(s, 22050, &a);
    note(s, 60, 0);
    render(s, 22050, &a);
    CHECK(a.peak < 1.01, "fx type %d: peak %f", o, a.peak);
    tap(s, "panic");
    render(s, 4410);
  }
  seti(s, "fx_type", 0);
  printf("ok   every FX type (%d) played\n", ft->nvals - 1);
}

// The whole library is listed (made with no HOME, as MPC makes it: 0.1.0-0.1.3 could not), factory and third party,
// and every third-party wavetable has its picture.
void testLibrary(void *s) {
  int np = atoi(get(s, "test_num_patches").c_str()), nw = atoi(get(s, "test_num_wt").c_str());
  CHECK(np == 3008, "%d patches listed, expected 3008 ", np);
  CHECK(nw == 761, "%d wavetables listed, expected 761 ", nw);
  int third = 0, factory = 0;
  for (int i = 0; i < np; ++i) {
    seti(s, "patch", i);
    std::string c = get(s, "patch_cat");
    if (!c.compare(0, 9, "3RD PARTY")) ++third;
    else if (!c.compare(0, 7, "FACTORY")) ++factory;
  }
  CHECK(third > 0 && factory > 0, "patch categories: %d factory, %d third party", factory, third);
  seti(s, "patch", 0);
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 0);                     // Classic: no table shown, as in Surge's own display
  render(s, 512);
  CHECK(get(s, "wt_name") == "Classic" && get(s, "wt_folder") == "No wavetable", "Classic shows %s / %s",
        get(s, "wt_name").c_str(), get(s, "wt_folder").c_str());
  seti(s, "osc_type", 2);                     // Wavetable: its table's name and folder
  render(s, 512);
  int wpics = 0, wthird = 0;
  for (int i = 0; i < nw; ++i) {
    seti(s, "wt", i);
    render(s, 128);
    if (!get(s, "wt_folder").compare(0, 9, "3RD PARTY")) {
      ++wthird;
      if (atoi(get(s, "wt_pic").c_str()) > 0) ++wpics;
    }
  }
  CHECK(wthird > 0 && wpics == wthird, "third-party wavetables: %d listed, %d with a picture", wthird, wpics);
  printf("ok   library: %d factory + %d third-party patches, %d third-party wavetables (all with pictures)\n", factory,
         third, wthird);
}

void testWavetables(void *s, const std::string &stage) {
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 2);     // Wavetable
  render(s, 512);
  int n = atoi(get(s, "test_num_wt").c_str()), pics = 0;
  for (int i = 0; i < n; i += 7) {
    seti(s, "wt", i);
    render(s, 256);
    if (atoi(get(s, "wt_pic").c_str()) > 0) ++pics;
    CHECK(!get(s, "wt_name").empty(), "wavetable %d: no name", i);
  }
  CHECK(pics > 0, "no wavetable picture numbers");
  // a user wavetable: copied into the user folder, then WT RESCAN
  std::string user = get(s, "test_user_dir") + "/Wavetables/SurgeXXL Test.wt";
  std::string src = stage + "/Synths/plugin/data/wavetables/Basic/Sine Octaves.wt";
  if (!exists(src)) src = stage + "/Synths/plugin/data/wavetables/Basic/Sine HQ.wav";
  std::string cmd = "cp \"" + src + "\" \"" + user + "\"";
  CHECK(system(cmd.c_str()) == 0, "copy a user wavetable");
  tap(s, "wt_rescan");
  int n2 = atoi(get(s, "test_num_wt").c_str());
  CHECK(n2 == n + 1, "rescan: %d wavetables, expected %d", n2, n + 1);
  bool found = false;
  for (int i = 0; i < n2 && !found; ++i) {
    seti(s, "wt", i);
    render(s, 256);
    if (get(s, "wt_name").find("SurgeXXL Test") != std::string::npos) {
      found = true;
      CHECK(atoi(get(s, "wt_pic").c_str()) == 0, "user wavetable has a factory picture");
      CHECK(get(s, "wt_folder").find("USER") == 0, "user wavetable folder: %s", get(s, "wt_folder").c_str());
      Audio a;
      note(s, 60, 100);
      render(s, 11025, &a);
      note(s, 60, 0);
      render(s, 4410);
      CHECK(a.peak > 1e-3, "user wavetable is silent");
    }
  }
  CHECK(found, "the user wavetable is not in the list");
  unlink(user.c_str());   // the stage is reused: a leftover would change the next run's counts
  tap(s, "wt_rescan");
  printf("ok   wavetables: %d listed, pictures on factory tables, a user wavetable loads after RESCAN\n", n);
}

void testSave(void *s) {
  int before = atoi(get(s, "test_num_patches").c_str());
  tap(s, "patch_save");
  std::string file = get(s, "test_user_dir") + "/Patches/SurgeXXL/SurgeXXL 001.fxp";
  CHECK(exists(file), "SAVE wrote no %s", file.c_str());
  CHECK(atoi(get(s, "test_num_patches").c_str()) == before + 1, "the saved patch is not in the list");
  CHECK(get(s, "patch_name") == "SurgeXXL 001", "loaded name after SAVE: %s", get(s, "patch_name").c_str());
  CHECK(get(s, "patch_browse") == "SurgeXXL 001", "browse after SAVE: %s", get(s, "patch_browse").c_str());
  printf("ok   SAVE writes SurgeXXL 001 to the user folder and browses to it\n");
}

// Value pop-overs (value_pop): blocks as the wrapper runs them, each followed by mpc_engine_changed() until none is
// left (what the wrapper reports to MPC)
void popRun(void *s, int frames) {
  char key[64];
  for (; frames > 0; frames -= 128) {
    render(s, 128);
    while (mpc_engine_changed(s, key, sizeof key) > 0) {}
  }
}
void testPop(void *s) {
  std::string type = get(s, "osc_type"), ftype = get(s, "f1_type");
  seti(s, "osc_type", 10);                    // Twist: most of its engines' names are cut, so the list pops up whole
  popRun(s, 512);
  setf(s, "osc_p1", 0.25);
  popRun(s, 128);
  CHECK(get(s, "osc_p1_display") == "Harmonic" && get(s, "value_pop") == "1",
        "a list that pops up whole didn't for %s: %s", get(s, "osc_p1_display").c_str(), get(s, "value_pop").c_str());
  setf(s, "osc_p1", 0.75);
  popRun(s, 128);
  CHECK(get(s, "osc_p1_display") == "Inharmonic String" && get(s, "value_pop") == "1",
        "a value MPC cuts (%s) didn't pop up: %s", get(s, "osc_p1_display").c_str(), get(s, "value_pop").c_str());
  popRun(s, 22050);
  set(s, "osc_p1", get(s, "osc_p1").c_str());  // MPC's echo of the value the wrapper reported: not a turn
  popRun(s, 18000);
  CHECK(get(s, "value_pop") == "1", "the pop-over went before its second");
  popRun(s, 4500);
  CHECK(get(s, "value_pop") == "0", "the pop-over stayed past its second (an echo restarted it?)");
  setf(s, "osc_p1", 0.875);
  popRun(s, 128);
  seti(s, "osc_type", 9);                     // String: its balance is a number, with words at three values
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "0", "a type change left the pop-over up");
  setf(s, "osc_p6", 0.6);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "0", "a number that fits (%s) popped up: %s", get(s, "osc_p6_display").c_str(),
        get(s, "value_pop").c_str());
  setf(s, "osc_p6", 0.5);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "6", "a number MPC cuts (%s) didn't pop up: %s", get(s, "osc_p6_display").c_str(),
        get(s, "value_pop").c_str());
  setf(s, "osc_p6", 0.6);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "0", "a number that fits (%s) left the pop-over up: %s",
        get(s, "osc_p6_display").c_str(), get(s, "value_pop").c_str());
  seti(s, "f1_type", 13);                     // LP K35: every subtype is cut
  popRun(s, 512);
  seti(s, "f1_subtype", 2);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "8", "filter 1's subtype (%s) didn't pop up: %s", get(s, "f1_subtype_display").c_str(),
        get(s, "value_pop").c_str());
  set(s, "osc_type", type.c_str());
  set(s, "f1_type", ftype.c_str());
  popRun(s, 512);
  printf("ok   value pop-overs: up for a second on a value MPC cuts or a list that is mostly cut, not on a number that "
         "fits or an echo; down on another control or type\n");
}

int waveRun(void *s, int blocks, int *maxPerBlock = nullptr, bool *order = nullptr);

// The MSEG editor (STEP SEQ's MSEG sub-page, src/mseg_edit.h), on LFO 2, whose shape is not MSEG (so only the state's
// MSEGS section keeps its MSEG): ADD splits the selected segment (the new point selected, the curve the same), DELETE
// takes a point out, never the first; TIME in LFO mode keeps the cycle; a strip's tap selects the nearest point; the
// curve is reported in at most kPerBlock columns a block, and drawn (the band above zero has the curve where the
// points are high); a second instance from the state has the same MSEG.
int msegPoints(void *s) {
  std::string p = get(s, "ms_point_display");      // "3 / 7"
  const char *sl = strchr(p.c_str(), '/');
  return sl ? atoi(sl + 1) : 0;
}
int msegDrain(void *s, int blocks, int *maxPerBlock) {
  int total = 0;
  char key[64];
  for (int b = 0; b < blocks; ++b) {
    render(s, 128);
    int in = 0;
    while (mpc_engine_changed(s, key, sizeof key) > 0)
      if (!strncmp(key, "msu", 3) || !strncmp(key, "msl", 3) || !strncmp(key, "msm_", 4)) ++in;
    total += in;
    if (in > *maxPerBlock) *maxPerBlock = in;
  }
  return total;
}
// ENV / LFO's wave display (src/lfo_view.h) and the 12 LFOs: the view draws the selected LFO (a sine in every column),
// follows its shape, reports at most 16 columns a block; LFO 1-6 and S-LFO 1-6 all selectable; a state keeps the
// selection, and one from before the 12 (its 3-5: S-LFO 1-3) still means what it did
int lvDrain(void *s, int blocks, int *maxPerBlock) {
  int total = 0;
  char key[64];
  for (int b = 0; b < blocks; ++b) {
    render(s, 128);
    int in = 0;
    while (mpc_engine_changed(s, key, sizeof key) > 0)
      if (!strncmp(key, "lvt_", 4) || !strncmp(key, "lvb_", 4) || !strncmp(key, "lve_", 4)) ++in;
    total += in;
    if (in > *maxPerBlock) *maxPerBlock = in;
  }
  return total;
}
std::string lvPicture(void *s, int *drawn) {     // the wave's columns (drawn: not the flat zero line)
  std::string pic;
  *drawn = 0;
  for (int c = 1; c <= LV_COLS; ++c) {
    char k[32];
    snprintf(k, sizeof k, "lvt_%d", c);
    int t = atoi(get(s, k).c_str());
    snprintf(k, sizeof k, "lvb_%d", c);
    int b = atoi(get(s, k).c_str());
    *drawn += t != LV_LEVELS / 2 - 1 || b != LV_LEVELS / 2 - 1;
    pic += std::to_string(t) + "," + std::to_string(b) + " ";
  }
  return pic;
}
int lvEgTop(void *s, int c) {                       // the EG line's top row in column c (-1: none)
  char k[32];
  snprintf(k, sizeof k, "lve_%d", c);
  int v = atoi(get(s, k).c_str());
  return v ? (v - 1) / LV_EG_SPAN : -1;
}
void testLfoView(void *s, const char *dataDir) {
  std::string keep = get(s, "lfo_sel");
  int maxPer = 0, drawn = 0;
  seti(s, "lfo_sel", 0);
  set(s, "lfo_shape", "0");                        // Sine
  lvDrain(s, 120, &maxPer);
  std::string sine = lvPicture(s, &drawn);
  CHECK(drawn >= LV_COLS - 4, "LFO view: a sine drawn in %d of %d columns", drawn, LV_COLS);
  CHECK(lvEgTop(s, 1) >= 0 && lvEgTop(s, LV_COLS) >= 0, "LFO view: no EG line");
  // an attack: the EG line rises from zero (the upper half's last rows) to the amplitude (its first)
  std::string att = get(s, "lfo_attack");
  setf(s, "lfo_attack", 0.6);
  lvDrain(s, 120, &maxPer);
  CHECK(lvEgTop(s, 1) > LV_LEVELS / 2 - 6 && lvEgTop(s, LV_COLS * 3 / 4) < 6, "LFO view: the attack's EG line from row "
        "%d to %d", lvEgTop(s, 1), lvEgTop(s, LV_COLS * 3 / 4));
  set(s, "lfo_attack", att.c_str());
  set(s, "lfo_shape", "2");                        // Square
  lvDrain(s, 120, &maxPer);
  CHECK(lvPicture(s, &drawn) != sine, "LFO view: Square drawn as Sine");
  CHECK(maxPer <= 16, "LFO view: %d columns reported in one block", maxPer);
  set(s, "lfo_shape", "0");
  seti(s, "lfo_sel", 11);
  render(s, 128);
  CHECK(get(s, "lfo_sel") == "11", "LFO 12 (S-LFO 6) selected as %s", get(s, "lfo_sel").c_str());
  lvDrain(s, 120, &maxPer);
  lvPicture(s, &drawn);
  CHECK(drawn > 0, "LFO view: S-LFO 6 not drawn");
  // the state keeps S-LFO 6; one from before the 12 LFOs with 4 (its S-LFO 2) selects S-LFO 2
  std::string st = get(s, "state");
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  CHECK(get(t, "lfo_sel") == "11", "state: LFO %s, expected 11", get(t, "lfo_sel").c_str());
  int o, l;
  char rest[8];
  if (sscanf(st.c_str(), "SXXL1 %d %d%7s", &o, &l, rest) >= 2) {
    std::string old = st;
    size_t a = old.find(' ', 6), b = old.find(' ', a + 1);
    old.replace(a + 1, b - a - 1, "4");
    set(t, "state", old.c_str());
    CHECK(get(t, "lfo_sel") == "7", "an old state's LFO 4 (S-LFO 2) is %s", get(t, "lfo_sel").c_str());
  } else {
    CHECK(false, "state head: %.30s", st.c_str());
  }
  E->destroy(t);
  set(s, "lfo_sel", keep.c_str());
  render(s, 128);
  printf("ok   LFO view: a sine in all %d columns, Square differs, %d columns a block at most; 12 LFOs, the state's "
         "LFO (and an old state's)\n", LV_COLS, maxPer);
}

// SYNC: the selected LFO's rate in note lengths; a Q-Link event (read-back + 1/128) and a data wheel click (+ 0.01) each
// move it to the next length, which Surge's own snapping would undo
void testLfoSync(void *s) {
  std::string keepSel = get(s, "lfo_sel"), keepRate = get(s, "lfo_rate");
  seti(s, "lfo_sel", 0);
  CHECK(get(s, "lfo_sync") == "0", "SYNC: on in the init patch");
  std::string free_ = get(s, "lfo_rate_display");
  seti(s, "lfo_sync", 1);
  CHECK(get(s, "lfo_sync") == "1", "SYNC: didn't turn on");
  std::string d = get(s, "lfo_rate_display");
  CHECK(d.find('/') != std::string::npos || d.find("bar") != std::string::npos || d.find("whole") != std::string::npos,
        "SYNC: rate shows %s (was %s), not a note length", d.c_str(), free_.c_str());
  for (double step : {1.0 / 128, 0.01}) {
    std::vector<std::string> seen;
    for (int i = 0; i < 6; ++i) {
      seen.push_back(get(s, "lfo_rate_display"));
      setf(s, "lfo_rate", atof(get(s, "lfo_rate").c_str()) + step);
    }
    for (int i = 1; i < 6; ++i)
      CHECK(seen[i] != seen[i - 1], "SYNC: a step of %.4f stuck at %s", step, seen[i].c_str());
    for (int i = 0; i < 6; ++i)                     // and back down
      setf(s, "lfo_rate", atof(get(s, "lfo_rate").c_str()) - step);
    CHECK(get(s, "lfo_rate_display") == seen[0], "SYNC: down again to %s, not %s", get(s, "lfo_rate_display").c_str(),
          seen[0].c_str());
  }
  seti(s, "lfo_sel", 6);                            // S-LFO 1: its own flag
  CHECK(get(s, "lfo_sync") == "0", "SYNC: S-LFO 1 synced with LFO 1");
  seti(s, "lfo_sel", 0);
  seti(s, "lfo_sync", 0);
  CHECK(get(s, "lfo_sync") == "0" && get(s, "lfo_rate_display").find('/') == std::string::npos,
        "SYNC: off still shows %s", get(s, "lfo_rate_display").c_str());
  set(s, "lfo_rate", keepRate.c_str());
  set(s, "lfo_sel", keepSel.c_str());
}

void testMseg(void *s, const char *dataDir) {
  std::string keep = get(s, "lfo_sel");
  seti(s, "lfo_sel", 1);
  set(s, "lfo_shape", "0");
  render(s, 256);
  CHECK(get(s, "ms_info").find("not this MSEG") != std::string::npos, "MSEG: info on a Sine LFO: %s",
        get(s, "ms_info").c_str());
  seti(s, "ms_mode", 0);                           // LFO mode: one cycle
  render(s, 128);
  int n0 = msegPoints(s);
  CHECK(n0 >= 2, "MSEG: LFO 2 has points (%d)", n0);
  seti(s, "ms_point", 1);
  tap(s, "ms_add");
  CHECK(msegPoints(s) == n0 + 1 && get(s, "ms_point") == "2", "MSEG: ADD: %d points, point %s selected",
        msegPoints(s), get(s, "ms_point").c_str());
  setf(s, "ms_value", 0.8);
  setf(s, "ms_time", 0.25);
  render(s, 128);
  CHECK(fabs(atof(get(s, "ms_value").c_str()) - 0.8) < 1e-4, "MSEG: VALUE reads %s", get(s, "ms_value").c_str());
  CHECK(fabs(atof(get(s, "ms_time").c_str()) - 0.25) < 1e-3, "MSEG: TIME reads %s", get(s, "ms_time").c_str());
  double sum = 0;                                  // the segments' shares of the cycle still add up to it
  for (int i = 1; i < msegPoints(s); ++i) seti(s, "ms_point", i), sum += atof(get(s, "ms_time_display").c_str());
  CHECK(fabs(sum - 100.0) < 0.5, "MSEG: LFO mode: the segments make %.2f %% of the cycle", sum);
  int maxPer = 0;
  msegDrain(s, 200, &maxPer);
  CHECK(maxPer <= 16, "MSEG: %d columns reported in one block", maxPer);
  int high = 0;                                    // point 2 at +0.8: the band above zero reaches its top fifth
  for (int c = 1; c <= MSEG_COLS; ++c) {
    char k[16];
    snprintf(k, sizeof k, "msut_%d", c);
    if (atoi(get(s, k).c_str()) < MSEG_BAND / 5) ++high;
  }
  CHECK(high > 0, "MSEG: the curve doesn't reach +0.8");
  seti(s, "ms_point", 1);
  tap(s, "ms_del");
  CHECK(msegPoints(s) == n0 + 1 && get(s, "ms_info").find("first point") != std::string::npos,
        "MSEG: DELETE of the first point: %d points, %s", msegPoints(s), get(s, "ms_info").c_str());
  tap(s, "ms_tap_20");                             // the last strip: the end point
  CHECK(atoi(get(s, "ms_point").c_str()) == msegPoints(s), "MSEG: the last strip selects point %s of %d",
        get(s, "ms_point").c_str(), msegPoints(s));
  seti(s, "ms_point", 2);
  tap(s, "ms_del");
  CHECK(msegPoints(s) == n0, "MSEG: DELETE: %d points", msegPoints(s));
  tap(s, "ms_add");
  setf(s, "ms_value", 0.1);
  render(s, 128);
  // the state keeps it, though LFO 2 doesn't play it
  void *t = E->create(dataDir);
  set(t, "state", get(s, "state").c_str());
  seti(t, "lfo_sel", 1);
  render(t, 256);
  int n = msegPoints(s), same = msegPoints(t) == n;
  for (int i = 1; same && i <= n; ++i) {
    seti(s, "ms_point", i), seti(t, "ms_point", i);
    same = get(s, "ms_value") == get(t, "ms_value") && get(s, "ms_time") == get(t, "ms_time") &&
           get(s, "ms_type") == get(t, "ms_type");
  }
  CHECK(same, "MSEG: the state's MSEG (%d points) differs from the instance's (%d)", msegPoints(t), n);
  E->destroy(t);
  seti(s, "ms_point", 1);                          // (the selection is the instance's: as a new one has it)
  set(s, "lfo_sel", keep.c_str());
  render(s, 128);
  printf("ok   MSEG editor: ADD, DELETE (not the first point), VALUE, TIME in LFO mode, a strip's tap, the curve %d "
         "columns a block at most, the MSEG in the state\n", maxPer);
}

// the FORMULA sub-page: a tutorial's formula, wrapped to the lines MPC can show (62 characters), its numbers on a
// line's first part only, scrolled by DOWN / UP, the Q-Link and a drag, and what the info says of an LFO without one
int fsScrollTop(void *s) { return atoi(get(s, "fs_scroll").c_str()); }
void testFormula(void *s) {
  int total = atoi(get(s, "test_num_patches").c_str()), at = -1;
  for (int i = 0; i < total && at < 0; ++i)
    if (seti(s, "patch", i), get(s, "patch_browse") == "01 A Simple Formula") at = i;
  CHECK(at >= 0, "FORMULA: the tutorial patch is not listed");
  if (at < 0) return;
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "FORMULA: the tutorial never loaded");
  std::string keep = get(s, "lfo_sel");
  seti(s, "lfo_sel", 0);
  render(s, 256);
  CHECK(get(s, "fs_info") == "LFO 1 plays this formula", "FORMULA: info %s", get(s, "fs_info").c_str());
  CHECK(get(s, "fs_line_1") == "-- Tutorial 01" && get(s, "fs_num_1") == "1", "FORMULA: line 1 is %s: %s",
        get(s, "fs_num_1").c_str(), get(s, "fs_line_1").c_str());
  // every part fits, and a wrapped part has no number; the last line is reached by SCROLL's highest value
  seti(s, "fs_scroll", 999);
  render(s, 128);
  char key[64];
  bool told = false;                               // past the end: MPC is told SCROLL's value is the last line's
  for (int b = 0; b < 4; ++b, render(s, 128))
    while (mpc_engine_changed(s, key, sizeof key) > 0) told |= !strcmp(key, "fs_scroll");
  CHECK(told, "FORMULA: SCROLL past the end was not reported");
  int last = fsScrollTop(s), n = last + FS_LINES, longest = 0, unnumbered = 0, indented = 0, spaced = 0;
  for (int top = 0; top <= last; top += FS_LINES) {
    seti(s, "fs_scroll", top);
    for (int l = 1; l <= FS_LINES; ++l) {
      char k[32];
      snprintf(k, sizeof k, "fs_line_%d", l);
      std::string t = get(s, k);
      longest = std::max(longest, (int)t.size());
      indented += !t.compare(0, 2, "\xc2\xa0");      // the indent as no-break spaces: MPC strips leading spaces
      spaced += !t.empty() && t[0] == ' ';
      snprintf(k, sizeof k, "fs_num_%d", l);
      unnumbered += get(s, k).empty();
    }
  }
  CHECK(last > 0 && longest <= FS_CHARS && unnumbered > 0 && indented > 0 && !spaced,
        "FORMULA: %d lines, the longest %d bytes, %d unnumbered, %d indented, %d with a leading space", n, longest,
        unnumbered, indented, spaced);
  char pos[64];
  snprintf(pos, sizeof pos, "Lines 1-%d of %d", FS_LINES, n);
  seti(s, "fs_scroll", 0);
  CHECK(get(s, "fs_pos") == pos, "FORMULA: %s, expected %s", get(s, "fs_pos").c_str(), pos);
  tap(s, "fs_down");
  CHECK(fsScrollTop(s) == FS_LINES - 1, "FORMULA: DOWN scrolled to %d", fsScrollTop(s));
  tap(s, "fs_up");
  CHECK(fsScrollTop(s) == 0, "FORMULA: UP scrolled to %d", fsScrollTop(s));
  tap(s, "fs_tap");                                // a drag up: later lines come
  setf(s, "fs_drag", 0.6), render(s, 128), setf(s, "fs_drag", 0.7), render(s, 128);
  CHECK(fsScrollTop(s) >= 2, "FORMULA: a drag scrolled to %d", fsScrollTop(s));
  seti(s, "fs_scroll", 0);
  seti(s, "lfo_sel", 1);
  render(s, 128);
  // (Surge gives every LFO the default formula: LFO 2 has one, unplayed)
  CHECK(get(s, "fs_info") == "LFO 2 plays Sine, not this formula" && !get(s, "fs_line_1").empty(), "FORMULA: LFO 2: %s, %s",
        get(s, "fs_info").c_str(), get(s, "fs_line_1").c_str());
  set(s, "lfo_sel", keep.c_str());
  render(s, 128);
  printf("ok   FORMULA view: %d lines of the tutorial, wrapped at %d characters, DOWN / UP, SCROLL, a drag\n", n,
         FS_CHARS);
}

void testState(void *s, const char *dataDir) {
  std::string st = get(s, "state");
  CHECK(st.size() > 1000, "state is %zu bytes", st.size());
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  render(t, 1024);
  waveRun(s, 400), waveRun(t, 400);           // both have drawn their waveform (the same one)
  int diff = 0;
  for (const KeyDef &k : kKeys) {
    if (k.bind == B_ENGINE && (strstr(k.key, "_prev") || strstr(k.key, "_next") || strstr(k.key, "learn"))) continue;
    if (!strcmp(k.key, "wave_info")) continue;   // the instance's own timing, not part of the sound
    // the MSEG editor's curve as each instance has reported it so far, and its drag
    if (!strncmp(k.key, "msu", 3) || !strncmp(k.key, "msl", 3) || !strncmp(k.key, "msm_", 4) ||
        !strcmp(k.key, "ms_drag") || !strcmp(k.key, "ms_info") ||   // (and its notes for a while)
        !strncmp(k.key, "lv", 2))   // (the LFO view's: as far as its run got)
      continue;
    // pick mode's taps rest where the instance's last tap left them (MPC's UNDO needs it), not part of the sound
    if (!strncmp(k.key, "mod_pick", 8) || !strncmp(k.key, "mod_clear", 9) || !strcmp(k.key, "mod_done") ||
        !strncmp(k.key, "mod_start", 9) || !strcmp(k.key, "mod_forget_cc") || !strcmp(k.key, "mod_cc_chan") ||
        !strcmp(k.key, "mod_ask_cancel"))
      continue;
    // the MOD list's taps and source lists rest likewise; its selection and info are the instance's
    if (!strncmp(k.key, "ml_src_", 7) || !strncmp(k.key, "ml_clear", 8) || !strcmp(k.key, "ml_yes") ||
        !strcmp(k.key, "ml_no") || !strcmp(k.key, "ml_sel") || !strcmp(k.key, "ml_info"))
      continue;
    // the pop-over and what its browser lists show are the instance's view, not part of the sound
    if (!strncmp(k.key, "vp_", 3) || !strncmp(k.key, "pb", 2) || !strncmp(k.key, "kb_", 3)) continue;
    // what the instance's clipboard holds (PASTE lit), not part of the sound
    if (strstr(k.key, "_paste_ok") || !strcmp(k.key, "fx_swap_ok")) continue;
    // PASTE and SWAP rest where the instance's last tap left them (MPC's UNDO needs it), as pick mode's taps
    if (strstr(k.key, "_paste") || !strcmp(k.key, "fx_swap") || !strncmp(k.key, "ml_mute_", 8)) continue;
    std::string a = get(s, k.key), b = get(t, k.key);
    if (a != b && !(k.bind == B_CONT && fabs(atof(a.c_str()) - atof(b.c_str())) < 1e-4)) {
      ++diff;
      if (diff < 10) printf("     state: %s %s != %s\n", k.key, a.c_str(), b.c_str());
    }
  }
  CHECK(diff == 0, "state restore: %d values differ", diff);
  E->destroy(t);
  printf("ok   state chunk (%zu bytes of text) restores a second instance\n", st.size());
}

void testMod(void *s) {
  seti(s, "mod_slot", 64);                    // past the end: a new routing
  seti(s, "mod_src", 16);                     // Voice LFO 1 (Surge's source 17)
  tap(s, "mod_learn");
  CHECK(get(s, "mod_target").find("LEARN") == 0, "learn armed: %s", get(s, "mod_target").c_str());
  setf(s, "f1_cutoff", 0.5);
  std::string t = get(s, "mod_target");
  CHECK(t.find("Cutoff") != std::string::npos, "learned target: %s", t.c_str());
  setf(s, "mod_depth", 0.5);
  double d = atof(get(s, "mod_depth").c_str());
  CHECK(fabs(d - 0.5) < 0.01, "mod depth %f", d);
  Audio a;
  note(s, 60, 100);
  render(s, 22050, &a);
  note(s, 60, 0);
  CHECK(a.peak > 1e-3, "modulated patch is silent");
  set(s, "mod_clear", "1");                  // (pick mode's CLEAR too: MPC sends 1 once, the engine reports its rest)
  render(s, 128 * 130);
  printf("ok   LEARN routes LFO 1 to %s; depth and CLEAR work\n", t.c_str());
}

// Pick mode (modulation from a page): a source picked in a page's MOD list, then a tap on a control's plate (mod_pick
// = its target number) makes the routing; DEPTH and CLEAR act on it, the marks follow, DONE ends it. MPC's echoes of
// what the engine reports (mod_pick_src's value, mod_pick 0) change nothing.
std::string modCount(void *s) {
  std::string d = get(s, "mod_slot_display");               // "n / N" or "NEW (N used)"
  size_t at = d.find_first_of("/(");
  return at == std::string::npos ? d : d.substr(at + 1);
}
// the keys mpc_engine_changed() reports over a few blocks
std::vector<std::string> reportedKeys(void *s, int blocks) {
  std::vector<std::string> out;
  char key[64];
  for (int b = 0; b < blocks; ++b) {
    render(s, 128);
    while (mpc_engine_changed(s, key, sizeof key) > 0) out.push_back(key);
  }
  return out;
}
bool has(const std::vector<std::string> &v, const char *k) { return std::find(v.begin(), v.end(), k) != v.end(); }

// MPC's UNDO history as a Force keeps it (2026-12-02): a tap's set is a step (the value MPC read before it, the value
// set); UNDO sets the value from before, but sends nothing if the parameter reads that now; REDO sets the value it read
// after the tap (the plugin's rest).
// What the plugin reports itself is no step. A pick mode button sends 1 once per tap (as a plate its option).
struct MpcStep { std::string key, before, after; };
std::vector<MpcStep> mpcUndo, mpcRedo;
void mpcSet(void *s, const char *k, const std::string &v) {
  mpcUndo.push_back({k, get(s, k), v});
  mpcRedo.clear();
  set(s, k, v.c_str());
}
void mpcSeti(void *s, const char *k, int v) { mpcSet(s, k, std::to_string(v)); }
void ptap(void *s, const char *k) {             // a pick mode button: 1, then long enough for the next tap to count
                                                // (the wrapper asks what changed after every block, as reportedKeys)
  mpcSet(s, k, "1");
  reportedKeys(s, 130);
}
// pick mode started again (DONE first when it is on: the triangle in pick mode is DONE); it selects the control last
// moved or picked on the page
void restartPick(void *s, const char *start) {
  if (get(s, "mod_mode") == "1") ptap(s, "mod_done");
  ptap(s, start);
}
bool mpcUndoPress(void *s) {                    // false: MPC sent nothing
  if (mpcUndo.empty()) return false;
  MpcStep st = mpcUndo.back();
  // what MPC's REDO sets is what it read after the tap: the rest the plugin reported then (the virtual Live III,
  // 2026-12-08), which the parameter reads now (the steps after it, of the same parameter or not, are undone)
  st.after = get(s, st.key.c_str());
  mpcUndo.pop_back(), mpcRedo.push_back(st);
  if (get(s, st.key.c_str()) == st.before) return false;
  set(s, st.key.c_str(), st.before.c_str());
  return true;
}
bool mpcRedoPress(void *s) {
  if (mpcRedo.empty()) return false;
  MpcStep st = mpcRedo.back();
  mpcRedo.pop_back(), mpcUndo.push_back(st);
  if (get(s, st.key.c_str()) == st.after) return false;
  set(s, st.key.c_str(), st.after.c_str());
  return true;
}
void echo(void *s, const char *k) { set(s, k, get(s, k).c_str()); }   // MPC's echo of a value the plugin reported

void testPick(void *s) {
  const int pitch = P_MM_OSC_PITCH - P_MM_FIRST + 1;           // osc_pitch's target number (mod_pick option)
  const int lfo2 = 18;                                         // Voice LFO 2: Surge's source 18, the list's option 18
  const std::string lfo2Mark = "msrc_18";
  CHECK(get(s, "mod_mode") == "0", "pick mode on at start");
  CHECK(get(s, "mm_osc_pitch") == "0", "pitch marked before any routing: %s", get(s, "mm_osc_pitch").c_str());
  std::string before = modCount(s);
  mpcSeti(s, "mod_pick", pitch);                               // a plate's value while pick mode is off: nothing
  reportedKeys(s, 130);
  CHECK(modCount(s) == before, "a pick outside pick mode routed: %s", modCount(s).c_str());
  mpc_engine_popup(s, "mod_pick_src", 1);                      // the OSC page's list opens
  reportedKeys(s, 2);
  CHECK(get(s, lfo2Mark.c_str()) == "0", "LFO 2's cell marked with no routing: %s", get(s, lfo2Mark.c_str()).c_str());
  mpcSeti(s, "mod_pick_src", lfo2);
  mpc_engine_popup(s, "mod_pick_src", 0);                      // ... and closes with the pick
  CHECK(get(s, "mod_mode") == "1", "pick mode not on after a source pick");
  auto rep = reportedKeys(s, 2);
  std::string rest = get(s, "mod_pick_src");                  // at a rest: no cell lit, and not what it was (0)
  CHECK(has(rep, "mod_pick_src") && rest != "0" && rest != std::to_string(lfo2), "the picked cell stays lit: %s",
        rest.c_str());
  echo(s, "mod_pick_src");                                     // MPC's echo of that: pick mode goes on as it is
  CHECK(get(s, "mod_mode") == "1", "the rest's echo ended pick mode");
  CHECK(get(s, "mod_bar").find("tap") != std::string::npos, "prompt: %s", get(s, "mod_bar").c_str());
  CHECK(atof(get(s, "mod_depth").c_str()) == 0.0, "depth before a tap: %s", get(s, "mod_depth").c_str());
  CHECK(get(s, "mod_sel") == "0" && get(s, "mod_has") == "0", "DEPTH/CLEAR or CLEAR ALL shown before a routing");
  mpcSeti(s, "mod_pick", pitch);
  CHECK(get(s, "mod_pick") == std::to_string(pitch), "the tapped plate isn't lit: %s", get(s, "mod_pick").c_str());
  CHECK(get(s, "mm_osc_pitch") == "4", "pitch mark after the pick (selected): %s", get(s, "mm_osc_pitch").c_str());
  CHECK(get(s, "mod_sel") == "1" && get(s, "mod_has") == "1", "DEPTH/CLEAR or CLEAR ALL dimmed with a routing");
  std::string bar = get(s, "mod_bar");
  CHECK(bar.find("LFO 2") != std::string::npos && bar.find("Pitch") != std::string::npos, "prompt after pick: %s",
        bar.c_str());
  CHECK(fabs(atof(get(s, "mod_depth").c_str()) - 0.25) < 1e-3, "new routing's depth %s", get(s, "mod_depth").c_str());
  setf(s, "mod_depth", 0.0);                                   // through 0 (the data wheel): the routing stays
  CHECK(get(s, "mod_sel") == "1" && fabs(atof(get(s, "mod_depth").c_str())) < 1e-3, "DEPTH 0 removed the routing");
  CHECK(get(s, "mod_depth_display") == "+0.0 %", "DEPTH 0 shows %s", get(s, "mod_depth_display").c_str());
  setf(s, "mod_depth", -0.6);
  CHECK(fabs(atof(get(s, "mod_depth").c_str()) + 0.6) < 1e-3, "depth set %s", get(s, "mod_depth").c_str());
  echo(s, "mod_pick");                                         // MPC's echo of the lit plate
  CHECK(get(s, "mod_bar").find("Pitch") != std::string::npos, "an echo ended the pick: %s", get(s, "mod_bar").c_str());
  // the flash: mod_pick goes back to a rest (no plate lit: not a target) and is reported, a quarter of a second later
  rep = reportedKeys(s, 120);
  int plate = atoi(get(s, "mod_pick").c_str());
  CHECK(has(rep, "mod_pick") && (plate == 0 || plate > MOD_TARGET_COUNT), "the plate's flash didn't end: %d", plate);
  echo(s, "mod_pick");
  CHECK(get(s, "mod_sel") == "1", "the rest's echo undid the tap");
  CHECK(get(s, "mm_osc_pitch") == "4", "the selection went with the flash: %s", get(s, "mm_osc_pitch").c_str());
  int cant = 0;
  for (int j = 0; j < MOD_MACRO_FIRST; ++j)
    cant += get(s, kKeys[P_MM_FIRST + j].key) == "3";
  // the list opened again: LFO 2's cell says pick mode's source, with a routing on this page; on the FX page, elsewhere
  mpc_engine_popup(s, "mod_pick_src", 1);
  rep = reportedKeys(s, 2);
  CHECK(has(rep, lfo2Mark.c_str()) && get(s, lfo2Mark.c_str()) == "5", "LFO 2's cell on OSC: %s",
        get(s, lfo2Mark.c_str()).c_str());
  mpc_engine_popup(s, "mod_pick_src", 0);
  mpc_engine_popup(s, "mod_pick_src_6", 1);
  reportedKeys(s, 2);
  CHECK(get(s, lfo2Mark.c_str()) == "4", "LFO 2's cell on FX: %s", get(s, lfo2Mark.c_str()).c_str());
  mpc_engine_popup(s, "mod_pick_src_6", 0);
  rep = reportedKeys(s, 2);
  CHECK(has(rep, lfo2Mark.c_str()) && get(s, lfo2Mark.c_str()) == "0", "LFO 2's cell marked with the list closed");
  // the same source picked again with Pitch selected: its routing selected again, none made
  std::string one = modCount(s);
  mpcSeti(s, "mod_pick_src", lfo2);
  CHECK(get(s, "mod_sel") == "1" && get(s, "mm_osc_pitch") == "4" && modCount(s) == one,
        "picking LFO 2 again with Pitch selected: sel %s, mark %s, %s routings", get(s, "mod_sel").c_str(),
        get(s, "mm_osc_pitch").c_str(), modCount(s).c_str());
  ptap(s, "mod_done");
  CHECK(get(s, "mod_mode") == "0" && get(s, "mod_bar").empty(), "DONE didn't end pick mode");
  CHECK(get(s, "mm_osc_pitch") == "1", "pitch mark outside pick mode: %s", get(s, "mm_osc_pitch").c_str());
  std::string made = modCount(s);
  // picked again: the routing is selected (not made twice), its depth as set; CLEAR removes it
  mpcSeti(s, "mod_pick_src", lfo2);
  mpcSeti(s, "mod_pick", pitch);
  CHECK(modCount(s) == made, "a second pick made another routing: %s -> %s", made.c_str(), modCount(s).c_str());
  CHECK(fabs(atof(get(s, "mod_depth").c_str()) + 0.6) < 1e-3, "selected routing's depth %s", get(s, "mod_depth").c_str());
  ptap(s, "mod_clear");                          // (LFO 2 picked: no control selected after it, "LFO 2: tap a control")
  CHECK(get(s, "mm_osc_pitch") != "4" && get(s, "mod_tgt") == "0", "pitch mark after CLEAR: %s",
        get(s, "mm_osc_pitch").c_str());
  CHECK(get(s, "mod_bar").find("Removed") == 0, "prompt after CLEAR: %s", get(s, "mod_bar").c_str());
  CHECK(modCount(s) == before, "CLEAR left %s routings (before: %s)", modCount(s).c_str(), before.c_str());
  CHECK(get(s, "mod_sel") == "0" && get(s, "ml_pending") == "1", "after CLEAR: DEPTH/CLEAR shown, or no pending row");
  std::string other = get(s, "mod_slot_display");
  ptap(s, "mod_clear");                                         // nothing picked now: CLEAR does nothing
  CHECK(get(s, "mod_slot_display") == other, "CLEAR with nothing picked removed a routing");
  // CL.ALL: two routings on this page (OSC) and one on FILTER; it asks, CANCEL leaves them, THIS PAGE removes the two,
  // ALL PAGES the last one
  mpcUndo.clear();                                             // MPC's history from here on (UNDO below)
  // (a tap within a plate's flash, a quarter of a second, would have the lit plate as MPC's value before it, and its
  // UNDO would be a tap on that plate: taps here are as far apart as fingers make them)
  for (int n : {P_MM_F1_CUTOFF - P_MM_FIRST + 1, pitch, P_MM_OSC_P2 - P_MM_FIRST + 1}) {   // (on FILTER, then back on
    mpcSeti(s, "mod_pick", n);                                                            // OSC: THIS PAGE is OSC)
    reportedKeys(s, 130);
  }
  std::string three = modCount(s);
  ptap(s, "mod_clear_all");                                     // MORE: its panel, with the counts
  CHECK(get(s, "mod_ask") == "1" && get(s, "mod_n_page") == "LFO 2 on OSC  (2)" &&
        get(s, "mod_n_src") == "LFO 2, all pages  (3)" && get(s, "mod_n_ctl").find("(1)") != std::string::npos,
        "MORE's panel: %s / %s / %s", get(s, "mod_n_ctl").c_str(), get(s, "mod_n_page").c_str(),
        get(s, "mod_n_src").c_str());
  ptap(s, "mod_ask_cancel");
  CHECK(get(s, "mod_ask") == "0" && modCount(s) == three, "CANCEL: ask %s, %s routings", get(s, "mod_ask").c_str(),
        modCount(s).c_str());
  ptap(s, "mod_clear_here");                                    // not asked: nothing
  CHECK(modCount(s) == three, "THIS PAGE unasked removed routings");
  ptap(s, "mod_clear_all");
  ptap(s, "mod_clear_here");
  CHECK(get(s, "mod_bar").find("Removed 2") == 0 && get(s, "mod_ask") == "0", "THIS PAGE: %s",
        get(s, "mod_bar").c_str());
  CHECK(get(s, "mm_f1_cutoff") == "2" && get(s, "mod_has") == "1", "THIS PAGE took FILTER's routing too");
  ptap(s, "mod_clear_all");
  ptap(s, "mod_clear_every");
  CHECK(modCount(s) == before && get(s, "mod_bar").find("Removed 1") == 0, "ALL PAGES: %s routings, %s",
        modCount(s).c_str(), get(s, "mod_bar").c_str());
  // MPC's UNDO, step by step back through the history above; REDO
  CHECK(mpcUndoPress(s), "UNDO of ALL PAGES sent nothing (it rests where it was before the tap)");
  CHECK(modCount(s) != before, "UNDO of ALL PAGES left %s routings", modCount(s).c_str());
  CHECK(get(s, "mm_f1_cutoff") == "2" && get(s, "mod_ask") == "1" && get(s, "mod_n_src") == "LFO 2, all pages  (1)",
        "UNDO of ALL PAGES: mark %s, ask %s, %s", get(s, "mm_f1_cutoff").c_str(), get(s, "mod_ask").c_str(),
        get(s, "mod_n_src").c_str());
  echo(s, "mod_clear_every");                                  // the echo of UNDO's value: nothing more
  CHECK(get(s, "mod_ask") == "1", "an echo of UNDO took another step back");
  CHECK(mpcUndoPress(s) && get(s, "mod_ask") == "0", "UNDO of CL.ALL left the question up");
  CHECK(mpcUndoPress(s), "UNDO of THIS PAGE sent nothing");
  CHECK(modCount(s) == three && get(s, "mm_osc_p2") == "4", "UNDO of THIS PAGE: %s routings (want %s), osc_p2 %s",
        modCount(s).c_str(), three.c_str(), get(s, "mm_osc_p2").c_str());
  CHECK(mpcRedoPress(s), "REDO of THIS PAGE sent nothing");
  CHECK(get(s, "mm_osc_p2") != "4" && get(s, "mod_sel") == "0" && get(s, "mm_f1_cutoff") == "2",
        "REDO of THIS PAGE: osc_p2 %s (LFO 2 picked: none selected), sel %s, f1_cutoff %s", get(s, "mm_osc_p2").c_str(),
        get(s, "mod_sel").c_str(), get(s, "mm_f1_cutoff").c_str());
  CHECK(mpcUndoPress(s) && modCount(s) == three, "UNDO again after REDO: %s routings", modCount(s).c_str());
  for (int k = 0; k < 4; ++k) CHECK(mpcUndoPress(s), "UNDO %d of CL.ALL, THIS PAGE unasked, CANCEL, CL.ALL", k + 1);
  CHECK(get(s, "mod_ask") == "0" && modCount(s) == three, "UNDO back to before CL.ALL: ask %s, %s routings",
        get(s, "mod_ask").c_str(), modCount(s).c_str());
  reportedKeys(s, 130);
  // the three plate taps that made them, back one by one: each UNDO arrives, as each rests elsewhere than before
  for (int k = 3; k > 0; --k) {
    CHECK(mpcUndoPress(s), "UNDO of plate tap %d sent nothing", k);
    reportedKeys(s, 130);
  }
  CHECK(modCount(s) == before, "UNDO of the three plate taps left %s routings (want %s)", modCount(s).c_str(),
        before.c_str());
  CHECK(mpcRedoPress(s) && get(s, "mm_f1_cutoff") == "4", "REDO of a plate tap: f1_cutoff %s",
        get(s, "mm_f1_cutoff").c_str());
  reportedKeys(s, 130);
  ptap(s, "mod_done");
  CHECK(get(s, "mod_mode") == "0", "DONE");
  CHECK(mpcUndoPress(s) && get(s, "mod_mode") == "1", "UNDO of DONE left pick mode off");
  ptap(s, "mod_done");
  CHECK(mpcUndoPress(s) && mpcUndoPress(s) && modCount(s) == before, "UNDO of DONE and of the plate: %s routings",
        modCount(s).c_str());
  ptap(s, "mod_done");
  // another page's list: its own parameter (FILTER's), the page in CL.ALL's question
  mpc_engine_popup(s, "mod_pick_src_2", 1);
  mpcSeti(s, "mod_pick_src_2", lfo2);
  mpc_engine_popup(s, "mod_pick_src_2", 0);
  rep = reportedKeys(s, 2);
  CHECK(get(s, "mod_mode") == "1" && has(rep, "mod_pick_src_2") && get(s, "mod_pick_src_2") != std::to_string(lfo2),
        "a pick from FILTER's list: mode %s", get(s, "mod_mode").c_str());
  mpcSeti(s, "mod_pick", P_MM_F1_CUTOFF - P_MM_FIRST + 1);
  reportedKeys(s, 130);
  ptap(s, "mod_clear_all");
  CHECK(get(s, "mod_n_page").find(" on FILTER") != std::string::npos, "MORE's PAGE on FILTER: %s",
        get(s, "mod_n_page").c_str());
  ptap(s, "mod_ask_cancel");
  for (int k = 0; k < 2; ++k) ptap(s, "mod_clear_all"), ptap(s, "mod_clear_every");   // leave no routing behind
  ptap(s, "mod_done");
  printf("ok   pick mode: LFO 2 -> Pitch made, depth, list marks, selected again, cleared, CL.ALL page/all, UNDO/REDO,"
         " FILTER's list (%d targets can't take LFO 2)\n", cant);
}

// Pick mode from the control (TODO.md, in-page modulation step 1): the MOD triangle (mod_start_<t>) starts pick mode
// with no source; a tap on a plate selects the control and, tap by tap, each of its routings; SOURCE (the page's list)
// routes a source to the selected control; MORE's CONTROL clears the control's routings (a step of MPC's UNDO).
void testPickFromControl(void *s) {
  const int cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1, pitch = P_MM_OSC_PITCH - P_MM_FIRST + 1;
  const int lfo2 = 18, lfo3 = 19;
  auto plate = [&](int n) { mpcSeti(s, "mod_pick", n); reportedKeys(s, 130); };
  auto pick = [&](int src) {                     // FILTER's source list (the bar's SOURCE): open, pick, closed
    mpc_engine_popup(s, "mod_pick_src_2", 1);
    mpcSeti(s, "mod_pick_src_2", src);
    mpc_engine_popup(s, "mod_pick_src_2", 0);
    reportedKeys(s, 2);
  };
  std::string before = modCount(s);
  // the control last moved on the page (MPC's set: the data wheel on a focused control) is selected by the triangle
  set(s, "f1_res", get(s, "f1_res").c_str());
  ptap(s, "mod_start_2");
  CHECK(get(s, "mod_mode") == "1" && get(s, "mod_bar") == "Filter 1 Resonance: no modulation" &&
        get(s, "mm_f1_res") == "4", "the triangle after Resonance moved: %s", get(s, "mod_bar").c_str());
  ptap(s, "mod_start_2");                        // again: DONE (either triangle ends pick mode)
  CHECK(get(s, "mod_mode") == "0", "the triangle in pick mode: mode %s, %s", get(s, "mod_mode").c_str(),
        get(s, "mod_bar").c_str());
  ptap(s, "mod_start_6");                        // (a page with nothing moved: nothing selected)
  CHECK(get(s, "mod_mode") == "1" && get(s, "mod_bar") == "Tap a control" && get(s, "mod_sel") == "0",
        "the triangle: mode %s, %s", get(s, "mod_mode").c_str(), get(s, "mod_bar").c_str());
  plate(cutoff);
  std::string had = get(s, "mm_f1_cutoff");
  CHECK(get(s, "mod_sel") == "0" && get(s, "mod_bar") == "Filter 1 Cutoff: no modulation" && had == "4" &&
        modCount(s) == before, "a plate with no routing: sel %s, %s, mark %s, %s routings", get(s, "mod_sel").c_str(),
        get(s, "mod_bar").c_str(), had.c_str(), modCount(s).c_str());
  pick(lfo2);                                    // SOURCE with Cutoff selected: LFO 2 > Cutoff made, LFO 2 active
  CHECK(get(s, "mod_sel") == "1" && get(s, "mod_bar") == "LFO 2  >  Filter 1 Cutoff" && modCount(s) != before,
        "SOURCE with a control selected: sel %s, %s", get(s, "mod_sel").c_str(), get(s, "mod_bar").c_str());
  plate(pitch);                                  // LFO 2 active: a tap routes it, as before
  CHECK(get(s, "mod_bar") == "LFO 2  >  Osc 1 Pitch", "a tap with LFO 2 active: %s", get(s, "mod_bar").c_str());
  restartPick(s, "mod_start_2");                 // pick mode again: no source, Cutoff (the last picked) selected
  CHECK(get(s, "mod_sel") == "1" && get(s, "mod_bar") == "LFO 2  >  Filter 1 Cutoff", "Cutoff, one routing: %s",
        get(s, "mod_bar").c_str());
  pick(lfo3);                                    // a second source on Cutoff
  restartPick(s, "mod_start_2");
  std::string a = get(s, "mod_bar");
  plate(cutoff);
  std::string b = get(s, "mod_bar");
  plate(cutoff);
  std::string c = get(s, "mod_bar");
  CHECK(a.find("1/2") != std::string::npos && b.find("2/2") != std::string::npos && c == a && a.substr(0, 5) != b.substr(0, 5),
        "taps on Cutoff step its routings: %s | %s | %s", a.c_str(), b.c_str(), c.c_str());
  setf(s, "mod_depth", 0.5);                     // DEPTH on the one selected (the second)
  ptap(s, "mod_clear_all");                      // MORE
  CHECK(get(s, "mod_ask") == "1" && get(s, "mod_n_ctl") == "Filter 1 Cutoff  (2)" &&
        get(s, "mod_n_page") == "All on FILTER  (2)" && get(s, "mod_n_src").find(", all pages  (") != std::string::npos,
        "MORE with no source: %s / %s / %s", get(s, "mod_n_ctl").c_str(), get(s, "mod_n_page").c_str(),
        get(s, "mod_n_src").c_str());
  std::string two = modCount(s);
  ptap(s, "mod_clear_ctl");
  CHECK(get(s, "mod_ask") == "0" && get(s, "mod_bar") == "Removed 2 routings" && get(s, "mm_f1_cutoff") == "4" &&
        get(s, "mod_sel") == "0", "CONTROL: %s, mark %s", get(s, "mod_bar").c_str(), get(s, "mm_f1_cutoff").c_str());
  CHECK(mpcUndoPress(s) && modCount(s) == two, "UNDO of CONTROL: %s routings (want %s)", modCount(s).c_str(), two.c_str());
  reportedKeys(s, 130);
  CHECK(mpcRedoPress(s) && get(s, "mod_bar") == "Removed 2 routings", "REDO of CONTROL: %s, %s routings",
        get(s, "mod_bar").c_str(), modCount(s).c_str());
  CHECK(mpcUndoPress(s) && modCount(s) == two, "UNDO after REDO of CONTROL: %s routings", modCount(s).c_str());
  reportedKeys(s, 130);
  // two taps of one parameter in a row (two plates): UNDO, UNDO, REDO, REDO, each the right one (a REDO sends the
  // rest after its tap: with two rests it was the same value as the UNDO of the tap before)
  mpcUndo.clear(), mpcRedo.clear();
  plate(pitch);                                  // Pitch (LFO 2's routing, from above)
  std::string bar1 = get(s, "mod_bar");
  plate(cutoff);                                 // Cutoff, its first routing
  std::string bar2 = get(s, "mod_bar");
  CHECK(bar1 != bar2 && mpcUndoPress(s) && get(s, "mod_bar") == bar1, "UNDO of the Cutoff tap: %s", get(s, "mod_bar").c_str());
  reportedKeys(s, 130);
  CHECK(mpcUndoPress(s) && get(s, "mod_bar").find("Filter 1 Cutoff") != std::string::npos, "UNDO of the Pitch tap: %s",
        get(s, "mod_bar").c_str());
  reportedKeys(s, 130);
  CHECK(mpcRedoPress(s) && get(s, "mod_bar") == bar1, "REDO of the Pitch tap: %s", get(s, "mod_bar").c_str());
  reportedKeys(s, 130);
  CHECK(mpcRedoPress(s) && get(s, "mod_bar") == bar2, "REDO of the Cutoff tap: %s (want %s)", get(s, "mod_bar").c_str(),
        bar2.c_str());
  reportedKeys(s, 130);
  ptap(s, "mod_clear_all");
  ptap(s, "mod_clear_ctl");                      // (the panel is down again after the UNDO)
  plate(pitch);
  ptap(s, "mod_clear");
  CHECK(modCount(s) == before, "left %s routings (before: %s)", modCount(s).c_str(), before.c_str());
  ptap(s, "mod_done");
  CHECK(get(s, "mod_mode") == "0" && get(s, "mm_f1_cutoff") == "0", "DONE: mode %s, mark %s", get(s, "mod_mode").c_str(),
        get(s, "mm_f1_cutoff").c_str());
  printf("ok   pick mode from the control: triangle, select, SOURCE to it, routings stepped (%s | %s), MORE CONTROL, UNDO\n",
         a.c_str(), b.c_str());
}

// LEARN (TODO.md, in-page modulation step 2): MIDI learn on the selected control. LEARN arms it, a CC Surge keeps for
// itself is refused (still armed), the next CC is learned; the CC then sets the control and the engine reports it; the
// mapping goes in the state; FORGET clears it; UNDO takes back a LEARN; VIA MACRO routes a free macro learned from a CC.
void cc(void *s, int n, int v, int ch = 0) {
  uint8_t m[3] = {(uint8_t)(0xb0 | ch), (uint8_t)n, (uint8_t)v};
  E->midi(s, m, 3);
}
// LEARN (TODO.md, in-page modulation steps 2 and 2b): the selected control's or macro's next CC is learned, with its
// channel; it has a CC mark and is the last entry its plate steps through ("CC 21 sets ..."), which the bar's CLEAR
// forgets; MORE's MIDI CC rows: CLEAR, CHANNEL (Omni, 1..16). Each is a step of MPC's UNDO, a learn too.
void testLearn(void *s, const char *dataDir) {
  const int cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1, res = P_MM_F1_RES - P_MM_FIRST + 1;
  const int macro1 = MOD_MACRO_FIRST + 1, scene = MOD_SCENE_TARGET + 1, lfo2 = 18;
  auto plate = [&](int n) { mpcSeti(s, "mod_pick", n); reportedKeys(s, 130); };
  auto bar = [&]() { return get(s, "mod_bar"); };
  std::string before = modCount(s);
  restartPick(s, "mod_start_6");                 // (a page with nothing moved: nothing selected)
  CHECK(get(s, "mod_tgt") == "0", "LEARN shown with no control selected");
  ptap(s, "mod_learn_cc");
  CHECK(bar() == "Tap a control first", "LEARN with nothing selected: %s", bar().c_str());
  plate(cutoff);
  CHECK(get(s, "mod_tgt") == "1" && get(s, "mod_n_cc") == "No MIDI CC learned" && get(s, "mcc_f1_cutoff") == "0",
        "Cutoff selected: tgt %s, %s, CC mark %s", get(s, "mod_tgt").c_str(), get(s, "mod_n_cc").c_str(),
        get(s, "mcc_f1_cutoff").c_str());
  ptap(s, "mod_learn_cc");
  CHECK(bar() == "Move a MIDI control: Filter 1 Cutoff", "LEARN armed: %s", bar().c_str());
  cc(s, 74, 64);                                 // Surge's own (MPE timbre): refused, still armed
  CHECK(bar().find("CC 74 is Surge's own") == 0, "CC 74: %s", bar().c_str());
  cc(s, 21, 0);                                  // (CC 20-35 reach the engine: vst.json "cc": false)
  CHECK(bar() == "CC 21 sets Filter 1 Cutoff" && get(s, "mod_n_cc") == "CC 21, Ch 1 > Filter 1 Cutoff" &&
        get(s, "mcc_f1_cutoff") == "1" && get(s, "mod_clr") == "1" && get(s, "mod_sel") == "0",
        "learned: %s / %s, CC mark %s, clear %s, depth %s", bar().c_str(), get(s, "mod_n_cc").c_str(),
        get(s, "mcc_f1_cutoff").c_str(), get(s, "mod_clr").c_str(), get(s, "mod_sel").c_str());
  reportedKeys(s, 4);
  cc(s, 21, 127);
  auto rep = reportedKeys(s, 40);                // (Surge smooths the value: a few blocks)
  double hi = atof(get(s, "f1_cutoff").c_str());
  cc(s, 21, 0);
  reportedKeys(s, 40);
  double lo = atof(get(s, "f1_cutoff").c_str());
  CHECK(has(rep, "f1_cutoff") && hi > 0.99 && lo < 0.01, "CC 21 moves Cutoff: reported %d, %.3f .. %.3f",
        (int)has(rep, "f1_cutoff"), lo, hi);
  cc(s, 21, 127, 1);                             // learned on channel 1: channel 2 doesn't move it
  render(s, 128 * 40);
  CHECK(atof(get(s, "f1_cutoff").c_str()) < 0.01, "CC 21 on channel 2 moved Cutoff (learned on 1)");
  // the mapping in the state: a second instance answers CC 21 too
  void *t = E->create(dataDir);
  set(t, "state", get(s, "state").c_str());
  render(t, 1024);
  cc(t, 21, 127);
  render(t, 128 * 40);
  CHECK(atof(get(t, "f1_cutoff").c_str()) > 0.99, "restored state: CC 21 left Cutoff at %s", get(t, "f1_cutoff").c_str());
  E->destroy(t);
  // a routing too: the plate steps through the routing, then the CC
  mpc_engine_popup(s, "mod_pick_src_2", 1);
  mpcSeti(s, "mod_pick_src_2", lfo2);            // SOURCE: LFO 2 routed to Cutoff (selected)
  mpc_engine_popup(s, "mod_pick_src_2", 0);
  reportedKeys(s, 2);
  restartPick(s, "mod_start_2");                 // (no source, Cutoff selected: its first entry)
  std::string b1 = bar(), s1 = get(s, "mod_sel");
  plate(cutoff);
  std::string b2 = bar(), s2 = get(s, "mod_sel"), c2 = get(s, "mod_clr");
  plate(cutoff);
  CHECK(b1 == "LFO 2  >  Filter 1 Cutoff  1/2" && s1 == "1" && b2 == "CC 21 sets Filter 1 Cutoff  2/2" && s2 == "0" &&
        c2 == "1" && bar() == b1, "the plate's entries: %s (depth %s) | %s (depth %s, clear %s) | %s", b1.c_str(),
        s1.c_str(), b2.c_str(), s2.c_str(), c2.c_str(), bar().c_str());
  ptap(s, "mod_clear");                          // the routing goes; the CC stays
  CHECK(modCount(s) == before && get(s, "mcc_f1_cutoff") == "1", "CLEAR of the routing: %s routings, CC mark %s",
        modCount(s).c_str(), get(s, "mcc_f1_cutoff").c_str());
  plate(cutoff);
  CHECK(bar() == "CC 21 sets Filter 1 Cutoff", "the CC alone: %s", bar().c_str());
  // the bar's CLEAR on the CC entry, its UNDO
  ptap(s, "mod_clear");
  CHECK(bar() == "Cleared CC 21, Ch 1 > Filter 1 Cutoff" && get(s, "mcc_f1_cutoff") == "0" && get(s, "mod_clr") == "0",
        "CLEAR of the CC: %s, mark %s", bar().c_str(), get(s, "mcc_f1_cutoff").c_str());
  CHECK(mpcUndoPress(s) && get(s, "mcc_f1_cutoff") == "1" && bar() == "CC 21 sets Filter 1 Cutoff", "UNDO of CLEAR: %s",
        bar().c_str());
  reportedKeys(s, 130);
  // MORE's CLEAR, its UNDO
  ptap(s, "mod_clear_all");
  ptap(s, "mod_forget_cc");
  CHECK(bar() == "Cleared CC 21, Ch 1 > Filter 1 Cutoff" && get(s, "mod_n_cc") == "No MIDI CC learned",
        "MORE's CLEAR: %s", bar().c_str());
  cc(s, 21, 127);
  render(s, 128 * 40);
  CHECK(atof(get(s, "f1_cutoff").c_str()) < 0.01, "CC 21 still moves Cutoff after CLEAR");
  CHECK(mpcUndoPress(s) && get(s, "mod_n_cc") == "CC 21, Ch 1 > Filter 1 Cutoff", "UNDO of MORE's CLEAR: %s",
        get(s, "mod_n_cc").c_str());
  reportedKeys(s, 130);
  // CHANNEL: 2 .. 16, then Omni; channel 3 moves it then
  std::string ch2;
  for (int k = 0; k < 16; ++k) {
    ptap(s, "mod_cc_chan");
    if (!k) ch2 = get(s, "mod_n_chan");
  }
  CHECK(ch2 == "Channel 2 only" && get(s, "mod_n_chan") == "Omni: any channel" && get(s, "mod_ask") == "1" &&
        get(s, "mod_n_cc") == "CC 21, Omni > Filter 1 Cutoff", "CHANNEL: %s, then %s (%s), panel %s", ch2.c_str(),
        get(s, "mod_n_chan").c_str(), get(s, "mod_n_cc").c_str(), get(s, "mod_ask").c_str());
  cc(s, 21, 127, 2);
  render(s, 128 * 40);
  CHECK(atof(get(s, "f1_cutoff").c_str()) > 0.99, "Omni: CC 21 on channel 3 left Cutoff at %s", get(s, "f1_cutoff").c_str());
  cc(s, 21, 0);
  render(s, 128 * 40);
  ptap(s, "mod_ask_cancel");
  // another patch loaded: the CC still moves Cutoff (Surge keeps a parameter's CC; the patch file has none)
  std::string keep = get(s, "state");            // (put back after: the tests after this one know the patch before)
  seti(s, "patch", 3);
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "patch load hung");
  cc(s, 21, 127);
  render(s, 128 * 40);
  CHECK(atof(get(s, "f1_cutoff").c_str()) > 0.99, "after loading %s: CC 21 left Cutoff at %s",
        get(s, "patch_name").c_str(), get(s, "f1_cutoff").c_str());
  set(s, "state", keep.c_str());
  render(s, 1024);
  cc(s, 21, 0);
  render(s, 128 * 40);
  // LEARN, then another tap: disarmed
  restartPick(s, "mod_start_2");                 // (Cutoff selected)
  ptap(s, "mod_learn_cc");
  plate(res);
  cc(s, 22, 10);
  CHECK(get(s, "mod_n_cc") == "No MIDI CC learned", "a plate's tap left LEARN armed: %s", get(s, "mod_n_cc").c_str());
  plate(cutoff);                                 // (leave no CC behind)
  ptap(s, "mod_clear");
  CHECK(get(s, "mcc_f1_cutoff") == "0", "Cutoff's CC left: %s", get(s, "mod_n_cc").c_str());
  ptap(s, "mod_done");
  // a macro knob (the PATCH page): Surge's default CC 41 (Omni); LEARN gives it another, which turns the macro
  restartPick(s, "mod_start_7");
  plate(macro1);
  CHECK(bar() == "CC 41 sets Macro 1" && get(s, "mod_n_cc") == "CC 41, Omni > Macro 1" && get(s, "mcc_macro_1") == "1" &&
        get(s, "mm_macro_1") == "4" && get(s, "mod_tgt") == "1" && get(s, "mod_sel") == "0",
        "Macro 1: %s / %s, CC mark %s, mark %s", bar().c_str(), get(s, "mod_n_cc").c_str(), get(s, "mcc_macro_1").c_str(),
        get(s, "mm_macro_1").c_str());
  ptap(s, "mod_learn_cc");
  CHECK(bar() == "Move a MIDI control: Macro 1", "LEARN on Macro 1: %s", bar().c_str());
  cc(s, 23, 0);
  CHECK(bar() == "CC 23 sets Macro 1" && get(s, "mod_n_cc") == "CC 23, Ch 1 > Macro 1", "Macro 1 learned: %s / %s",
        bar().c_str(), get(s, "mod_n_cc").c_str());
  reportedKeys(s, 4);
  cc(s, 23, 127);
  rep = reportedKeys(s, 40);
  CHECK(has(rep, "macro_1") && atof(get(s, "macro_1").c_str()) > 0.99, "CC 23 turns Macro 1: reported %d, %s",
        (int)has(rep, "macro_1"), get(s, "macro_1").c_str());
  CHECK(mpcUndoPress(s) && get(s, "mod_n_cc") == "CC 41, Omni > Macro 1", "UNDO of the macro's LEARN: %s",
        get(s, "mod_n_cc").c_str());
  reportedKeys(s, 130);
  CHECK(mpcRedoPress(s) && get(s, "mod_n_cc") == "CC 23, Ch 1 > Macro 1", "REDO of the macro's LEARN: %s",
        get(s, "mod_n_cc").c_str());
  reportedKeys(s, 130);
  CHECK(mpcUndoPress(s), "UNDO sent nothing");    // (back to CC 41)
  reportedKeys(s, 130);
  cc(s, 23, 0), cc(s, 41, 0);
  render(s, 128 * 40);
  // the scene selector (PATCH's SCENE): LEARN only; a CC 64 and up is B, below A; the pages follow, MPC sees it move
  CHECK(get(s, "scene") == "0", "scene before its LEARN: %s", get(s, "scene").c_str());
  plate(scene);
  CHECK(bar().size() > 12 && bar().substr(bar().size() - 12) == ": no MIDI CC" && get(s, "mm_scene") == "4" &&
        get(s, "mcc_scene") == "0" && get(s, "mod_tgt") == "1",
        "the scene: %s, mark %s, CC mark %s", bar().c_str(), get(s, "mm_scene").c_str(), get(s, "mcc_scene").c_str());
  ptap(s, "mod_learn_cc");
  cc(s, 24, 0);
  CHECK(bar().find("CC 24 sets ") == 0 && get(s, "mcc_scene") == "1", "the scene learned: %s", bar().c_str());
  reportedKeys(s, 130);
  cc(s, 24, 127);
  render(s, 128 * 4);
  rep = reportedKeys(s, 40);
  CHECK(get(s, "scene") == "1" && has(rep, "scene"), "CC 24 at 127: scene %s, reported %d", get(s, "scene").c_str(),
        (int)has(rep, "scene"));
  cc(s, 24, 0);
  render(s, 128 * 4);
  CHECK(get(s, "scene") == "0", "CC 24 at 0: scene %s", get(s, "scene").c_str());
  plate(scene);
  ptap(s, "mod_clear");
  CHECK(get(s, "mcc_scene") == "0", "CLEAR of the scene's CC: %s", bar().c_str());
  reportedKeys(s, 130);
  // with a source active, a macro can't be selected (veiled)
  mpc_engine_popup(s, "mod_pick_src_7", 1);
  mpcSeti(s, "mod_pick_src_7", lfo2);
  mpc_engine_popup(s, "mod_pick_src_7", 0);
  reportedKeys(s, 2);
  CHECK(get(s, "mm_macro_1") == "3" && get(s, "mm_scene") == "3", "Macro 1 / the scene with LFO 2 active: marks %s, %s",
        get(s, "mm_macro_1").c_str(), get(s, "mm_scene").c_str());
  plate(scene);
  CHECK(bar() == "The scene can't be modulated", "the scene with LFO 2 active: %s", bar().c_str());
  // PATCH's SCENE row: Gain (after the scene among the targets) takes LFO 2
  const int vcaGain = MOD_SCENE_TARGET + 1 + 2;
  plate(vcaGain);
  CHECK(get(s, "mm_vca_gain") == "4" && bar().find("LFO 2") != std::string::npos && get(s, "mod_sel") == "1",
        "LFO 2 > VCA Gain: mark %s, %s", get(s, "mm_vca_gain").c_str(), bar().c_str());
  ptap(s, "mod_clear");
  CHECK(get(s, "mm_vca_gain") != "1" && get(s, "mod_sel") == "0", "VCA Gain's routing cleared: mark %s",
        get(s, "mm_vca_gain").c_str());
  ptap(s, "mod_done");
  CHECK(get(s, "mm_macro_1") == "0" && get(s, "mcc_macro_1") == "1", "Macro 1 after DONE: mark %s, CC mark %s",
        get(s, "mm_macro_1").c_str(), get(s, "mcc_macro_1").c_str());
  CHECK(modCount(s) == before, "left %s routings (before %s)", modCount(s).c_str(), before.c_str());
  printf("ok   LEARN: refused CC 74, CC 21 > Cutoff (channel, reported, in the state, kept by a patch load), entries "
         "routing then CC, CLEAR on the bar and in MORE, CHANNEL to Omni, UNDO, disarm, Macro 1 (CC 41, learned, UNDO/REDO), the scene (learned, A / B, CLEAR), LFO 2 > VCA Gain\n");
}

// The MOD list (the MOD page): NEW (the MOD page's source list) starts pick mode, whose plates make the routings; the
// rows show them sorted by target, each row's depth and source can be changed in place (a source pick is a step of
// MPC's UNDO, as pick mode's taps), CLEAR removes the selected row, CLEAR ALL asks first; UP / DOWN page the rows.
int mlCount(void *s) {                                         // "a-b / n" or "none"
  std::string p = get(s, "ml_pos");
  size_t at = p.find('/');
  return at == std::string::npos ? 0 : atoi(p.c_str() + at + 1);
}
// the row (1..) whose target's name has `target` and whose source is one of `sources` (the patch has routings of its own)
int mlRowOf(void *s, const char *target, std::vector<std::string> sources = {"LFO 2", "Velocity"}) {
  for (int r = 1; r <= ML_ROWS; ++r) {
    std::string n = std::to_string(r);
    if (get(s, ("ml_row_" + n).c_str()) == "1" && get(s, ("ml_tgt_" + n).c_str()).find(target) != std::string::npos &&
        std::find(sources.begin(), sources.end(), get(s, ("ml_src_" + n + "_display").c_str())) != sources.end())
      return r;
  }
  return 0;
}
// ... on whichever page it is: UP to the first page, then DOWN until it shows (0: on none)
int mlFind(void *s, const char *target, std::vector<std::string> sources = {"LFO 2", "Velocity"}) {
  for (int k = 0; k < 10; ++k) tap(s, "ml_up");
  for (int k = 0; k < 10; ++k) {
    if (int r = mlRowOf(s, target, sources)) return r;
    tap(s, "ml_down");
  }
  return 0;
}
void testModList(void *s) {
  const int lfo2 = 18, velocity = 1;
  const int pitch = P_MM_OSC_PITCH - P_MM_FIRST + 1, cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1;
  mpcUndo.clear(), mpcRedo.clear();
  int before = mlCount(s);
  CHECK(get(s, "ml_ask") == "0", "CLEAR ALL's question up at start");
  // NEW: the MOD page's list starts pick mode; the target is tapped on another page (here: Cutoff, then Pitch)
  mpc_engine_popup(s, "mod_pick_src_5", 1);
  mpcSeti(s, "mod_pick_src_5", lfo2);
  mpc_engine_popup(s, "mod_pick_src_5", 0);
  reportedKeys(s, 2);
  CHECK(get(s, "mod_mode") == "1" && get(s, "mod_bar_ml") == "LFO 2: tap a control on another page",
        "NEW: mode %s, the MOD page's bar %s", get(s, "mod_mode").c_str(), get(s, "mod_bar_ml").c_str());
  // the pending row: first, selected, no depth; its source list changes the active source
  CHECK(get(s, "ml_pending") == "1" && get(s, "ml_num_1") == "+" && get(s, "ml_tgt_1") == "tap a control" &&
        get(s, "ml_src_1_display") == "LFO 2" && get(s, "ml_sel") == "0" && get(s, "ml_depth_1_display") == "",
        "the pending row: %s %s | %s | %s, sel %s", get(s, "ml_pending").c_str(), get(s, "ml_num_1").c_str(),
        get(s, "ml_src_1_display").c_str(), get(s, "ml_tgt_1").c_str(), get(s, "ml_sel").c_str());
  CHECK(get(s, "ml_num_2") == (before ? "1" : ""), "the row after the pending one: %s", get(s, "ml_num_2").c_str());
  mpcSeti(s, "ml_src_1", velocity);
  reportedKeys(s, 2);
  CHECK(get(s, "mod_bar") == "Velocity: tap a control" && get(s, "ml_src_1_display") == "Velocity",
        "the pending row's source: %s", get(s, "mod_bar").c_str());
  mpcSeti(s, "ml_src_1", lfo2);
  reportedKeys(s, 2);
  mpcSeti(s, "mod_pick", cutoff), reportedKeys(s, 130);
  int rsel = atoi(get(s, "ml_sel").c_str()) + 1;
  CHECK(get(s, "ml_pending") == "0" && get(s, ("ml_tgt_" + std::to_string(rsel)).c_str()) == "Filter 1 Cutoff" &&
        get(s, ("ml_src_" + std::to_string(rsel) + "_display").c_str()) == "LFO 2",
        "the pending row made: pending %s, row %d selected: %s", get(s, "ml_pending").c_str(), rsel,
        get(s, ("ml_tgt_" + std::to_string(rsel)).c_str()).c_str());
  mpcSeti(s, "mod_pick", pitch), reportedKeys(s, 130);
  ptap(s, "mod_done");
  CHECK(mlCount(s) == before + 2, "NEW made %d routings, not 2", mlCount(s) - before);
  int rc = mlFind(s, "Cutoff"), nc = atoi(get(s, ("ml_num_" + std::to_string(rc)).c_str()).c_str());
  int rp = mlFind(s, "Pitch"), np = atoi(get(s, ("ml_num_" + std::to_string(rp)).c_str()).c_str());
  CHECK(rp > 0 && rc > 0 && nc > np, "rows by target: Pitch %d, Cutoff %d", np, nc);
  std::string rs = std::to_string(rp);
  CHECK(get(s, ("ml_src_" + rs + "_display").c_str()) == "LFO 2", "row %d's source: %s", rp,
        get(s, ("ml_src_" + rs + "_display").c_str()).c_str());
  // depth in place: through 0 the routing stays (silent), as DEPTH's
  std::string dk = "ml_depth_" + rs;
  setf(s, dk.c_str(), -0.5);
  CHECK(fabs(atof(get(s, dk.c_str()).c_str()) + 0.5) < 1e-3 && get(s, (dk + "_display").c_str()) == "-50.0 %",
        "row depth -0.5 reads %s (%s)", get(s, dk.c_str()).c_str(), get(s, (dk + "_display").c_str()).c_str());
  CHECK(get(s, "ml_sel") == std::to_string(rp - 1), "a depth touch didn't select row %d: %s", rp,
        get(s, "ml_sel").c_str());
  setf(s, dk.c_str(), 0.0);
  CHECK(mlRowOf(s, "Pitch") == rp && get(s, (dk + "_display").c_str()) == "+0.0 %", "row depth 0 removed the routing");
  setf(s, dk.c_str(), -0.5);
  // the source in place: Velocity instead, the same depth; the value rests (reported), UNDO puts LFO 2 back
  mpcSeti(s, ("ml_src_" + rs).c_str(), velocity);
  auto rep = reportedKeys(s, 2);
  rp = mlRowOf(s, "Pitch"), rs = std::to_string(rp), dk = "ml_depth_" + rs;
  CHECK(get(s, ("ml_src_" + rs + "_display").c_str()) == "Velocity" && fabs(atof(get(s, dk.c_str()).c_str()) + 0.5) < 1e-3,
        "re-routed: %s at %s", get(s, ("ml_src_" + rs + "_display").c_str()).c_str(), get(s, dk.c_str()).c_str());
  CHECK(has(rep, ("ml_src_" + rs).c_str()) && get(s, ("ml_src_" + rs).c_str()) != std::to_string(velocity),
        "the source list's value didn't go to a rest: %s", get(s, ("ml_src_" + rs).c_str()).c_str());
  CHECK(mpcUndoPress(s), "UNDO of a source pick sent nothing");
  rp = mlRowOf(s, "Pitch"), rs = std::to_string(rp);
  CHECK(get(s, ("ml_src_" + rs + "_display").c_str()) == "LFO 2", "UNDO of the source: %s",
        get(s, ("ml_src_" + rs + "_display").c_str()).c_str());
  CHECK(mpcRedoPress(s) && get(s, ("ml_src_" + rs + "_display").c_str()) == "Velocity", "REDO of the source: %s",
        get(s, ("ml_src_" + rs + "_display").c_str()).c_str());
  // CLEAR: the selected row
  rc = mlFind(s, "Cutoff");
  seti(s, "ml_sel", rc - 1);
  ptap(s, "ml_clear");
  CHECK(mlFind(s, "Cutoff") == 0 && mlCount(s) == before + 1 && get(s, "ml_info") == "Removed LFO 2 > " +
        std::string("Filter 1 Cutoff"), "CLEAR: %d routings, %s", mlCount(s), get(s, "ml_info").c_str());
  CHECK(mpcUndoPress(s) && mlFind(s, "Cutoff") > 0, "UNDO of CLEAR left Cutoff out");
  // CLEAR ALL asks; CANCEL leaves them, YES removes them all, UNDO puts them back
  int all = mlCount(s);
  ptap(s, "ml_clear_all");
  CHECK(get(s, "ml_ask") == "1" && get(s, "ml_info") == "Clear all " + std::to_string(all) + " routings?",
        "CLEAR ALL's question: %s %s", get(s, "ml_ask").c_str(), get(s, "ml_info").c_str());
  ptap(s, "ml_no");
  CHECK(get(s, "ml_ask") == "0" && mlCount(s) == all, "CANCEL: ask %s, %d routings", get(s, "ml_ask").c_str(), mlCount(s));
  ptap(s, "ml_yes");                                          // not asked: nothing
  CHECK(mlCount(s) == all, "YES unasked removed routings");
  ptap(s, "ml_clear_all");
  ptap(s, "ml_yes");
  CHECK(mlCount(s) == 0 && get(s, "ml_pos") == "none" && get(s, "ml_row_1") == "0", "YES left %d routings", mlCount(s));
  CHECK(mpcUndoPress(s) && mlCount(s) == all && get(s, "ml_ask") == "1", "UNDO of YES: %d routings, ask %s",
        mlCount(s), get(s, "ml_ask").c_str());
  ptap(s, "ml_no");
  // more routings than rows: DOWN shows the next page, the selection moves into it; UP back
  mpc_engine_popup(s, "mod_pick_src_5", 1);
  mpcSeti(s, "mod_pick_src_5", lfo2);
  mpc_engine_popup(s, "mod_pick_src_5", 0);
  for (int k = 0; k < 7; ++k) mpcSeti(s, "mod_pick", P_MM_OSC_P1 - P_MM_FIRST + 1 + k), reportedKeys(s, 130);
  ptap(s, "mod_done");
  int n = mlCount(s);
  CHECK(n > ML_ROWS, "%d routings, not more than a page", n);
  CHECK(get(s, "ml_pos") == "1-" + std::to_string(ML_ROWS) + " / " + std::to_string(n), "first page: %s",
        get(s, "ml_pos").c_str());
  tap(s, "ml_down");
  CHECK(get(s, "ml_pos").find(std::to_string(ML_ROWS + 1) + "-") == 0 && get(s, "ml_sel") == "0" &&
        get(s, "ml_num_1") == std::to_string(ML_ROWS + 1), "DOWN: %s, selected %s, row 1 is %s", get(s, "ml_pos").c_str(),
        get(s, "ml_sel").c_str(), get(s, "ml_num_1").c_str());
  const int last = (n - 1) / ML_ROWS * ML_ROWS + 1;           // the last page's first number
  for (int k = 0; k < 10; ++k) tap(s, "ml_down");             // past the last page: it stays
  const int shown = n - last + 1;                              // the rows the last page fills; the rest are hidden
  CHECK(get(s, "ml_pos") == std::to_string(last) + "-" + std::to_string(n) + " / " + std::to_string(n) &&
        get(s, ("ml_row_" + std::to_string(shown)).c_str()) == "1" &&
        (shown == ML_ROWS || get(s, ("ml_row_" + std::to_string(shown + 1)).c_str()) == "0"),
        "DOWN to the end: %s", get(s, "ml_pos").c_str());
  tap(s, "ml_up");
  CHECK(get(s, "ml_pos").find(std::to_string(last - ML_ROWS) + "-") == 0, "UP: %s", get(s, "ml_pos").c_str());
  for (int k = 0; k < 10; ++k) tap(s, "ml_up");
  CHECK(get(s, "ml_pos").find("1-") == 0, "UP to the top: %s", get(s, "ml_pos").c_str());
  // a host write to a display-only one (MPC's echo) changes nothing
  echo(s, "ml_row_1"), echo(s, "ml_ask");
  CHECK(mlCount(s) == n, "an echo changed the list");
  ptap(s, "ml_clear_all");
  ptap(s, "ml_yes");
  CHECK(mlCount(s) == 0, "the list isn't empty after CLEAR ALL: %d", mlCount(s));
  printf("ok   MOD list: NEW, rows by target, depth and source in place (UNDO/REDO), CLEAR, CLEAR ALL asks (UNDO), "
         "%d routings paged by %d\n", n, ML_ROWS);
}

// The OSC page's waveform (wf_1..wf_128): blocks as the wrapper runs them, each followed by mpc_engine_changed()
// until it says none is left (main() sets display.conf's interval to 2 ms, so a change is drawn at once). Returns the
// values reported; *maxPerBlock the most in one block, *order false when the beam went backwards within a block (it
// goes round: one wrap to the left edge is allowed).
// The VOICE / PATCH pop-over: opened and closed from its corner, its sub-pages; the browser's three lists (SOURCE,
// TYPE, patches): a touch on a row (it selects), on a column's title (the wheel's column, nothing else), the data wheel
// stepping the selection of that column (pb_nav, the pads' shared value; MPC's read-back plus 0.01 a click), a drag
// (pb_nav moving right after a touch: the rows scroll, the touch's selection is taken back), the scroll bars, paging, a
// patch loading once the selection rests (or on a push of the wheel), REVERT; grouped by source, the search with the
// keyboard, OPTIONS
std::string row(void *s, char x, int r) { return get(s, ("pb" + std::string(1, x) + "_" + std::to_string(r)).c_str()); }
std::string rowKey(char x, const char *what, int r) { return "pb" + std::string(1, x) + "_" + what + "_" + std::to_string(r); }
int rowOf(void *s, char x, const std::string &text) {
  for (int r = 1; r <= PB_ROWS; ++r)
    if (row(s, x, r) == text) return r;
  return 0;
}
void touchRow(void *s, char x, int r) { tap(s, rowKey(x, "tap", r).c_str()); }
void nav(void *s, double d) {                  // a move of pb_nav from what MPC read back
  setf(s, "pb_nav", atof(get(s, "pb_nav").c_str()) + d);
  reportedKeys(s, 1);
}
void wheel(void *s, int clicks) {
  for (int i = 0; i < abs(clicks); ++i) nav(s, clicks > 0 ? 0.01 : -0.01);
}
void drag(void *s, double d, int moves) {      // a finger's drag: a move of pb_nav each 20 ms
  for (int i = 0; i < moves; ++i) render(s, 44100 / 50), nav(s, d);
}
void settle(void *s) { render(s, 44100 * 6 / 10); }   // past a touch: pb_nav's next move is the wheel's
int kbKey(const char *name) {
  static const char *keys[] = KB_KEYS;
  for (int i = 0; i < KB_KEY_COUNT; ++i)
    if (!strcmp(keys[i], name)) return i + 1;
  return 0;
}
void type(void *s, const char *text) {
  for (const char *c = text; *c; ++c) {
    char k[2] = {(char)toupper((unsigned char)*c), 0};
    seti(s, "kb_key", kbKey(*c == ' ' ? "SPACE" : k));
    reportedKeys(s, 1);
  }
}
int kind(void *s, int r) { return atoi(get(s, ("pbp_kind_" + std::to_string(r)).c_str()).c_str()); }
void testPopover(void *s) {
  CHECK(get(s, "vp_view") == "0" && get(s, "vp_shown") == "0", "pop-over: closed at first");
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "1" && get(s, "vp_shown") == "1", "pop-over: open on BROWSE (%s)", get(s, "vp_view").c_str());
  seti(s, "vp_page", 1);
  CHECK(get(s, "vp_view") == "2", "pop-over: VOICE (%s)", get(s, "vp_view").c_str());
  tap(s, "vp_close");
  CHECK(get(s, "vp_view") == "0", "pop-over: CLOSE");
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "2", "pop-over: opens on the sub-page last shown");
  seti(s, "vp_page", 0);
  CHECK(get(s, "pb_focus") == "0", "browser: no column framed before a touch (%s)", get(s, "pb_focus").c_str());
  // the lists open on the browsed patch's source and type
  CHECK(row(s, 's', 1) == "All" && row(s, 's', 2) == "Factory", "browser: sources %s, %s", row(s, 's', 1).c_str(),
        row(s, 's', 2).c_str());
  // SOURCE: Factory; TYPE: Leads
  int r = rowOf(s, 's', "Factory");
  CHECK(r > 0, "browser: Factory in SOURCE");
  touchRow(s, 's', r);
  CHECK(get(s, "pbs_sel") == std::to_string(r) && get(s, "pb_focus") == "1", "browser: Factory selected (%s, focus %s)",
        get(s, "pbs_sel").c_str(), get(s, "pb_focus").c_str());
  CHECK(row(s, 't', 1) == "All", "browser: TYPE starts with All");
  tap(s, "pbt_dn");
  CHECK(get(s, "pb_focus") == "2", "browser: DOWN gives its column the wheel");
  tap(s, "pbt_up");
  for (int i = 0; i < 6 && !rowOf(s, 't', "Leads"); ++i) tap(s, "pbt_dn");
  r = rowOf(s, 't', "Leads");
  CHECK(r > 0, "browser: Leads in Factory's types");
  touchRow(s, 't', r);
  CHECK(get(s, "pb_pos") == "131", "browser: Factory Leads are 131 (%s)", get(s, "pb_pos").c_str());
  CHECK(kind(s, 1) == 0 && get(s, "pbp_info_1").empty(), "browser: one source and type: no titles, no info (%d, %s)",
        kind(s, 1), get(s, "pbp_info_1").c_str());
  // the list from its top (the scroll bar to the top), a touch on row 2: it loads once it rests
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  std::string first[PB_ROWS + 1];
  for (int i = 1; i <= PB_ROWS; ++i) first[i] = row(s, 'p', i);
  std::string name = row(s, 'p', 2), before = get(s, "patch_name");
  touchRow(s, 'p', 2);
  CHECK(get(s, "pbp_sel") == "2" && get(s, "pb_focus") == "3", "browser: row 2 selected (%s)", get(s, "pbp_sel").c_str());
  CHECK(get(s, "patch_name") == before, "browser: nothing loaded before the selection rests");
  render(s, 44100 / 2);
  waitLoaded(s);
  CHECK(get(s, "patch_name") == name, "browser: %s loaded (%s)", name.c_str(), get(s, "patch_name").c_str());
  CHECK(get(s, "vp_back") == "1", "browser: REVERT shown after a load");
  // the wheel: rows 3..7, then past row 7: the list scrolls, the selection stays on the last row
  settle(s);
  wheel(s, 5);
  CHECK(get(s, "pbp_sel") == "7" && row(s, 'p', 7) == first[7], "browser: the wheel to row 7 (%s)", get(s, "pbp_sel").c_str());
  wheel(s, 1);
  CHECK(get(s, "pbp_sel") == "7" && row(s, 'p', 6) == first[7], "browser: the wheel past the last row scrolls (%s)",
        get(s, "pbp_sel").c_str());
  std::string eighth = row(s, 'p', 7);
  echo(s, "pb_nav");                             // MPC's echo of the value reported: nothing
  echo(s, "pbp_sel");
  CHECK(row(s, 'p', 7) == eighth && get(s, "pbp_sel") == "7", "browser: an echo moves nothing");
  wheel(s, -7);
  CHECK(get(s, "pbp_sel") == "1" && row(s, 'p', 1) == first[1], "browser: the wheel back to the first row (%s, %s)",
        get(s, "pbp_sel").c_str(), row(s, 'p', 1).c_str());
  nav(s, 0.02);                                  // a fast click: two rows
  CHECK(get(s, "pbp_sel") == "3", "browser: a fast wheel click steps two (%s)", get(s, "pbp_sel").c_str());
  nav(s, -0.02);
  render(s, 44100 / 2);
  waitLoaded(s);
  CHECK(get(s, "patch_name") == first[1], "browser: only where the wheel stopped loads (%s)", get(s, "patch_name").c_str());
  // a drag: a touch on row 4 and the finger moving up at once (a move each 20 ms): the rows scroll, more than one
  // per move's units as a slow drag would, row 4 isn't selected after all; pb_nav stays where MPC dragged it while
  // the finger is down
  touchRow(s, 'p', 4);
  CHECK(get(s, "pbp_sel") == "4", "browser: the drag's touch selects at first");
  double nav0 = atof(get(s, "pb_nav").c_str());
  drag(s, 0.03, 5);
  int k = 0;
  while (k < PB_ROWS && row(s, 'p', 1) != first[k + 1]) ++k;
  CHECK(k >= 2 && k < PB_ROWS && get(s, "pbp_sel") == "0", "browser: the drag scrolls %d rows, takes the touch's "
        "selection back (lit %s)", k, get(s, "pbp_sel").c_str());
  CHECK(fabs(atof(get(s, "pb_nav").c_str()) - nav0 - 0.15) < 0.001, "browser: pb_nav as dragged while the finger is down (%s)",
        get(s, "pb_nav").c_str());
  // the finger lets go: pb_nav back to the middle, the list glides on and stops; should MPC keep its own value, its
  // next move is still the drag's (no selection, as the wheel would make)
  std::string atRelease = row(s, 'p', 1);
  render(s, 44100 * 3 / 10);
  CHECK(get(s, "pb_nav") == "0.500000", "browser: pb_nav to the middle once the finger let go (%s)",
        get(s, "pb_nav").c_str());
  CHECK(row(s, 'p', 1) != atRelease, "browser: the list glides on after a fast drag (%s)", row(s, 'p', 1).c_str());
  setf(s, "pb_nav", nav0 + 0.18);
  reportedKeys(s, 1);
  CHECK(get(s, "pbp_sel") == "0", "browser: a move from MPC's own value is the drag's (lit %s)", get(s, "pbp_sel").c_str());
  render(s, 44100 * 2);
  std::string glided = row(s, 'p', 1);
  render(s, 44100 / 2);
  CHECK(row(s, 'p', 1) == glided, "browser: the glide stops");
  CHECK(get(s, "patch_name") == first[1], "browser: the dragged-over row didn't load (%s)", get(s, "patch_name").c_str());
  // a touch on a gliding list stops it and selects nothing
  tap(s, "pbp_head");
  drag(s, 0.03, 5);
  render(s, 44100 / 10);
  touchRow(s, 'p', 3);
  glided = row(s, 'p', 1);
  render(s, 44100);
  CHECK(row(s, 'p', 1) == glided && get(s, "pbp_sel") != "3", "browser: a touch stops the glide, selects nothing (%s)",
        get(s, "pbp_sel").c_str());
  // a long drag (from the title: nothing selected) has pb_nav's half range: it scrolls the whole page
  settle(s);
  setf(s, "pbp_bar", 0.9999);
  tap(s, "pbp_head");
  drag(s, 0.033, 15);
  int r6 = rowOf(s, 'p', first[6]);
  CHECK(r6 <= 1, "browser: a long drag scrolls 5 rows or more (row 6 at %d)", r6);
  settle(s);
  setf(s, "pbp_bar", 0.9999);
  CHECK(row(s, 'p', 1) == first[1] && get(s, "pbp_sel") == "1", "browser: dragged back (%s)", row(s, 'p', 1).c_str());
  settle(s);
  // a column's title: the wheel's column, nothing selected; a push of the wheel hands it to the next column
  std::string srcSel = get(s, "pbs_sel");
  tap(s, "pbs_head");
  CHECK(get(s, "pb_focus") == "1" && get(s, "pbs_sel") == srcSel, "browser: SOURCE's title gives it the wheel (%s)",
        get(s, "pb_focus").c_str());
  settle(s);
  wheel(s, 1);
  CHECK(get(s, "pbs_sel") == std::to_string(atoi(srcSel.c_str()) + 1), "browser: the wheel steps SOURCE (%s)",
        get(s, "pbs_sel").c_str());
  wheel(s, -1);
  CHECK(get(s, "pbs_sel") == srcSel && get(s, "pb_pos") == "131", "browser: back to Factory, Leads still chosen (%s, %s)",
        get(s, "pbs_sel").c_str(), get(s, "pb_pos").c_str());
  tap(s, "pb_push");
  CHECK(get(s, "pb_focus") == "2", "browser: a push hands the wheel to TYPE (%s)", get(s, "pb_focus").c_str());
  tap(s, "pb_push");
  CHECK(get(s, "pb_focus") == "3", "browser: ... and to the patches (%s)", get(s, "pb_focus").c_str());
  wheel(s, 1);
  tap(s, "pb_push");                             // loads at once
  render(s, 256);
  waitLoaded(s);
  CHECK(get(s, "patch_name") == first[2], "browser: a push loads the selected patch at once (%s)",
        get(s, "patch_name").c_str());
  // the scroll bars: to the bottom, the end of the list; SOURCE's too; one that fits has none
  // (the thumb: 7 of 131 rows, its top and end frames two edge positions apart at least)
  CHECK(atof(get(s, "pbp_bar_end").c_str()) > 0 &&
        atof(get(s, "pbp_bar").c_str()) > atof(get(s, "pbp_bar_end").c_str()), "browser: the thumb (%s .. %s)",
        get(s, "pbp_bar").c_str(), get(s, "pbp_bar_end").c_str());
  setf(s, "pbp_bar", 0.0);
  std::string last = row(s, 'p', PB_ROWS);
  CHECK(fabs(atof(get(s, "pbp_bar_end").c_str()) - 1.0) < 1e-4 && !last.empty(),
        "browser: the scroll bar at the bottom: its end there (%s)", get(s, "pbp_bar_end").c_str());
  tap(s, "pbp_dn");
  CHECK(last == row(s, 'p', PB_ROWS), "browser: the scroll bar had the end of the list: DOWN stays");
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(row(s, 'p', 1) == first[1], "browser: the scroll bar to the top (%s)", row(s, 'p', 1).c_str());
  CHECK(get(s, "pbt_bar") == "0.000000" || atof(get(s, "pbt_bar").c_str()) > 0, "browser: TYPE's bar answers");
  // SOURCE All with Leads: grouped by source, a title row before each source's patches, the wheel over the titles
  setf(s, "pbs_bar", 0.9999);   // (a drag to the top)
  touchRow(s, 's', 1);
  CHECK(atoi(get(s, "pb_pos").c_str()) > 131, "browser: All sources' Leads (%s)", get(s, "pb_pos").c_str());
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(kind(s, 1) == 1 && get(s, "pbp_head_1").find("Factory") == 0 && row(s, 'p', 1).empty(),
        "browser: the first row is Factory's title (%d, %s)", kind(s, 1), get(s, "pbp_head_1").c_str());
  // the whole list, a page at a time (the last page overlaps the one before: its rows already seen are skipped): the
  // titles' counts add up to the patches
  auto page = [&](std::vector<std::string> &rows) {
    rows.clear();
    for (int i = 1; i <= PB_ROWS; ++i)
      rows.push_back(std::to_string(kind(s, i)) + "|" + get(s, ("pbp_head_" + std::to_string(i)).c_str()) + "|" +
                     row(s, 'p', i) + "|" + get(s, ("pbp_info_" + std::to_string(i)).c_str()));
  };
  int titles = 0, sum = 0;
  std::vector<std::string> prev, cur;
  page(cur);
  for (int guard = 0; guard < 1000; ++guard) {
    int skip = 0;                              // rows of this page the last one showed
    if (!prev.empty())
      for (int k = PB_ROWS; k > 0 && !skip; --k)
        if (std::equal(prev.end() - k, prev.end(), cur.begin())) skip = k;
    if (!prev.empty() && skip == PB_ROWS) break;   // DOWN at the end: the same rows
    for (int i = skip; i < PB_ROWS; ++i)
      if (cur[i][0] == '1') {
        std::string h = cur[i].substr(2, cur[i].find('|', 2) - 2);
        ++titles, sum += atoi(h.c_str() + h.rfind(' ') + 1);
      }
    prev = cur;
    tap(s, "pbp_dn");
    page(cur);
  }
  CHECK(titles > 5 && sum == atoi(get(s, "pb_pos").c_str()), "browser: %d titles counting %d of %s patches", titles, sum,
        get(s, "pb_pos").c_str());
  CHECK(kind(s, PB_ROWS) == 3, "browser: the list's last row closes its box (%d)", kind(s, PB_ROWS));
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  touchRow(s, 'p', 2);
  settle(s);
  bool onTitle = false;
  for (int i = 0; i < 40; ++i) {
    wheel(s, 1);
    int lit = atoi(get(s, "pbp_sel").c_str());
    if (lit < 1 || kind(s, lit) == 1) onTitle = true;
  }
  CHECK(!onTitle, "browser: the wheel stepped onto a title");
  // OPTIONS: the panel; group by source off: no titles, the source on each row
  tap(s, "pb_opts_tap");
  CHECK(get(s, "pb_opts") == "1", "browser: OPTIONS shows its panel");
  seti(s, "pb_group", 0);
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(kind(s, 1) == 0 && !row(s, 'p', 1).empty() && !get(s, "pbp_info_1").empty() &&
        get(s, "pbp_info_1").find(',') == std::string::npos,
        "browser: ungrouped, the source on the row, not the type (%d, %s)", kind(s, 1), get(s, "pbp_info_1").c_str());
  CHECK(exists(std::string(get(s, "test_user_dir")) + "/browser.conf"), "browser: OPTIONS kept in browser.conf");
  touchRow(s, 'p', 1);
  CHECK(get(s, "pb_opts") == "0", "browser: a touch elsewhere closes OPTIONS");
  seti(s, "pb_group", 1);
  // OPTIONS: no macro knobs, two rows more (rows 8 and 9, their taps and kinds); back on, rows 8 and 9 empty
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  std::string row8 = row(s, 'p', PB_ROWS + 1);
  CHECK(row8.empty() && get(s, "pbp_kind_8") == "0", "browser: with the macros, no row 8 (%s)", row8.c_str());
  seti(s, "pb_macros", 0);
  int r9 = PB_ROWS + 1;                          // (a patch's row of the two: grouped, either can be a source's title)
  if (kind(s, r9) == 1) ++r9;
  CHECK(kind(s, 1) == 1 && (!row(s, 'p', PB_ROWS_MAX).empty() || !get(s, "pbp_head_9").empty()) &&
        !row(s, 'p', r9).empty(), "browser: without the macros, rows 8 and 9 (%s, %s)", row(s, 'p', PB_ROWS + 1).c_str(),
        row(s, 'p', PB_ROWS_MAX).c_str());
  auto line = [&](int r) { return row(s, 'p', r) + "|" + get(s, ("pbp_head_" + std::to_string(r)).c_str()); };
  std::set<std::string> page1;
  for (int r = 1; r <= PB_ROWS_MAX; ++r) page1.insert(line(r));
  tap(s, ("pbp_tap_" + std::to_string(r9)).c_str());
  settle(s);
  CHECK(get(s, "pbp_sel") == std::to_string(r9), "browser: a tap on row %d selects it (%s)", r9,
        get(s, "pbp_sel").c_str());
  tap(s, "pbp_dn");
  CHECK(!page1.count(line(1)) && !page1.count(line(PB_ROWS_MAX)), "browser: DOWN a page of 9 rows (%s)",
        line(1).c_str());
  seti(s, "pb_macros", 1);
  CHECK(row(s, 'p', PB_ROWS + 1).empty() && get(s, "pb_macros") == "1", "browser: the macros back, no row 8");
  // the search: the keyboard over BROWSE, the list following the typing (TYPE All: the four Clarinets)
  setf(s, "pbt_bar", 0.9999);   // (a drag to the top)
  touchRow(s, 't', 1);
  CHECK(get(s, "pb_find_state") == "1", "search: the field empty (%s)", get(s, "pb_find_state").c_str());
  tap(s, "pb_find_open");
  CHECK(get(s, "vp_view") == "3" && get(s, "kb_shift") == "1" && get(s, "pb_find_state") == "0",
        "search: the keyboard shown (%s)", get(s, "vp_view").c_str());
  type(s, "clarinet");                           // (4 Clarinets, 2 Bass Clarinets, 2 Closeup Clarinets)
  CHECK(get(s, "kb_text") == "clarinet|" && get(s, "pb_pos") == "8" && get(s, "kb_info") == "8 patches found",
        "search: %s finds %s (%s)", get(s, "kb_text").c_str(), get(s, "pb_pos").c_str(), get(s, "kb_info").c_str());
  CHECK(get(s, "kb_key") == "0", "search: the key reported back");
  seti(s, "kb_key", kbKey("DEL"));
  CHECK(get(s, "kb_text") == "clarine|", "search: DEL (%s)", get(s, "kb_text").c_str());
  seti(s, "kb_key", kbKey("DONE"));
  CHECK(get(s, "vp_view") == "1" && get(s, "pb_find") == "clarine" && get(s, "pb_find_state") == "2",
        "search: DONE, back to the lists (%s)", get(s, "vp_view").c_str());
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(kind(s, 1) == 1 && kind(s, 2) == 3 && row(s, 'p', 2) == "Clarinet" && get(s, "pbp_info_2") == "Winds",
        "search: grouped, each Clarinet its source's (%d %d %s, %s)", kind(s, 1), kind(s, 2), row(s, 'p', 2).c_str(),
        get(s, "pbp_info_2").c_str());
  tap(s, "pb_find_open");
  seti(s, "kb_key", kbKey("CLEAR"));
  seti(s, "kb_key", kbKey("SHIFT"));
  type(s, "zq");
  CHECK(get(s, "kb_text") == "Zq|" && get(s, "kb_info") == "No patch found" && row(s, 'p', 1).find("No patch") == 0,
        "search: SHIFT for one letter, nothing found (%s, %s, %s)", get(s, "kb_text").c_str(), get(s, "kb_info").c_str(),
        row(s, 'p', 1).c_str());
  seti(s, "vp_page", 0);                         // the BROWSE tab: the keyboard closes
  CHECK(get(s, "vp_view") == "1", "search: the tab closes the keyboard");
  tap(s, "pb_find_clear");
  CHECK(get(s, "pb_find_state") == "1" && atoi(get(s, "pb_pos").c_str()) > 1000, "search: X clears it (%s)",
        get(s, "pb_pos").c_str());
  // REVERT: the sound from before the first load
  tap(s, "vp_revert");
  CHECK(get(s, "patch_name") == before, "browser: REVERT back to %s (%s)", before.c_str(), get(s, "patch_name").c_str());
  CHECK(get(s, "vp_back") == "0", "browser: REVERT once");
  int rs = atoi(get(s, "pbp_sel").c_str());      // the list on the reverted patch, or none lit: not the one tried first
  CHECK(rs < 1 || rs > PB_ROWS || row(s, 'p', rs) == before, "browser: after REVERT row %d (%s) is lit, not %s", rs,
        rs >= 1 && rs <= PB_ROWS ? row(s, 'p', rs).c_str() : "", before.c_str());
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "0" && get(s, "pb_focus") == "0" && get(s, "pbp_sel") == "0",
        "pop-over: the corner closes it (nothing of BROWSE shown)");
  printf("ok   the VOICE / PATCH pop-over: touch, wheel, drag, scroll bars, groups, search, OPTIONS\n");
}

// The wavetable browser (the pop-over's Tables view, the OSC page's): the OSC page's name and folder pads and the data
// wheel (wt_nav), BROWSE, the lists filled with the wavetables (SOURCE, FOLDER, the tables) on the patch browser's
// parameters, a table loading into the selected oscillator once the selection rests (a Classic one becomes Wavetable),
// the selection following OSC 1 / 2, the search, the parameters' names, REVERT, and the patch browser afterwards
void wtWheel(void *s, int clicks) {
  for (int i = 0; i < abs(clicks); ++i) {
    setf(s, "wt_nav", atof(get(s, "wt_nav").c_str()) + (clicks > 0 ? 0.01 : -0.01));
    render(s, 256);
  }
}
void testWavetableBrowser(void *s) {
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 0);                        // Classic: no table shown, the wheel steps nothing
  render(s, 512);
  tap(s, "wt_tap");
  settle(s);
  wtWheel(s, 1);
  CHECK(get(s, "wt_name") == "Classic", "wt wheel: a Classic oscillator's table doesn't step (%s)", get(s, "wt_name").c_str());
  seti(s, "osc_type", 2);                        // Wavetable
  render(s, 512);
  int pos0 = atoi(get(s, "wt").c_str());
  std::string name0 = get(s, "wt_name"), folder0 = get(s, "wt_folder");
  tap(s, "wt_tap");
  settle(s);
  wtWheel(s, 1);
  CHECK(atoi(get(s, "wt").c_str()) == pos0 + 1 && get(s, "wt_name") != name0, "wt wheel: the next table (%s, %s)",
        get(s, "wt").c_str(), get(s, "wt_name").c_str());
  wtWheel(s, -1);
  CHECK(atoi(get(s, "wt").c_str()) == pos0 && get(s, "wt_name") == name0, "wt wheel: back (%s)", get(s, "wt_name").c_str());
  tap(s, "wt_cat_tap");
  settle(s);
  wtWheel(s, 1);
  CHECK(get(s, "wt_folder") != folder0, "wt wheel: the next folder (%s)", get(s, "wt_folder").c_str());
  wtWheel(s, -1);
  // a drag on the name: a step for each 1 / WT_DRAG_STEPS of wt_nav; wt_nav back to the middle once it ends
  seti(s, "wt", pos0);
  render(s, 512);
  tap(s, "wt_tap");
  for (int i = 0; i < 5; ++i) render(s, 44100 / 50), setf(s, "wt_nav", atof(get(s, "wt_nav").c_str()) + 0.03);
  render(s, 512);
  CHECK(atoi(get(s, "wt").c_str()) == pos0 + 3, "wt drag: 3 steps (%d from %d)", atoi(get(s, "wt").c_str()), pos0);
  render(s, 44100 * 3 / 10);
  CHECK(get(s, "wt_nav") == "0.500000", "wt drag: wt_nav to the middle once the finger let go (%s)",
        get(s, "wt_nav").c_str());
  seti(s, "wt", pos0);
  render(s, 512);
  // BROWSE: the Tables view on the oscillator's table
  tap(s, "wt_browse");
  CHECK(get(s, "vp_view") == "4" && get(s, "vp_shown") == "0", "wt browser: open (view %s, shown %s)",
        get(s, "vp_view").c_str(), get(s, "vp_shown").c_str());
  CHECK(row(s, 's', 1) == "All" && row(s, 's', 2) == "Factory", "wt browser: sources %s, %s", row(s, 's', 1).c_str(),
        row(s, 's', 2).c_str());
  int lit = atoi(get(s, "pbp_sel").c_str());
  CHECK(lit > 0 && row(s, 'p', lit) == name0, "wt browser: opens on %s (row %d: %s)", name0.c_str(), lit,
        lit > 0 ? row(s, 'p', lit).c_str() : "");
  CHECK(get(s, "osc_pname_1") == "Morph", "wt browser: the first knob's name (%s)", get(s, "osc_pname_1").c_str());
  // SOURCE Factory, FOLDER Basic: its 13 tables
  int r = rowOf(s, 's', "Factory");
  touchRow(s, 's', r);
  r = rowOf(s, 't', "Basic");
  CHECK(r > 0, "wt browser: Basic in Factory's folders");
  touchRow(s, 't', r);
  CHECK(get(s, "pb_pos") == "13", "wt browser: Factory Basic has 13 tables (%s)", get(s, "pb_pos").c_str());
  setf(s, "pbp_bar", 0.9999);
  std::string pick = row(s, 'p', 3);
  touchRow(s, 'p', 3);
  CHECK(get(s, "pbp_sel") == "3" && get(s, "wt_name") != pick, "wt browser: row 3 selected, not loaded yet (%s)",
        get(s, "wt_name").c_str());
  render(s, 44100 / 2);
  CHECK(get(s, "wt_name") == pick && get(s, "vp_back") == "1", "wt browser: %s loaded once it rests (%s, back %s)",
        pick.c_str(), get(s, "wt_name").c_str(), get(s, "vp_back").c_str());
  // the wheel down the list (the focus is on the tables): only where it stops loads
  settle(s);
  wheel(s, 2);
  std::string fifth = row(s, 'p', 5);
  CHECK(get(s, "pbp_sel") == "5" && get(s, "wt_name") == pick, "wt browser: the wheel to row 5 (%s)",
        get(s, "pbp_sel").c_str());
  render(s, 44100 / 2);
  CHECK(get(s, "wt_name") == fifth, "wt browser: row 5 loaded (%s)", get(s, "wt_name").c_str());
  // OSC 2 (Classic): its own selection; a table picked makes it a Wavetable oscillator
  seti(s, "osc_sel", 1);
  render(s, 512);
  CHECK(get(s, "wt_name") == "Classic", "wt browser: OSC 2 is Classic (%s)", get(s, "wt_name").c_str());
  CHECK(get(s, "pbp_sel") == "0" || row(s, 'p', atoi(get(s, "pbp_sel").c_str())) != fifth,
        "wt browser: OSC 2 doesn't show OSC 1's table lit");
  touchRow(s, 'p', 2);
  render(s, 44100 / 2);
  CHECK(get(s, "wt_name") == row(s, 'p', 2) && get(s, "osc_type") == "2", "wt browser: OSC 2 plays %s (%s, type %s)",
        row(s, 'p', 2).c_str(), get(s, "wt_name").c_str(), get(s, "osc_type").c_str());
  // the search: the keyboard over the browser and back
  tap(s, "pb_find_open");
  CHECK(get(s, "vp_view") == "3", "wt search: the keyboard (%s)", get(s, "vp_view").c_str());
  type(s, "sine");
  CHECK(get(s, "kb_info").find("wavetables found") != std::string::npos, "wt search: %s", get(s, "kb_info").c_str());
  seti(s, "kb_key", kbKey("DONE"));
  CHECK(get(s, "vp_view") == "4" && get(s, "pb_find") == "sine", "wt search: DONE, back to the tables (%s, %s)",
        get(s, "vp_view").c_str(), get(s, "pb_find").c_str());
  bool allSine = true;
  for (int i = 1; i <= PB_ROWS; ++i) {
    std::string t = row(s, 'p', i);
    std::string lt = t;
    for (auto &c : lt) c = (char)tolower((unsigned char)c);
    if (kind(s, i) != 1 && !t.empty() && lt.find("sine") == std::string::npos) allSine = false;
  }
  CHECK(allSine, "wt search: every table shown has sine in its name");
  tap(s, "pb_find_clear");
  // REVERT: OSC 2 Classic again, OSC 1 its first table
  tap(s, "vp_revert");
  render(s, 512);
  CHECK(get(s, "wt_name") == "Classic", "wt browser: REVERT puts OSC 2 back (%s)", get(s, "wt_name").c_str());
  seti(s, "osc_sel", 0);
  render(s, 512);
  CHECK(get(s, "wt_name") == name0, "wt browser: REVERT puts OSC 1's table back (%s)", get(s, "wt_name").c_str());
  // the corner's triangle over it (or on a page without it): the patch pop-over; CLOSE; the patches again
  tap(s, "wt_browse");
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "1" && get(s, "vp_shown") == "1", "wt browser: the triangle shows the patch pop-over (%s)",
        get(s, "vp_view").c_str());
  tap(s, "vp_close");
  tap(s, "wt_browse");
  tap(s, "vp_close");
  CHECK(get(s, "vp_view") == "0", "wt browser: CLOSE");
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "1" && get(s, "vp_shown") == "1" && atoi(get(s, "pb_pos").c_str()) > 100,
        "pop-over: the patches again after the wavetables (%s, %s)", get(s, "vp_view").c_str(), get(s, "pb_pos").c_str());
  tap(s, "vp_close");
  printf("ok   the wavetable browser: the OSC page's wheel and drag, the lists, loading, OSC 2, search, REVERT\n");
}

// modulator presets: PRESET on a control with no LFO routing (a new LFO, routed at the first load), the lists (SOURCE,
// TYPE of the LFO's kind, the presets), a load, a Step Seq one, REVERT (the routing gone too), the shared LFO's
// warning, a macro, the search, the bar's slot (browser.conf) and MORE's other button
std::string lfoBox(void *s) {                    // THE LFO's lines, joined
  std::string out;
  for (const char *k : {"mp_info", "mp_info_2", "mp_info_3", "mp_info_4"})
    if (!get(s, k).empty()) out += (out.empty() ? "" : " ") + get(s, k);
  return out;
}
// Pick mode and the pop-overs exclude each other (docs/ui: no pick mode hidden under a pop-over): either triangle in
// pick mode is DONE (its preset browser closes with it), the MOD triangle over a pop-over closes it, and the wavetable
// browser opening ends pick mode
void testPickExclusive(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  const int cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1;
  auto plate = [&](int n) { mpcSeti(s, "mod_pick", n); reportedKeys(s, 130); };
  restartPick(s, "mod_start_2");
  tap(s, "vp_open");
  CHECK(get(s, "mod_mode") == "0" && get(s, "vp_view") == "0", "the left triangle in pick mode: mode %s, view %s",
        get(s, "mod_mode").c_str(), get(s, "vp_view").c_str());
  ptap(s, "mod_start_2");
  plate(cutoff);
  tap(s, "mod_preset");
  CHECK(get(s, "vp_view") == "5", "PRESET: view %s", get(s, "vp_view").c_str());
  tap(s, "vp_open");
  CHECK(get(s, "mod_mode") == "0" && get(s, "vp_view") == "0", "the left triangle over the presets: mode %s, view %s",
        get(s, "mod_mode").c_str(), get(s, "vp_view").c_str());
  ptap(s, "mod_start_2");
  plate(cutoff);
  tap(s, "mod_preset");
  ptap(s, "mod_start_2");
  CHECK(get(s, "mod_mode") == "0" && get(s, "vp_view") == "0", "the MOD triangle over the presets: mode %s, view %s",
        get(s, "mod_mode").c_str(), get(s, "vp_view").c_str());
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "1", "the pop-over: view %s", get(s, "vp_view").c_str());
  ptap(s, "mod_start_2");
  CHECK(get(s, "mod_mode") == "1" && get(s, "vp_view") == "0", "the MOD triangle over the pop-over: mode %s, view %s",
        get(s, "mod_mode").c_str(), get(s, "vp_view").c_str());
  tap(s, "wt_browse");
  CHECK(get(s, "mod_mode") == "0" && get(s, "vp_view") == "4", "the wavetable browser in pick mode: mode %s, view %s",
        get(s, "mod_mode").c_str(), get(s, "vp_view").c_str());
  tap(s, "vp_close");
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   pick mode and the pop-overs exclude each other: either triangle is DONE (the presets close too), the MOD "
         "triangle closes the pop-over, the wavetable browser ends pick mode\n");
}

// PRESET with no control selected (MORE shows in pick mode with none too): a preset into a free LFO, which becomes
// the active source ("LFO 1: tap a control", the MOD list's pending row); a tap on a control routes it. MORE's buttons
// that would do nothing are hidden. REVERT puts the source back.
void testPresetNoControl(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  const int cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1;
  auto plate = [&](int n) { mpcSeti(s, "mod_pick", n); reportedKeys(s, 130); };
  auto shape = [&](int lfo) { seti(s, "lfo_sel", lfo); render(s, 128); return atoi(get(s, "lfo_shape").c_str()); };
  restartPick(s, "mod_start_6");                 // (nothing selected)
  ptap(s, "mod_clear_all");
  CHECK(get(s, "mod_tgt") == "0" && get(s, "mod_ask") == "1" && get(s, "mod_can_ctl") == "0" &&
        get(s, "mod_can_cc") == "0" && get(s, "mod_can_learn") == "0",
        "MORE with no control: ask %s, CONTROL %s, CC %s, LEARN %s", get(s, "mod_ask").c_str(),
        get(s, "mod_can_ctl").c_str(), get(s, "mod_can_cc").c_str(), get(s, "mod_can_learn").c_str());
  tap(s, "mod_preset_more");
  CHECK(get(s, "vp_view") == "5" && get(s, "mp_target") == "into LFO 1 (new)  >  a control you tap" &&
        lfoBox(s) == "LFO 1 modulates nothing yet: after the preset, tap a control to route it.",
        "PRESET with no control: view %s, %s | %s", get(s, "vp_view").c_str(), get(s, "mp_target").c_str(),
        lfoBox(s).c_str());
  tap(s, "pb_find_clear");                       // (the lists as the test before left them: no search, TYPE LFO)
  settle(s);
  touchRow(s, 't', rowOf(s, 't', "LFO"));
  settle(s);
  int r = rowOf(s, 'p', "Noise");
  CHECK(r > 0, "the LFO presets have Noise");
  touchRow(s, 'p', r);
  render(s, 44100 * 4 / 10);
  CHECK(shape(0) == 4, "LFO 1 is Noise (%d)", shape(0));
  tap(s, "vp_close");
  CHECK(get(s, "vp_view") == "0" && get(s, "mod_bar") == "LFO 1: tap a control" && get(s, "ml_pending") == "1" &&
        get(s, "ml_src_1_display") == "LFO 1", "after the preset: view %s, %s, pending %s (%s)",
        get(s, "vp_view").c_str(), get(s, "mod_bar").c_str(), get(s, "ml_pending").c_str(),
        get(s, "ml_src_1_display").c_str());
  plate(cutoff);
  CHECK(get(s, "mod_bar") == "LFO 1  >  Filter 1 Cutoff" && get(s, "ml_pending") == "0", "the tap routed it: %s",
        get(s, "mod_bar").c_str());
  // REVERT: the source as before (none)
  restartPick(s, "mod_start_6");
  ptap(s, "mod_clear_all");
  tap(s, "mod_preset_more");
  CHECK(get(s, "mp_target") == "into LFO 2 (new)  >  a control you tap", "the next free LFO: %s",
        get(s, "mp_target").c_str());
  touchRow(s, 'p', rowOf(s, 'p', "Noise"));
  render(s, 44100 * 4 / 10);
  tap(s, "vp_revert");
  render(s, 4410);
  tap(s, "vp_close");
  CHECK(get(s, "mod_bar") == "Tap a control" && get(s, "ml_pending") == "0", "REVERT: %s, pending %s",
        get(s, "mod_bar").c_str(), get(s, "ml_pending").c_str());
  ptap(s, "mod_done");
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   PRESET with no control: MORE without one, a free LFO, then LFO 1: tap a control (the pending row), "
         "routed by a tap, REVERT\n");
}

// FX presets (src/engine.cpp, FX presets): the FX page's PRESETS shows the view Effects on the selected slot's effect's
// presets; one selected loads into that slot once the selection rests (its type too), REVERT puts the slot back.
void testFxPresets(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  const KeyDef *ft = nullptr;
  for (const KeyDef &k : kKeys)
    if (!strcmp(k.key, "fx_type")) ft = &k;
  int delay = -1;
  for (int o = 0; o < ft->nvals; ++o)
    if (ft->vals[o] == 1) delay = o;           // (Surge's fxt_delay)
  seti(s, "fx_sel", 0);
  seti(s, "fx_type", delay);
  render(s, 512);
  auto type = [&]() { return get(s, "fx_type_display"); };
  CHECK(type() == "Delay", "A1 is a Delay (%s)", type().c_str());
  tap(s, "fx_presets");
  CHECK(get(s, "vp_view") == "6" && get(s, "fp_target") == "into A1:  Delay" && row(s, 's', 1) == "All" &&
        row(s, 's', 2) == "Factory", "PRESETS: view %s, %s, sources %s, %s", get(s, "vp_view").c_str(),
        get(s, "fp_target").c_str(), row(s, 's', 1).c_str(), row(s, 's', 2).c_str());
  int sel = atoi(get(s, "pbt_sel").c_str());
  CHECK(sel > 0 && row(s, 't', sel) == "Delay" && atoi(get(s, "pb_pos").c_str()) >= 20,
        "PRESETS opens on the Delay's presets: TYPE %s, %s presets", sel > 0 ? row(s, 't', sel).c_str() : "-",
        get(s, "pb_pos").c_str());
  CHECK(get(s, "fx_pname_1") == "Left" && get(s, "pbp_sel") == "0", "the first knob: %s; lit %s",
        get(s, "fx_pname_1").c_str(), get(s, "pbp_sel").c_str());
  // a Delay preset: the slot's parameters change, the type stays
  std::string p2 = get(s, "fx_p2"), p3 = get(s, "fx_p3");
  int first = 1;
  while (first < PB_ROWS && kind(s, first) == 1) ++first;
  std::string name = row(s, 'p', first);
  touchRow(s, 'p', first);
  render(s, 44100 * 4 / 10);
  CHECK(get(s, "vp_back") == "1" && type() == "Delay" && get(s, "pbp_sel") == std::to_string(first) &&
        (get(s, "fx_p2") != p2 || get(s, "fx_p3") != p3),
        "%s loaded: back %s, type %s, lit %s, p2 %s -> %s", name.c_str(), get(s, "vp_back").c_str(), type().c_str(),
        get(s, "pbp_sel").c_str(), p2.c_str(), get(s, "fx_p2").c_str());
  // another effect's preset: the slot's type changes with it
  settle(s);
  int r = rowOf(s, 't', "Chorus");
  CHECK(r > 0, "Chorus among the TYPE rows shown");
  touchRow(s, 't', r);
  first = 1;
  while (first < PB_ROWS && kind(s, first) == 1) ++first;
  settle(s);
  touchRow(s, 'p', first);
  render(s, 44100 * 4 / 10);
  CHECK(type() == "Chorus" && get(s, "fp_target") == "into A1:  Chorus" && !get(s, "fx_pname_1").empty(),
        "a Chorus preset: type %s, %s, knob 1 %s", type().c_str(), get(s, "fp_target").c_str(),
        get(s, "fx_pname_1").c_str());
  Audio a;                                       // (it plays)
  note(s, 60, 110);
  render(s, 22050, &a);
  note(s, 60, 0);
  render(s, 4410, &a);
  CHECK(a.peak > 0.001 && a.peak < 1.01, "the Chorus preset plays: peak %f", a.peak);
  // SAVE: the keyboard names the Chorus as a user preset; DONE writes it and selects it
  std::string loadedName = row(s, 'p', atoi(get(s, "pbp_sel").c_str()));
  tap(s, "fp_save");
  CHECK(get(s, "vp_view") == "3" && get(s, "kb_text") == loadedName + "|" &&
        get(s, "kb_info") == "DONE saves the Chorus preset", "SAVE: view %s, text %s (loaded %s), %s",
        get(s, "vp_view").c_str(), get(s, "kb_text").c_str(), loadedName.c_str(), get(s, "kb_info").c_str());
  int listed = atoi(get(s, "pb_pos").c_str());
  seti(s, "kb_key", kbKey("CLEAR"));
  reportedKeys(s, 1);
  CHECK(get(s, "kb_info") == "Name the Chorus preset", "SAVE, no name: %s", get(s, "kb_info").c_str());
  ::type(s, "sxxl test chorus");
  CHECK(atoi(get(s, "pb_pos").c_str()) == listed, "SAVE's typing doesn't search: %s", get(s, "pb_pos").c_str());
  seti(s, "kb_key", kbKey("DONE"));
  reportedKeys(s, 1);
  std::string fxDir = get(s, "test_user_dir") + "/FX Presets";
  bool written = system(("find \"" + fxDir + "\" -name 'sxxl test chorus.srgfx' | grep -q .").c_str()) == 0;
  int lit = atoi(get(s, "pbp_sel").c_str());
  CHECK(written && get(s, "vp_view") == "6" && lit > 0 && row(s, 'p', lit) == "sxxl test chorus" &&
        type() == "Chorus" && get(s, "vp_back") == "1" && rowOf(s, 's', "User") > 0,
        "DONE saved: file %d, view %s, lit %d %s, type %s, back %s", (int)written, get(s, "vp_view").c_str(), lit,
        lit > 0 ? row(s, 'p', lit).c_str() : "-", type().c_str(), get(s, "vp_back").c_str());
  int users = atoi(get(s, "pb_pos").c_str());
  CHECK(users == listed + 1, "the list has it: %d presets, %d before", users, listed);
  // SAVE again with the name in another case: it replaces it (the MPC's drive doesn't tell case apart)
  tap(s, "fp_save");
  seti(s, "kb_key", kbKey("CLEAR"));
  reportedKeys(s, 1);
  ::type(s, "SXXL TEST CHORUS");
  CHECK(get(s, "kb_info") == "DONE replaces your preset", "SAVE over it: %s", get(s, "kb_info").c_str());
  seti(s, "kb_key", kbKey("DONE"));
  reportedKeys(s, 1);
  lit = atoi(get(s, "pbp_sel").c_str());
  CHECK(atoi(get(s, "pb_pos").c_str()) == users && lit > 0 && row(s, 'p', lit) == "sxxl test chorus",
        "replaced: %s presets, lit %s", get(s, "pb_pos").c_str(), lit > 0 ? row(s, 'p', lit).c_str() : "-");
  // DONE with no name: nothing saved
  tap(s, "fp_save");
  seti(s, "kb_key", kbKey("CLEAR"));
  reportedKeys(s, 1);
  seti(s, "kb_key", kbKey("DONE"));
  reportedKeys(s, 1);
  CHECK(get(s, "vp_view") == "6" && atoi(get(s, "pb_pos").c_str()) == users, "DONE with no name: view %s, %s presets",
        get(s, "vp_view").c_str(), get(s, "pb_pos").c_str());
  system(("find \"" + fxDir + "\" -name 'sxxl test chorus.srgfx' -delete").c_str());
  // Airwindows: the folder under the effect in the rows' info
  settle(s);
  touchRow(s, 't', rowOf(s, 't', "Airwindows"));
  first = 1;
  while (first < PB_ROWS && kind(s, first) == 1) ++first;
  CHECK(!get(s, ("pbp_info_" + std::to_string(first)).c_str()).empty(), "an Airwindows preset's folder: %s",
        get(s, ("pbp_info_" + std::to_string(first)).c_str()).c_str());
  // SAVE after a factory preset with a / in its name: a - there (Surge would make the part before it a folder)
  settle(s);
  touchRow(s, 't', rowOf(s, 't', "Delay"));
  settle(s);
  int basic = rowOf(s, 'p', "Basic 1/1");
  CHECK(basic > 0, "Basic 1/1 among the Delay rows shown");
  touchRow(s, 'p', basic);
  render(s, 44100 * 4 / 10);
  tap(s, "fp_save");
  CHECK(get(s, "kb_text") == "Basic 1-1|", "SAVE after Basic 1/1: %s", get(s, "kb_text").c_str());
  seti(s, "kb_key", kbKey("CLEAR"));
  reportedKeys(s, 1);
  seti(s, "kb_key", kbKey("DONE"));
  reportedKeys(s, 1);
  // REVERT: the Delay as before
  tap(s, "vp_revert");
  render(s, 512);
  CHECK(type() == "Delay" && get(s, "fx_p2") == p2 && get(s, "vp_back") == "0", "REVERT: %s, p2 %s", type().c_str(),
        get(s, "fx_p2").c_str());
  tap(s, "vp_close");
  CHECK(get(s, "vp_view") == "0", "CLOSE: view %s", get(s, "vp_view").c_str());
  // PRESETS on an empty slot (Off): all the presets
  seti(s, "fx_sel", 1);
  render(s, 512);
  tap(s, "fx_presets");
  CHECK(get(s, "fp_target") == "into A2:  Off" && atoi(get(s, "pb_pos").c_str()) > 200, "on A2 (Off): %s, %s presets",
        get(s, "fp_target").c_str(), get(s, "pb_pos").c_str());
  tap(s, "fp_save");
  CHECK(get(s, "vp_view") == "6", "SAVE on an Off slot: no keyboard (view %s)", get(s, "vp_view").c_str());
  tap(s, "vp_close");
  seti(s, "fx_sel", 0);
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   FX presets: opened on the slot's effect, a preset of it and of another effect loaded (and played), "
         "SAVE (named, replaced, no name), the folder in the info, REVERT, CLOSE, an empty slot\n");
}

// zero crossings of the left channel over frames, each past a margin (a held note's pitch, relative)
int crossings(void *s, int frames) {
  int16_t buf[256];
  int c = 0, prev = 0;
  while (frames > 0) {
    int n = frames > 128 ? 128 : frames;
    E->render(s, buf, n);
    for (int i = 0; i < n; ++i) {
      int v = buf[2 * i], sg = v > 3000 ? 1 : v < -3000 ? -1 : 0;   // (past a margin: no wiggle near zero)
      if (sg && prev && sg != prev) ++c;
      if (sg) prev = sg;
    }
    frames -= n;
  }
  return c;
}

// PATCH's SCENE row and CHARACTER: Surge's scene Octave, Pitch, VCA Gain, Velocity > VCA Gain, Keytrack Root Key and
// the global Character, heard and shown
void testSceneRow(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  CHECK(get(s, "scene_octave_display") == "0" && get(s, "scene_pitch_display") == "0 st" &&
        get(s, "vca_gain_display") == "0 dB" && get(s, "ktrk_root_display") == "C4" &&
        get(s, "character_display") == "Neutral", "the SCENE row at Init: %s, %s, %s, %s, %s",
        get(s, "scene_octave_display").c_str(), get(s, "scene_pitch_display").c_str(),
        get(s, "vca_gain_display").c_str(), get(s, "ktrk_root_display").c_str(), get(s, "character_display").c_str());
  auto held = [&]() {                            // a held C3's zero crossings and level
    note(s, 48, 100);
    render(s, 4410);
    int c = crossings(s, 44100 / 2);
    Audio a;
    render(s, 4410, &a);
    note(s, 48, 0);
    render(s, 44100);
    return std::make_pair(c, sqrt(a.sumsq / std::max(1L, a.n)));
  };
  auto base = held();
  seti(s, "scene_octave", 4);                    // +1
  auto up = held();
  seti(s, "scene_octave", 3);
  setf(s, "scene_pitch", 1.0);                   // +7 semitones
  auto fifth = held();
  setf(s, "scene_pitch", 0.5);
  double r1 = (double)up.first / base.first, r2 = (double)fifth.first / base.first;
  CHECK(fabs(r1 - 2.0) < 0.1 && fabs(r2 - 1.498) < 0.08, "Octave +1: %.3f x the crossings, Pitch +7: %.3f (%d, %d, %d)",
        r1, r2, base.first, up.first, fifth.first);
  setf(s, "vca_gain", 0.0);                      // -48 dB
  auto quiet = held();
  CHECK(get(s, "vca_gain_display") == "-48 dB" && quiet.second < base.second * 0.02, "VCA Gain %s: rms %.5f (was %.5f)",
        get(s, "vca_gain_display").c_str(), quiet.second, base.second);
  setf(s, "vca_gain", 0.5);
  seti(s, "character", 0);
  CHECK(get(s, "character_display") == "Warm", "Character: %s", get(s, "character_display").c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   SCENE row: Octave +1 %.2f x, Pitch +7 %.3f x the pitch; VCA Gain -48 dB quiet; Character Warm\n", r1, r2);
}

// TUNING: the tuning library's scales and mappings retune Surge (heard), the header and lines follow; a patch load keeps
// the tuning, the state has it, REVERT and STANDARD put 12-TET back
void testTuning(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  auto c3 = [&]() {                              // a held C3's zero crossings
    note(s, 48, 100);
    render(s, 4410);
    int c = crossings(s, 44100 / 2);
    note(s, 48, 0);
    render(s, 44100);
    return c;
  };
  int std12 = c3();
  tap(s, "tuning");
  int sel = atoi(get(s, "pbt_sel").c_str());
  CHECK(get(s, "vp_view") == "7" && get(s, "tn_now") == "12-TET  /  Concert C" && sel > 0 &&
        row(s, 't', sel) == "Scales" && atoi(get(s, "pb_pos").c_str()) > 100,
        "TUNING: view %s, %s, TYPE %s, %s files", get(s, "vp_view").c_str(), get(s, "tn_now").c_str(),
        sel > 0 ? row(s, 't', sel).c_str() : "-", get(s, "pb_pos").c_str());
  const std::string gamma = "35.1 CET - Wendy Carlos - Gamma";
  int r = rowOf(s, 'p', gamma);
  CHECK(r > 0, "%s among the rows shown", gamma.c_str());
  touchRow(s, 'p', r);
  render(s, 44100 * 4 / 10);
  CHECK(get(s, "tn_now") == gamma + "  /  Concert C" && get(s, "vp_back") == "1" &&
        get(s, "tn_scale").find("(1 tone)") != std::string::npos, "Gamma loaded: %s | %s, back %s",
        get(s, "tn_now").c_str(), get(s, "tn_scale").c_str(), get(s, "vp_back").c_str());
  // C3 is 12 steps of 35.1 cents below C4 now: 2^(-421.2/1200) = 0.784 x C4, against 0.5 x
  double ratio = (double)c3() / std12;
  CHECK(fabs(ratio - 0.784 / 0.5) < 0.06, "C3 in Gamma: %.3f x its 12-TET pitch (want %.3f)", ratio, 0.784 / 0.5);
  // a mapping: the scale stays
  settle(s);
  touchRow(s, 't', rowOf(s, 't', "Mappings"));
  settle(s);
  const std::string concD = "62-294-62 Concert D";
  int m = rowOf(s, 'p', concD);
  CHECK(m > 0, "Concert D among the mappings shown");
  touchRow(s, 'p', m);
  render(s, 44100 * 4 / 10);
  CHECK(get(s, "tn_now") == gamma + "  /  " + concD && get(s, "tn_map").find("key 62 at 293.") != std::string::npos,
        "Concert D: %s | %s", get(s, "tn_now").c_str(), get(s, "tn_map").c_str());
  // the state has it; a patch load keeps it
  std::string withTuning = get(s, "state");
  tap(s, "vp_close");
  seti(s, "patch", 3);
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "a patch didn't load");
  tap(s, "tuning");
  CHECK(get(s, "tn_now") == gamma + "  /  " + concD, "after a patch load: %s", get(s, "tn_now").c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  CHECK(get(s, "tn_now") == "12-TET  /  Concert C", "the first state: %s", get(s, "tn_now").c_str());
  set(s, "state", withTuning.c_str());
  render(s, 4410);
  CHECK(get(s, "tn_now") == gamma + "  /  " + concD && get(s, "tn_scale").find("(1 tone)") != std::string::npos,
        "the state with the tuning: %s | %s",
        get(s, "tn_now").c_str(), get(s, "tn_scale").c_str());
  // REVERT: the tuning before the browsing (12-TET); STANDARD
  tap(s, "vp_close");
  tap(s, "tuning");
  touchRow(s, 'p', rowOf(s, 'p', "60-262-60 Concert C"));
  render(s, 44100 * 4 / 10);
  tap(s, "vp_revert");
  render(s, 512);
  CHECK(get(s, "tn_now") == gamma + "  /  " + concD, "REVERT: %s", get(s, "tn_now").c_str());
  tap(s, "tn_standard");
  CHECK(get(s, "tn_now") == "12-TET  /  Concert C" && get(s, "tn_scale").find("standard") != std::string::npos,
        "STANDARD: %s | %s", get(s, "tn_now").c_str(), get(s, "tn_scale").c_str());
  double back = (double)c3() / std12;
  CHECK(fabs(back - 1.0) < 0.03, "C3 after STANDARD: %.3f x", back);
  tap(s, "vp_close");
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   TUNING: Gamma retunes (C3 %.3f x), a mapping, kept by a patch load, in the state, REVERT, STANDARD\n",
         ratio);
}

// SAVE AS: the keyboard names the patch, then its category, author and comment; DONE saves it there, loaded and
// browsed to; the author is remembered; the same name again (in other capitals) replaces it; no name saves nothing
void testSaveAs(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  auto key = [&](const char *k) {
    seti(s, "kb_key", kbKey(k));
    reportedKeys(s, 1);
  };
  auto text = [&]() { return get(s, "kb_text"); };
  auto info = [&]() { return get(s, "kb_info"); };
  std::string name = get(s, "patch_name"), wasBy = get(s, "test_author");
  int before = atoi(get(s, "test_num_patches").c_str());
  tap(s, "patch_save_as");
  CHECK(get(s, "vp_view") == "3" && text() == "Name: " + name + "|" && info() == "DONE: then its category",
        "SAVE AS: view %s, %s (the patch %s), %s", get(s, "vp_view").c_str(), text().c_str(), name.c_str(),
        info().c_str());
  key("CLEAR");
  CHECK(info() == "Name the patch", "SAVE AS, no name: %s", info().c_str());
  std::string pos = get(s, "pb_pos");
  ::type(s, "my pad");
  CHECK(get(s, "pb_pos") == pos, "SAVE AS's typing searched: %s", get(s, "pb_pos").c_str());
  key("DONE");
  CHECK(get(s, "vp_view") == "3" && text().rfind("Category: ", 0) == 0, "SAVE AS's category step: view %s, %s",
        get(s, "vp_view").c_str(), text().c_str());
  key("CLEAR");
  CHECK(info() == "No category: SurgeXXL", "SAVE AS, no category: %s", info().c_str());
  ::type(s, "sxxl test");
  CHECK(info() == "DONE: then the author", "SAVE AS's category: %s", info().c_str());
  key("DONE");
  // the author: none typed before (the user folder is new), the patch's own not kept
  std::string none = wasBy.empty() ? "No author: DONE" : "Before: " + wasBy;
  CHECK(text() == "Author: |" && info() == none, "SAVE AS's author step: %s, %s (%s)", text().c_str(), info().c_str(),
        none.c_str());
  ::type(s, "jo test");                          // (an empty text starts with a capital)
  std::string by = wasBy.empty() ? "DONE: then a comment" : "Before: " + wasBy;   // (the patch's author shown)
  CHECK(text() == "Author: Jo test|" && info() == by, "SAVE AS's author: %s", info().c_str());
  key("DONE");
  CHECK(text().rfind("Comment: ", 0) == 0 && info() == "DONE saves my pad", "SAVE AS's comment step: %s, %s",
        text().c_str(), info().c_str());
  key("CLEAR");
  std::string warm = get(s, "kb_shift") == "2" ? "A warm pad" : "a warm pad";   // (a capital first if it began empty)
  ::type(s, "a warm pad");
  key("DONE");
  std::string dir = get(s, "test_user_dir") + "/Patches/sxxl test";
  CHECK(exists(dir + "/my pad.fxp") && get(s, "vp_view") == "0" && get(s, "patch_name") == "my pad" &&
        get(s, "patch_browse") == "my pad" && atoi(get(s, "test_num_patches").c_str()) == before + 1,
        "SAVE AS saved: file %d, view %s, loaded %s, browse %s, %s patches (%d before)", (int)exists(dir + "/my pad.fxp"),
        get(s, "vp_view").c_str(), get(s, "patch_name").c_str(), get(s, "patch_browse").c_str(),
        get(s, "test_num_patches").c_str(), before);
  CHECK(get(s, "test_author") == "Jo test" && get(s, "test_comment") == warm, "SAVE AS's author %s, comment %s",
        get(s, "test_author").c_str(), get(s, "test_comment").c_str());
  std::string conf;
  if (FILE *f = fopen((get(s, "test_user_dir") + "/author.conf").c_str(), "r")) {
    char b[256];
    while (fgets(b, sizeof b, f)) conf += b;
    fclose(f);
  }
  CHECK(conf.find("author = Jo test\n") != std::string::npos, "author.conf: %s", conf.c_str());
  // load it back from the file: the author and comment are in it
  set(s, "state", init.c_str());
  render(s, 4410);
  CHECK(get(s, "test_author") == wasBy, "a patch load: author %s", get(s, "test_author").c_str());
  // again, in other capitals: it replaces it (the MPC's drive doesn't tell case apart); the author remembered, the
  // comment kept whole when left as it was
  tap(s, "patch_save_as");
  key("CLEAR");
  key("SHIFT");
  key("SHIFT");                                  // (every letter a capital)
  ::type(s, "MY PAD");
  key("DONE");
  key("CLEAR");
  ::type(s, "sxxl test");
  CHECK(info() == "Your MY PAD there is replaced", "SAVE AS over it: %s, %s", text().c_str(), info().c_str());
  key("DONE");
  CHECK(text() == "Author: Jo test|", "SAVE AS remembers the author: %s", text().c_str());
  key("DONE");
  CHECK(info() == "DONE replaces your MY PAD", "SAVE AS over it, last step: %s", info().c_str());
  std::string comment = get(s, "test_comment");
  key("DONE");
  CHECK(atoi(get(s, "test_num_patches").c_str()) == before + 1 && get(s, "patch_name") == "my pad" &&
        get(s, "test_author") == "Jo test" && get(s, "test_comment") == comment,
        "replaced: %s patches, loaded %s, by %s, comment %s", get(s, "test_num_patches").c_str(),
        get(s, "patch_name").c_str(), get(s, "test_author").c_str(), get(s, "test_comment").c_str());
  // no name: nothing saved, back to the page
  tap(s, "patch_save_as");
  key("CLEAR");
  key("DONE");
  CHECK(get(s, "vp_view") == "0" && atoi(get(s, "test_num_patches").c_str()) == before + 1,
        "SAVE AS with no name: view %s, %s patches", get(s, "vp_view").c_str(), get(s, "test_num_patches").c_str());
  // (the patch stays: the user folder is emptied before each run, and a second instance lists the same patches)

  // a macro's name: tapped, typed (19 characters at most), DONE; no name: its own back; in the state
  set(s, "state", init.c_str());
  render(s, 4410);
  tap(s, "macro_1_rename");
  CHECK(get(s, "vp_view") == "3" && text() == "Macro 1: |" && info() == "DONE: back to MACRO 1",
        "a macro's name: view %s, %s, %s", get(s, "vp_view").c_str(), text().c_str(), info().c_str());
  ::type(s, "cutoff sweep and more words");
  CHECK(text() == "Macro 1: Cutoff sweep and mo|" && info() == "DONE names macro 1", "a macro's name typed: %s, %s",
        text().c_str(), info().c_str());
  key("DONE");
  CHECK(get(s, "vp_view") == "0" && get(s, "macro_1_name") == "Cutoff sweep and mo", "a macro named: view %s, %s",
        get(s, "vp_view").c_str(), get(s, "macro_1_name").c_str());
  std::string named = get(s, "state");
  set(s, "state", init.c_str());
  render(s, 4410);
  set(s, "state", named.c_str());
  render(s, 4410);
  CHECK(get(s, "macro_1_name") == "Cutoff sweep and mo", "a macro's name in the state: %s", get(s, "macro_1_name").c_str());
  tap(s, "macro_1_rename");
  CHECK(text() == "Macro 1: Cutoff sweep and mo|", "a macro's name to start from: %s", text().c_str());
  key("CLEAR");
  key("DONE");
  CHECK(get(s, "macro_1_name") == "MACRO 1" && get(s, "test_macro_label") == "-", "a macro's name cleared: %s (%s)",
        get(s, "macro_1_name").c_str(), get(s, "test_macro_label").c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   SAVE AS: name, category, author (remembered), comment on the keyboard; saved, loaded, browsed to; "
         "replaced in other capitals; no name saves nothing. A macro's name: tapped, typed, in the state\n");
}

// Copy / paste: an oscillator (with its modulation), an LFO, a scene, an FX slot (and SWAP); PASTE lit only for what
// was copied; the clipboard stays through a patch load
void testCopyPaste(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  auto ok = [&](const char *k) { return get(s, k) == "1"; };
  CHECK(!ok("osc_paste_ok") && !ok("lfo_paste_ok") && !ok("scene_paste_ok") && !ok("fx_paste_ok") && !ok("fx_swap_ok"),
        "nothing copied: PASTE lit (osc %s lfo %s scene %s fx %s swap %s)", get(s, "osc_paste_ok").c_str(),
        get(s, "lfo_paste_ok").c_str(), get(s, "scene_paste_ok").c_str(), get(s, "fx_paste_ok").c_str(),
        get(s, "fx_swap_ok").c_str());
  // OSC: oscillator 1 (Twist, Shape 0.25) onto oscillator 2
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 10);
  render(s, 256);
  setf(s, "osc_p1", 0.25);
  render(s, 256);
  std::string shape = get(s, "osc_p1");
  tap(s, "osc_copy");
  CHECK(ok("osc_paste_ok") && !ok("lfo_paste_ok") && !ok("scene_paste_ok"), "an oscillator copied: osc %s lfo %s scene %s",
        get(s, "osc_paste_ok").c_str(), get(s, "lfo_paste_ok").c_str(), get(s, "scene_paste_ok").c_str());
  seti(s, "osc_sel", 1);
  CHECK(get(s, "osc_type") != "10", "oscillator 2 is Twist before the paste");
  ptap(s, "osc_paste");
  render(s, 256);
  CHECK(get(s, "osc_type") == "10" && get(s, "osc_p1") == shape, "PASTE: oscillator 2 type %s, Shape %s (%s)",
        get(s, "osc_type").c_str(), get(s, "osc_p1").c_str(), shape.c_str());
  // the clipboard stays through a patch load: into the loaded patch's oscillator 3
  set(s, "state", init.c_str());
  render(s, 4410);
  seti(s, "osc_sel", 2);
  ptap(s, "osc_paste");
  render(s, 256);
  CHECK(get(s, "osc_type") == "10", "PASTE after a patch load: %s", get(s, "osc_type").c_str());
  // ENV / LFO: LFO 1 (Square, a rate) onto LFO 3
  seti(s, "lfo_sel", 0);
  set(s, "lfo_shape", "2");
  setf(s, "lfo_rate", 0.7);
  render(s, 256);
  std::string rate = get(s, "lfo_rate");
  tap(s, "lfo_copy");
  CHECK(ok("lfo_paste_ok") && !ok("osc_paste_ok"), "an LFO copied: lfo %s osc %s", get(s, "lfo_paste_ok").c_str(),
        get(s, "osc_paste_ok").c_str());
  seti(s, "lfo_sel", 2);
  ptap(s, "lfo_paste");
  render(s, 256);
  CHECK(get(s, "lfo_shape") == "2" && get(s, "lfo_rate") == rate, "PASTE: LFO 3 shape %s, rate %s (%s)",
        get(s, "lfo_shape").c_str(), get(s, "lfo_rate").c_str(), rate.c_str());
  // PATCH: scene A (its oscillator 1 String, its filter) onto scene B
  seti(s, "scene", 0);
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 9);
  render(s, 256);
  std::string f1 = get(s, "f1_type"), cutoff = get(s, "f1_cutoff");
  tap(s, "scene_copy");
  CHECK(ok("scene_paste_ok") && !ok("lfo_paste_ok"), "a scene copied: scene %s lfo %s", get(s, "scene_paste_ok").c_str(),
        get(s, "lfo_paste_ok").c_str());
  seti(s, "scene", 1);
  render(s, 256);
  CHECK(get(s, "osc_type") != "9", "scene B's oscillator 1 is String before the paste");
  ptap(s, "scene_paste");
  render(s, 256);
  CHECK(get(s, "osc_type") == "9" && get(s, "f1_type") == f1 && get(s, "f1_cutoff") == cutoff,
        "PASTE scene: B's oscillator 1 %s, filter %s (%s), cutoff %s (%s)", get(s, "osc_type").c_str(),
        get(s, "f1_type").c_str(), f1.c_str(), get(s, "f1_cutoff").c_str(), cutoff.c_str());
  Audio a;
  note(s, 60, 100);
  render(s, 4410, &a);
  note(s, 60, 0);
  render(s, 4410);
  CHECK(a.finite && a.peak > 0.001, "after the scene paste it plays: peak %.4f", a.peak);
  seti(s, "scene", 0);
  // FX: slot A1 onto A2 and A3 (pasted twice: Surge's own paste empties its clipboard), then SWAP A4 with A1
  seti(s, "fx_sel", 0);
  seti(s, "fx_type", 3);
  render(s, 256);
  setf(s, "fx_p1", 0.3);
  render(s, 256);
  std::string ftype = get(s, "fx_type"), p1 = get(s, "fx_p1");
  tap(s, "fx_copy");
  CHECK(ok("fx_paste_ok") && !ok("fx_swap_ok"), "an FX copied: paste %s, swap %s (the same slot)",
        get(s, "fx_paste_ok").c_str(), get(s, "fx_swap_ok").c_str());
  for (int slot = 1; slot <= 2; ++slot) {
    seti(s, "fx_sel", slot);
    ptap(s, "fx_paste");
    render(s, 256);
    CHECK(get(s, "fx_type") == ftype && get(s, "fx_p1") == p1, "PASTE FX into slot %d: type %s (%s), %s (%s)", slot,
          get(s, "fx_type").c_str(), ftype.c_str(), get(s, "fx_p1").c_str(), p1.c_str());
  }
  seti(s, "fx_sel", 3);
  seti(s, "fx_type", 5);
  render(s, 256);
  std::string other = get(s, "fx_type");
  CHECK(other != ftype && ok("fx_swap_ok"), "A4 another FX (%s), SWAP lit %s", other.c_str(), get(s, "fx_swap_ok").c_str());
  ptap(s, "fx_swap");
  render(s, 256);
  CHECK(get(s, "fx_type") == ftype && get(s, "fx_p1") == p1, "SWAP: A4 now %s (%s)", get(s, "fx_type").c_str(),
        ftype.c_str());
  seti(s, "fx_sel", 0);
  CHECK(get(s, "fx_type") == other, "SWAP: A1 now %s (%s)", get(s, "fx_type").c_str(), other.c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  CHECK(!ok("fx_swap_ok") && ok("fx_paste_ok"), "after a patch load: SWAP %s, PASTE %s", get(s, "fx_swap_ok").c_str(),
        get(s, "fx_paste_ok").c_str());

  // MPC's UNDO and REDO of a paste (its history as a Force keeps it: the pastes and Volume below are in it)
  mpcUndo.clear(), mpcRedo.clear();
  seti(s, "scene", 0);
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 9);
  render(s, 256);
  tap(s, "scene_copy");
  seti(s, "scene", 1);
  render(s, 256);
  std::string bType = get(s, "osc_type"), vol0 = get(s, "volume");
  ptap(s, "scene_paste");
  render(s, 256);
  CHECK(get(s, "osc_type") == "9" && bType != "9", "scene pasted for UNDO: %s (was %s)", get(s, "osc_type").c_str(),
        bType.c_str());
  mpcSet(s, "volume", "0.3");                    // a change after it, in MPC's history
  render(s, 256);
  std::string vol = get(s, "volume");
  CHECK(mpcUndoPress(s) && get(s, "volume") == vol0 && get(s, "osc_type") == "9", "UNDO of Volume: %s, osc %s",
        get(s, "volume").c_str(), get(s, "osc_type").c_str());
  reportedKeys(s, 130);
  CHECK(mpcUndoPress(s), "UNDO of the scene paste sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "osc_type") == bType, "UNDO of the scene paste: B's oscillator 1 %s (%s)", get(s, "osc_type").c_str(),
        bType.c_str());
  Audio u;
  note(s, 60, 100);
  render(s, 4410, &u);
  note(s, 60, 0);
  render(s, 4410);
  CHECK(u.finite && u.peak > 0.001, "after the UNDO it plays: peak %.4f", u.peak);
  CHECK(mpcRedoPress(s), "REDO of the scene paste sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "osc_type") == "9", "REDO of the scene paste: %s", get(s, "osc_type").c_str());
  CHECK(mpcRedoPress(s) && get(s, "volume") == vol, "REDO of Volume: %s", get(s, "volume").c_str());
  reportedKeys(s, 130);
  // a change MPC's history doesn't have (a MIDI controller's) to something the paste changed: its UNDO leaves it
  seti(s, "osc_type", 4);
  render(s, 256);
  mpcUndoPress(s);                               // (Volume)
  reportedKeys(s, 130);
  mpcUndoPress(s);                               // (the paste: changed since)
  reportedKeys(s, 130);
  CHECK(get(s, "osc_type") == "4", "UNDO of a paste changed since: %s", get(s, "osc_type").c_str());
  // an FX paste: UNDO gives the slot its effect back, REDO the pasted one
  mpcUndo.clear(), mpcRedo.clear();
  seti(s, "scene", 0);
  seti(s, "fx_sel", 0);
  seti(s, "fx_type", 3);
  render(s, 256);
  tap(s, "fx_copy");
  seti(s, "fx_sel", 1);
  seti(s, "fx_type", 6);
  render(s, 256);
  std::string a2 = get(s, "fx_type"), a2p = get(s, "fx_p1");
  // a routing to it (S-LFO 1 > its first knob, in pick mode): Surge clears it with the paste, UNDO brings it back
  std::string noRoute = modCount(s);
  restartPick(s, "mod_start_6");
  mpc_engine_popup(s, "mod_pick_src_6", 1);
  mpcSeti(s, "mod_pick_src_6", 23);               // (S-LFO 1: a voice LFO can't modulate an effect)
  mpc_engine_popup(s, "mod_pick_src_6", 0);
  reportedKeys(s, 2);
  mpcSeti(s, "mod_pick", P_MM_FX_P1 - P_MM_FIRST + 1);
  reportedKeys(s, 130);
  ptap(s, "mod_done");
  std::string routed = modCount(s);
  CHECK(routed != noRoute, "S-LFO 1 > A2's first knob: %s routings (%s before)", routed.c_str(), noRoute.c_str());
  mpcUndo.clear(), mpcRedo.clear();
  ptap(s, "fx_paste");
  render(s, 256);
  CHECK(get(s, "fx_type") == ftype && modCount(s) == noRoute, "FX pasted for UNDO: %s, %s routings",
        get(s, "fx_type").c_str(), modCount(s).c_str());
  CHECK(mpcUndoPress(s), "UNDO of the FX paste sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "fx_type") == a2 && get(s, "fx_p1") == a2p && modCount(s) == routed,
        "UNDO of the FX paste: %s %s (%s %s), %s routings (%s)", get(s, "fx_type").c_str(), get(s, "fx_p1").c_str(),
        a2.c_str(), a2p.c_str(), modCount(s).c_str(), routed.c_str());
  CHECK(mpcRedoPress(s), "REDO of the FX paste sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "fx_type") == ftype, "REDO of the FX paste: %s", get(s, "fx_type").c_str());
  // SWAP: UNDO swaps back
  tap(s, "fx_copy");                             // (A2, the pasted one)
  seti(s, "fx_sel", 0);
  seti(s, "fx_type", 5);
  render(s, 256);
  ptap(s, "fx_swap");
  render(s, 256);
  CHECK(get(s, "fx_type") == ftype, "SWAP for UNDO: A1 %s", get(s, "fx_type").c_str());
  CHECK(mpcUndoPress(s), "UNDO of SWAP sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "fx_type") == other, "UNDO of SWAP: A1 %s (%s)", get(s, "fx_type").c_str(), other.c_str());
  seti(s, "fx_sel", 1);
  CHECK(get(s, "fx_type") == ftype, "UNDO of SWAP: A2 %s (%s)", get(s, "fx_type").c_str(), ftype.c_str());
  seti(s, "fx_sel", 0);
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   COPY / PASTE: an oscillator, an LFO, a scene (it plays), an FX slot twice, SWAP; PASTE lit only for "
         "what was copied; the clipboard stays through a patch load; MPC's UNDO / REDO of a paste and SWAP, past a change made "
         "after it, and none of one changed since\n");
}

// Voice and MIDI settings (PATCH's SETTINGS): the edited scene's mono note priority (Lowest / Highest heard), its
// envelopes and hard clip, the output's hard clip, MPE and its bend range; the patch's in the patch, MPE in the project
void testSettings(void *s, const std::string &init, const char *dataDir) {
  set(s, "state", init.c_str());
  render(s, 4410);
  tap(s, "settings");
  CHECK(get(s, "vp_view") == "8", "SETTINGS opens the view: %s", get(s, "vp_view").c_str());
  seti(s, "play_mode", 1);                       // Mono
  auto two = [&]() {                             // C3 held, then C4 held over it: the crossings heard
    note(s, 48, 100);
    render(s, 2205);
    note(s, 60, 100);
    render(s, 4410);
    int c = crossings(s, 44100 / 2);
    note(s, 60, 0);
    note(s, 48, 0);
    render(s, 44100);
    return c;
  };
  seti(s, "mono_priority", 1);                   // Highest
  int hi = two();
  seti(s, "mono_priority", 2);                   // Lowest
  int lo = two();
  double r = (double)hi / std::max(1, lo);
  CHECK(fabs(r - 2.0) < 0.15 && get(s, "mono_priority") == "2",
        "mono note priority: Highest %d, Lowest %d crossings (%.2f x), %s", hi, lo, r, get(s, "mono_priority").c_str());
  // POLY REPEATED KEY: a key struck twice, held: two voices, or with Same Voice the one (Surge's piano mode)
  seti(s, "play_mode", 0);
  auto twice = [&]() {
    note(s, 60, 100);
    render(s, 2205);
    note(s, 60, 100);
    render(s, 2205);
    int v = atoi(get(s, "test_voices").c_str());
    note(s, 60, 0);
    render(s, 44100 * 2);
    return v;
  };
  int nv = twice();
  seti(s, "poly_repeat", 1);
  int sv = twice();
  CHECK(nv == 2 && sv == 1, "a key struck twice: %d voices (New Voice), %d (Same Voice)", nv, sv);
  seti(s, "play_mode", 1);
  seti(s, "mono_env", 1);
  seti(s, "scene_clip", 2);
  seti(s, "out_clip", 1);
  seti(s, "scene", 1);
  CHECK(get(s, "mono_priority") != "2" && get(s, "mono_env") == "0" && get(s, "scene_clip") == "0" &&
        get(s, "poly_repeat") == "0", "scene B has its own: priority %s, envelopes %s, clip %s, repeated key %s",
        get(s, "mono_priority").c_str(), get(s, "mono_env").c_str(), get(s, "scene_clip").c_str(),
        get(s, "poly_repeat").c_str());
  seti(s, "scene", 0);
  seti(s, "mpe", 1);
  seti(s, "mpe_bend", 2);
  CHECK(get(s, "mpe") == "1" && get(s, "mpe_bend") == "2", "MPE %s, bend %s", get(s, "mpe").c_str(),
        get(s, "mpe_bend").c_str());
  // all of it in the project's state (a second instance), MPE as the instrument's
  std::string st = get(s, "state");
  void *t = E->create(dataDir);
  if (t) {
    set(t, "state", st.c_str());
    render(t, 1024);
    CHECK(get(t, "mono_priority") == "2" && get(t, "mono_env") == "1" && get(t, "poly_repeat") == "1" && get(t, "scene_clip") == "2" &&
          get(t, "out_clip") == "1" && get(t, "mpe") == "1" && get(t, "mpe_bend") == "2",
          "the settings in the state: priority %s, envelopes %s, clip %s, output %s, MPE %s, bend %s",
          get(t, "mono_priority").c_str(), get(t, "mono_env").c_str(), get(t, "scene_clip").c_str(),
          get(t, "out_clip").c_str(), get(t, "mpe").c_str(), get(t, "mpe_bend").c_str());
    E->destroy(t);
  }
  // MPC's UNDO sets one back (a plain parameter)
  mpcUndo.clear(), mpcRedo.clear();
  mpcSeti(s, "out_clip", 0);
  CHECK(get(s, "out_clip") == "0" && mpcUndoPress(s) && get(s, "out_clip") == "1", "UNDO of OUTPUT HARD CLIP: %s",
        get(s, "out_clip").c_str());
  tap(s, "vp_close");
  set(s, "state", init.c_str());
  render(s, 4410);
  CHECK(get(s, "mpe") == "0" && get(s, "out_clip") == "0", "the Init state: MPE %s, output clip %s",
        get(s, "mpe").c_str(), get(s, "out_clip").c_str());
  printf("ok   SETTINGS: mono note priority (Highest %d, Lowest %d crossings), envelopes, hard clips, MPE and its "
         "range, the repeated key (%d voices, %d); per scene, in the state, UNDO\n", hi, lo, nv, sv);
}

// STEP SEQ's envelope retriggers (F, A under each step: Surge's trigmask). With the Amp EG's sustain at 0 a held note
// dies away; LFO 2 as a step sequencer retriggering the Amp EG on every step keeps it sounding, the Filter EG doesn't
void testSeqTriggers(void *s, const std::string &init, const char *dataDir) {
  set(s, "state", init.c_str());
  render(s, 4410);
  setf(s, "aeg_a", 0.0);
  setf(s, "aeg_d", 0.3);
  setf(s, "aeg_s", 0.0);
  seti(s, "lfo_sel", 1);                         // LFO 2
  seti(s, "lfo_shape", 7);                       // Step Seq
  setf(s, "lfo_rate", 0.7);                      // a step each 25 ms or so (a step a cycle)
  auto tail = [&]() {                            // a held C4's level after its decay
    note(s, 60, 100);
    render(s, 44100);
    Audio a;
    render(s, 22050, &a);
    note(s, 60, 0);
    render(s, 44100);
    return sqrt(a.sumsq / std::max(1L, a.n));
  };
  double none = tail();
  for (int i = 1; i <= 16; ++i) seti(s, ("seq_feg_" + std::to_string(i)).c_str(), 1);
  double feg = tail();
  for (int i = 1; i <= 16; ++i) seti(s, ("seq_aeg_" + std::to_string(i)).c_str(), 1);
  double both = tail();
  for (int i = 1; i <= 16; ++i) seti(s, ("seq_feg_" + std::to_string(i)).c_str(), 0);
  double aeg = tail();
  CHECK(none < 0.0005 && feg < 0.0005 && both > 0.003 && aeg > 0.003,
        "retriggers: none %.4f, Filter EG %.4f, both %.4f, Amp EG %.4f (rms after the decay)", none, feg, both, aeg);
  // the toggles as Surge's bits: both on is the desktop's "both" bit; another LFO has its own
  for (int i = 1; i <= 16; ++i) seti(s, ("seq_aeg_" + std::to_string(i)).c_str(), 0);
  seti(s, "seq_feg_3", 1);
  seti(s, "seq_aeg_3", 1);
  seti(s, "seq_aeg_7", 1);
  CHECK(get(s, "seq_feg_3") == "1" && get(s, "seq_aeg_3") == "1" && get(s, "seq_feg_7") == "0" &&
        get(s, "seq_aeg_7") == "1", "step 3 F %s A %s, step 7 F %s A %s", get(s, "seq_feg_3").c_str(),
        get(s, "seq_aeg_3").c_str(), get(s, "seq_feg_7").c_str(), get(s, "seq_aeg_7").c_str());
  seti(s, "seq_feg_3", 0);
  CHECK(get(s, "seq_feg_3") == "0" && get(s, "seq_aeg_3") == "1", "step 3, F off: F %s A %s",
        get(s, "seq_feg_3").c_str(), get(s, "seq_aeg_3").c_str());
  seti(s, "seq_feg_3", 1);
  seti(s, "lfo_sel", 0);
  CHECK(get(s, "seq_aeg_3") == "0" && get(s, "seq_aeg_7") == "0", "LFO 1 has its own: %s %s",
        get(s, "seq_aeg_3").c_str(), get(s, "seq_aeg_7").c_str());
  seti(s, "lfo_sel", 1);
  std::string st = get(s, "state");
  void *t = E->create(dataDir);
  if (t) {
    set(t, "state", st.c_str());
    render(t, 1024);
    seti(t, "lfo_sel", 1);
    CHECK(get(t, "seq_feg_3") == "1" && get(t, "seq_aeg_3") == "1" && get(t, "seq_aeg_7") == "1" &&
          get(t, "seq_feg_7") == "0", "the retriggers in the state: %s %s %s %s", get(t, "seq_feg_3").c_str(),
          get(t, "seq_aeg_3").c_str(), get(t, "seq_aeg_7").c_str(), get(t, "seq_feg_7").c_str());
    E->destroy(t);
  }
  mpcUndo.clear(), mpcRedo.clear();
  mpcSeti(s, "seq_aeg_7", 0);
  CHECK(get(s, "seq_aeg_7") == "0" && mpcUndoPress(s) && get(s, "seq_aeg_7") == "1", "UNDO of a retrigger: %s",
        get(s, "seq_aeg_7").c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   STEP SEQ retriggers: a held note after its decay %.4f, Filter EG on each step %.4f, Amp EG %.4f, both "
         "%.4f; F / A as Surge's bits, per LFO, in the state, UNDO\n", none, feg, aeg, both);
}

// MUTE on the MOD page: a routing muted and unmuted (its light), in the state, an MPC UNDO step
void testMute(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  mpcUndo.clear(), mpcRedo.clear();
  restartPick(s, "mod_start_2");
  mpc_engine_popup(s, "mod_pick_src_2", 1);
  mpcSeti(s, "mod_pick_src_2", 18);              // LFO 2
  mpc_engine_popup(s, "mod_pick_src_2", 0);
  reportedKeys(s, 2);
  mpcSeti(s, "mod_pick", P_MM_F1_CUTOFF - P_MM_FIRST + 1);
  reportedKeys(s, 130);
  ptap(s, "mod_done");
  CHECK(get(s, "ml_row_1") == "1" && get(s, "ml_muted_1") == "0", "a routing, not muted: row %s, muted %s",
        get(s, "ml_row_1").c_str(), get(s, "ml_muted_1").c_str());
  mpcUndo.clear(), mpcRedo.clear();
  ptap(s, "ml_mute_1");
  CHECK(get(s, "ml_muted_1") == "1" && get(s, "ml_info") == "Muted LFO 2 > Filter 1 Cutoff",
        "MUTE: %s, %s", get(s, "ml_muted_1").c_str(), get(s, "ml_info").c_str());
  std::string st = get(s, "state");
  set(s, "state", init.c_str());
  render(s, 4410);
  set(s, "state", st.c_str());
  render(s, 4410);
  CHECK(get(s, "ml_muted_1") == "1", "muted in the state: %s", get(s, "ml_muted_1").c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  set(s, "state", st.c_str());
  render(s, 4410);
  mpcUndo.clear(), mpcRedo.clear();
  ptap(s, "ml_mute_1");
  CHECK(get(s, "ml_muted_1") == "0", "MUTE again unmutes: %s", get(s, "ml_muted_1").c_str());
  CHECK(mpcUndoPress(s), "UNDO of MUTE sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "ml_muted_1") == "1", "UNDO of the unmute: %s", get(s, "ml_muted_1").c_str());
  CHECK(mpcRedoPress(s), "REDO of MUTE sent nothing");
  reportedKeys(s, 130);
  CHECK(get(s, "ml_muted_1") == "0", "REDO of the unmute: %s", get(s, "ml_muted_1").c_str());
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   MUTE: a routing muted and unmuted on the MOD page, in the state, MPC's UNDO / REDO\n");
}

void testModPresets(void *s, const std::string &init) {
  set(s, "state", init.c_str());
  render(s, 4410);
  const int cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1, pitch = P_MM_OSC_PITCH - P_MM_FIRST + 1, lfo2 = 18;
  const int macro1 = MOD_MACRO_FIRST + 1;
  auto plate = [&](int n) { mpcSeti(s, "mod_pick", n); reportedKeys(s, 130); };
  auto shape = [&](int lfo) { seti(s, "lfo_sel", lfo); render(s, 128); return atoi(get(s, "lfo_shape").c_str()); };
  std::string before = modCount(s);
  restartPick(s, "mod_start_2");
  plate(cutoff);
  tap(s, "mod_preset");
  CHECK(get(s, "vp_view") == "5" && get(s, "mp_target") == "into LFO 1 (new)  >  Filter 1 Cutoff" &&
        lfoBox(s) == "LFO 1 is free: the first preset routes it here at 25% depth." && get(s, "mp_knobs") == "1",
        "PRESET with no LFO routing: view %s, %s | %s | knobs %s", get(s, "vp_view").c_str(), get(s, "mp_target").c_str(),
        lfoBox(s).c_str(), get(s, "mp_knobs").c_str());
  CHECK(row(s, 's', 1) == "All" && row(s, 's', 2) == "Factory" && get(s, "pbt_sel") != "0" &&
        row(s, 't', atoi(get(s, "pbt_sel").c_str())) == "LFO" && atoi(get(s, "pb_pos").c_str()) == 9,
        "the lists: %s, %s; TYPE %s; %s presets", row(s, 's', 1).c_str(), row(s, 's', 2).c_str(),
        row(s, 't', atoi(get(s, "pbt_sel").c_str())).c_str(), get(s, "pb_pos").c_str());
  int r = rowOf(s, 'p', "Noise");
  CHECK(r > 0, "the LFO presets have Noise");
  touchRow(s, 'p', r);
  render(s, 44100 * 4 / 10);
  CHECK(get(s, "vp_back") == "1" && get(s, "mp_target") == "into LFO 1  >  Filter 1 Cutoff" && modCount(s) != before &&
        get(s, "pbp_sel") == std::to_string(r), "a preset loaded: back %s, %s, routings %s, lit %s",
        get(s, "vp_back").c_str(), get(s, "mp_target").c_str(), modCount(s).c_str(), get(s, "pbp_sel").c_str());
  CHECK(shape(0) == 4, "LFO 1 is Noise (%d)", shape(0));
  // a Step Seq one
  settle(s);
  touchRow(s, 't', rowOf(s, 't', "Step Seq"));
  int first = 1;                                 // (grouped by source: a title row first)
  while (first < PB_ROWS && kind(s, first) == 1) ++first;
  std::string info = get(s, ("pbp_info_" + std::to_string(first)).c_str());
  CHECK(!row(s, 'p', first).empty() && (info == "Melodic" || info == "Rhythmic" || info == "Waveforms"),
        "Step Seq's first preset: %s (%s)", row(s, 'p', first).c_str(), info.c_str());
  settle(s);
  touchRow(s, 'p', first);
  render(s, 44100 * 4 / 10);
  CHECK(shape(0) == 7, "LFO 1 is a step sequence (%d)", shape(0));
  // REVERT: LFO 1 a sine again, its routing gone
  tap(s, "vp_revert");
  render(s, 4410);
  CHECK(shape(0) == 0 && modCount(s) == before && get(s, "mp_target") == "into LFO 1 (new)  >  Filter 1 Cutoff",
        "REVERT: shape %d, routings %s (%s), %s", shape(0), modCount(s).c_str(), before.c_str(), get(s, "mp_target").c_str());
  // the search
  tap(s, "pb_find_open");
  type(s, "major");
  CHECK(get(s, "kb_info").find("presets found") != std::string::npos, "search: %s", get(s, "kb_info").c_str());
  seti(s, "kb_key", kbKey("DONE"));
  CHECK(get(s, "vp_view") == "5", "search: DONE, back to the presets (%s)", get(s, "vp_view").c_str());
  tap(s, "pb_find_clear");
  tap(s, "vp_close");
  CHECK(get(s, "vp_view") == "0" && get(s, "mod_mode") == "1" && get(s, "mod_bar").find("Filter 1 Cutoff") != std::string::npos,
        "CLOSE after REVERT: pick mode, Cutoff still selected (%s, %s)", get(s, "mod_mode").c_str(),
        get(s, "mod_bar").c_str());
  // a shared LFO: LFO 2 to Pitch and Cutoff; PRESET on Cutoff's says Pitch changes too
  mpc_engine_popup(s, "mod_pick_src_2", 1);
  mpcSeti(s, "mod_pick_src_2", lfo2);
  mpc_engine_popup(s, "mod_pick_src_2", 0);
  reportedKeys(s, 2);
  plate(pitch);
  plate(cutoff);
  tap(s, "mod_preset");
  CHECK(get(s, "mp_target") == "into LFO 2  >  Filter 1 Cutoff" &&
        lfoBox(s) == "LFO 2 also modulates Osc 1 Pitch: they change too." && get(s, "mp_info") == "LFO 2 also modulates",
        "PRESET on a shared LFO: %s | %s", get(s, "mp_target").c_str(), lfoBox(s).c_str());
  tap(s, "vp_close");
  // a macro: no LFO
  restartPick(s, "mod_start_7");
  plate(macro1);
  tap(s, "mod_preset");
  CHECK(get(s, "vp_view") == "0" && get(s, "mod_bar") == "A macro has no LFO", "PRESET on a macro: %s",
        get(s, "mod_bar").c_str());
  // the bar's slot: PRESET; MORE's other button is LEARN (and PRESET the other way round)
  set(s, "mod_bar_slot", "1");
  CHECK(get(s, "mod_bar_slot") == "1", "the slot: PRESET");
  restartPick(s, "mod_start_2");
  plate(cutoff);
  ptap(s, "mod_clear_all");
  ptap(s, "mod_learn_more");
  CHECK(get(s, "mod_ask") == "0" && get(s, "mod_bar").find("Move a MIDI control") == 0, "MORE's LEARN: ask %s, %s",
        get(s, "mod_ask").c_str(), get(s, "mod_bar").c_str());
  set(s, "mod_bar_slot", "0");
  ptap(s, "mod_clear_all");
  tap(s, "mod_preset_more");
  CHECK(get(s, "vp_view") == "5" && get(s, "mod_ask") == "0", "MORE's PRESET: view %s", get(s, "vp_view").c_str());
  tap(s, "vp_close");
  ptap(s, "mod_done");
  set(s, "state", init.c_str());
  render(s, 4410);
  printf("ok   modulator presets: a new LFO routed at the first load, the lists, Noise, a step sequence, REVERT, a shared "
         "LFO's warning, a macro, the search, the bar's slot and MORE\n");
}

int waveRun(void *s, int blocks, int *maxPerBlock, bool *order) {
  int total = 0;
  char key[64];
  for (int b = 0; b < blocks; ++b) {
    render(s, 128);
    int inBlock = 0, last = -1, wraps = 0;
    while (mpc_engine_changed(s, key, sizeof key) > 0) {
      if (strncmp(key, "wf_", 3) && strncmp(key, "wb_", 3)) continue;   // (the MSEG editor's columns, the others)
      int c = atoi(key + 3);                         // wf_N (a column's top) or wb_N (its bottom), in that order
      if (c < last) ++wraps;
      last = c, ++inBlock, ++total;
    }
    if (order && wraps > 1) *order = false;
    if (maxPerBlock && inBlock > *maxPerBlock) *maxPerBlock = inBlock;
  }
  return total;
}
std::vector<int> waveLevels(void *s, const char *which = "wf") {
  std::vector<int> v;
  char k[16];
  for (int c = 1; c <= P_WF_128 - P_WF_1 + 1; ++c)
    snprintf(k, sizeof k, "%s_%d", which, c), v.push_back(atoi(get(s, k).c_str()));
  return v;
}
// The audio input: a SurgeXXL Audio Send (here its link code, src/audio_link.h) writes a tone each host block; with
// oscillator 1 on Audio In and the others muted, a held note plays it; with the link silent (or no sender) it does not.
// The host blocks come as the wrapper gives them: song_pos() first, then render() (here split as MPC's sample-accurate
// MIDI would split it).
void testAudioIn(void *s) {
  sxxl_link_t *L = sxxl_link_open(0);
  CHECK(L, "audio in: the sender's link opens");
  if (!L) return;
  sxxl_tx_t tx;
  sxxl_tx_init(&tx, L);
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 4);   // Audio In
  set(s, "mute_o1", "0");
  set(s, "mute_o2", "1");
  set(s, "mute_o3", "1");
  set(s, "mute_noise", "1");
  set(s, "mute_r12", "1");
  set(s, "mute_r23", "1");
  render(s, 1024);
  double ph = 0;
  auto run = [&](int blocks, double amp, bool send) {
    Audio a;
    float lr[256];
    int16_t out[256];
    for (int b = 0; b < blocks; ++b) {
      for (int i = 0; i < 128; ++i) lr[2 * i] = lr[2 * i + 1] = (float)(amp * sin(ph)), ph += 2 * M_PI * 220 / 44100.0;
      if (send) sxxl_tx_write(&tx, lr, 128);
      E->song_pos(s, -1, 120, 0, 128);
      for (int off = 0, n; off < 128; off += n) {
        n = off == 0 ? 37 : 128 - off;
        E->render(s, out, n);
        char key[64];
        while (mpc_engine_changed(s, key, sizeof key) > 0) {}   // the waveform's columns, as the wrapper asks
        for (int i = 0; i < 2 * n; ++i) {
          double v = out[i] / 32768.0;
          a.peak = std::max(a.peak, fabs(v));
          a.sumsq += v * v;
          ++a.n;
        }
      }
    }
    return a.n ? sqrt(a.sumsq / a.n) : 0.0;
  };
  note(s, 60, 110);
  run(40, 0.5, true);                       // settle
  double withTone = run(200, 0.5, true);
  run(100, 0.0, true);                      // the tone's tail (the patch's effects) dies away
  double silentLink = run(200, 0.0, true);
  // the OSC page's waveform shows the input: a tone spans the levels, silence is a flat line
  const int levels = (int)kKeys[P_WF_1].hi + 1, mid = (levels - 1) / 2;
  auto span = [&]() {
    auto v = waveLevels(s), vb = waveLevels(s, "wb");
    return std::make_pair(*std::min_element(vb.begin(), vb.end()), *std::max_element(v.begin(), v.end()));
  };
  auto quiet = span();
  CHECK(quiet.first == mid && quiet.second == mid, "audio in: the waveform of a silent input is flat (%d..%d)",
        quiet.first, quiet.second);
  double toneAgain = run(200, 0.5, true);
  auto tone = span();
  CHECK(tone.second - tone.first >= levels / 4, "audio in: the waveform shows the input tone (levels %d..%d)", tone.first,
        tone.second);
  // String with its Audio In exciter: drawn from the input too
  seti(s, "osc_type", 9);
  run(4, 0.0, true);                          // Surge applies a type change (and its defaults) in the next block
  setf(s, "osc_p1", 1.0);                     // the exciter's last mode: Audio In
  render(s, 512);
  CHECK(get(s, "osc_p1_display").find("Audio") != std::string::npos, "audio in: String's exciter is %s",
        get(s, "osc_p1_display").c_str());
  run(200, 0.0, true);
  auto strQuiet = span();
  run(200, 0.5, true);
  auto strTone = span();
  CHECK(strQuiet.first == mid && strQuiet.second == mid, "audio in: String excited by silence is flat (%d..%d)",
        strQuiet.first, strQuiet.second);
  CHECK(strTone.second - strTone.first >= levels / 8, "audio in: String excited by the tone moves (levels %d..%d)",
        strTone.first, strTone.second);
  seti(s, "osc_type", 4);
  sxxl_tx_release(&tx);
  run(100, 0.5, false);                     // the sender gone: past the stall time, the input is off
  double noSender = run(200, 0.5, false);
  note(s, 60, 0);
  tap(s, "panic");
  render(s, 4410);
  CHECK(withTone > 0.02, "audio in: a held note plays the sent tone (rms %.4f)", withTone);
  CHECK(silentLink < 0.002, "audio in: silence when the sender sends silence (rms %.4f)", silentLink);
  CHECK(toneAgain > 0.02, "audio in: the tone again (rms %.4f)", toneAgain);
  CHECK(noSender < 0.002, "audio in: silence when the sender is gone (rms %.4f)", noSender);
  sxxl_link_close(L, 0);
  seti(s, "osc_type", 0);
  set(s, "mute_o2", "0");
  set(s, "mute_o3", "0");
  printf("ok   audio in: tone rms %.3f, silent link %.4f, no sender %.4f; waveform levels %d..%d (Audio In), %d..%d "
         "(String)\n", withTone, silentLink, noSender, tone.first, tone.second, strTone.first, strTone.second);
}

void testWave(void *s) {
  const int levels = (int)kKeys[P_WF_1].hi + 1, mid = (levels - 1) / 2;
  const char *types[] = {"Classic", "Sine", "Wavetable", "S&H Noise", "Audio In", "FM3", "FM2", "Window", "Modern",
                         "String", "Twist", "Alias"};
  seti(s, "osc_sel", 0);
  waveRun(s, 400);                                       // whatever was showing settles
  CHECK(waveRun(s, 200) == 0, "wave: columns reported with nothing changed");
  for (int t = 0; t < 12; ++t) {
    seti(s, "osc_type", t);
    int maxPer = 0;
    bool order = true;
    int n = waveRun(s, 400, &maxPer, &order);
    auto v = waveLevels(s), vb = waveLevels(s, "wb");
    int lo = *std::min_element(vb.begin(), vb.end()), hi = *std::max_element(v.begin(), v.end()), crossed = 0;
    for (size_t c = 0; c < v.size(); ++c) crossed += vb[c] > v[c];
    CHECK(crossed == 0, "wave: %s: %d columns with the bottom above the top", types[t], crossed);
    if (t == 4) CHECK(lo == mid && hi == mid, "wave: Audio In is not a flat line (%d..%d)", lo, hi);
    else CHECK(hi - lo >= levels / 8, "wave: %s spans only levels %d..%d", types[t], lo, hi);
    CHECK(order, "wave: %s: a sweep went backwards", types[t]);
    CHECK(maxPer <= 6, "wave: %s: %d values in one block (sweep 2 columns per 128 frames)", types[t], maxPer);
    CHECK(waveRun(s, 200) == 0, "wave: %s keeps reporting columns at rest", types[t]);
    printf("     wave %-10s levels %3d..%3d, %3d values reported, slowest slice so far %4d us\n", types[t], lo, hi, n,
           atoi(get(s, "test_wave_us").c_str()));
  }
  // a parameter moves the picture: Classic's Shape from saw to square
  seti(s, "osc_type", 0);
  waveRun(s, 400);
  auto before = waveLevels(s);
  setf(s, "osc_p1", 1.0);
  waveRun(s, 400);
  auto after = waveLevels(s);
  int moved = 0;
  for (size_t i = 0; i < before.size(); ++i) moved += before[i] != after[i];
  CHECK(moved > 32, "wave: Classic Shape moved only %d columns", moved);
  // a wavetable's morph position too
  seti(s, "osc_type", 2);
  seti(s, "wt", 40);
  waveRun(s, 400);
  setf(s, "osc_p1", 0.0);
  waveRun(s, 400);
  before = waveLevels(s);
  setf(s, "osc_p1", 1.0);
  waveRun(s, 400);
  after = waveLevels(s);
  moved = 0;
  for (size_t i = 0; i < before.size(); ++i) moved += before[i] != after[i];
  printf("     wave: wavetable %s, morph 0 -> 1 moved %d columns\n", get(s, "wt_name").c_str(), moved);
  // a control that moves every block (a Q-Link turning): the display still follows, a cycle at a time
  seti(s, "osc_type", 0);
  waveRun(s, 400);
  int turning = 0;
  for (int b = 0; b < 120; ++b) setf(s, "osc_p1", (b % 60) / 59.0), turning += waveRun(s, 1);
  CHECK(turning > 64, "wave: only %d values drawn while a control turned for 120 blocks", turning);
  // a tap steps the speed: 2 (main()'s display.conf) -> 4 -> 8 -> OFF (nothing drawn) -> 1 -> 2
  const char *want[] = {"SWEEP 4", "SWEEP 8", "WAVE OFF", "SWEEP 1", "SWEEP 2"};
  for (int i = 0; i < 5; ++i) {
    tap(s, "wave_tap");
    std::string info = get(s, "wave_info");
    CHECK(info.find(want[i]) == 0, "wave: tap %d shows \"%s\", expected %s", i + 1, info.c_str(), want[i]);
    if (i == 2) {
      setf(s, "osc_p1", 0.3);
      CHECK(waveRun(s, 400) == 0, "wave: values reported while OFF");
    }
  }
  printf("     wave: %d values drawn while a control turned; taps step 4, 8, OFF, 1, 2: %s\n", turning,
         get(s, "wave_info").c_str());
  seti(s, "osc_type", 2);         // back to Wavetable: the state test saves the table with the patch
  // the timing under the display: blocks as the wrapper opens them (song_pos), one of them 20 ms late
  for (int b = 0; b < 40; ++b) {
    if (b == 30) usleep(20000);
    E->song_pos(s, -1.0, 120.0, 0, 128);
    render(s, 128);
    usleep(1000);
  }
  std::string timing = get(s, "wave_info");
  CHECK(timing.find("late 1") != std::string::npos && timing.find("peak 0 %") == std::string::npos,
        "wave: timing after a late block: %s", timing.c_str());
  printf("     wave: timing after one late block: %s\n", timing.c_str());
  // the cost: one cycle, timed
  double t0 = now();
  for (int i = 0; i < 20; ++i) setf(s, "osc_p1", i & 1 ? 0.2 : 0.8), waveRun(s, 70);
  printf("ok   wave: every oscillator type drawn, the beam left to right, top and bottom of at most 3 columns a block, quiet at rest "
         "(20 cycles in %.0f ms incl. audio)\n", (now() - t0) * 1000);
}
}  // namespace

// Gen2's decoded skin images (src/filmstrip_purge.h): an earlier app's that no one holds go; the running app's (newer
// than its start), one a process holds open and files of other names stay
void testFilmstripPurge() {
  char tmpl[] = "/tmp/sxxl_filmstrips_XXXXXX";
  std::string dir = mkdtemp(tmpl);
  auto make = [&](const char *name, time_t mtime) {
    std::string p = dir + "/" + name;
    FILE *f = fopen(p.c_str(), "w");
    fputs("pixels", f);
    fclose(f);
    struct timespec ts[2] = {{mtime, 0}, {mtime, 0}};
    utimensat(AT_FDCWD, p.c_str(), ts, 0);
    return p;
  };
  time_t now = time(nullptr);
  std::string old = make("temp_18eead785eea60b0.img", now - 3600), fresh = make("temp_18eead78264bbd04.img", now),
              held = make("temp_18eead7800000001.img", now - 3600), other = make("other.img", now - 3600);
  FILE *h = fopen(held.c_str(), "r");
  sxxl::PurgeResult r = sxxl::purgeFilmstrips(dir, now - 60);
  fclose(h);
  bool gone = access(old.c_str(), F_OK) != 0, stay = !access(fresh.c_str(), F_OK) && !access(held.c_str(), F_OK) &&
                                                      !access(other.c_str(), F_OK);
  CHECK(r.deleted == 1 && r.bytes == 6 && r.kept == 2 && gone && stay, "filmstrips: deleted %d (%lld bytes), kept %d",
        r.deleted, r.bytes, r.kept);
  CHECK(sxxl::processStart() > now - 86400 * 365 && sxxl::processStart() <= now + 1, "filmstrips: the process's start");
  for (const char *n : {"temp_18eead78264bbd04.img", "temp_18eead7800000001.img", "other.img"})
    unlink((dir + "/" + n).c_str());
  rmdir(dir.c_str());
  printf("ok   Gen2 filmstrip leftovers: an earlier app's unused ones deleted, the running app's and held ones kept\n");
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: engine_test <stage dir> [--patches all|N] [--fx] [--quick]\n");
    return 2;
  }
  std::string stage = argv[1];
  int stride = 0;
  bool fx = false;
  for (int i = 2; i < argc; ++i) {
    if (!strcmp(argv[i], "--patches") && i + 1 < argc) stride = !strcmp(argv[++i], "all") ? 1 : atoi(argv[i]);
    if (!strcmp(argv[i], "--fx")) fx = true;
  }
  std::string data = stage + "/Synths/plugin/data";
  // the waveform's thread looks for changes every 2 ms here (the default 50 ms would make the test wait)
  mkdir((stage + "/SurgeXXL").c_str(), 0755);
  if (FILE *f = fopen((stage + "/SurgeXXL/display.conf").c_str(), "w")) fputs("sweep = 2\ninterval_ms = 2\n", f), fclose(f);
  E = mpc_engine();
  double t0 = now();
  void *s = E->create(data.c_str());
  CHECK(s, "create");
  if (!s) return 1;
  if (argc > 2 && !strcmp(argv[2], "--values")) {   // every continuous control's value text at 0, 1/4 .. 1 (text sizes)
    for (int t = 0; t < 12; ++t) {
      seti(s, "osc_type", t);
      render(s, 256);
      for (const KeyDef &k : kKeys) {
        if (k.bind != B_CONT && !(k.bind == B_ENGINE && k.hi > k.lo && strncmp(k.key, "w", 1))) continue;
        if (t > 0 && strncmp(k.key, "osc_p", 5)) continue;   // the rest don't change with the osc type
        for (int v = 0; v <= 4; ++v) {
          setf(s, k.key, k.lo + (k.hi - k.lo) * v / 4.0);
          render(s, 128);
          printf("%s\t%s\n", k.key, get(s, (std::string(k.key) + "_display").c_str()).c_str());
        }
      }
    }
    return 0;
  }
  if (argc > 2 && !strcmp(argv[2], "--crash")) {   // the crash log's own test: run_tests.sh reads the log after
    render(s, 128);
    set(s, "test_crash", "1");
    return 3;
  }
  printf("ok   created in %.0f ms: %s patches, %s wavetables, user folder %s\n", (now() - t0) * 1000,
         get(s, "test_num_patches").c_str(), get(s, "test_num_wt").c_str(), get(s, "test_user_dir").c_str());
  testLibrary(s);
  render(s, 4410);
  std::string init = get(s, "state");
  testParams(s);
  testRoundTrips(s);
  testDefaults(s);
  testLoadWhileHostReads(s, stride > 1 ? stride * 7 : 97);
  if (stride > 0) testPatches(s, stride);
  if (fx) testFx(s);
  // the loads above leave a patch loaded that depends on their stride (its routings, its sound): the tests after them
  // start from the new instance's sound (Init)
  set(s, "state", init.c_str());
  render(s, 4410);
  testWavetables(s, stage);
  testWave(s);
  testPop(s);
  testSave(s);
  testMod(s);
  testPick(s);
  testPickFromControl(s);
  testLearn(s, data.c_str());
  testModList(s);
  testPopover(s);
  testWavetableBrowser(s);
  testModPresets(s, init);
  testFxPresets(s, init);
  testSceneRow(s, init);
  testTuning(s, init);
  testSaveAs(s, init);
  testCopyPaste(s, init);
  testSettings(s, init, data.c_str());
  testMute(s, init);
  testSeqTriggers(s, init, data.c_str());
  testPickExclusive(s, init);
  testPresetNoControl(s, init);
  testFilmstripPurge();
  testMseg(s, data.c_str());
  testLfoView(s, data.c_str());
  testLfoSync(s);
  testState(s, data.c_str());
  testAudioIn(s);
  testFormula(s);
  // the stage is reused: testSave's patch left there would make the next run's SAVE 002 and change its counts
  std::string saved = get(s, "test_user_dir") + "/Patches/SurgeXXL/SurgeXXL 001.fxp";
  E->destroy(s);
  unlink(saved.c_str());
  printf(fails ? "FAILED: %d\n" : "PASSED\n", fails);
  return fails ? 1 : 0;
}
