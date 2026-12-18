// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL: Surge XT (the Surge Synth Team's open-source hybrid synthesizer) as an MPC OS VST2 instrument for the
// Akai Force. The sound engine is Surge XT 1.3.4's own, vendored and built headless (third_party/surge, see
// src/VENDORED.md), the way Surge's VCV Rack modules build it. This file is the plugin layer: it drives one
// SurgeSynthesizer from MPC through the mpc-vst-plugins engine interface (wrapper/engine.h).
//
// Parameters (tools/gen_params.py, src/param_table.inc): most keys are Surge's own parameters for what the pages are
// showing, the edited scene (Surge's "Active Scene"), the selected oscillator, LFO and FX slot. A continuous one is
// Surge's normalised 0..1 value with Surge's own value text; an option list is a Surge int parameter, option i setting
// the Surge value listed for it. Changing the selection changes what every such key reads, so the engine bumps
// "display_rev" and the wrapper re-reads the values (HAS_DISPLAY_REV).
//
// Patches: the browse list is Surge's own (factory, third party, then the user's folder), in Surge's order; LOAD loads
// the browsed patch on the plugin's own load thread (nothing else touches the synth meanwhile), SAVE writes the sound as "SurgeXXL NNN" to the user folder.
// Wavetables: the selected oscillator's table is picked from Surge's list (factory, third party, the user's
// Wavetables folder). wt_pic numbers the shipped tables (the skin showed a still of each before the live waveform).
// The user folder is "SurgeXXL" next to the "Synths" folder the plugin is installed in (/sdcard/SurgeXXL on a Force):
// Patches/ and Wavetables/ there, as Surge's own user folder.
//
// The OSC page's waveform (wf_/wb_1..N, each column's top and bottom): a producer and a consumer, both on the audio
// thread after each block, under the wrapper's lock like every engine call (so no thread, no locks). The producer
// renders one cycle of the selected oscillator when its type, parameters or table change, as Surge's own display renders
// it (a display instance of the oscillator: one voice, no drift, the parameters without modulation), a slice per host
// block (a cycle in ~8), into each column's highest and lowest level. MPC can only switch pre-drawn frames, so each
// column is two stacked filmstrips of levels. The consumer is a beam going round the columns a few per block, like a
// CRT's, reporting (mpc_engine_changed) each it passes that differs from what MPC shows; a cycle finished mid-sweep
// shows from where the beam is. display.conf in the user folder sets the pace.
// Value pop-overs (value_pop): MPC cuts a value text too wide for its box ("Inharmo..."), so when the host sets one of
// the pop-over targets (tools/gen_params.py POP_KEYS: the OSC, FILTER and FX controls whose values are Surge's words) to
// a value MPC would cut, the engine puts that control's pop-over up (the whole text, over its value) for a second and
// reports it like a waveform column. A list (a Surge whole-number parameter: Twist's engines, a filter's subtypes) of
// which at least kPopListShare of the values are cut pops up for every value, so turning through it doesn't flicker
// between a pop-over and none. value_fit.inc (tools/panel_art.py) says what MPC cuts.
// Pick mode (modulation from any page): a page's MOD triangle (mod_start_<t>) turns it on (mod_mode) with no source;
// in pick mode either triangle is DONE. Pick mode and the pop-overs exclude each other (docs/ui, tools/ui_explore.py:
// no pick mode unseen): the MOD triangle closes a pop-over, the pop-over and the wavetable browser end pick mode; its
// own pop-over, the modulator preset browser (PRESET), closes with it. The MOD page shows the bar too. The skin shows a prompt bar and a plate over every control that can be a modulation target, so a
// tap reaches the plate, not the control (its value doesn't move), while Q-Links still turn the controls. A plate's tap
// sets mod_pick to its target's number and selects that control (pickTgt): with no source, its first routing, then
// on each further tap the next (none: nothing made); with an active source, the routing from it, made or selected.
// The bar's DEPTH and CLEAR act on the selected routing (mod_sel: shown, else dimmed); mod_pick goes back to 0 after
// kFlashFrames (the plate lit meanwhile). SOURCE (the page's source list, mod_pick_src) makes a source the active one
// and routes it to the selected control; it goes back to option 0 (no cell) at once (changed()), so no cell stays lit
// and a tap on the same source again is a change MPC sends. MORE (mod_clear_all; mod_has: there is a routing) drops
// down a panel (mod_ask): clear the control's routings, the page's or the source's, each counted (mod_n_*); and
// MIDI CC: CLEAR, CHANNEL. LEARN (mod_learn_cc) arms Surge's MIDI learn for the selected control or macro knob (the
// PATCH page's macros have plates too), and a control's learned CC is one of the entries its plate steps through (see
// "LEARN" below). The triangle selects the control last moved on the page (pickBrowse()). DONE ends it (pickEnd()). The
// marks mm_<key> (none, modulated, modulated by the picked source, can't be, selected) and the CC marks mcc_<key> are
// worked out when display_rev changes, so the wrapper reports them with the
// rest. The open list's marks msrc_<n> (wrapper/engine.h mpc_engine_popup() says which page's list is open) are
// reported by changed() as the list opens and closes. Every page with targets has the triangle and its own list
// (mod_pick_src on OSC, mod_pick_src_<t> on page t; the triangles likewise), so a pick says the page. MPC echoes what is reported as a set of
// the same value: mod_mode, the marks and a 0 soon after mod_pick or a list went back to 0 ignore host writes.
// Pick mode's undo: MPC's UNDO puts back what a tap changed (see Undo below), so each tap in pick mode is a step the
// engine can take back: the routings and pick mode's state before and after it.
// The MOD list (the MOD page, see "The MOD list" below): the edited scene's routings as rows, sorted by target, each
// with its number, source (a popup that re-routes it), target and depth; NEW (the MOD page's source list) starts pick
// mode, CLEAR removes the selected row, CLEAR ALL asks, then removes them all. Its taps are UNDO steps as pick mode's.
//
// FX: Spring Reverb is not built (tools/gen_params.py REMOVED_FX); a patch that uses it loads with that slot off.
// Output: Surge's stereo out, through RMXXXL's brickwall limiter (-0.3 dBFS), to MPC's int16.
// State: the whole Surge patch (Surge's own saveRaw: parameters, modulation, wavetables, step sequences, MSEGs) as
// base64 text in the plugin chunk, with the page selections in front.
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <iterator>
#include <string>
#include <pthread.h>
#include <condition_variable>
#include <mutex>
#include <chrono>
#include <unordered_map>
#include <vector>

#include "SurgeSynthesizer.h"
#include "SurgeStorage.h"
#include "ModulatorPresetManager.h"
#include "FxPresetAndClipboardManager.h"
#include "dsp/Effect.h"
#include "dsp/Oscillator.h"
#include "dsp/oscillators/AliasOscillator.h"
#include "dsp/oscillators/StringOscillator.h"

#include "audio_link.h"
#include "denormals.h"
#include "diag.h"
#include "hostlog.h"
#include "filmstrip_purge.h"
#include "limiter.h"
#include "mseg_edit.h"
#include "lfo_view.h"
#include "param_ids.h"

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
const int kNumKeys = sizeof(kKeys) / sizeof(kKeys[0]);
static_assert(sizeof(kKeys) / sizeof(kKeys[0]) == P_COUNT, "param_table.inc and param_ids.h disagree");

const char *kWtPictures[] = {
#include "wt_pictures.inc"
};
const int kNumWtPictures = sizeof(kWtPictures) / sizeof(kWtPictures[0]);

#include "value_fit.inc"

// whether MPC cuts this value text in pop-over target t's box (value_fit.inc): wider than its room even narrowed to
// kFitMinScale. The sum of advances leaves out kerning and JUCE's sub-pixel layout, so a text within 1 px of the room
// counts as cut (OSC's value texts, all types: the closest cut one needs 86.2 px of 86, the closest that fits 81)
bool valueCut(const char *s, int t) {
  const int *adv = kFitAdv[kFitTargets[t].font];
  long w = 0;
  for (const unsigned char *c = (const unsigned char *)s; *c; ++c) {
    if (*c >= 32 && *c < 127) w += adv[*c - 32];
    else if ((*c & 0xc0) != 0x80) w += adv[95];       // a UTF-8 sequence's first byte
  }
  return w * kFitMinScale >= kFitTargets[t].room - 64;
}

// the pop-over target a parameter is (its index in kFitTargets), or -1
int popTarget(int param) {
  static int of[P_COUNT];
  static bool init = false;
  if (!init) {
    for (int &x : of) x = -1;
    for (int t = 0; t < (int)(sizeof kFitTargets / sizeof kFitTargets[0]); ++t) of[kFitTargets[t].param] = t;
    init = true;
  }
  return param >= 0 && param < P_COUNT ? of[param] : -1;
}

const float kSampleRate = 44100.0f;
const char *const kVersion = "0.2.0";
const uint64_t kGestureFrames = 15435;   // 0.35 s: trigger sets closer than this are one Q-Link turn
const int kRemovedFx[] = {27};           // Spring Reverb (Surge's fx type number)
const char *kSlotNames[n_fx_slots] = {"A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4",
                                      "S1", "S2", "S3", "S4", "G1", "G2", "G3", "G4"};

std::unordered_map<std::string, int> &keyIndex() {
  static std::unordered_map<std::string, int> m;
  if (m.empty())
    for (int i = 0; i < kNumKeys; ++i) m[kKeys[i].key] = i;
  return m;
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---- value text, compact ----------------------------------------------------------------------------------------
// Surge's value text for the values under the controls, shortened so it can be drawn bigger in a control's width
// (a Force's screen is ~215 ppi): no trailing zeros after a decimal point ("12.50" -> "12.5", "0.00" -> "0"), short
// units ("semitones" -> "st", "cents" -> "ct"), "(Left)" / "(Right)" / "(Center)" -> "L" / "R" / "C".
std::string compactValue(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    if (isdigit((unsigned char)in[i])) {                      // a number: no trailing zeros, 4 significant digits
      size_t j = i;
      while (j < in.size() && isdigit((unsigned char)in[j])) ++j;
      std::string num = in.substr(i, j - i);
      if (j + 1 < in.size() && in[j] == '.' && isdigit((unsigned char)in[j + 1])) {
        size_t k = j + 1;
        while (k < in.size() && isdigit((unsigned char)in[k])) ++k;
        std::string frac = in.substr(j + 1, k - j - 1);
        // at most 4 significant digits ("297.94" -> "297.9"), Hz from 1000 up in kHz ("3838.59 Hz" -> "3.84 kHz")
        double v = atof(in.substr(i, k - i).c_str());
        bool khz = in.compare(k, 3, " Hz") == 0 && v >= 1000.0;
        if (khz) v /= 1000.0;
        int ints = 1;
        for (double t = v; t >= 10.0; t /= 10.0) ++ints;
        int dec = std::max(0, std::min((int)frac.size(), 4 - ints));
        char t[64];
        snprintf(t, sizeof t, "%.*f", dec, v);
        num = t;
        if (num.find('.') != std::string::npos) {
          while (num.back() == '0') num.pop_back();
          if (num.back() == '.') num.pop_back();
        }
        if (khz) num += " k", k += 1;                          // " Hz" -> " kHz"
        j = k;
      }
      out += num;
      i = j;
      continue;
    }
    out += in[i++];
  }
  if (out == "-0" || out.compare(0, 3, "-0 ") == 0) out.erase(0, 1);
  static const char *const kShort[][2] = {{" semitones", " st"}, {" semitone", " st"}, {" cents", " ct"},
                                          {" (Left)", " L"}, {" (Right)", " R"}, {" (Center)", " C"}};
  for (auto &r : kShort) {
    size_t at = out.find(r[0]);
    if (at != std::string::npos) out.replace(at, strlen(r[0]), r[1]);
  }
  return out;
}

// ---- base64 (the state chunk is text) ---------------------------------------------------------------------------
const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64enc(const unsigned char *d, size_t n) {
  std::string o;
  o.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    o += kB64[v >> 18 & 63];
    o += kB64[v >> 12 & 63];
    o += i + 1 < n ? kB64[v >> 6 & 63] : '=';
    o += i + 2 < n ? kB64[v & 63] : '=';
  }
  return o;
}

bool b64dec(const char *s, std::vector<unsigned char> &out) {
  int val[256];
  for (int i = 0; i < 256; ++i) val[i] = -1;
  for (int i = 0; i < 64; ++i) val[(unsigned char)kB64[i]] = i;
  uint32_t acc = 0;
  int bits = 0;
  out.clear();
  for (; *s; ++s) {
    if (*s == '=') break;
    int v = val[(unsigned char)*s];
    if (v < 0) return false;
    acc = acc << 6 | v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back((unsigned char)(acc >> bits & 0xff));
    }
  }
  return true;
}

// ---- the instance -----------------------------------------------------------------------------------------------
struct ModSlot {
  long ptag;
  int src, srcScene, index;
};

struct Inst : public SurgeSynthesizer::PluginLayer {
  SurgeSynthesizer *synth = nullptr;
  std::unordered_map<std::string, Parameter *> byName;
  std::vector<int> wtPicOf;             // wt_list index -> picture (1-based; 0: none)

  int osc = 0, lfo = 0, fxPos = 0;      // the selected oscillator, LFO (Surge's 0-11) and FX slot (display position 0-15)
  int browse = 0;                       // patch browse position in patchOrder
  std::vector<int> patchOrder, wtOrder; // Surge's orderings with the user's own first (the knob reaches them)
  std::string loadedPath, loadedName = "Init";
  // LOAD runs Surge's loadPatch on our own thread. While it runs nothing else touches the synth: render() plays
  // silence, set() and MIDI are dropped and get() answers from textCache (the last answer per key). The wrapper
  // serializes every engine call, so `loading` is only read and written under its lock; the loader thread only sets
  // loadDone. (Surge's own patch-load thread let the host's reads, notes and Q-Links run into the half-loaded patch:
  // a Force crashed on LOAD, 2026-10-13; test/engine_test.cpp testLoadWhileHostReads under ThreadSanitizer.)
  bool loading = false;
  pthread_t loader;
  bool loaderRunning = false;
  int loadId = -1;
  std::atomic<bool> loadDone{false};
  std::unordered_map<std::string, std::string> textCache;
  int modSlot = 0;                      // 0-based; == count: a new routing
  int modNewSrc = ms_lfo1;              // the source a new routing gets
  bool learn = false;
  std::string modMsg;
  // Pick mode (modulation from any page, see the top of this file): on from a source picked in a page's MOD list until
  // DONE. picked: a plate was tapped, and modSlot is that routing (DEPTH and CLEAR act on it); before that they act on
  // nothing. pickShown: the plate lit for kFlashFrames after its tap (mod_pick, 0: none).
  static constexpr int kTargets = MOD_TARGET_COUNT;
  static constexpr uint64_t kFlashFrames = 44100 / 4;
  static constexpr float kNewDepth = 0.25f;
  bool pickOn = false, picked = false;
  int pickSrc = 0;                      // the active source (0: none; the MOD triangle starts pick mode with none)
  int pickTgt = 0;                      // the selected control: its target number (mod_pick's option), 0 none
  // LEARN (MIDI learn on the selected control, Surge's own; see "LEARN" below): learnTag the Surge parameter armed
  // (-1: none), learnMacro the macro armed (-1: none). pickCC: the selected control's entry is its learned CC (a tap
  // on its plate steps through its routings, then its CC): CLEAR forgets it, DEPTH is dimmed
  int learnTag = -1, learnMacro = -1;
  bool pickCC = false;
  std::vector<int> ccTargets[128];      // the targets each CC moves now (worked out again when rev changes)
  unsigned ccRev = ~0u;
  std::vector<int> ccDirty;             // parameters a CC moved, to report (changed()); ccFlag: in ccDirty already
  std::vector<char> ccFlag = std::vector<char>(P_COUNT, 0);
  int pickShown = 0;
  uint64_t pickUntil = 0;
  std::string pickMsg;
  bool asking = false;                  // CL.ALL tapped: THIS PAGE / ALL PAGES / CANCEL shown (mod_ask)
  static constexpr const char *kSourceNames[MOD_SOURCE_COUNT] = MOD_SOURCE_NAMES;
  int pickPage = 0;                     // the page whose list the source was picked from (CLEAR ALL's "other pages")
  int listPage = -1;                    // the page whose source list is open (-1: none)
  static constexpr int kSources = MOD_SOURCE_COUNT;
  static constexpr int kPages = MOD_PAGE_COUNT;
  static constexpr int kListParam[kPages] = MOD_LIST_PARAMS;   // each page's source list (-1: none)
  static constexpr int kStartParam[kPages] = MOD_START_PARAMS; // each page's MOD triangle (-1: none)
  static constexpr const char *kPageNames[kPages] = MOD_PAGE_NAMES;
  static constexpr int kTargetPage[kTargets] = MOD_TARGET_PAGES;
  unsigned char srcMarks[kSources], srcShown[kSources];   // msrc_<n>: worked out (srcMarkStates()), reported
  unsigned srcMarksRev = 0;
  int srcMarksPage = -2;
  int targetParam[kTargets];            // mod_pick option n's control: kKeys index of PICK_TARGETS[n - 1]
  static constexpr int kMacroFirst = MOD_MACRO_FIRST;          // targets from here (0-based) are the macro knobs (then
                                                               // the scene, then PATCH's SCENE row: Surge's again)
  static constexpr int kSceneTgt = MOD_SCENE_TARGET + 1;       // target n of the scene selector (A / B): LEARN only
  static constexpr int kMarkParam[kTargets] = MOD_MARK_PARAMS;     // each target's mark mm_<key>
  static constexpr int kCcMarkParam[kTargets] = MOD_CC_MARK_PARAMS; // and its CC mark mcc_<key>
  std::vector<int> tgtOfParam = std::vector<int>(P_COUNT, 0);   // parameter -> its target number (0: none)
  std::vector<int> markOf = std::vector<int>(P_COUNT, -1), ccMarkOf = std::vector<int>(P_COUNT, -1);   // -> target index
  int lastTgt[MOD_PAGE_COUNT] = {};     // per page: the control last moved (by MPC) or picked there (the triangle selects it)
  unsigned char marks[kTargets];        // mm_<key>: 0 None, 1 Mod, 2 Source, 3 Can't (markStates())
  unsigned marksRev = 0;                // the display_rev they were worked out for
  // Undo (pick mode's taps, see undoableSet())
  struct Route {
    ModSlot m;
    float depth;
    bool muted = false;
  };
  struct PickState {
    bool on, picked, asking, mlAsk;
    int src, page, tgt;
    ModSlot sel;
    std::string msg;
    int learnTag = -1, learnMacro = -1;
    bool cc = false;
  };
  // the MIDI learn mapping (LEARN, CLEAR of a CC, CHANNEL are UNDO steps too): each parameter's CC and channel, the macros'
  struct MidiMap {
    std::vector<std::array<int, 3>> p;  // Surge parameter id, midictrl, midichan
    std::array<int, n_customcontrollers> ctl{}, chan{};
    bool operator==(const MidiMap &o) const { return p == o.p && ctl == o.ctl && chan == o.chan; }
  };
  struct PasteSnap;                     // (Copy / paste)
  struct Step {
    int param, value;
    unsigned char kBefore, kAfter;      // the rest MPC read before the tap (its UNDO sets it), and after (its REDO)
    std::vector<Route> before, after;
    PickState pb, pa;
    MidiMap mb, ma;
    std::shared_ptr<PasteSnap> paste;   // a PASTE's or SWAP's (Copy / paste): what it changed, before and after
  };
  std::vector<Step> undoSteps, redoSteps;
  static constexpr size_t kMaxSteps = 64;
  static constexpr float kZeroDepth = 1e-5f;    // DEPTH 0: the least depth that keeps a routing (P_MOD_DEPTH)
  // The MOD list (the MOD page): rows mlTop.. of mlSlots(); the selected routing (mlHasSel), CLEAR ALL's question
  static constexpr int kRows = ML_ROWS;
  static constexpr int kRowStride = P_ML_ROW_2 - P_ML_ROW_1;   // a row's parameters: row, num, src, tgt, depth
  int mlTop = 0;
  ModSlot mlSelM{-1, 0, 0, 0};
  bool mlHasSel = false, mlAsk = false, mlWasPending = false;
  std::string mlMsg;
  unsigned char restK[P_COUNT];         // which of its three rests an undoable parameter is at (restValue)
  bool restDue[P_COUNT];                // ... and is to be reported there (changed())
  bool restAny = false;                 // some restDue[] is set
  // The pop-over (see "The pop-over" below): the sub-page shown (0: closed, 1 BROWSE, 2 VOICE, 3 the keyboard over
  // BROWSE), the one its tabs chose
  static constexpr uint64_t kAuditionFrames = 44100 * 3 / 10;
  static constexpr uint64_t kTouchFrames = 44100 / 2;   // pb_nav moving this soon after a pad's touch: the finger drags
  static constexpr float kWheelStep = 0.01f;            // a data wheel click (1.28 / 128, docs/NOTES.md "Input probe")
  static constexpr uint64_t kDragQuiet = 44100 * 8 / 100;   // a drag without a move this long: the finger has let go
  static constexpr uint64_t kSpeedFrames = 44100 / 10;  // a drag's speed: over its last moves this long
  static constexpr size_t kKbMax = 40;                  // the keyboard's text, at most
  int vpView = 0, vpPage = 1;
  // A browser's catalog (see "The pop-over", "The wavetable browser" and "Modulator presets" below): 0 the patches
  // (BROWSE), 1 the wavetables (the OSC page's browser), 2 the modulator presets (pick mode's PRESET). Every item's source and type (per position in patchOrder or wtOrder), the
  // lists, what is selected and shown; the same lists, pads and parameters show whichever catalog's view is up.
  struct Cat {
    std::vector<std::string> sources, typeNames;
    std::vector<int> posSource, posType;
    std::vector<std::string> nameLower;   // every item's name in lower case (the search)
    std::vector<int> types;               // the selected source's types: -1 (All), then indices into typeNames
    std::vector<int> list;                // the item list's rows: positions, or a source's title (-1 - source)
    std::vector<int> inGroup;             // per source: its items in the list (a title's count)
    int items = 0;                        // items in the list (its titles not counted)
    int src = 0, type = 0;                // the selected rows of SOURCE (sources) and TYPE (types)
    std::string wantType = "All";         // the type last chosen: selected again in every source that has it
    int top[3] = {0, 0, 0};               // each list's first row shown
    float barV[3] = {0, 0, 0};            // each scroll bar's thumb top, as reported (pbBarSync) or as MPC set it
    float barEnd[3] = {0, 0, 0};          // ... and its end (the thumb as long as the share of the list shown)
    bool fresh = true;                    // no source or type chosen yet: the selected item's, when the view opens
    std::string find;                     // the search text
    std::vector<std::string> words;       // ... lower case, its words
  };
  Cat cats[5];
  int pbFocus = 0, pbLastFocus = 3;     // the column the data wheel steps (PB_FOCUS: 0 none shown yet), the last one
  float navHost = 0.5f;                 // pb_nav as reported to MPC (its next move is from there, or ...)
  float navMpc = 0.5f;                  // ... from the value MPC set last, when it didn't take the one reported
  // browser.conf's feel of a drag: the rows' speed (1: they follow the finger; a pad's knob is PB_DRAG_ROWS rows
  // tall, gen_params), at most this many times that for a fast drag, the glide after it (its time constant in seconds;
  // 0: none)
  float dragSpeed = 1.f, dragAccel = 1.f, flingTime = 0.5f;
  bool logMoves = false;                // browser.conf log_moves: every host set of pb_nav and the scroll bars logged
  struct Touch {                        // a pad's touch: a tap, or the start of a drag
    int col = -1;                       // its column (-1: none)
    uint64_t at = 0;                    // its time, then its last drag move's
    uint64_t start = 0;                 // its time
    float acc = 0, moved = 0;           // rows dragged not yet scrolled; all rows dragged
    int moves = 0;                      // the drag's moves of pb_nav (0: a tap so far)
    bool ended = false;                 // ... none for kDragQuiet: the finger let go (logged, glides on)
    float v0 = 0, vMin = 0, vMax = 0, maxStep = 0, rows = 0;   // (the log: pb_nav at the start, its range, the
                                                               // largest move, the rows scrolled)
    static constexpr int kN = 32;       // the last moves: time, units of pb_nav, rows (the speed, the glide's)
    uint64_t sAt[kN] = {};
    float sD[kN] = {}, sRows[kN] = {};
    int sN = 0;
    bool undo = false;                  // the tap selected a row, which a drag takes back:
    int prevSel = -1, prevBrowse = 0;   // ... the column's selection before it
    std::string prevType;               // ... (SOURCE: the type selected before)
    bool prevDue = false;               // ... (PATCHES: the audition pending before)
    uint64_t prevAt = 0;
    int prevCat = 0;
  } touch;
  struct Fling {                        // the glide after a fast drag: rows per second, slowing down
    int col = -1;                       // its column (-1: none)
    float speed = 0, acc = 0;           // rows / s; rows not yet scrolled
  } fling;
  bool pbGroup = true, pbInfo = true, pbMacros = true, pbOpts = false;   // browser.conf: group by source, source / type on the rows
  int kbBack = 1;                       // the view the keyboard goes back to (BROWSE or the wavetable browser)
  std::string kbText;                   // the keyboard's text
  int kbShift = 0;                      // 0 off, 1 the next letter a capital, 2 every letter
  enum { KB_FX = 1, KB_NAME, KB_CATEGORY, KB_AUTHOR, KB_COMMENT, KB_MACRO };
  int kbSave = 0;                       // what the keyboard names, not a search: KB_FX an FX preset (FX presets' SAVE),
                                        // KB_NAME... KB_COMMENT SAVE AS's steps, KB_MACRO a macro (its name tapped)
  int psView = 0;                       // SAVE AS, a macro's name: the view DONE goes back to (0: the page)
  std::string psName, psCat, psAuthor;  // ... the name, category and author the steps before gave
  std::string psComment;                // ... the comment step's text to start from (kept whole if left so)
  int psMacro = 0;                      // the macro named (0-7)
  bool auditionDue = false;             // an item was selected: load it at auditionAt (once the selection rests)
  uint64_t auditionAt = 0;
  int auditionCat = 0;                  // ... a patch (0) or a wavetable (1)
  int wtBrowse = -1;                    // the wavetable selected in the browser while it waits to load (wtOrder)
  // the modulator presets (catalog 2, see "Modulator presets"): every .modpreset, the user's first, in Surge's order
  struct ModPreset {
    std::string name, path, src, type, sub;   // its source (Factory, User), type (its top folder), the folder under it
  };
  std::vector<ModPreset> mpList;
  int mpBrowse = -1;                    // the preset selected (mpList): waiting to load, or loaded
  // the FX presets (catalog 3, see "FX presets"): every .srgfx of a type SurgeXXL has, the user's first
  struct FxPreset {
    Surge::Storage::FxUserPreset::Preset p;   // (Surge's scan: the type and the parameters, in memory)
    std::string src, type, sub;               // its source (Factory, User), type (the effect's name), the folder under it
  };
  std::vector<FxPreset> fpList;
  int fpBrowse = -1;                    // the preset selected (fpList): waiting to load, or loaded
  int fpLoaded = -1;                    // the preset loaded last into the slot (-1: none since PRESETS)
  int fpPos = 0;                        // the slot they load into (a display position, as fxPos)
  struct TuningFile {
    std::string path, name, src, type, sub;   // the file, its name (the file's), source (Factory, User), type, folder
    bool kbm = false;                         // a keyboard mapping (.kbm), else a scale (.scl)
  };
  std::vector<TuningFile> tnList;
  int tnBrowse = -1;                    // the file selected (tnList): waiting to load, or loaded
  int tnLoaded = -1;                    // the file loaded last (-1: none since TUNING)
  std::string tnErr;                    // the last file Surge couldn't read, and why
  std::string tnNameKey, tnNameVal;     // the scale now (its text) and its file's name, once looked up (tnScaleName)
  int mpLoaded = -1;                    // the preset loaded last into the LFO (-1: none since PRESET)
  int mpScene = 0, mpLfo = -1;          // the LFO the presets load into: its scene, Surge's LFO (0-5 voice, 6-11 scene)
  long mpPtag = -1;                     // the control PRESET was for (-1: none, the LFO becomes the active source)
  int mpPrevSrc = 0;                    // ... the active source before (REVERT)
  bool mpNew = false, mpMade = false;   // the LFO had no routing: the routing to the control is made at the first load
  bool slotPreset = false;              // the bar's slot: PRESET (else LEARN); browser.conf bar_button
  // the OSC page's wavetable name and folder pads (wt_tap, wt_cat_tap on wt_nav): the one touched last has the wheel
  int wtFocus = 0;                      // 1 the name (steps the table), 2 the folder
  bool wtTouched = false;               // a pad was touched: wt_nav moving soon after it is a drag
  uint64_t wtTouchAt = 0;               // the touch's time, then the drag's last move's
  int wtMoves = 0;                      // the drag's moves
  float wtNavHost = 0.5f, wtNavMpc = 0.5f, wtDragAcc = 0;
  std::string revertState;              // the sound before the first patch the browser loaded (REVERT)
  bool haveRevert = false, revertArmed = false;
  int armBrowse = 0, revertBrowse = 0;  // the browse position when REVERT was armed; the one REVERT puts back

  float outL[BLOCK_SIZE], outR[BLOCK_SIZE];
  int outPos = BLOCK_SIZE;
  // the audio input: what a SurgeXXL Audio Send on some track hands over (src/audio_link.h), into Surge's input
  // before each block (the Audio In oscillator, Vocoder, Ring Modulator and Audio Input effects read it)
  sxxl_link_t *link = nullptr;
  sxxl_rx_t rx;
  bool rxLive = false;                  // a sender was there at this host block's start
  std::vector<float> bufL, bufR;
  sxxl::Limiter lim;

  uint64_t frames = 0;
  unsigned rev = 1;
  int revAgain = 0;                     // blocks until a second display_rev bump (Surge applies type changes later)
  float trigLast[P_COUNT];
  uint64_t trigAt[P_COUNT];
  double ppq = -1, bpm = 120;
  int playing = 0;

  std::string userDir;

  // the OSC page's waveform (see the top of this file)
  static constexpr int kWaveCols = P_WF_128 - P_WF_1 + 1;
  static constexpr int kWavePeriod = 512;      // samples per cycle at Surge's oversampled rate
  static constexpr int kWaveWarm = 2 * kWavePeriod;   // rendered first, so band-limited oscillators settle
  static constexpr int kWaveSlice = 3;         // display oscillator blocks per host block: a cycle in ~8 host blocks
  int waveLevels = 2;                          // levels per column (the wf_/wb_ parameters' range)
  unsigned char waveTop[kWaveCols], waveBot[kWaveCols];       // the last finished cycle: each column's max and min
  unsigned char shownTop[kWaveCols], shownBot[kWaveCols];     // what MPC was told
  int waveCursor = 0;                          // the beam: the column it passes next
  bool waveBotDue = false;                     // the beam's column still has its bottom to report
  float waveBudget = 0;                        // columns the beam may pass before the next block
  float waveSweep = 2;                         // display.conf "sweep": columns per 128 frames; 0: all at once
  bool waveOff = false;                        // display.conf "sweep = off", or tapped off: nothing drawn or reported
  int waveIntervalMs = 50;                     // display.conf "interval_ms": how often a changed oscillator is redrawn
  uint64_t waveHash = 0;                       // what the last finished (or the running) cycle shows
  uint64_t waveStruct = 0;                     // the running cycle's oscillator, type and table (waveKey's first part)
  uint64_t waveAt = 0;                         // frames when the last cycle started
  unsigned char *oscBuf = nullptr;             // the display oscillator is built here (16-byte aligned)
  Oscillator *dispOsc = nullptr;               // the display oscillator while a cycle is being rendered
  float dispNote = 60;
  int dispSample = 0;                          // samples of the cycle rendered so far (warm-up included)
  float colMax[kWaveCols], colMin[kWaveCols], colLast[kWaveCols];
  // the audio input on the display: an oscillator that plays the input (Audio In; String's Audio In exciter; Alias's
  // audio buffer wave) is drawn from the input Surge actually got, kept here at the oversampled rate (capIn, after each
  // block), and redrawn every interval while a Send is live, like a scope: the display oscillator reads that history in
  // place of storage.audio_in, and the cycle starts at a rising zero crossing of its output
  static constexpr int kCapLen = 16384;        // ~186 ms at 88.2 kHz; a power of two
  static constexpr int kScopePeriod = 2048;    // Audio In's window: ~23 ms (other oscillators: one cycle, kWavePeriod)
  float capL[kCapLen], capR[kCapLen];
  uint32_t capW = 0;                           // samples captured so far
  bool dispInput = false;                      // the running cycle is drawn from the input
  uint32_t dispRead = 0;                       // the input sample the display oscillator reads next
  int dispWarm = kWaveWarm, dispPeriod = kWavePeriod;
  int dispWait = 0;                            // samples waited for the zero crossing (-1: started)
  float dispPrev = 0.f;
  bool inputDrawn = false;                     // the display shows live input (one more cycle when it stops: silence)
  int waveUs = 0;                              // the slowest slice so far (the offline test reads it)
  // the MSEG editor (STEP SEQ's MSEG sub-page, mseg_edit.h): the selected point, the curve as MPC shows it; its touch
  // strips' drag (ms_drag, as wt_nav: a drag soon after a strip's touch moves the selected point, otherwise the data
  // wheel steps the selection); a note in its info line for a while (msNoteUntil)
  sxxl::MsegEdit mseg;
  sxxl::LfoView lview;                  // ENV / LFO's wave display (lfo_view.h)
  unsigned lvBlocks = 0;
  float msDragHost = 0.5f, msDragMpc = 0.5f;
  bool msTouched = false;
  uint64_t msTouchAt = 0;
  int msMoves = 0;
  std::string msNote;
  uint64_t msNoteUntil = 0;
  // the formula view (STEP SEQ's FORMULA sub-page, gen_params "the formula view"): the selected LFO's code wrapped into
  // lines (fsLines, each with its number or 0 for a wrapped part: fsNums) for fsKey (its formula, scene and LFO), the
  // first one shown (fsTop); its pad's drag as ms_drag's
  std::vector<std::string> fsLines;
  std::vector<int> fsNums;
  uint64_t fsKey = 0;
  int fsTop = 0;
  float fsDragHost = 0.5f, fsDragMpc = 0.5f, fsDragAcc = 0;
  bool fsTouched = false;
  uint64_t fsTouchAt = 0;
  int fsMoves = 0;
  // the value pop-overs (value_pop, see the top of this file): up for kPopFrames after their control is set.
  // kPopListShare: a list pops up for every value when at least this share of them is cut (0: every list always; above
  // 1: only a value that is cut), a candidate for a preference
  static constexpr uint64_t kPopFrames = 44100;
  static constexpr float kPopListShare = 0.5f;
  int popWant = 0;                             // the pop-over that should be up: target 1.., 0 none
  int popShown = 0;                            // what MPC was told
  uint64_t popUntil = 0;                       // frames when it goes
  // the plugin's own timing, shown under the waveform from the last tap on it: song_pos() opens every host block,
  // before the wrapper's reports to MPC and the rendering, so a block's work is from there to the end of its last render
  using Clock = std::chrono::steady_clock;
  Clock::time_point blockStart, renderEnd;
  bool haveBlock = false;
  int blockFrames = 128;
  int peakPct = 0;                             // the most of a block's time the plugin took in the last 1.5-3 s (5 % steps)
  int peakNow = 0, peakPrev = 0;               // ... in this 1.5 s window and in the one before it
  Clock::time_point peakWindow;
  int lateBlocks = 0;                          // blocks that began more than two block times after the one before

  void surgeParameterUpdated(const SurgeSynthesizer::ID &, float) override {}
  void surgeMacroUpdated(long, float) override {}

  // ---- Surge parameters ----
  SurgePatch &patch() { return synth->storage.getPatch(); }
  int scene() { return clampi(patch().scene_active.val.i, 0, n_scenes - 1); }
  int lfoIndex() { return lfo; }          // LFO 1-6 = Surge's lfo0-5, S-LFO 1-6 = lfo6-11
  // A step's envelope retriggers (STEP SEQ's F and A): Surge's trigmask has, per step, a bit for both envelopes (the
  // desktop's plain click), one for the Filter EG only (16 + step) and one for the Amp EG only (32 + step)
  bool seqTrig(int step, bool feg) {
    uint64_t m = patch().stepsequences[scene()][lfoIndex()].trigmask;
    return (m >> step & 1) || (m >> ((feg ? 16 : 32) + step) & 1);
  }
  void seqTrigSet(int step, bool feg, bool on) {
    bool f = feg ? on : seqTrig(step, true), a = feg ? seqTrig(step, false) : on;
    uint64_t &m = patch().stepsequences[scene()][lfoIndex()].trigmask;
    m &= ~((UINT64_C(1) << step) | (UINT64_C(1) << (16 + step)) | (UINT64_C(1) << (32 + step)));
    if (f && a) m |= UINT64_C(1) << step;
    else if (f) m |= UINT64_C(1) << (16 + step);
    else if (a) m |= UINT64_C(1) << (32 + step);
  }
  std::string lfoName() {
    char t[16];
    snprintf(t, sizeof t, lfo < n_lfos_voice ? "LFO %d" : "S-LFO %d", lfo % n_lfos_voice + 1);
    return t;
  }
  int fxSlot() { return fxslot_order[clampi(fxPos, 0, n_fx_slots - 1)]; }

  // A tempo-synced parameter (Surge's Tempo Sync: the LFO's rate with SYNC on, a delay time...) snaps to note lengths:
  // whole, triplet (x 4/3) and dotted (x 1.5) in each octave of its log2 value (Parameter::bound_value). Those are up to
  // 0.42 octave apart, while a Q-Link event or a data wheel click moves 1/128 or 1/100 of the range (an LFO rate's 16
  // octaves: 0.125 or 0.16), which snaps straight back: the control would never move. So a move that would snap back
  // to where it is goes to the next note length that way. Returns whether it handled the set.
  bool syncStep(Parameter *p, float v01) {
    if (!p->temposync || p->valtype != vt_float || !p->can_temposync()) return false;
    float lo = p->val_min.f, hi = p->val_max.f, cur = p->val.f, want = lo + v01 * (hi - lo);
    if (fabsf(want - cur) < 1e-5f) return false;
    Parameter probe = *p;
    probe.val.f = want;
    probe.bound_value();
    if (fabsf(probe.val.f - cur) > 1e-4f) return false;      // it lands on another length: as it is
    static const float kGrid[3] = {0.f, 0.4150375f, 0.5849625f};   // log2 of 1, 4/3, 3/2
    float best = want > cur ? 1e9f : -1e9f;
    for (int oct = (int)floorf(lo) - 1; oct <= (int)ceilf(hi); ++oct)
      for (float g : kGrid) {
        float x = oct + g;
        if (x < lo - 1e-4f || x > hi + 1e-4f) continue;
        if (want > cur ? (x > cur + 1e-3f && x < best) : (x < cur - 1e-3f && x > best)) best = x;
      }
    if (fabsf(best) > 1e8f) return true;                    // at the end of the range: stays
    // a hair above the length, so that rounding can't put it just under a whole octave (which snaps to the dotted
    // length below)
    float f = clampf((best + 1e-4f - lo) / (hi - lo), 0.f, 1.f);
    synth->setParameter01(synth->idForParameter(p), f, false, false);
    return true;
  }

  Parameter *resolve(const KeyDef &k) {
    char name[96];
    int o = 0;
    for (const char *s = k.pat; *s && o < (int)sizeof(name) - 4; ++s) {
      if (*s == '%' && s[1]) {
        ++s;
        if (*s == 's') o += snprintf(name + o, sizeof(name) - o, "%c", 'a' + scene());
        else if (*s == 'o') o += snprintf(name + o, sizeof(name) - o, "%d", osc + 1);
        else if (*s == 'l') o += snprintf(name + o, sizeof(name) - o, "%d", lfoIndex());
        else if (*s == 'x') o += snprintf(name + o, sizeof(name) - o, "%d", fxSlot() + 1);
      } else {
        name[o++] = *s;
      }
    }
    name[o] = 0;
    auto it = byName.find(name);
    return it == byName.end() ? nullptr : it->second;
  }

  void setInt(Parameter *p, int v) {
    if (p->valtype == vt_bool) {
      synth->setParameter01(synth->idForParameter(p), v ? 1.f : 0.f, false, true);
      return;
    }
    v = clampi(v, p->val_min.i, p->val_max.i);
    synth->setParameter01(synth->idForParameter(p), Parameter::intScaledToFloat(v, p->val_max.i, p->val_min.i), false, true);
  }

  // ---- create ----
  // Gen2: the decoded skin images earlier MPC apps left in RAM (filmstrip_purge.h), once per process, on a thread of
  // its own (it reads every process's open files)
  static void *purgeMain(void *) {
    time_t start = sxxl::processStart();
    if (!start) return nullptr;
    sxxl::PurgeResult r = sxxl::purgeFilmstrips("/var/volatile/tmp/filmstrips", start - 1);
    sxxl::Diag::get().log("filmstrips: %d left over by earlier MPC apps deleted (%.0f MB), %d kept, %d failed",
                          r.deleted, r.bytes / 1048576.0, r.kept, r.failed);
    return nullptr;
  }
  static void purgeOnce() {
    static std::atomic<bool> done{false};
    if (!sxxl::insideGen2Mpc() || done.exchange(true)) return;
    pthread_t t;
    if (pthread_create(&t, nullptr, purgeMain, nullptr) == 0) pthread_detach(t);
  }
  bool init(const char *dataDir) {
    std::string data = dataDir ? dataDir : "";
    // the user folder: "SurgeXXL" next to the folder the plugin's folder is in (<card>/Synths/<plugin>/data)
    std::string up = data;
    for (int i = 0; i < 3 && !up.empty(); ++i) {
      size_t sl = up.find_last_of('/');
      up = sl == std::string::npos ? "" : up.substr(0, sl);
    }
    userDir = (up.empty() ? std::string(".") : up) + "/SurgeXXL";
    surgeXXLUserDataPath() = userDir;
    sxxl::Diag::get().open(userDir);
    sxxl::Diag::get().install();
    sxxl::Diag::get().log("SurgeXXL %s: new instance, data %s", kVersion, data.c_str());
    hostlog_init(userDir.c_str(), kVersion), hostlogged = true;   // (host_events.log, if log.conf says so)
    purgeOnce();
    synth = new SurgeSynthesizer(this, data);
    synth->setSamplerate(kSampleRate);
    synth->time_data.tempo = 120;
    synth->time_data.ppqPos = 0;
    for (auto *p : patch().param_ptr) byName[p->get_storage_name()] = p;
    mapPictures();
    pbLoadConf();
    makeOrders();
    lim.Init();
    for (int i = 0; i < P_COUNT; ++i) trigLast[i] = 0, trigAt[i] = 0, restK[i] = 0, restDue[i] = false;
    for (int j = 0; j < kTargets; ++j) {
      targetParam[j] = keyIndex().at(kKeys[kMarkParam[j]].key + 3);   // "mm_<key>" -> <key>
      tgtOfParam[targetParam[j]] = j + 1, markOf[kMarkParam[j]] = j, ccMarkOf[kCcMarkParam[j]] = j;
      marks[j] = 0;
    }
    memset(srcMarks, 0, sizeof srcMarks), memset(srcShown, 0, sizeof srcShown);
    waveInit();
    wtStart();
    link = sxxl_link_open(1);
    sxxl_rx_init(&rx, link);
    if (!link) sxxl::Diag::get().log("audio link: cannot open (%s); no audio input", strerror(errno));
    sxxl::Diag::get().log("ready: %d patches, %d wavetables", numPatches(), (int)wtOrder.size());
    return true;
  }

  // ---- the OSC page's waveform ----
  void waveInit() {
    waveLevels = (int)kKeys[P_WF_1].hi + 1;
    int mid = (waveLevels - 1) / 2;
    memset(waveTop, mid, sizeof waveTop), memset(waveBot, mid, sizeof waveBot);
    memset(shownTop, mid, sizeof shownTop), memset(shownBot, mid, sizeof shownBot);
    if (posix_memalign((void **)&oscBuf, 16, oscillator_buffer_size)) oscBuf = nullptr;
    // display.conf: the sweep's pace, made the first time with the defaults (to tune on the device)
    std::string conf = userDir + "/display.conf";
    if (FILE *f = fopen(conf.c_str(), "r")) {
      char line[128];
      while (fgets(line, sizeof line, f)) {
        float v;
        if (strstr(line, "sweep") && strstr(line, "off")) waveOff = true;
        else if (sscanf(line, " sweep = %f", &v) == 1) waveSweep = clampf(v, 0.f, (float)kWaveCols);
        else if (sscanf(line, " interval_ms = %f", &v) == 1) waveIntervalMs = clampi((int)v, 0, 5000);
      }
      fclose(f);
    } else {
      waveSaveConf();
    }
    sxxl::Diag::get().log("display: %d columns, %d levels, sweep %g, interval %d ms", kWaveCols, waveLevels, waveSweep,
                          waveIntervalMs);
  }

  void waveSaveConf() {
    std::string conf = userDir + "/display.conf";
    if (FILE *f = fopen(conf.c_str(), "w")) {
      fprintf(f, "# SurgeXXL: the OSC page's waveform display. Read when an instance starts; a tap on the display\n"
                 "# steps the speed and writes it here.\n"
                 "# sweep: columns the display's beam passes per 128 audio frames (2.9 ms), left to right, redrawing\n"
                 "# those that changed; 0 = all at once; off = no drawing at all\n");
      if (waveOff) fprintf(f, "sweep = off\n");
      else fprintf(f, "sweep = %g\n", waveSweep);
      fprintf(f, "# interval_ms: at most one new cycle drawn per this many ms while a control turns\n"
                 "interval_ms = %d\n", waveIntervalMs);
      fclose(f);
    }
  }

  // a tap on the display: the next speed (off, then 1, 2, 4, 8 columns a block, then off again), the timing counted anew
  void waveTap() {
    static const float kSpeeds[] = {1, 2, 4, 8};
    if (waveOff) {
      waveOff = false, waveSweep = kSpeeds[0];
    } else {
      float next = 0;
      for (float v : kSpeeds)
        if (v > waveSweep + 0.01f) { next = v; break; }
      if (next > 0) waveSweep = next;
      else waveOff = true, waveAbort();
    }
    peakPct = peakNow = peakPrev = 0, lateBlocks = 0;
    waveSaveConf();
    sxxl::Diag::get().log("display: %s", waveInfo().c_str());
  }
  std::string waveInfo() {
    char t[96];
    if (waveOff) snprintf(t, sizeof t, "WAVE OFF  (tap to draw)    peak %d %%   late %d", peakPct, lateBlocks);
    else if (waveSweep <= 0) snprintf(t, sizeof t, "SWEEP ALL    peak %d %%   late %d", peakPct, lateBlocks);
    else snprintf(t, sizeof t, "SWEEP %g    peak %d %%   late %d", waveSweep, peakPct, lateBlocks);
    return t;
  }

  // the plugin's timing: called as each host block opens (song_pos) and as each render ends
  void blockOpens(int nframes) {
    auto now = Clock::now();
    if (haveBlock) {
      double period = blockFrames / (double)kSampleRate;
      double work = std::chrono::duration<double>(renderEnd - blockStart).count();
      double gap = std::chrono::duration<double>(now - blockStart).count();
      if (renderEnd > blockStart) {
        int pct = (int)ceil(work / period * 20.0) * 5;
        if (pct > peakNow) peakNow = pct;
      }
      // a rolling peak: a spike (a wavetable loading, a burst of notes) is gone 3 s later; late blocks are counted on
      if (std::chrono::duration<double>(now - peakWindow).count() >= 1.5) peakPrev = peakNow, peakNow = 0, peakWindow = now;
      peakPct = std::max(peakNow, peakPrev);
      if (gap > 2 * period + 0.001 && gap < 0.25) ++lateBlocks;   // a longer pause is the host idling, not a dropout
    }
    blockStart = now, blockFrames = nframes > 0 ? nframes : 128, haveBlock = true;
  }

  // what the display shows: the selected oscillator, its type and its table (a change of these ends a cycle being
  // rendered: the display oscillator was built for them), then its parameters as set, without modulation (a change
  // of these lets the cycle finish; the next one has the new values)
  uint64_t waveStructKey() {
    OscillatorStorage &o = oscData();
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix((uint32_t)scene()), mix((uint32_t)osc), mix((uint32_t)o.type.val.i);
    for (int i = 0; i < n_osc_params; ++i) mix(o.p[i].ctrltype);
    mix((uintptr_t)o.wt.TableF32Data), mix(o.wt.n_tables), mix(o.wt.size), mix((uint32_t)o.wt.current_id);
    return h;
  }
  uint64_t waveKey(uint64_t structKey) {
    OscillatorStorage &o = oscData();
    uint64_t h = structKey;
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (int i = 0; i < n_osc_params; ++i)
      mix((uint32_t)o.p[i].val.i), mix(o.p[i].deform_type), mix(o.p[i].extend_range);
    return h;
  }

  void waveAbort() {
    if (dispOsc) dispOsc->~Oscillator(), dispOsc = nullptr;
  }

  // a new cycle of the selected oscillator, rendered as Surge's own display renders it (one voice, no drift, the
  // parameters without modulation); the display oscillator reads its parameters from dispParams
  pdata dispParams alignas(16)[n_scene_params];
  void waveStart(uint64_t key, uint64_t structKey) {
    waveAbort();
    auto &st = synth->storage;
    OscillatorStorage &o = oscData();
    memcpy(dispParams, patch().scenedata[scene()], sizeof dispParams);
    dispParams[o.pitch.param_id_in_scene].f = 0;
    for (int i = 0; i < n_osc_params; ++i) dispParams[o.p[i].param_id_in_scene].i = o.p[i].val.i;
    dispOsc = spawn_osc(o.type.val.i, &st, &o, dispParams, oscBuf);
    waveHash = key, waveStruct = structKey, waveAt = frames, dispSample = 0;
    for (int c = 0; c < kWaveCols; ++c) colMax[c] = -1e9f, colMin[c] = 1e9f, colLast[c] = 0.f;
    if (!dispOsc) return;
    dispInput = usesInput();
    bool scope = o.type.val.i == ot_audioinput;
    if (!dispOsc->allow_display() && !scope) {   // (none of Surge's; Audio In is drawn from the input below)
      waveAbort();
      for (int c = 0; c < kWaveCols; ++c) colMax[c] = colMin[c] = colLast[c] = 0.f;
      wavePublish();
      return;
    }
    dispWarm = scope ? 256 : kWaveWarm;        // Audio In: only its filters to settle
    dispPeriod = scope ? kScopePeriod : kWavePeriod;
    dispWait = dispInput ? 0 : -1;             // a cycle from the input waits for a zero crossing, up to one period
    dispPrev = 0.f;
    // the history it reads: far enough back that the whole cycle (warm-up, wait, period) is already captured
    dispRead = capW - (uint32_t)(dispWarm + 2 * dispPeriod + BLOCK_SIZE_OS);
    dispNote = 69.f + 12.f * log2f((float)(st.dsamplerate_os / kWavePeriod / 440.0));
    dispOsc->init(dispNote, true, false);
  }

  // whether the selected oscillator plays the audio input
  bool usesInput() {
    OscillatorStorage &o = oscData();
    switch (o.type.val.i) {
      case ot_audioinput: return true;
      case ot_string: return o.p[StringOscillator::str_exciter_mode].val.i == StringOscillator::constant_audioin;
      case ot_alias: return o.p[AliasOscillator::ao_wave].val.i == AliasOscillator::aow_audiobuffer;
      default: return false;
    }
  }

  // the next slice of the running cycle; the finished cycle goes to the beam
  void waveSliceRender() {
    auto t0 = std::chrono::steady_clock::now();
    auto &st = synth->storage;
    float saved[2][BLOCK_SIZE_OS];
    if (dispInput) memcpy(saved, st.audio_in, sizeof saved);
    for (int b = 0; b < kWaveSlice && dispOsc; ++b) {
      if (dispInput)                           // the next stretch of the captured input, where Surge's is read
        for (int i = 0; i < BLOCK_SIZE_OS; ++i, ++dispRead)
          st.audio_in[0][i] = capL[dispRead & (kCapLen - 1)], st.audio_in[1][i] = capR[dispRead & (kCapLen - 1)];
      dispOsc->process_block(dispNote);
      for (int i = 0; i < BLOCK_SIZE_OS; ++i, ++dispSample) {
        if (dispSample < dispWarm) continue;
        float x = dispOsc->output[i];
        if (!std::isfinite(x)) x = 0.f;
        if (dispWait >= 0) {                   // waiting for a rising zero crossing (or a period, for a flat input)
          bool rise = dispPrev < 0.f && x >= 0.f;
          dispPrev = x;
          if (!rise && ++dispWait < dispPeriod) continue;
          dispWait = -1, dispSample = dispWarm;
        }
        int c = (dispSample - dispWarm) * kWaveCols / dispPeriod;
        if (c >= kWaveCols) break;
        colMax[c] = std::max(colMax[c], x), colMin[c] = std::min(colMin[c], x), colLast[c] = x;
      }
      if (dispWait < 0 && dispSample >= dispWarm + dispPeriod) waveAbort(), wavePublish();
    }
    if (dispInput) memcpy(st.audio_in, saved, sizeof saved);
    int us = (int)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    waveUs = std::max(waveUs, us);
  }
  int waveLevel(float v) {
    float mid = (waveLevels - 1) * 0.5f;
    return clampi((int)lroundf(mid + clampf(v / 1.05f, -1.f, 1.f) * mid), 0, waveLevels - 1);
  }
  // each column spans from the previous column's last sample too, so the curve connects like a line plot (a saw's
  // jump between two columns is drawn); the cycle repeats, so the first column connects to the last
  void wavePublish() {
    for (int c = 0; c < kWaveCols; ++c)
      if (colMax[c] < colMin[c]) colMax[c] = colMin[c] = colLast[c] = 0.f;
    for (int c = 0; c < kWaveCols; ++c) {
      float prev = colLast[(c + kWaveCols - 1) % kWaveCols];
      waveTop[c] = (unsigned char)waveLevel(std::max(colMax[c], prev));
      waveBot[c] = (unsigned char)waveLevel(std::min(colMin[c], prev));
    }
  }

  // after each rendered block (the audio thread, under the wrapper's lock like every engine call): the producer renders
  // a slice of the cycle, starting a new one when the oscillator changed; the beam moves on
  void waveTick(int n) {
    if (waveOff || !oscBuf) return;
    waveBudget = std::min(waveBudget + (waveSweep > 0 ? waveSweep * n / 128.f : (float)kWaveCols), (float)kWaveCols);
    uint64_t sk = waveStructKey();
    if (dispOsc && sk != waveStruct) waveAbort(), waveHash = 0;   // another oscillator, type or table: start over
    if (!dispOsc) {
      uint64_t key = waveKey(sk);
      // the input on the display: redrawn every interval while a Send is live, once more when it stops
      bool live = rxLive && usesInput();
      if (live || inputDrawn) {
        if (frames - waveAt >= (uint64_t)waveIntervalMs * 44) waveStart(key, sk), inputDrawn = live;
      } else if (key != waveHash && frames - waveAt >= (uint64_t)waveIntervalMs * 44) {
        waveStart(key, sk);
      }
    }
    if (dispOsc) waveSliceRender();
  }

  // whether a host set of parameter i to v moves it: MPC echoes what the wrapper reports (a type change moves every
  // slider, the engine's own value_pop and waveform) as a set of the value it has, which is nobody turning anything
  bool movesValue(int i, const char *key, float v) {
    char b[64];
    if (i == P_VALUE_POP || getNow(key, b, sizeof b) <= 0) return false;
    return fabsf(v - (float)atof(b)) > 1e-3f;
  }

  // after a host set of parameter i that moved it: its pop-over up for a second when MPC cuts its new value text or it
  // is a list that pops up whole (listPops), any pop-over down when not or when i is not a target (another control, a
  // type, a slot: the targets show something else now)
  void popAfterSet(int i) {
    int t = popTarget(i);
    char key[48], txt[256];
    snprintf(key, sizeof key, "%s_display", kKeys[i].key);
    if (t >= 0 && getNow(key, txt, sizeof txt) > 0 && (valueCut(txt, t) || listPops(i, t))) {
      popWant = t + 1;
      popUntil = frames + kPopFrames;
    } else {
      popWant = 0;
    }
  }

  // whether target t's parameter i is a list (a Surge whole-number parameter, up to 64 values) of whose distinct value
  // texts at least kPopListShare are cut
  bool listPops(int i, int t) {
    Parameter *p = kKeys[i].bind != B_ENGINE ? resolve(kKeys[i]) : nullptr;
    if (!p || p->valtype != vt_int || p->ctrltype == ct_none) return false;
    int lo = p->val_min.i, hi = p->val_max.i;
    if (hi <= lo || hi - lo >= 64) return false;
    std::vector<std::string> seen;
    int cut = 0;
    char txt[256];
    for (int v = lo; v <= hi; ++v) {
      p->get_display(txt, true, p->value_to_normalized((float)v));   // (Surge's getParameterDisplay(ID, ..., x) drops x)
      std::string s = compactValue(txt);
      if (std::find(seen.begin(), seen.end(), s) != seen.end()) continue;
      seen.push_back(s);
      cut += valueCut(s.c_str(), t);
    }
    return cut >= kPopListShare * seen.size();
  }

  // mpc_engine_changed: the pop-over first, then the waveform's columns
  int changed(char *key, int len) {
    if (restAny) {                              // a pick mode tap: back at a rest (a plate after its flash)
      bool more = false;                        // (restAny: one is due, so the ~2170 aren't scanned on every call)
      for (int i = 0; i < P_COUNT; ++i)
        if (restDue[i]) {
          if (i == P_MOD_PICK && pickShown && frames < pickUntil) { more = true; continue; }
          restDue[i] = false;
          if (i == P_MOD_PICK) pickShown = 0;
          return snprintf(key, len, "%s", kKeys[i].key) > 0;
        }
      restAny = more;
    }
    const unsigned char *sm = srcMarkStates();
    for (int n = 0; n < kSources; ++n)
      if (sm[n] != srcShown[n]) {
        srcShown[n] = sm[n];
        return snprintf(key, len, "%s", kKeys[P_MSRC_FIRST + n].key) > 0;
      }
    if (pickShown && frames >= pickUntil) {    // the tapped plate's flash is over
      pickShown = 0;
      return snprintf(key, len, "%s", kKeys[P_MOD_PICK].key) > 0;
    }
    if (!ccDirty.empty()) {                    // controls a learned CC moved (ccMoved())
      int i = ccDirty.back();
      ccDirty.pop_back(), ccFlag[i] = 0;
      return snprintf(key, len, "%s", kKeys[i].key) > 0;
    }
    if (popWant && frames >= popUntil) popWant = 0;
    if (popShown != popWant) {
      popShown = popWant;
      return snprintf(key, len, "%s", kKeys[P_VALUE_POP].key) > 0;
    }
    if (!loading) {
      if (int m = mseg.changed(); m >= 0) return snprintf(key, len, "%s", kKeys[m].key) > 0;
      if (int m = lview.changed(); m >= 0) return snprintf(key, len, "%s", kKeys[m].key) > 0;
    }
    return waveChanged(key, len);
  }

  // mpc_engine_changed: the beam goes round the columns at the sweep's pace; each column it passes that differs from
  // what MPC shows is reported, its top and its bottom one after the other
  int waveChanged(char *key, int len) {
    if (loading) return 0;
    if (waveBotDue) {
      waveBotDue = false;
      int c = (waveCursor + kWaveCols - 1) % kWaveCols;
      shownBot[c] = waveBot[c];
      return snprintf(key, len, "wb_%d", c + 1) > 0;
    }
    if (waveOff) return 0;
    while (waveBudget >= 1.f) {
      int c = waveCursor;
      waveCursor = (waveCursor + 1) % kWaveCols;
      waveBudget -= 1.f;
      bool top = shownTop[c] != waveTop[c], bot = shownBot[c] != waveBot[c];
      if (top) {
        shownTop[c] = waveTop[c];
        waveBotDue = bot;
        return snprintf(key, len, "wf_%d", c + 1) > 0;
      }
      if (bot) {
        shownBot[c] = waveBot[c];
        return snprintf(key, len, "wb_%d", c + 1) > 0;
      }
    }
    return 0;
  }

  void mapPictures() {
    auto &st = synth->storage;
    std::string data = st.datapath.generic_string();
    if (!data.empty() && data.back() != '/') data += '/';
    std::unordered_map<std::string, int> pic;
    for (int i = 0; i < kNumWtPictures; ++i) pic[kWtPictures[i]] = i + 1;
    wtPicOf.assign(st.wt_list.size(), 0);
    for (size_t i = 0; i < st.wt_list.size(); ++i) {
      std::string p = st.wt_list[i].path.generic_string();
      if (p.compare(0, data.size(), data) == 0) {
        auto it = pic.find(p.substr(data.size()));
        if (it != pic.end()) wtPicOf[i] = it->second;
      }
    }
  }

  ~Inst() {
    if (hostlogged) hostlog_release();
    waveAbort();
    if (synth) {
      joinLoader();                             // a load in flight finishes first
      wtStop();
      delete synth;
    }
    sxxl_link_close(link, 1);
    free(oscBuf);
  }

  bool hostlogged = false;                      // hostlog_init() made (released as the instance goes)
  void bump() { ++rev; revAgain = 3; }

  // ---- patches ----
  void makeOrders() {
    auto &st = synth->storage;
    patchOrder.clear();
    for (int id : st.patchOrdering)
      if (st.patch_list[id].category >= st.firstUserCategory) patchOrder.push_back(id);
    for (int id : st.patchOrdering)
      if (st.patch_list[id].category < st.firstUserCategory) patchOrder.push_back(id);
    wtOrder.clear();
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category >= st.firstUserWTCategory) wtOrder.push_back(id);
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category < st.firstUserWTCategory) wtOrder.push_back(id);
    mpScan(), fpScan(), tnScan();
    pbBuild(0), pbBuild(1), pbBuild(2), pbBuild(3), pbBuild(4);
  }
  int numPatches() { return (int)patchOrder.size(); }
  int patchAt(int pos) {
    auto &o = patchOrder;
    if (o.empty()) return -1;
    return o[clampi(pos, 0, (int)o.size() - 1)];
  }
  std::string categoryName(int cat) {
    auto &st = synth->storage;
    if (cat < 0 || cat >= (int)st.patch_category.size()) return "";
    const char *root = cat >= st.firstUserCategory ? "USER" : (cat >= st.firstThirdPartyCategory ? "3RD PARTY" : "FACTORY");
    return std::string(root) + "  " + st.patch_category[cat].name;
  }
  void loadBrowsed() {
    int id = patchAt(browse);
    if (id < 0 || loading) return;
    loadedPath = synth->storage.patch_list[id].path.generic_string();
    loadedName = synth->storage.patch_list[id].name;
    joinLoader();
    waveAbort();                               // the display oscillator belongs to the patch being replaced
    loading = true;
    loadDone = false;
    loadId = id;
    sxxl::Diag::get().log("LOAD %d: %s", id, loadedPath.c_str());
    hostlog_note("patch load (its name not logged)");
    // our own thread with a known 8 MB stack (a host may run with a small default) and its own signal stack
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8 * 1024 * 1024);
    loaderRunning = pthread_create(&loader, &at, loaderMain, this) == 0;
    pthread_attr_destroy(&at);
    if (!loaderRunning) {
      sxxl::Diag::get().log("LOAD: no thread, loading in place");
      loaderBody();
    }
    bump();
  }
  static void *loaderMain(void *self) {
    sxxl::Diag::altStack();
    ((Inst *)self)->loaderBody();
    return nullptr;
  }
  void loaderBody() {
    auto t0 = std::chrono::steady_clock::now();
    try {
      synth->stopSound();
      synth->loadPatch(loadId);
      synth->storage.getPatch().isDirty = false;
    } catch (const std::exception &e) {
      sxxl::Diag::get().log("LOAD %d: exception %s", loadId, e.what());
    } catch (...) {
      sxxl::Diag::get().log("LOAD %d: unknown exception", loadId);
    }
    long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    sxxl::Diag::get().log("LOAD %d: done in %ld ms", loadId, ms);
    loadDone = true;
  }
  void joinLoader() {
    if (loaderRunning) pthread_join(loader, nullptr), loaderRunning = false;
  }
  // called under the wrapper's lock: a finished load hands the synth back
  void finishLoad(bool wait) {
    if (!loading || !(wait || loadDone)) return;
    joinLoader();
    synth->patchChanged = false;
    afterPatchLoad();
  }
  void stepCategory(int dir) {
    int n = numPatches();
    if (n <= 0) return;
    auto &pl = synth->storage.patch_list;
    int cur = pl[patchAt(browse)].category, pos = browse;
    if (dir > 0) {
      while (pos < n - 1 && pl[patchAt(pos)].category == cur) ++pos;
    } else {
      while (pos > 0 && pl[patchAt(pos)].category == cur) --pos;       // into the category before
      int c = pl[patchAt(pos)].category;
      while (pos > 0 && pl[patchAt(pos - 1)].category == c) --pos;     // its first patch
    }
    browse = pos;
    bump();
  }
  // SAVE: the sound as the next free SurgeXXL 001, 002... in the user's Patches/SurgeXXL
  void savePatch() {
    fs::path dir = fs::path(userDir) / "Patches" / "SurgeXXL";
    std::error_code ec;
    int n = 1;
    char name[64];
    for (; n < 1000; ++n) {
      snprintf(name, sizeof name, "SurgeXXL %03d", n);
      if (!fs::exists(dir / (std::string(name) + ".fxp"), ec)) break;
    }
    savePatchAs(name, "SurgeXXL");
  }
  // the user's patch file of this name in category cat (case not counted: the MPC's drive doesn't), "" if none
  std::string psExisting(const std::string &name, const std::string &cat) {
    std::error_code ec;
    fs::path dir = fs::path(userDir) / "Patches" / cat;
    if (!fs::is_directory(dir, ec)) return "";
    for (auto &e : fs::directory_iterator(dir, ec))
      if (e.is_regular_file(ec) && lower(e.path().extension().generic_string()) == ".fxp" &&
          lower(e.path().stem().generic_string()) == lower(name))
        return e.path().generic_string();
    return "";
  }
  // the sound as name in the user's Patches/<cat> (a file there of that name replaced), loaded and browsed to
  void savePatchAs(std::string name, const std::string &cat) {
    fs::path dir = fs::path(userDir) / "Patches" / cat;
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string old = psExisting(name, cat);
    if (!old.empty()) name = fs::path(old).stem().generic_string();   // (the file there: its own spelling)
    patch().name = name;
    patch().category = cat;
    fs::path file = old.empty() ? dir / (name + ".fxp") : fs::path(old);
    synth->savePatchToPath(file, false);   // no patch database (its rescan would parse every patch on the Force)
    synth->storage.refresh_patchlist();
    makeOrders();
    loadedPath = file.generic_string();
    loadedName = name;
    // browse to it in the refreshed list
    auto &st = synth->storage;
    for (int pos = 0; pos < numPatches(); ++pos)
      if (st.patch_list[patchAt(pos)].path.generic_string() == loadedPath) browse = pos;
    bump();
  }

  int removedFx = 0;                    // FX slots the last load turned off (removed types; the offline test counts them)

  // ---- Voice and MIDI settings ----
  // PATCH's SETTINGS opens them in the pop-over (its Settings view, vp_view 8), as Surge's menus have them: the edited
  // scene's mono note priority and envelopes (for the Mono play modes and Latch) and hard clip, the output's hard clip
  // (all saved with the patch), MPE and its pitch bend range (as on the desktop, the instrument's, kept with the
  // project in the DAW state: a patch load leaves them). Each a plain parameter: MPC's UNDO sets it back.
  static constexpr int kMonoPri[4] = {ALWAYS_LATEST, ALWAYS_HIGHEST, ALWAYS_LOWEST, NOTE_ON_LATEST_RETRIGGER_HIGHEST};
  static constexpr int kMpeBends[5] = {2, 12, 24, 48, 96};
  void stOpen() {
    if (vpView == 8 || loading) return;
    if (pickOn) pickEnd();                       // (pick mode and the other pop-overs exclude each other)
    mlAsk = false, mlMsg.clear();
    vpView = 8;
    pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();
    bump();
  }
  bool stSet(int i, int n) {
    auto &st = synth->storage;
    auto &sc = patch().scene[scene()];
    switch (i) {
      case P_MONO_PRIORITY: sc.monoVoicePriorityMode = (MonoVoicePriorityMode)kMonoPri[clampi(n, 0, 3)]; break;
      case P_MONO_ENV: sc.monoVoiceEnvelopeMode = n ? RESTART_FROM_LATEST : RESTART_FROM_ZERO; break;
      case P_POLY_REPEAT: sc.polyVoiceRepeatedKeyMode = n ? ONE_VOICE_PER_KEY : NEW_VOICE_EVERY_NOTEON; break;
      case P_SCENE_CLIP: st.sceneHardclipMode[scene()] = (SurgeStorage::HardClipMode)(clampi(n, 0, 2) + 1); break;
      case P_OUT_CLIP: st.hardclipMode = (SurgeStorage::HardClipMode)(clampi(n, 0, 1) + 1); break;
      case P_MPE:
        if ((n != 0) != synth->mpeEnabled) synth->allNotesOff();   // (notes held under the other way of reading MIDI)
        synth->mpeEnabled = n != 0;
        if (st.mpePitchBendRange <= 0) st.mpePitchBendRange = 48;
        break;
      case P_MPE_BEND: st.mpePitchBendRange = (float)kMpeBends[clampi(n, 0, 4)]; break;
      default: return false;
    }
    if (i != P_MPE && i != P_MPE_BEND) patch().isDirty = true;
    bump();
    return true;
  }
  int stGet(int i) {
    auto &st = synth->storage;
    auto &sc = patch().scene[scene()];
    switch (i) {
      case P_MONO_PRIORITY:
        for (int k = 0; k < 4; ++k)
          if (kMonoPri[k] == sc.monoVoicePriorityMode) return k;
        return 0;
      case P_MONO_ENV: return sc.monoVoiceEnvelopeMode == RESTART_FROM_LATEST ? 1 : 0;
      case P_POLY_REPEAT: return sc.polyVoiceRepeatedKeyMode == ONE_VOICE_PER_KEY ? 1 : 0;
      case P_SCENE_CLIP: return clampi((int)st.sceneHardclipMode[scene()] - 1, 0, 2);
      case P_OUT_CLIP: return clampi((int)st.hardclipMode - 1, 0, 1);
      case P_MPE: return synth->mpeEnabled ? 1 : 0;
      case P_MPE_BEND: {                         // (the nearest: an MPE controller may set another)
        int best = 3;
        float r = st.mpePitchBendRange > 0 ? st.mpePitchBendRange : 48;
        for (int k = 0; k < 5; ++k)
          if (fabsf(kMpeBends[k] - r) < fabsf(kMpeBends[best] - r)) best = k;
        return best;
      }
      default: return -1;
    }
  }

  // ---- Copy / paste ----
  // As Surge's menus: COPY / PASTE on OSC (the oscillator shown, with the modulation of its controls: Surge's Copy With
  // Modulation, so the copy sounds the same), ENV / LFO (the LFO shown, without its targets: Surge's Copy, as a second
  // LFO on the same targets would change the sound), PATCH's VOICE (the edited scene: all of it, its modulation and
  // its insert FX: Surge's Copy Scene), FX (the selected slot: Surge's FX clipboard; SWAP trades it with the slot
  // copied, their modulation with them, as a drag in Surge does). Surge's clipboard holds one oscillator, LFO or
  // scene, the FX one an effect; both stay through patch loads, so a part of one patch pastes into another. PASTE is
  // lit only where what was copied fits. A paste is not undone by MPC's UNDO (its history has the taps only).
  int clipKind = cp_off;                // what Surge's clipboard holds: cp_osc, cp_lfo, cp_scene (ours: Surge doesn't
                                        // set its own until a copy)
  Surge::FxClipboard::Clipboard fxClip; // the FX copied (Surge's paste empties a clipboard: a copy of it is pasted)
  int fxCopied = -1;                    // the slot COPY took, for SWAP (-1: none, or another patch's)

  bool pasteOk(int kind) { return clipKind == kind; }
  bool fxSwapOk() { return fxCopied >= 0 && fxCopied != fxSlot(); }
  void oscCopy() {
    synth->storage.clipboard_copy(cp_oscmod, scene(), osc);
    clipKind = cp_osc;
    bump();
  }
  void lfoCopy() {
    synth->storage.clipboard_copy(cp_lfo, scene(), lfo);
    clipKind = cp_lfo;
    bump();
  }
  void sceneCopy() {
    synth->storage.clipboard_copy(cp_scene, scene(), -1);
    clipKind = cp_scene;
    bump();
  }
  FxStorage &fxNow(int slot) { return synth->fx_reload[slot] ? synth->fxsync[slot] : patch().fx[slot]; }
  void fxCopy() {
    Surge::FxClipboard::copyFx(&synth->storage, &fxNow(fxSlot()), fxClip);
    fxCopied = fxSlot();
    bump();
  }

  // A paste and SWAP are MPC UNDO steps (undoableSet: PASTE and SWAP rest at 0, UNDO_REST, UNDO_REST2 in turn). The
  // step keeps what the paste changed, before and after: the parameters whose values it changed, the pasted part's
  // own contents (an oscillator's wavetable, an LFO's step sequence, MSEG, formula and names, a scene's all of them),
  // the effects it replaced and the routings to them (Surge clears an effect's routings when its slot reloads: they
  // come back through its fxmodsync, as for its own SWAP). UNDO puts back only what the paste changed, so a change
  // made since to anything else stays; if something the paste changed was changed again since (a MIDI controller's
  // knob: MPC's history doesn't have it), its UNDO does nothing. SWAP's UNDO and REDO swap again. The last
  // kPasteSteps are kept (each holds a scene's tables at most); the steps before them go.
  static constexpr int kPasteSteps = 8;
  struct PVal {
    int bits, ts, ext, deact, abs, pc, pg, pr, pcv, deform;
    bool operator==(const PVal &o) const { return !memcmp(this, &o, sizeof o); }
    bool operator!=(const PVal &o) const { return !(*this == o); }
  };
  static PVal pval(const Parameter *p) {
    PVal v{};
    memcpy(&v.bits, &p->val, sizeof v.bits);
    v.ts = p->temposync, v.ext = p->extend_range, v.deact = p->deactivated, v.abs = p->absolute;
    v.pc = p->porta_constrate, v.pg = p->porta_gliss, v.pr = p->porta_retrigger, v.pcv = p->porta_curve;
    v.deform = p->deform_type;
    return v;
  }
  struct FxPart {
    int slot;
    Surge::FxClipboard::Clipboard fx;
    std::vector<SurgeSynthesizer::FXModSyncItem> mods;   // the routings to it
  };
  struct PartState {
    std::shared_ptr<Wavetable> wt[n_oscs];
    std::string wtName[n_oscs];
    OscillatorStorage::ExtraConfigurationData xc[n_oscs];
    std::vector<std::pair<int, StepSequencerStorage>> ss;
    std::vector<std::pair<int, MSEGStorage>> ms;
    std::vector<std::pair<int, FormulaModulatorStorage>> fm;
    std::vector<std::pair<int, std::vector<std::string>>> labels;
    MonoVoicePriorityMode pri = ALWAYS_LATEST;
    MonoVoiceEnvelopeMode env = RESTART_FROM_ZERO;
    std::vector<FxPart> fx;
  };
  struct PasteSnap {
    int kind = 0, sc = 0, entry = -1;    // cp_osc / cp_lfo (entry: which), cp_scene; 0: effects only
    int swapA = -1, swapB = -1;          // a SWAP: its slots
    std::vector<Parameter *> ps;         // the parameters the paste changed
    std::vector<PVal> before, after;
    PartState b, a;
  };
  std::shared_ptr<PasteSnap> lastPaste;   // the tap's, for undoableSet to keep with its step

  bool covers(int kind, int entry, int i, bool lfoPart) const {
    return kind == cp_scene || (kind == (lfoPart ? cp_lfo : cp_osc) && i == entry);
  }
  std::vector<SurgeSynthesizer::FXModSyncItem> fxRoutes(int slot) {
    std::vector<SurgeSynthesizer::FXModSyncItem> out;
    auto &fx = patch().fx[slot];
    for (auto &m : patch().modulation_global)
      for (int q = 0; q < n_fx_params; ++q)
        if (m.destination_id == fx.p[q].id)
          out.push_back({m.source_id, m.source_scene, m.source_index, q,
                         synth->getModDepth01(fx.p[q].id, (modsources)m.source_id, m.source_scene, m.source_index),
                         synth->isModulationMuted(fx.p[q].id, (modsources)m.source_id, m.source_scene,
                                                  m.source_index)});
    return out;
  }
  void partCapture(PartState &st, const PasteSnap &ps, const std::vector<int> &slots, bool withRoutes) {
    auto &P = patch();
    int sc = ps.sc;
    for (int o = 0; o < n_oscs; ++o) {
      if (!covers(ps.kind, ps.entry, o, false)) continue;
      auto &os = P.scene[sc].osc[o];
      st.wt[o] = std::make_shared<Wavetable>();
      st.wt[o]->Copy(&os.wt);
      st.wtName[o] = os.wavetable_display_name, st.xc[o] = os.extraConfig;
    }
    for (int l = 0; l < n_lfos; ++l) {
      if (!covers(ps.kind, ps.entry, l, true)) continue;
      st.ss.push_back({l, P.stepsequences[sc][l]});
      st.ms.push_back({l, P.msegs[sc][l]});
      st.fm.push_back({l, P.formulamods[sc][l]});
      std::vector<std::string> n;
      for (int q = 0; q < max_lfo_indices; ++q) n.push_back(P.LFOBankLabel[sc][l][q]);
      st.labels.push_back({l, n});
    }
    st.pri = P.scene[sc].monoVoicePriorityMode, st.env = P.scene[sc].monoVoiceEnvelopeMode;
    for (int slot : slots) {
      FxPart f{slot, {}, {}};
      Surge::FxClipboard::copyFx(&synth->storage, &fxNow(slot), f.fx);
      if (withRoutes) f.mods = fxRoutes(slot);
      st.fx.push_back(std::move(f));
    }
  }
  void partRestore(const PartState &st, const PasteSnap &ps) {
    auto &P = patch();
    int sc = ps.sc;
    wtForget();
    for (int o = 0; o < n_oscs; ++o)
      if (st.wt[o]) {
        auto &os = P.scene[sc].osc[o];
        os.wt.Copy(st.wt[o].get());
        os.wavetable_display_name = st.wtName[o], os.extraConfig = st.xc[o];
      }
    for (auto &x : st.ss) P.stepsequences[sc][x.first] = x.second;
    for (auto &x : st.ms) P.msegs[sc][x.first] = x.second;
    for (auto &x : st.fm) P.formulamods[sc][x.first] = x.second;
    for (auto &x : st.labels)
      for (int q = 0; q < max_lfo_indices; ++q)
        strxcpy(P.LFOBankLabel[sc][x.first][q], x.second[q].c_str(), CUSTOM_CONTROLLER_LABEL_SIZE);
    if (ps.kind == cp_scene) P.scene[sc].monoVoicePriorityMode = st.pri, P.scene[sc].monoVoiceEnvelopeMode = st.env;
    for (auto &f : st.fx) {
      pasteFxInto(f.slot, f.fx);
      synth->fxmodsync[f.slot] = f.mods;         // (Surge's reload clears the slot's routings, then sets these)
      synth->fx_reload_mod[f.slot] = true;
    }
  }
  // the parameters as vals (the oscillators' types first: their other controls' kinds follow them, as Surge's paste)
  void paramsRestore(const PasteSnap &ps, const std::vector<PVal> &vals) {
    auto &P = patch();
    auto put = [&](Parameter *p, const PVal &v) {
      memcpy(&p->val, &v.bits, sizeof v.bits);
      p->temposync = v.ts, p->deactivated = v.deact, p->absolute = v.abs;
      p->set_extend_range(v.ext);
      p->porta_constrate = v.pc, p->porta_gliss = v.pg, p->porta_retrigger = v.pr, p->porta_curve = v.pcv;
      p->deform_type = v.deform;
    };
    for (size_t k = 0; k < ps.ps.size(); ++k)
      for (int o = 0; o < n_oscs; ++o)
        if (ps.ps[k] == &P.scene[ps.sc].osc[o].type) {
          put(ps.ps[k], vals[k]);
          P.update_controls(false, &P.scene[ps.sc].osc[o]);
        }
    for (size_t k = 0; k < ps.ps.size(); ++k) {
      put(ps.ps[k], vals[k]);
      if (ps.ps[k] == &P.scene[ps.sc].f2_cutoff_is_offset) {   // (Surge's paste: it changes Filter 2's cutoff's kind)
        auto &c = P.scene[ps.sc].filterunit[1].cutoff;
        c.set_type(vals[k].bits ? ct_freq_mod : ct_freq_audible_with_tunability);
        c.set_name(vals[k].bits ? "Offset" : "Cutoff");
      }
    }
  }
  std::vector<Parameter *> sceneParams(int sc) {
    std::vector<Parameter *> v;
    for (auto *p : patch().param_ptr)
      if (p->scene == sc + 1) v.push_back(p);
    return v;
  }
  // a paste done: what Surge's next block rebuilds (oscillators, filters, LFOs), the patch changed
  void pasted(const char *what) {
    synth->switch_toggled_queued = true;
    patch().isDirty = true;
    wtForget();                                  // (a table on its way was for the oscillator before)
    sxxl::Diag::get().log("PASTE %s", what);
    bump();
  }
  // a slot's FX from a clipboard (a copy of it: Surge's paste empties one), for Surge's next block (as an FX preset)
  void pasteFxInto(int slot, const Surge::FxClipboard::Clipboard &cb) {
    auto c = cb;
    Surge::FxClipboard::pasteFx(&synth->storage, &synth->fxsync[slot], c);
    synth->fx_reload[slot] = true;
    synth->load_fx_needed = true;
  }
  std::vector<int> sceneFxSlots(int sc) {
    std::vector<int> v;
    for (int i = 0; i < n_fx_per_chain; ++i) v.push_back(fxslot_order[i + sc * n_fx_per_chain]);
    return v;
  }
  // PASTE of an oscillator, an LFO or a scene: Surge's, with the step's snapshot around it
  void partPaste(int kind) {
    if (loading || !pasteOk(kind)) return;
    auto snap = std::make_shared<PasteSnap>();
    snap->kind = kind, snap->sc = scene(), snap->entry = kind == cp_osc ? osc : kind == cp_lfo ? lfo : -1;
    std::vector<int> slots = kind == cp_scene ? sceneFxSlots(snap->sc) : std::vector<int>();
    auto all = sceneParams(snap->sc);
    std::vector<PVal> before;
    for (auto *p : all) before.push_back(pval(p));
    partCapture(snap->b, *snap, slots, true);
    int sc = snap->sc;
    if (kind == cp_scene)
      synth->storage.clipboard_paste(
          cp_scene, sc, -1, ms_original, [this](int p, modsources m) { return synth->isValidModulation(p, m); },
          [this](std::unique_ptr<Surge::FxClipboard::Clipboard> &cb, int slot) { pasteFxInto(slot, *cb); });
    else
      synth->storage.clipboard_paste(kind, sc, snap->entry);
    for (size_t k = 0; k < all.size(); ++k) {
      PVal now = pval(all[k]);
      if (now != before[k]) snap->ps.push_back(all[k]), snap->before.push_back(before[k]), snap->after.push_back(now);
    }
    partCapture(snap->a, *snap, slots, false);   // (the pasted effects' routings: none, Surge's reload clears them)
    lastPaste = snap;
    pasted(kind == cp_osc ? "oscillator" : kind == cp_lfo ? "LFO" : "scene");
  }
  void fxPaste() {
    if (loading || !Surge::FxClipboard::isPasteAvailable(fxClip)) return;
    auto snap = std::make_shared<PasteSnap>();
    partCapture(snap->b, *snap, {fxSlot()}, true);
    pasteFxInto(fxSlot(), fxClip);
    snap->a.fx.push_back({fxSlot(), fxClip, {}});
    lastPaste = snap;
    fpLoaded = -1;                               // (no FX preset is the one loaded there now)
    patch().isDirty = true;
    sxxl::Diag::get().log("PASTE FX into slot %d", fxSlot());
    bump();
  }
  void fxSwap() {
    if (loading || !fxSwapOk()) return;
    auto snap = std::make_shared<PasteSnap>();
    snap->swapA = fxCopied, snap->swapB = fxSlot();
    synth->reorderFx(fxCopied, fxSlot(), SurgeSynthesizer::FXReorderMode::SWAP);
    synth->load_fx_needed = true;
    fxCopied = fxSlot();                         // (what was copied is here now)
    lastPaste = snap;
    fpLoaded = -1;
    patch().isDirty = true;
    sxxl::Diag::get().log("SWAP FX slots");
    bump();
  }
  // a paste step's UNDO (back: true) or REDO; false: something it changed was changed since (nothing done)
  bool pasteStep(const PasteSnap &ps, bool back) {
    if (ps.swapA >= 0) {
      synth->reorderFx(ps.swapA, ps.swapB, SurgeSynthesizer::FXReorderMode::SWAP);
      synth->load_fx_needed = true;
    } else {
      const auto &from = back ? ps.after : ps.before;
      for (size_t k = 0; k < ps.ps.size(); ++k)
        if (pval(ps.ps[k]) != from[k]) return false;
      paramsRestore(ps, back ? ps.before : ps.after);
      if (ps.kind) synth->switch_toggled_queued = true;
      // the part's contents (the scene's or the oscillator's or LFO's); an FX paste's slot (for REDO: no routings)
      partRestore(back ? ps.b : ps.a, ps);
    }
    fpLoaded = -1;
    patch().isDirty = true;
    return true;
  }
  // a new paste step: the oldest beyond kPasteSteps go, and every step before it
  void prunePasteSteps() {
    int n = 0;
    for (auto &st : undoSteps) n += st.paste ? 1 : 0;
    while (n > kPasteSteps) {
      size_t k = 0;
      while (!undoSteps[k].paste) ++k;
      undoSteps.erase(undoSteps.begin(), undoSteps.begin() + k + 1);
      --n;
    }
  }
  void afterPatchLoad() {
    loading = false;
    wtForget();                                 // a table still on its way was for the patch before
    // removed FX types: their slots off
    removedFx = 0;
    fxCopied = -1;                              // (SWAP is within a patch)
    for (int s = 0; s < n_fx_slots; ++s) {
      int t = patch().fx[s].type.val.i;
      for (int r : kRemovedFx)
        if (t == r) setInt(&patch().fx[s].type, fxt_off), ++removedFx;
    }
    modSlot = 0;
    learn = false;
    picked = asking = pickCC = false, pickTgt = 0, pickMsg.clear();
    cancelLearn();
    undoSteps.clear(), redoSteps.clear();      // MPC's history of the taps before is about another patch
    bump();
  }

  // ---- The pop-over ----
  // The VOICE / PATCH pop-over covers any page from the triangle in its top left corner (vp_open; CLOSE). Its tabs
  // (vp_page) show BROWSE, the patch browser, or VOICE (the scenes, play mode; both have the macros). The engine reports
  // vp_view (Closed, Browse, Voice, Keys: the keyboard over BROWSE or the wavetable browser, Tables: the wavetable
  // browser), vp_shown (the patch pop-over's header) and vp_back, which the skin's parts are shown by; MPC can't tell
  // the plugin a page change, so the pop-over stays open over the next page as pick mode's bar does.
  // The browser: SOURCE (All, Factory, User, each third-party author), TYPE (All, then the patch folders' names the
  // source has: Basses, Leads...) and the patches of both (and of the search's words), in Surge's order, each list
  // pbRows() rows at a time from its top. The patch list's selection is the browse position (the PATCH page's too): a
  // patch selected loads once the selection has rested kAuditionFrames (the wheel can run through a list loading only
  // where it stops). The first load since the pop-over opened keeps the sound before it (revertState), which REVERT puts
  // back.
  // Touch: every row and column title is a pad (gen_params: pb<x>_tap_<r>, pb<x>_head), whose touch gives it MPC's
  // focus, and the data wheel then moves pb_nav, the pads' shared value. The engine tells a wheel click from a drag by
  // time: pb_nav moving within kTouchFrames of a pad's touch (or of the drag's last move) is that finger dragging, which
  // scrolls the touched column (and takes back the row the touch selected); later, it is the wheel, which steps the
  // selection of the column with the focus (pb_focus, framed: the last one touched). A title's touch only gives its
  // column the wheel. MPC's next move starts from the pb_nav it read, so the engine keeps it (navHost) and puts it back
  // to the middle: for the wheel near the ends, for a drag once the finger has let go (pbNav). A fast drag glides on.
  // Grouped (pbGrouped: OPTIONS' group by source, SOURCE All, and a TYPE or a search), the patch list has a title row
  // before each source's patches; the wheel steps over the titles.
  // The wavetable browser (vp_view Tables, the OSC page's; see "The wavetable browser" below) is the same lists on the
  // same parameters, filled from the wavetables' catalog (cats[1]) while it is shown: catIdx() says which.
  static bool lessNoCase(const std::string &a, const std::string &b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                        [](char x, char y) { return tolower((unsigned char)x) < tolower((unsigned char)y); });
  }
  static std::string lower(std::string s) {
    for (auto &c : s) c = (char)tolower((unsigned char)c);
    return s;
  }
  // the catalog the lists show: the wavetables' while the wavetable browser (or the keyboard over it) is up, the
  // modulator presets' while theirs is
  int catIdx() const {
    int v = vpView == 3 ? kbBack : vpView;
    return v == 4 ? 1 : v == 5 ? 2 : v == 6 ? 3 : v == 7 ? 4 : 0;
  }
  Cat &cur() { return cats[catIdx()]; }
  int itemCount(int k) {
    return k == 4 ? (int)tnList.size() : k == 3 ? (int)fpList.size() : k == 2 ? (int)mpList.size() : k ? (int)wtOrder.size() : numPatches();
  }
  std::string itemName(int k, int pos) {
    auto &st = synth->storage;
    if (pos < 0 || pos >= itemCount(k)) return "";
    if (k == 2) return mpList[pos].name;
    if (k == 3) return fpList[pos].p.name;
    if (k == 4) return tnList[pos].name;
    return k ? st.wt_list[wtOrder[pos]].name : st.patch_list[patchAt(pos)].name;
  }
  // the item catalog k has selected (the browse position, the wavetable or preset waiting to load): pbItem() reads it
  int &browseOf(int k) { return k == 4 ? tnBrowse : k == 3 ? fpBrowse : k == 2 ? mpBrowse : k ? wtBrowse : browse; }
  // an item's source and type: a factory category is its type ("Basses"; "Tutorials/Formula Modulator": Tutorials;
  // a wavetable's "Basic"), a third-party one "<author>/<type>" (an author's files outside a folder: Unsorted), a user
  // one the folder under the user's Patches (Wavetables)
  void sourceAndType(int k, int pos, std::string &src, std::string &type) {
    auto &st = synth->storage;
    if (k == 2) {
      src = mpList[pos].src, type = mpList[pos].type;
      return;
    }
    if (k == 3) {
      src = fpList[pos].src, type = fpList[pos].type;
      return;
    }
    if (k == 4) {
      src = tnList[pos].src, type = tnList[pos].type;
      return;
    }
    int cat = k ? st.wt_list[wtOrder[pos]].category : st.patch_list[patchAt(pos)].category;
    auto &cats_ = k ? st.wt_category : st.patch_category;
    int user = k ? st.firstUserWTCategory : st.firstUserCategory;
    int third = k ? st.firstThirdPartyWTCategory : st.firstThirdPartyCategory;
    std::string name = cat >= 0 && cat < (int)cats_.size() ? cats_[cat].name : "";
    std::string first = name.substr(0, name.find('/')), rest;
    if (name.find('/') != std::string::npos) rest = name.substr(name.find('/') + 1), rest = rest.substr(0, rest.find('/'));
    if (cat >= user) src = "User", type = first;
    else if (cat >= third) src = first, type = rest;
    else src = "Factory", type = first;
    if (type.empty() || type == "_Unsorted") type = "Unsorted";
    if (!k && type == "Bass") type = "Basses";   // one author's single "Bass" among 30 "Basses"
  }
  // catalog k's items' sources and types, its lists anew (after a rescan, a SAVE): the same source and type stay
  // selected
  void pbBuild(int k) {
    Cat &c = cats[k];
    int n = itemCount(k);
    std::string keepS = c.src < (int)c.sources.size() ? c.sources[c.src] : "", keepT = pbTypeName(k, c.type);
    std::vector<std::string> authors, types;
    bool user = false;
    std::vector<std::string> ps(n), pt(n);
    c.nameLower.assign(n, "");
    for (int pos = 0; pos < n; ++pos) {
      sourceAndType(k, pos, ps[pos], pt[pos]);
      c.nameLower[pos] = lower(itemName(k, pos));
      if (ps[pos] == "User") user = true;
      else if (ps[pos] != "Factory" && std::find(authors.begin(), authors.end(), ps[pos]) == authors.end()) authors.push_back(ps[pos]);
      if (std::find(types.begin(), types.end(), pt[pos]) == types.end()) types.push_back(pt[pos]);
    }
    std::sort(authors.begin(), authors.end(), lessNoCase);
    std::sort(types.begin(), types.end(), lessNoCase);
    c.sources = {"All", "Factory"};
    if (user) c.sources.push_back("User");
    c.sources.insert(c.sources.end(), authors.begin(), authors.end());
    c.typeNames = types;
    c.posSource.assign(n, 0), c.posType.assign(n, 0);
    for (int pos = 0; pos < n; ++pos) {
      c.posSource[pos] = (int)(std::find(c.sources.begin(), c.sources.end(), ps[pos]) - c.sources.begin());
      c.posType[pos] = (int)(std::find(types.begin(), types.end(), pt[pos]) - types.begin());
    }
    auto s = std::find(c.sources.begin(), c.sources.end(), keepS);
    c.src = s == c.sources.end() ? 0 : (int)(s - c.sources.begin());
    pbFilter(k, keepT);
  }
  std::string pbTypeName(int k, int t) {
    Cat &c = cats[k];
    if (t < 0 || t >= (int)c.types.size()) return "";
    return c.types[t] < 0 ? "All" : c.typeNames[c.types[t]];
  }
  bool pbGrouped(int k) {
    Cat &c = cats[k];
    return pbGroup && c.src == 0 && c.type < (int)c.types.size() && (c.types[c.type] >= 0 || !c.words.empty());
  }
  bool pbMatch(int k, int pos) {               // every word of the search in the item's name
    for (auto &w : cats[k].words)
      if (cats[k].nameLower[pos].find(w) == std::string::npos) return false;
    return true;
  }
  // the selected source's types and the items of its selected type and the search (keepType still selected if the
  // source has it), grouped by source if pbGrouped()
  void pbFilter(int k, const std::string &keepType) {
    Cat &c = cats[k];
    int n = itemCount(k);
    std::vector<int> ts;
    for (int pos = 0; pos < n; ++pos)
      if ((c.src == 0 || c.posSource[pos] == c.src) && std::find(ts.begin(), ts.end(), c.posType[pos]) == ts.end())
        ts.push_back(c.posType[pos]);
    std::sort(ts.begin(), ts.end());           // (typeNames is sorted)
    c.types = {-1};
    c.types.insert(c.types.end(), ts.begin(), ts.end());
    c.type = 0;
    for (int t = 0; t < (int)c.types.size(); ++t)
      if (pbTypeName(k, t) == keepType) c.type = t;
    std::vector<int> hits;
    for (int pos = 0; pos < n; ++pos)
      if ((c.src == 0 || c.posSource[pos] == c.src) && (c.types[c.type] < 0 || c.posType[pos] == c.types[c.type]) &&
          pbMatch(k, pos))
        hits.push_back(pos);
    c.items = (int)hits.size();
    c.inGroup.assign(c.sources.size(), 0);
    c.list.clear();
    if (pbGrouped(k)) {
      std::vector<std::vector<int>> by(c.sources.size());
      for (int pos : hits) by[c.posSource[pos]].push_back(pos);
      for (int s = 1; s < (int)by.size(); ++s)
        if (!by[s].empty()) {
          c.list.push_back(-1 - s);
          c.list.insert(c.list.end(), by[s].begin(), by[s].end());
          c.inGroup[s] = (int)by[s].size();
        }
    } else {
      c.list = hits;
    }
    for (int l = 0; l < 3; ++l) c.top[l] = clampi(c.top[l], 0, pbMaxTop(k, l));
    int sel = pbSel(k, 2);                     // the item list from the selected item, else from its start
    c.top[2] = sel >= 0 ? clampi(sel - 1, 0, pbMaxTop(k, 2)) : 0;
    pbShow(k, 0), pbShow(k, 1), pbShow(k, 2);
    for (int l = 0; l < 3; ++l) pbBarSync(k, l);
  }
  // the selected item's source and type selected (the view opening on an item the lists don't have)
  void pbFromBrowse(int k) {
    Cat &c = cats[k];
    int pos = k >= 2 ? pbItem(k) : k ? wtPosOrNone() : browse;
    if (pos < 0 || pos >= itemCount(k)) return;
    c.src = c.posSource[pos];
    c.wantType = c.typeNames[c.posType[pos]];
    pbFilter(k, c.wantType);
    c.fresh = false;
  }
  int pbCount(int k, int l) {
    Cat &c = cats[k];
    return l == 0 ? (int)c.sources.size() : l == 1 ? (int)c.types.size() : (int)c.list.size();
  }
  // the rows each list shows: OPTIONS' macro knobs take two (the wavetable browser always has its knobs)
  int pbRows(int k) const { return pbMacros || k ? PB_ROWS : PB_ROWS_MAX; }
  int pbMaxTop(int k, int l) { return std::max(0, pbCount(k, l) - pbRows(k)); }
  bool pbPickable(int k, int l, int idx) { return idx >= 0 && idx < pbCount(k, l) && (l < 2 || cats[k].list[idx] >= 0); }
  // the item selected: the browse position (a patch), the wavetable waiting to load or else the oscillator's own
  int pbItem(int k) {
    if (!k) return browse;
    if (k == 2) return auditionDue && auditionCat == 2 ? mpBrowse : mpLoaded;
    if (k == 3) return auditionDue && auditionCat == 3 ? fpBrowse : fpLoaded;
    if (k == 4) return auditionDue && auditionCat == 4 ? tnBrowse : tnLoaded;
    return auditionDue && auditionCat == 1 ? wtBrowse : wtPosOrNone();
  }
  int pbSel(int k, int l) {
    Cat &c = cats[k];
    if (l == 0) return c.src;
    if (l == 1) return c.type;
    int item = pbItem(k);
    if (item < 0) return -1;
    auto it = std::find(c.list.begin(), c.list.end(), item);
    return it == c.list.end() ? -1 : (int)(it - c.list.begin());
  }
  bool browsing() const { return vpView == 1 || (vpView >= 4 && vpView <= 7); }
  // the row lit for list l: the selection's (1..pbRows()), none (0) if it is not among the rows shown (or no list is)
  int pbRow(int l) {
    int k = catIdx(), sel = pbSel(k, l), top = cats[k].top[l];
    if (!browsing() || sel < top || sel >= top + pbRows(k)) return 0;
    return sel - top + 1;
  }
  void pbShow(int k, int l) {                  // the rows shown so that the selection is among them (and its title)
    Cat &c = cats[k];
    int sel = pbSel(k, l);
    if (sel < 0) return;
    if (sel < c.top[l]) c.top[l] = sel;
    else if (sel >= c.top[l] + pbRows(k)) c.top[l] = sel - pbRows(k) + 1;
    if (l == 2 && sel == c.top[2] && sel > 0 && c.list[sel - 1] < 0) c.top[2] = sel - 1;
    pbBarSync(k, l);
  }
  // the scroll bar for the rows shown: its thumb from the first row's place in the list to the last's (at least two of
  // the Q edge positions long). pb<x>_bar: the top's frame, PB_BAR_FRAMES - 1 at the bar's top .. 1 at its bottom;
  // pb<x>_bar_end: the end's, 1 at the top .. PB_BAR_FRAMES - 1 at the bottom; both 0 (no bar) if the rows all fit
  static constexpr int kBarQ = PB_BAR_FRAMES - 2;
  void pbBarSync(int k, int l) {
    Cat &c = cats[k];
    int cnt = pbCount(k, l), m = pbMaxTop(k, l);
    if (!m) {
      c.barV[l] = c.barEnd[l] = 0;
      return;
    }
    int qb = clampi((int)lroundf((float)(c.top[l] + pbRows(k)) / cnt * kBarQ), 2, kBarQ);
    int qa = std::min((int)lroundf((float)c.top[l] / cnt * kBarQ), qb - 2);
    c.barV[l] = (float)(PB_BAR_FRAMES - 1 - qa) / (PB_BAR_FRAMES - 1);
    c.barEnd[l] = (float)(qb + 1) / (PB_BAR_FRAMES - 1);
  }
  // a host set of a scroll bar (a drag on its thumb, or MPC's echo of the value reported): the rows shown follow
  void pbSetBar(int l, float v) {
    if (logMoves) sxxl::Diag::get().log("move: %.3f s bar %d = %.4f", frames / 44100.0, l + 1, v);
    int k = catIdx();
    Cat &c = cats[k];
    if (fabsf(v - c.barV[l]) < 1e-5f) return;
    int m = pbMaxTop(k, l);
    float lo = 1.f / (PB_BAR_FRAMES - 1);
    if (!m || v < lo) restDue[P_PBS_BAR + l * kPadStride] = restAny = true;   // (back to no bar, or to the bottom's frame)
    if (m) {
      float qa = (PB_BAR_FRAMES - 1) * (1.f - v);                     // the thumb's top, 0 at the bar's top
      c.top[l] = clampi((int)lroundf(qa / kBarQ * pbCount(k, l)), 0, m);
      pbBarSync(k, l);
      c.barV[l] = std::max(v, lo);
    }
    pbOpts = false;
    if (fling.col == l) fling = Fling();     // (a touch on a gliding list stops it)
    bump();
  }
  void pbScroll(int l, int rows) {
    int k = catIdx();
    cats[k].top[l] = clampi(cats[k].top[l] + rows, 0, pbMaxTop(k, l));
    pbBarSync(k, l);
  }
  static int pbSelParam(int l) { return l == 0 ? P_PBS_SEL : l == 1 ? P_PBT_SEL : P_PBP_SEL; }
  static int pbListOf(int i) {
    if (i >= P_PBS_1 && i <= P_PBS_DN) return 0;
    if (i >= P_PBT_1 && i <= P_PBT_DN) return 1;
    if (i >= P_PBP_1 && i <= P_PBP_DN) return 2;
    return -1;
  }
  // the pads' parameters: per column (s, t, p) its rows' taps, its title's, its scroll bar
  static constexpr int kPadStride = P_PBT_TAP_1 - P_PBS_TAP_1;
  static constexpr int kRowKindStride = P_PBP_KIND_2 - P_PBP_KIND_1;
  // the rows past PB_ROWS (appended to the params): per list its rows' texts then taps, then the patch rows' kinds
  static constexpr int kExtra = PB_ROWS_MAX - PB_ROWS;
  static constexpr int kExtraStride = P_PBT_8 - P_PBS_8;
  static_assert(kExtraStride == 2 * kExtra && P_PBP_KIND_8 == P_PBS_8 + 3 * kExtraStride, "the extra rows' params");
  // i one of the extra rows' texts or taps: its list, row (0-based, from PB_ROWS) and whether a tap
  static bool pbExtraRow(int i, int &l, int &r, bool &tap) {
    if (i < P_PBS_8 || i >= P_PBS_8 + 3 * kExtraStride) return false;
    l = (i - P_PBS_8) / kExtraStride;
    int k = (i - P_PBS_8) % kExtraStride;
    tap = k >= kExtra, r = PB_ROWS + k % kExtra;
    return true;
  }
  // i a patch row's kind, group title or info: the row (0-based) and which (k: 0 kind, 1 title, 2 info); -1: not one
  static int pbKindRow(int i, int &k) {
    if (i >= P_PBP_KIND_1 && i < P_PBP_KIND_1 + PB_ROWS * kRowKindStride)
      return k = (i - P_PBP_KIND_1) % kRowKindStride, (i - P_PBP_KIND_1) / kRowKindStride;
    if (i >= P_PBP_KIND_8 && i < P_PBP_KIND_8 + kExtra * kRowKindStride)
      return k = (i - P_PBP_KIND_8) % kRowKindStride, PB_ROWS + (i - P_PBP_KIND_8) / kRowKindStride;
    return -1;
  }
  void pbSelect(int l, int idx) {
    int k = catIdx();
    Cat &c = cats[k];
    if (l == 0) {
      c.src = idx;
      pbFilter(k, c.wantType);
    } else if (l == 1) {
      c.type = idx;
      c.wantType = pbTypeName(k, c.type);
      pbFilter(k, c.wantType);
    } else {
      browseOf(k) = c.list[idx];
      auditionDue = true, auditionCat = k, auditionAt = frames + kAuditionFrames;
    }
    pbShow(k, l);
    bump();
  }
  void pbFocusOn(int l) {
    pbFocus = l + 1, pbLastFocus = pbFocus, pbOpts = false;
  }
  // a touch on row r (0-based) of column l: the column takes the wheel; a row with something on it is selected (taken
  // back if the touch turns out to be a drag)
  void pbTap(int l, int r) {
    int k = catIdx();
    pbFocusOn(l);
    bool gliding = fling.col == l;             // (a touch on a gliding list stops it, as on a phone: no selection)
    touch = Touch();
    touch.col = l, touch.at = touch.start = frames, fling = Fling();
    int idx = cats[k].top[l] + r;
    if (!gliding && pbPickable(k, l, idx) && idx != pbSel(k, l)) {
      touch.undo = true;
      touch.prevSel = pbSel(k, l), touch.prevBrowse = browseOf(k), touch.prevType = cats[k].wantType;
      touch.prevDue = auditionDue, touch.prevAt = auditionAt, touch.prevCat = auditionCat;
      pbSelect(l, idx);
    }
    bump();
  }
  void pbHead(int l) {                         // a column title's touch: the wheel, nothing else (a drag scrolls)
    pbFocusOn(l);
    touch = Touch();
    touch.col = l, touch.at = touch.start = frames, fling = Fling();
    bump();
  }
  void pbUntap() {                             // a drag: the selection as before its touch, the rows as dragged
    if (!touch.undo) return;
    touch.undo = false;
    int k = catIdx(), l = touch.col;
    Cat &c = cats[k];
    int top = c.top[l];
    if (l == 2) {
      if (!auditionDue) return;                // (loaded already: it stays)
      browseOf(k) = touch.prevBrowse;
      auditionDue = touch.prevDue, auditionAt = touch.prevAt, auditionCat = touch.prevCat;
      return;
    }
    if (touch.prevSel < 0) return;
    c.wantType = touch.prevType;
    if (l == 0) c.src = touch.prevSel, pbFilter(k, c.wantType);
    else c.type = touch.prevSel, pbFilter(k, pbTypeName(k, c.type));
    c.top[l] = top;
    pbBarSync(k, l);
  }
  // the wheel: steps (a click each) of the selection in column l, over the titles; with nothing selected the first
  // step selects the first row shown
  void pbStep(int l, int steps) {
    int k = catIdx();
    int cnt = pbCount(k, l), sel = pbSel(k, l), dir = steps > 0 ? 1 : -1, idx = sel;
    if (!cnt || !steps) return;
    if (sel < 0) {
      idx = cats[k].top[l];
      while (idx < cnt && !pbPickable(k, l, idx)) ++idx;
      if (idx >= cnt) return;
      steps -= dir;
    }
    for (int j_ = 0; j_ < abs(steps); ++j_) {
      int j = idx + dir;
      while (j >= 0 && j < cnt && !pbPickable(k, l, j)) j += dir;
      if (j < 0 || j >= cnt) break;
      idx = j;
    }
    if (idx != sel) pbSelect(l, idx);
    else pbShow(k, l);
  }
  // a host set of pb_nav: MPC's read-back plus the wheel's or the drag's move (or its echo of the value reported).
  // A drag comes as a knob's moves within pb_nav's 0..1, the whole range over the knob's height (PB_DRAG_ROWS rows,
  // gen_params), and MPC takes no value from the plugin while the finger is down (both measured on a virtual MPC Live
  // III, 2026-12-06): the drag has the range from where it starts, so pb_nav goes back to the middle only once the
  // finger has let go (pbTick). The rows follow the finger (dragSpeed; faster for a fast drag: dragAccel), then glide
  // (flingTime). Should MPC not take the middle, its moves are from its own value (navMpc).
  void pbNav(float v) {
    if (logMoves)
      sxxl::Diag::get().log("move: %.3f s pb_nav = %.4f (reported %.4f, touch %.3f s ago)", frames / 44100.0, v, navHost,
                            touch.col >= 0 ? (frames - touch.at) / 44100.0 : -1.0);
    float d = v - navHost, dm = v - navMpc;
    navMpc = v;
    if (fabsf(dm) < fabsf(d)) d = dm;          // (MPC kept its own value)
    bool drag = touch.col >= 0 && frames - touch.at < kTouchFrames;
    navHost = v;
    if (!drag && (v < 0.2f || v > 0.8f)) navHost = 0.5f, restDue[P_PB_NAV] = restAny = true;   // the wheel: room both ways
    if (fabsf(d) < 1e-5f || fabsf(d) > 0.3f) return;                                  // an echo, or not ours
    if (drag) {
      pbDragMove(v, d);
    } else {                                   // the wheel
      touch.col = -1, fling = Fling();
      int l = (pbFocus ? pbFocus : pbLastFocus) - 1;
      pbFocusOn(l);
      int steps = (int)lroundf(d / kWheelStep);
      pbStep(l, steps ? steps : (d > 0 ? 1 : -1));
    }
    bump();
  }
  // the moves of the drag within the last kSpeedFrames (from its touch for the first ones): units of pb_nav and rows
  // per second
  void pbDragSpeed(float *units, float *rows) {
    uint64_t from = touch.at > kSpeedFrames ? touch.at - kSpeedFrames : 0;
    uint64_t first = std::max(touch.start, from);   // (all the drag's moves in the window: from its touch)
    float u = 0, r = 0;
    int n = std::min(touch.sN, (int)Touch::kN);
    for (int k = 0; k < n; ++k) {
      int i = (touch.sN - 1 - k) % Touch::kN;
      if (touch.sAt[i] < from) {               // (older moves: the whole window)
        first = from;
        break;
      }
      u += touch.sD[i], r += touch.sRows[i];
    }
    float secs = std::max((float)(touch.at - std::min(first, touch.at)), 44100 * 0.02f) / 44100.f;
    if (units) *units = u / secs;
    if (rows) *rows = r / secs;
  }
  void pbDragMove(float v, float d) {
    if (!touch.moves) touch.v0 = v - d, touch.vMin = touch.vMax = touch.v0;
    if (touch.ended) touch.ended = false;      // (moving again: the same drag)
    fling = Fling();
    touch.at = frames, ++touch.moves;
    touch.vMin = std::min(touch.vMin, v), touch.vMax = std::max(touch.vMax, v);
    touch.maxStep = std::max(touch.maxStep, fabsf(d));
    int i = touch.sN++ % Touch::kN;
    touch.sAt[i] = frames, touch.sD[i] = fabsf(d), touch.sRows[i] = 0;
    float speed = 0;                           // units / s, this move's included
    pbDragSpeed(&speed, nullptr);
    speed *= PB_DRAG_ROWS;                     // rows of finger a second (a row is ~55 px)
    float rows = d * PB_DRAG_ROWS * dragSpeed * std::min(std::max(dragAccel, 1.f), 1 + std::max(0.f, speed - 10) / 20);
    touch.sRows[i] = rows;
    touch.moved += fabsf(d) * PB_DRAG_ROWS;
    if (touch.moved >= 0.25f) pbUntap();       // (a quarter row of finger: a drag, not a tap)
    touch.acc += rows, touch.rows += rows;
    int n = (int)(touch.acc + (touch.acc > 0 ? 1e-4f : -1e-4f));   // (toward 0: the rest waits for the next move)
    if (n) touch.acc -= n, pbScroll(touch.col, n);
  }
  // each block: a drag's end (pb_nav back to the middle, its glide, the log), the glide
  void pbTick(int nFrames) {
    if (touch.col >= 0 && touch.moves && !touch.ended && frames - touch.at >= kDragQuiet) {
      touch.ended = true;
      float speed = 0;
      pbDragSpeed(nullptr, &speed);
      int l = touch.col, k = catIdx();
      if (flingTime > 0 && fabsf(speed) >= 5.f && (speed > 0 ? cats[k].top[l] < pbMaxTop(k, l) : cats[k].top[l] > 0))
        fling.col = l, fling.speed = std::max(-150.f, std::min(150.f, speed)), fling.acc = touch.acc;
      if (fabsf(navHost - 0.5f) > 1e-4f) navHost = 0.5f, restDue[P_PB_NAV] = restAny = true, bump();
      sxxl::Diag::get().log("drag: column %d, %d moves in %d ms, pb_nav %.3f -> %.3f (%.3f..%.3f, largest move %.3f), "
                            "%.1f rows, glide %.0f rows/s", l + 1, touch.moves,
                            (int)((touch.at - touch.start) * 1000 / 44100), touch.v0, navMpc, touch.vMin, touch.vMax,
                            touch.maxStep, touch.rows, fling.col >= 0 ? fling.speed : 0.f);
    }
    wtTick();
    if (fling.col < 0) return;
    float dt = nFrames / 44100.f;
    fling.acc += fling.speed * dt;
    fling.speed *= expf(-dt / std::max(flingTime, 0.05f));
    int n = (int)fling.acc, l = fling.col, top = cur().top[l];
    if (n) {
      fling.acc -= n, pbScroll(l, n);
      bump();
    }
    if (fabsf(fling.speed) < 2.f || (n && cur().top[l] == top)) fling = Fling();   // slow, or at the end
  }
  // a push of the wheel: SOURCE and TYPE give it to the next column, the items' column loads the selected one now
  void pbPush() {
    int k = catIdx(), l = (pbFocus ? pbFocus : pbLastFocus) - 1;
    if (l < 2) {
      pbFocusOn(l + 1);
    } else {
      pbFocusOn(2);
      if (k == 2) {
        if (pbSel(2, 2) >= 0 && mpBrowse != mpLoaded) auditionDue = true, auditionCat = 2, auditionAt = frames;
      } else if (k == 3) {
        if (pbSel(3, 2) >= 0 && fpBrowse != fpLoaded) auditionDue = true, auditionCat = 3, auditionAt = frames;
      } else if (k == 4) {
        if (pbSel(4, 2) >= 0 && tnBrowse != tnLoaded) auditionDue = true, auditionCat = 4, auditionAt = frames;
      } else if (k) {
        int pos = pbItem(1);
        if (pbSel(1, 2) >= 0 && !wtIsLoaded(pos)) wtBrowse = pos, auditionDue = true, auditionCat = 1, auditionAt = frames;
      } else {
        int id = patchAt(browse);
        if (pbSel(0, 2) >= 0 && id >= 0 && synth->storage.patch_list[id].path.generic_string() != loadedPath)
          auditionDue = true, auditionCat = 0, auditionAt = frames;
      }
    }
    bump();
  }
  void pbPage(int l, int dir) {
    pbFocusOn(l);
    pbScroll(l, dir * pbRows(catIdx()));
    bump();
  }
  std::string pbRowText(int l, int r) {
    int k = catIdx();
    Cat &c = cats[k];
    int idx = c.top[l] + r;
    if (l == 2 && !pbCount(k, 2) && r == 0)
      return c.words.empty() ? "" : std::string(k == 4 ? "No tuning has \"" : k >= 2 ? "No preset has \"" : k ? "No wavetable has \"" : "No patch has \"") + c.find + "\"";
    if (idx < 0 || idx >= pbCount(k, l)) return "";
    if (l == 0) return c.sources[idx];
    if (l == 1) return pbTypeName(k, idx);
    if (c.list[idx] < 0) return "";
    return itemName(k, c.list[idx]);
  }
  // row r of the item list: what it is (gen_params PB_KINDS: Plain, Title, Member, Last), its title's text, its info
  int pbKind(int r) {
    int k = catIdx();
    Cat &c = cats[k];
    int idx = c.top[2] + r;
    if (!browsing() || idx >= pbCount(k, 2)) return 0;
    if (c.list[idx] < 0) return 1;
    if (!pbGrouped(k)) return 0;
    return idx + 1 >= pbCount(k, 2) || c.list[idx + 1] < 0 ? 3 : 2;
  }
  std::string pbHeadText(int r) {
    int k = catIdx();
    Cat &c = cats[k];
    int idx = c.top[2] + r;
    if (idx < 0 || idx >= pbCount(k, 2) || c.list[idx] >= 0) return "";
    int s = -1 - c.list[idx];
    return c.sources[s] + "   " + std::to_string(c.inGroup[s]);
  }
  std::string pbInfoText(int r) {             // what the lists don't say: the source (unless grouped), the type
    int k = catIdx();
    Cat &c = cats[k];
    int idx = c.top[2] + r;
    if (!pbInfo || idx < 0 || idx >= pbCount(k, 2) || c.list[idx] < 0) return "";
    std::string s;
    if (k == 2) {                              // a preset: its source, type, the folder under it ("MSEG, 1 Chords")
      auto &m = mpList[c.list[idx]];
      if (c.src == 0 && !pbGrouped(k) && m.src != "Factory") s = m.src;
      if (c.types[c.type] < 0) s += (s.empty() ? "" : ", ") + m.type;
      if (!m.sub.empty()) s += (s.empty() ? "" : ", ") + m.sub;
      return s;
    }
    if (k == 4) {                              // a tuning file: its source, type, the folder under it
      auto &f = tnList[c.list[idx]];
      if (c.src == 0 && !pbGrouped(k) && f.src != "Factory") s = f.src;
      if (c.types[c.type] < 0) s += (s.empty() ? "" : ", ") + f.type;
      if (!f.sub.empty()) s += (s.empty() ? "" : ", ") + f.sub;
      return s;
    }
    if (k == 3) {                              // an FX preset: its source, the effect, the folder under it
      auto &f = fpList[c.list[idx]];
      if (c.src == 0 && !pbGrouped(k) && f.src != "Factory") s = f.src;
      if (c.types[c.type] < 0) s += (s.empty() ? "" : ", ") + f.type;
      if (!f.sub.empty()) s += (s.empty() ? "" : ", ") + f.sub;
      return s;
    }
    if (c.src == 0 && !pbGrouped(k)) s = c.sources[c.posSource[c.list[idx]]];
    if (c.types[c.type] < 0) s += (s.empty() ? "" : ", ") + c.typeNames[c.posType[c.list[idx]]];
    return s;
  }
  std::string pbPos() { return std::to_string(cur().items); }
  // the search: its words, the item list anew
  void pbSetFind(const std::string &s) {
    int k = catIdx();
    Cat &c = cats[k];
    c.find = s;
    c.words.clear();
    std::string w, ls = lower(s);
    for (char ch : ls + " ")
      if (ch == ' ') {
        if (!w.empty()) c.words.push_back(w), w.clear();
      } else {
        w += ch;
      }
    pbFilter(k, pbTypeName(k, c.type));
  }
  // browser.conf (the user folder): the options, the same for every instance
  void pbLoadConf() {
    if (FILE *f_ = fopen((userDir + "/browser.conf").c_str(), "r")) {
      char line[128], v[16];
      float f;
      while (fgets(line, sizeof line, f_)) {
        if (sscanf(line, " group_by_source = %15s", v) == 1) pbGroup = !strcmp(v, "on");
        else if (sscanf(line, " source_and_type = %15s", v) == 1) pbInfo = !strcmp(v, "on");
        else if (sscanf(line, " macro_knobs = %15s", v) == 1) pbMacros = !strcmp(v, "on");
        else if (sscanf(line, " drag_speed = %f", &f) == 1) dragSpeed = std::max(0.1f, std::min(10.f, f));
        else if (sscanf(line, " drag_speed_up = %f", &f) == 1) dragAccel = std::max(1.f, std::min(10.f, f));
        else if (sscanf(line, " glide = %f", &f) == 1) flingTime = std::max(0.f, std::min(3.f, f));
        else if (sscanf(line, " log_moves = %15s", v) == 1) logMoves = !strcmp(v, "on");
        else if (sscanf(line, " bar_button = %15s", v) == 1) slotPreset = !strcmp(v, "preset");
      }
      fclose(f_);
    }
  }
  void pbSaveConf() {
    if (FILE *f = fopen((userDir + "/browser.conf").c_str(), "w")) {
      fprintf(f, "# SurgeXXL: the browsers' OPTIONS (the pop-over's BROWSE, the OSC page's wavetable browser), the same\n"
                 "# for every instance.\n"
                 "# group_by_source: with SOURCE All and a TYPE (FOLDER) or a search, each source's items under its name\n"
                 "group_by_source = %s\n"
                 "# source_and_type: on each item's row, its source and type (folder) where the lists don't say them\n"
                 "source_and_type = %s\n"
                 "# macro_knobs: the macro knobs under the patch browser (off: two rows more in each list)\n"
                 "macro_knobs = %s\n"
                 "# a drag in a list: drag_speed 1 moves the rows with the finger (2: twice as far), at most\n"
                 "# drag_speed_up times that when the finger is fast, then the rows glide on, slowing down in about\n"
                 "# glide seconds (0: no glide)\n"
                 "drag_speed = %g\ndrag_speed_up = %g\nglide = %g\n"
                 "# log_moves: every move MPC sends for a drag or the wheel goes to surgexxl.log (to tune the above)\n"
                 "log_moves = %s\n"
                 "# bar_button: pick mode's bar has LEARN (learn) or PRESET (preset); MORE has the other\n"
                 "bar_button = %s\n",
              pbGroup ? "on" : "off", pbInfo ? "on" : "off", pbMacros ? "on" : "off", dragSpeed, dragAccel, flingTime, logMoves ? "on" : "off",
              slotPreset ? "preset" : "learn");
      fclose(f);
    }
  }
  // ---- the on-screen keyboard (vp_view Keys): for the search now; SAVE AS and the patch's name and notes later ----
  static const char *kbKeyName(int n) {
    static const char *keys[] = KB_KEYS;
    return n >= 1 && n <= KB_KEY_COUNT ? keys[n - 1] : "";
  }
  void kbOpen() {
    kbBack = vpView >= 4 && vpView <= 7 ? vpView : 1;   // (catIdx() stays the list's)
    kbText = cur().find, kbShift = 0, pbOpts = false, kbSave = 0;
    vpView = 3;
    bump();
  }
  void kbKey(int n) {
    std::string k = kbKeyName(n);
    if (k == "DEL") {
      if (!kbText.empty()) kbText.pop_back();
    } else if (k == "CLEAR") {
      kbText.clear();
    } else if (k == "SHIFT") {
      kbShift = (kbShift + 1) % 3;
    } else if (k == "DONE") {
      if (kbSaving()) {
        if (kbSave == KB_FX) fpSaveDone();
        else if (kbSave == KB_NAME) psNameDone();
        else if (kbSave == KB_CATEGORY) psCategoryDone();
        else if (kbSave == KB_AUTHOR) psAuthorDone();
        else if (kbSave == KB_COMMENT) psCommentDone();
        else macroNameDone();
        return;
      }
      vpView = kbBack;
    } else if (kbText.size() < kbMax() && (k == "SPACE" || k.size() == 1)) {
      char c = k == "SPACE" ? ' ' : k[0];
      if (isalpha((unsigned char)c)) {
        c = (char)(kbShift ? toupper((unsigned char)c) : tolower((unsigned char)c));
        if (kbShift == 1) kbShift = 0;
      }
      kbText += c;
    }
    if (!kbSaving() && kbText != cur().find) pbSetFind(kbText);   // the list follows the typing
    bump();
  }
  bool kbSaving() const { return vpView == 3 && kbSave; }
  // the text's length at most: a macro's name as Surge keeps it, else the keyboard's
  size_t kbMax() const { return kbSaving() && kbSave == KB_MACRO ? CUSTOM_CONTROLLER_LABEL_SIZE - 1 : kKbMax; }
  std::string kbInfo() {
    if (kbSaving()) return kbSave == KB_FX ? fpSaveInfo() : kbSave == KB_MACRO ? macroNameInfo() : psInfo();
    int k = catIdx();
    Cat &c = cats[k];
    const char *one = k == 4 ? "tuning" : k >= 2 ? "preset" : k ? "wavetable" : "patch";
    const char *many = k == 4 ? "tunings" : k >= 2 ? "presets" : k ? "wavetables" : "patches";
    if (c.words.empty()) return std::string("Type a part of a ") + one + " name";
    if (!c.items) return std::string("No ") + one + " found";
    return c.items == 1 ? std::string("1 ") + one + " found" : std::to_string(c.items) + " " + many + " found";
  }
  // the pop-over opened (on the sub-page last shown) or closed
  void vpToggle(bool open) {
    if (open == (vpView != 0)) return;
    if (open && pickOn) pickEnd();               // (pick mode and the other pop-overs exclude each other)
    if (open) mlAsk = false, mlMsg.clear();      // (and the MOD list's question)
    vpView = open ? vpPage : 0;
    pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();   // the wheel's column framed again once a pad has the focus
    if (open) {
      revertArmed = true, armBrowse = browse;  // the next load keeps the sound (and selection) before it
      if (cats[0].fresh || pbSel(0, 2) < 0) pbFromBrowse(0);
      pbShow(0, 2);
    }
    bump();
  }
  // after each block: the selected patch (or wavetable) loads once the selection has rested
  void auditionTick() {
    if (!auditionDue || loading || frames < auditionAt) return;
    auditionDue = false;
    if (auditionCat == 2) {
      if (mpBrowse >= 0 && mpBrowse != mpLoaded) mpLoad(mpBrowse);
      return;
    }
    if (auditionCat == 3) {
      if (fpBrowse >= 0 && fpBrowse != fpLoaded) fpLoad(fpBrowse);
      return;
    }
    if (auditionCat == 4) {
      if (tnBrowse >= 0 && tnBrowse != tnLoaded) tnLoad(tnBrowse);
      return;
    }
    if (auditionCat == 1) {
      if (wtBrowse < 0 || wtBrowse >= (int)wtOrder.size() || wtIsLoaded(wtBrowse)) return;
      keepRevert();
      wtLoad(wtBrowse);
      return;
    }
    int id = patchAt(browse);
    if (id < 0 || synth->storage.patch_list[id].path.generic_string() == loadedPath) return;
    keepRevert();
    loadBrowsed();
  }
  // the first load since the pop-over opened: the sound before it, for REVERT (its browse position is already the new
  // patch's: revertBrowse is the old)
  void keepRevert() {
    if (!revertArmed) return;
    revertState = stateString();
    haveRevert = !revertState.empty(), revertArmed = false, revertBrowse = armBrowse;
  }
  void revert() {
    if (!haveRevert) return;
    auditionDue = false;
    finishLoad(true);
    int o = osc, l = lfo, f = fxPos;             // the sound back, the pages showing what they show (OSC 2 stays)
    int tgt = pickOn ? pickTgt : 0;              // (and pick mode's control: a load selects none)
    setState(revertState.c_str());
    osc = o, lfo = l, fxPos = f;
    if (tgt > 0) pickTarget(tgt, false);
    haveRevert = false, revertArmed = true, loadedPath.clear();
    if (mpMade && mpPtag < 0 && pickOn) pickSrc = mpPrevSrc;   // (PRESET with no control: the source before)
    mpLoaded = -1, mpMade = false;               // (the LFO as before: a routing PRESET made is gone too)
    fpLoaded = -1;                               // (the slot as before)
    tnLoaded = -1, tnErr.clear();                // (the tuning as before: it is in the state)
    browse = armBrowse = revertBrowse;  // the selection as before the browsing (lit if it's in the list shown);
                                        // SOURCE and TYPE stay where the browsing was
    pbShow(0, 2), pbShow(1, 2), pbShow(2, 2), pbShow(3, 2), pbShow(4, 2);
    sxxl::Diag::get().log("REVERT: %s", loadedName.c_str());
    bump();
  }
  // ---- The wavetable browser ----
  // The OSC page's BROWSE (wt_browse), or a push of the wheel on its wavetable's name or folder (wt_push), shows the
  // pop-over's view Tables over the OSC page: SOURCE (All, Factory, User, the third-party authors), FOLDER (All and
  // the source's folders) and the wavetables, the patch browser's lists, pads, scroll bars, search and OPTIONS on the
  // same parameters (catIdx() 1: cats[1], from wtOrder). Beside them the selected oscillator's table and its live
  // waveform, under them its parameters as knobs (the page's Q-Links turn them too). A table selected loads into the
  // selected oscillator once the selection rests, as a patch does (an oscillator of a type that plays no table becomes
  // a Wavetable one); the selection shown is the oscillator's own table otherwise, so it follows OSC 1 / 2 / 3 and a
  // load. REVERT (the first load since the pop-over opened kept the whole sound) puts back the sound from before.
  // The OSC page's name and folder are pads (wt_tap, wt_cat_tap) on wt_nav: a touch gives one MPC's focus (its ring)
  // and the data wheel (and +/-) steps the table or the folder (wtNav); a drag on one steps too, a step per
  // WT_DRAG_PX px; wt_nav goes back to the middle as pb_nav does.
  void wbOpen() {
    if (vpView == 4 || loading) return;
    if (pickOn) pickEnd();                       // (pick mode and the other pop-overs exclude each other)
    mlAsk = false, mlMsg.clear();
    if (!vpView) revertArmed = true, armBrowse = browse;
    vpView = 4;
    pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();
    if (cats[1].fresh || pbSel(1, 2) < 0) pbFromBrowse(1);
    pbShow(1, 2);
    bump();
  }
  void wbOscChanged() {                        // OSC 1 / 2 / 3: a table waiting to load is for the one before
    if (auditionDue && auditionCat == 1) auditionDue = false;
    if (vpView == 4 || (vpView == 3 && kbBack == 4)) {
      if (pbSel(1, 2) < 0) pbFromBrowse(1);
      pbShow(1, 2);
    }
  }
  void wtNav(float v) {
    if (logMoves)
      sxxl::Diag::get().log("move: %.3f s wt_nav = %.4f (reported %.4f)", frames / 44100.0, v, wtNavHost);
    float d = v - wtNavHost, dm = v - wtNavMpc;
    wtNavMpc = v;
    if (fabsf(dm) < fabsf(d)) d = dm;          // (MPC kept its own value)
    bool drag = wtTouched && frames - wtTouchAt < kTouchFrames;
    wtNavHost = v;
    if (!drag && (v < 0.2f || v > 0.8f)) wtNavHost = 0.5f, restDue[P_WT_NAV] = restAny = true;   // the wheel: room both ways
    if (fabsf(d) < 1e-5f || fabsf(d) > 0.3f || loading) return;                     // an echo, or not ours
    int steps;
    if (drag) {
      wtTouchAt = frames, ++wtMoves;
      wtDragAcc += d * WT_DRAG_STEPS;
      steps = (int)(wtDragAcc + (wtDragAcc > 0 ? 1e-4f : -1e-4f));
      wtDragAcc -= steps;
    } else {
      wtTouched = false;
      steps = (int)lroundf(d / kWheelStep);
      if (!steps) steps = d > 0 ? 1 : -1;
    }
    if (steps) wtStep(wtFocus == 2 ? 2 : 1, steps);
    bump();
  }
  void wtTick() {                              // a drag's end: wt_nav back to the middle
    if (wtTouched && wtMoves && frames - wtTouchAt >= kDragQuiet) {
      wtTouched = false, wtMoves = 0;
      if (fabsf(wtNavHost - 0.5f) > 1e-4f) wtNavHost = 0.5f, restDue[P_WT_NAV] = restAny = true, bump();
    }
  }
  void wtPad(int focus) {
    wtFocus = focus, wtTouched = true, wtTouchAt = frames, wtMoves = 0, wtDragAcc = 0;
  }
  // the wheel on the OSC page: the table (what = 1) or the folder (2), steps; only while the oscillator plays a table
  // (its name and folder are shown)
  void wtStep(int what, int steps) {
    if (!oscUsesWt() || wtOrder.empty() || !steps) return;
    if (what == 1) {
      wtSelectPos(clampi(wtPos() + steps, 0, (int)wtOrder.size() - 1));
      return;
    }
    for (int i = 0; i < abs(steps); ++i) wtStepFolder(steps > 0 ? 1 : -1);
  }
  // ---- the MSEG editor (mseg_edit.h) ----
  MSEGStorage *msegOf() { return &patch().msegs[scene()][lfoIndex()]; }
  float msegDeform() { return patch().scene[scene()].lfo[lfoIndex()].deform.val.f; }
  MSEGStorage *msegEdit() {                    // the MSEG to change: one made first if the LFO has none
    MSEGStorage *ms = msegOf();
    sxxl::MsegEdit::ensure(ms, lfoIndex() >= n_lfos_voice);
    mseg.fix(ms);
    return ms;
  }
  void msegNote(const char *s) { msNote = s, msNoteUntil = frames + 2 * 44100, bump(); }
  std::string msegInfo() {
    if (!msNote.empty() && frames < msNoteUntil) return msNote;
    char t[160], name[16];
    snprintf(name, sizeof name, "%s", lfoName().c_str());
    int shape = patch().scene[scene()].lfo[lfoIndex()].shape.val.i;
    if (msegOf()->n_activeSegments <= 0) snprintf(t, sizeof t, "%s has no MSEG yet: ADD makes one", name);
    else if (shape == lt_mseg) snprintf(t, sizeof t, "%s plays this MSEG", name);
    else snprintf(t, sizeof t, "%s plays %s, not this MSEG", name,
                  lt_names[clampi(shape, 0, n_lfo_types - 1)]);
    return t;
  }
  void msegAction(int i) {
    MSEGStorage *ms = msegEdit();
    switch (i) {
      case P_MS_PREV: mseg.step(ms, -1); break;
      case P_MS_NEXT: mseg.step(ms, 1); break;
      case P_MS_ADD:
        if (!mseg.add(ms, msegDeform())) msegNote("The MSEG is full");
        break;
      case P_MS_DEL:
        if (!mseg.del(ms)) msegNote("The first point stays");
        break;
      default:
        if (i >= P_MS_TAP_1 && i < P_MS_TAP_1 + MSEG_PADS) {
          mseg.tap(ms, i - P_MS_TAP_1);
          msTouched = true, msTouchAt = frames, msMoves = 0;
        }
        break;
    }
    bump();
  }
  // ms_drag set by MPC: a strip's drag moves the selected point (the strip's knob is MSEG_DRAG_PX tall: the finger
  // moves with the curve, whose 2 * MSEG_BAND px are the values -1..1), the data wheel steps the selection
  void msegDrag(float v) {
    float d = v - msDragHost, dm = v - msDragMpc;
    msDragMpc = v;
    if (fabsf(dm) < fabsf(d)) d = dm;          // (MPC kept its own value)
    bool drag = msTouched && frames - msTouchAt < kTouchFrames;
    msDragHost = v;
    if (!drag && (v < 0.2f || v > 0.8f)) msDragHost = 0.5f, restDue[P_MS_DRAG] = restAny = true;   // the wheel: room both ways
    if (fabsf(d) < 1e-5f || fabsf(d) > 0.6f || loading) return;                        // an echo, or not ours
    MSEGStorage *ms = msegEdit();
    if (drag) {
      msTouchAt = frames, ++msMoves;
      mseg.setValue(ms, mseg.value(ms) + d * 2.f * MSEG_DRAG_PX / (2.f * MSEG_BAND));
    } else {
      msTouched = false;
      int steps = (int)lroundf(d / kWheelStep);
      mseg.step(ms, steps ? steps : d > 0 ? 1 : -1);
    }
    bump();
  }
  void msegTick() {                            // after each block: the curve, this block's reports, a drag's end
    mseg.budget = sxxl::MsegEdit::kPerBlock;
    if (!loading) mseg.fix(msegOf()), mseg.draw(msegOf(), msegDeform());
    if (msTouched && msMoves && frames - msTouchAt >= kDragQuiet) {
      msTouched = false, msMoves = 0;
      if (fabsf(msDragHost - 0.5f) > 1e-4f) msDragHost = 0.5f, restDue[P_MS_DRAG] = restAny = true;
    }
    if (!msNote.empty() && frames >= msNoteUntil) msNote.clear(), bump();
  }
  // its parameters set by MPC (true: i was one)
  bool msegSet(int i, float v) {
    if (i < P_MS_INFO || i > P_MS_TAP_1 + MSEG_PADS - 1) return false;
    switch (i) {
      case P_MS_POINT: msegEdit(), mseg.sel = (int)lroundf(v) - 1, mseg.fix(msegOf()), bump(); break;
      case P_MS_VALUE: { MSEGStorage *ms = msegEdit(); mseg.setValue(ms, v); break; }
      case P_MS_TIME: { MSEGStorage *ms = msegEdit(); mseg.setTime(ms, v); break; }
      case P_MS_BEND: { MSEGStorage *ms = msegEdit(); mseg.setBend(ms, v); break; }
      case P_MS_TYPE: { MSEGStorage *ms = msegEdit(); mseg.setType(ms, (int)lroundf(v)); bump(); break; }
      case P_MS_LOOP: msegEdit()->loopMode = (MSEGStorage::LoopMode)(clampi((int)lroundf(v), 0, 2) + 1); break;
      case P_MS_MODE: {
        MSEGStorage *ms = msegEdit();
        auto m = lroundf(v) ? MSEGStorage::ENVELOPE : MSEGStorage::LFO;
        if (m != ms->editMode) Surge::MSEG::modifyEditMode(ms, m), Surge::MSEG::rebuildCache(ms), bump();
        break;
      }
      case P_MS_DRAG: msegDrag(v); break;
      case P_MS_INFO: break;
      default:
        if (fires(i, v)) msegAction(i);
        break;
    }
    return true;
  }
  // its values and texts (-1: not one of them)
  int msegGet(int i, bool disp, char *buf, int len) {
    if (mseg.owns(i)) return snprintf(buf, len, "%d", mseg.value(i));
    if (i < P_MS_INFO || i > P_MS_TAP_1 + MSEG_PADS - 1) return -1;
    MSEGStorage *ms = msegOf();
    mseg.fix(ms);
    bool none = ms->n_activeSegments <= 0;
    switch (i) {
      case P_MS_INFO: return put(buf, len, msegInfo());
      case P_MS_POINT:
        if (disp) return none ? put(buf, len, "-") : snprintf(buf, len, "%d / %d", mseg.sel + 1, ms->n_activeSegments + 1);
        return snprintf(buf, len, "%d", mseg.sel + 1);
      case P_MS_VALUE: return snprintf(buf, len, disp ? "%+.2f" : "%.6f", mseg.value(ms));
      case P_MS_BEND: return snprintf(buf, len, disp ? "%+.2f" : "%.6f", mseg.bend(ms));
      case P_MS_TIME:
        if (disp) {
          mseg.timeText(ms, buf, len);
          return (int)strlen(buf);
        }
        return snprintf(buf, len, "%.6f", mseg.time(ms));
      case P_MS_TYPE: return snprintf(buf, len, "%d", mseg.type(ms));
      case P_MS_LOOP: return snprintf(buf, len, "%d", clampi((int)ms->loopMode - 1, 0, 2));
      case P_MS_MODE: return snprintf(buf, len, "%d", ms->editMode == MSEGStorage::LFO ? 0 : 1);
      case P_MS_DRAG: return snprintf(buf, len, "%.6f", msDragHost);
      default: return snprintf(buf, len, "0");          // the triggers
    }
  }

  // ---- the formula view ----
  void fsWrap() {
    auto &fm = patch().formulamods[scene()][lfoIndex()];
    uint64_t key = (uint64_t)fm.formulaHash * 31 + scene() * 16 + lfoIndex() + 1;
    if (key == fsKey) return;
    fsKey = key, fsTop = 0;
    fsLines.clear(), fsNums.clear();
    std::string line;
    int num = 0;
    auto flush = [&]() {
      ++num;
      std::string l = line;
      line.clear();
      while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
      bool first = true;
      // parts of FS_CHARS bytes at most, broken after a space where there is one. MPC strips a readout's leading
      // spaces: the indent is sent as no-break spaces (2 bytes each in UTF-8, so a part's text is that much shorter)
      do {
        size_t lead = l.empty() ? 0 : std::min(l.find_first_not_of(' '), (size_t)16), room = FS_CHARS - 2 * lead;
        std::string body = l.substr(std::min(lead, l.size()));
        size_t cut = body.size();
        if (cut > room) {
          size_t sp = body.rfind(' ', room - 1);   // (the space kept: room at most)
          cut = sp != std::string::npos && sp > room / 2 ? sp + 1 : room;
        }
        std::string part;
        for (size_t k = 0; k < lead; ++k) part += "\xc2\xa0";
        fsLines.push_back(part + body.substr(0, cut)), fsNums.push_back(first ? num : 0);
        l = cut < body.size() ? std::string(std::min(lead + 4, (size_t)16), ' ') + body.substr(cut) : "";   // (indented)
        first = false;
      } while (!l.empty());
    };
    for (char ch : fm.formulaString) {
      if (ch == '\n') flush();
      else if (ch == '\t') line += "  ";
      else line += ch;
    }
    if (!line.empty()) flush();
  }
  int fsMaxTop() { return std::max(0, (int)fsLines.size() - FS_LINES); }
  void fsScroll(int top) {
    fsWrap();
    top = clampi(top, 0, fsMaxTop());
    if (top != fsTop) fsTop = top, bump(), restDue[P_FS_SCROLL] = restAny = true;   // (SCROLL's Q-Link from where it is now)
  }
  std::string fsInfo() {
    char t[160], name[16];
    snprintf(name, sizeof name, "%s", lfoName().c_str());
    int shape = patch().scene[scene()].lfo[lfoIndex()].shape.val.i;
    fsWrap();
    if (fsLines.empty()) snprintf(t, sizeof t, "%s has no formula", name);
    else if (shape == lt_formula) snprintf(t, sizeof t, "%s plays this formula", name);
    else snprintf(t, sizeof t, "%s plays %s, not this formula", name, lt_names[clampi(shape, 0, n_lfo_types - 1)]);
    return t;
  }
  void fsDrag(float v) {                       // as msegDrag: a drag scrolls with the finger, the wheel a line a click
    float d = v - fsDragHost, dm = v - fsDragMpc;
    fsDragMpc = v;
    if (fabsf(dm) < fabsf(d)) d = dm;
    bool drag = fsTouched && frames - fsTouchAt < kTouchFrames;
    fsDragHost = v;
    if (!drag && (v < 0.2f || v > 0.8f)) fsDragHost = 0.5f, restDue[P_FS_DRAG] = restAny = true;
    if (fabsf(d) < 1e-5f || fabsf(d) > 0.6f || loading) return;
    int steps;
    if (drag) {
      fsTouchAt = frames, ++fsMoves;
      fsDragAcc += d * FS_DRAG_PX / FS_LINE_PX;
      steps = (int)fsDragAcc;
      fsDragAcc -= steps;                      // (the finger up: the code goes up with it, later lines come)
    } else {
      fsTouched = false;
      steps = (int)lroundf(d / kWheelStep);
      if (!steps) steps = d > 0 ? 1 : -1;
    }
    fsScroll(fsTop + steps);
  }
  void fsTick() {
    if (fsTouched && fsMoves && frames - fsTouchAt >= kDragQuiet) {
      fsTouched = false, fsMoves = 0;
      if (fabsf(fsDragHost - 0.5f) > 1e-4f) fsDragHost = 0.5f, restDue[P_FS_DRAG] = restAny = true;
    }
    if (!loading) {                            // another formula (a patch, a preset): from its top
      uint64_t k = fsKey;
      fsWrap();
      if (fsKey != k) bump();
    }
  }
  bool fsSet(int i, float v) {
    if (i < P_FS_INFO || i > P_FS_NUM_1 + FS_LINES - 1) return false;
    switch (i) {
      case P_FS_SCROLL:                        // past the end: MPC's value back to the last line's, or a turn
        fsScroll((int)lroundf(v));             // back would do nothing until it came under it
        if ((int)lroundf(v) != fsTop) restDue[P_FS_SCROLL] = restAny = true;
        break;
      case P_FS_UP: if (fires(i, v)) fsScroll(fsTop - (FS_LINES - 1)); break;
      case P_FS_DOWN: if (fires(i, v)) fsScroll(fsTop + FS_LINES - 1); break;
      case P_FS_TAP: if (fires(i, v)) fsTouched = true, fsTouchAt = frames, fsMoves = 0, fsDragAcc = 0; break;
      case P_FS_DRAG: fsDrag(v); break;
      default: break;                          // the readouts
    }
    return true;
  }
  int fsGet(int i, bool disp, char *buf, int len) {
    if (i < P_FS_INFO || i > P_FS_NUM_1 + FS_LINES - 1) return -1;
    fsWrap();
    fsTop = clampi(fsTop, 0, fsMaxTop());
    int n = (int)fsLines.size();
    if (i >= P_FS_LINE_1 && i < P_FS_LINE_1 + FS_LINES) {
      int l = fsTop + i - P_FS_LINE_1;
      return put(buf, len, l < n ? fsLines[l] : std::string(""));
    }
    if (i >= P_FS_NUM_1 && i < P_FS_NUM_1 + FS_LINES) {
      int l = fsTop + i - P_FS_NUM_1;
      if (l >= n || !fsNums[l]) return put(buf, len, "");
      return snprintf(buf, len, "%d", fsNums[l]);
    }
    switch (i) {
      case P_FS_INFO: return put(buf, len, fsInfo());
      case P_FS_POS: {
        char t[64];
        if (!n) return put(buf, len, "");
        snprintf(t, sizeof t, "Lines %d-%d of %d", fsTop + 1, std::min(n, fsTop + FS_LINES), n);
        return put(buf, len, t);
      }
      case P_FS_SCROLL:
        if (disp) return snprintf(buf, len, "%d", fsTop + 1);
        return snprintf(buf, len, "%d", fsTop);
      case P_FS_DRAG: return snprintf(buf, len, "%.6f", fsDragHost);
      default: return snprintf(buf, len, "0");
    }
  }

  // ---- Modulator presets ----
  // Surge's .modpreset files (data/modulator_presets: Envelope, Formula, LFO, MSEG, Step Seq; the user's Modulator
  // Presets folder), each a whole LFO: its shape and parameters, and its MSEG, step sequence or formula. PRESET (pick
  // mode's bar, or MORE when the bar's slot is LEARN) opens the pop-over's view Mods for the selected control: the
  // patch browser's lists on the same parameters (catIdx() 2: cats[2], from mpList), SOURCE (All, Factory, User), TYPE
  // (the top folders) and the presets (the folder under the type, "1 Chords", in each row's info). The presets load
  // into the selected routing's LFO; when the selected entry is not an LFO's routing (none, another source's, the CC),
  // into the first LFO with no routings at all (LFO 1-6 first, then S-LFO 1-6), routed
  // to the control at kNewDepth at the first load. A preset selected loads once the selection rests, as a patch does,
  // and REVERT (the first load kept the whole sound) puts back the sound from before, the routing PRESET made too. The
  // header says which LFO (mp_target), the line under the lists what else it modulates (mp_info: a preset changes
  // those too); the knobs under it are the LFO's (the ENV / LFO page's, so they show only for an LFO it shows:
  // mp_knobs, and the page's LFO selection follows it). Some presets use what SurgeXXL has no editor for yet (MSEG,
  // Formula): they load and play all the same.
  void mpScan() {
    auto &st = synth->storage;
    mpList.clear();
    if (!st.modulatorPreset) return;
    st.modulatorPreset->forcePresetRescan();
    std::string user = (st.userDataPath / fs::path("Modulator Presets")).generic_string();
    std::vector<ModPreset> factory;
    for (auto &c : st.modulatorPreset->getPresets(&st)) {
      std::string cp = c.path;
      std::replace(cp.begin(), cp.end(), '\\', '/');
      size_t sl = cp.find('/');
      for (auto &p : c.presets) {
        ModPreset m;
        m.name = p.name, m.path = p.path.generic_string();
        m.src = !user.empty() && m.path.compare(0, user.size(), user) == 0 ? "User" : "Factory";
        m.type = cp.substr(0, sl), m.sub = sl == std::string::npos ? "" : cp.substr(sl + 1);
        if (m.type.empty()) m.type = "Unsorted";
        (m.src == "User" ? mpList : factory).push_back(m);
      }
    }
    mpList.insert(mpList.end(), factory.begin(), factory.end());
  }
  static int lfoSource(int id) { return ms_lfo1 + id; }   // Surge's LFO id (0-11): its modulation source
  // the routings from LFO id of scene sc
  std::vector<ModSlot> lfoRoutings(int sc, int id) {
    std::vector<ModSlot> out;
    for (auto &m : modSlots())
      if (m.src == lfoSource(id) && m.srcScene == sc) out.push_back(m);
    return out;
  }
  // the ENV / LFO page's LFO (lfo, 0-5) that is Surge's LFO id (-1: the page doesn't show it)
  static int lfoShown(int id) { return id >= 0 && id < n_lfos ? id : -1; }   // (all 12 are on ENV / LFO)
  void mpOpen() {
    if (loading) return;
    asking = false;
    if (!pickOn) return;
    Parameter *p = pickTgtParam();
    if (pickTgt && (!p || p->ctrltype == ct_none || learnOnly(pickTgt))) {
      pickMsg = macroOf(pickTgt) >= 0 ? "A macro has no LFO" : noModMsg(pickTgt);
      return bump();
    }
    ModSlot m;
    int sc = scene(), id = -1;
    bool fresh = false;
    if (!p) {                                  // no control: the active source if it is an LFO, else a free LFO; a
      if (pickSrc > 0 && isLFO((modsources)pickSrc)) {   // tap on a control routes it afterwards
        id = pickSrc - ms_lfo1, fresh = lfoRoutings(sc, id).empty();
      } else {
        for (int k : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11})
          if (lfoRoutings(sc, k).empty()) {
            id = k, fresh = true;
            break;
          }
        if (id < 0) {
          pickMsg = "Every LFO has routings: select an LFO routing";
          return bump();
        }
      }
    } else if (picked && currentMod(m) && isLFO((modsources)m.src)) {
      sc = m.srcScene, id = m.src - ms_lfo1;
    } else {
      for (int k : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11})
        if (lfoRoutings(sc, k).empty() && synth->isValidModulation(p->id, (modsources)lfoSource(k))) {
          id = k, fresh = true;
          break;
        }
      if (id < 0) {
        pickMsg = "Every LFO has routings: select an LFO routing";
        return bump();
      }
    }
    cancelLearn();
    mpScene = sc, mpLfo = id, mpPtag = p ? (long)p->id : -1, mpNew = fresh, mpMade = false, mpLoaded = -1;
    mlAsk = false, mlMsg.clear();              // (a pop-over: the MOD list's question goes, as under the others)
    if (lfoShown(id) >= 0 && sc == scene()) lfo = lfoShown(id);
    if (!vpView) revertArmed = true, armBrowse = browse;
    vpView = 5;
    pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();
    if (cats[2].fresh) {                       // the first time: the presets of the LFO's own kind (Step Seq, MSEG...)
      int shape = patch().scene[sc].lfo[id].shape.val.i;
      const char *type = shape == lt_mseg ? "MSEG" : shape == lt_stepseq ? "Step Seq" : shape == lt_envelope ? "Envelope"
                       : shape == lt_formula ? "Formula" : "LFO";
      cats[2].wantType = type, cats[2].fresh = false;
      pbFilter(2, type);
    }
    pbShow(2, 2);
    sxxl::Diag::get().log("PRESET: %s into %s scene %d", p ? paramName(p->id).c_str() : "(no control)", srcNameOf(lfoSource(id)).c_str(), sc);
    bump();
  }
  void mpLoad(int pos) {
    if (pos < 0 || pos >= (int)mpList.size() || mpLfo < 0 || !synth->storage.modulatorPreset) return;
    keepRevert();
    auto &st = synth->storage;
    st.modulatorPreset->loadPresetFrom(fs::path(mpList[pos].path), &st, mpScene, mpLfo);
    if (mpNew && !mpMade && mpPtag >= 0) {     // the control's routing from the LFO: made, and selected
      synth->setModDepth01(mpPtag, (modsources)lfoSource(mpLfo), mpScene, 0, kNewDepth);
      mpMade = true;
      auto v = modSlots();
      for (size_t i = 0; i < v.size(); ++i)
        if (v[i].ptag == mpPtag && v[i].src == lfoSource(mpLfo) && v[i].srcScene == mpScene && v[i].index == 0)
          modSlot = (int)i, picked = pickOn, pickCC = false, pickSrc = 0;
    } else if (mpPtag < 0 && !mpMade) {        // no control: the LFO is the active source ("LFO 1: tap a control")
      mpPrevSrc = pickSrc, mpMade = true;
      if (pickOn) pickSrc = lfoSource(mpLfo), picked = false, pickMsg.clear();
    }
    mpLoaded = pos;
    sxxl::Diag::get().log("PRESET %s: %s", srcNameOf(lfoSource(mpLfo)).c_str(), mpList[pos].path.c_str());
    bump();
  }
  std::string mpTarget() {
    if (mpLfo < 0) return "";
    return "into " + srcNameOf(lfoSource(mpLfo)) + (mpNew && !mpMade ? " (new)" : "") + "  >  " +
           (mpPtag >= 0 ? paramName(mpPtag) : std::string("a control you tap"));
  }
  // the box under SOURCE (THE LFO): what loading a preset does to the LFO, wrapped into MP_INFO_LINES lines
  std::string mpInfo() {
    if (mpLfo < 0) return "";
    std::string lfoName = srcNameOf(lfoSource(mpLfo));
    std::vector<std::string> others;
    for (auto &m : lfoRoutings(mpScene, mpLfo))
      if (m.ptag != mpPtag) others.push_back(paramName(m.ptag));
    std::string s;
    if (mpPtag < 0 && others.empty())
      s = lfoName + " modulates nothing yet: after the preset, tap a control to route it.";
    else if (mpNew && !mpMade)
      s = lfoName + " is free: the first preset routes it here at " + std::to_string((int)lroundf(kNewDepth * 100)) +
          "% depth.";
    else if (others.empty()) s = lfoName + " modulates only this control.";
    else {
      s = lfoName + " also modulates " + others[0];
      if (others.size() == 2) s += " and " + others[1];
      if (others.size() > 2) s += " and " + std::to_string(others.size() - 1) + " more";
      s += ": they change too.";
    }
    if (lfoShown(mpLfo) < 0 || mpScene != scene()) s += " Its knobs are not on ENV / LFO.";
    return s;
  }
  static constexpr size_t kInfoChars = 20;      // a line of the box (its 224 px)
  std::string mpInfoLine(int n) {
    std::vector<std::string> lines(1);
    std::string w, text = mpInfo() + " ";
    for (char ch : text) {
      if (ch != ' ') {
        w += ch;
        continue;
      }
      if (w.empty()) continue;
      if (!lines.back().empty() && lines.back().size() + 1 + w.size() > kInfoChars) lines.emplace_back();
      lines.back() += (lines.back().empty() ? "" : " ") + w;
      w.clear();
    }
    if ((int)lines.size() > MP_INFO_LINES) lines[MP_INFO_LINES - 1] += "...";
    return n < (int)lines.size() && n < MP_INFO_LINES ? lines[n] : "";
  }
  bool mpKnobs() { return mpLfo >= 0 && lfoShown(mpLfo) >= 0 && mpScene == scene() && lfo == lfoShown(mpLfo); }
  // browser.conf's bar_button: the bar's slot
  void setSlot(bool preset) {
    if (slotPreset == preset) return;
    slotPreset = preset;
    pbSaveConf();
    bump();
  }

  // ---- FX presets ----
  // Surge's .srgfx files (data/fx_presets: a folder per effect, Airwindows' with folders under it; the user's FX
  // Presets folder), each one effect's type and parameters, which Surge scans into memory at start (fxUserPreset). The
  // FX page's PRESETS (fx_presets) shows the pop-over's view Effects: the patch browser's lists on the same parameters
  // (catIdx() 3: cats[3], from fpList), SOURCE (All, Factory, User), TYPE (the effects) and the presets (the folder
  // under the effect in each row's info). They load into the slot selected when the view opened (FX SLOTS; the view
  // covers them), as Surge's own FX menu loads one: into the slot's fxsync, which Surge's next block takes (its type
  // and parameters). A preset selected loads once the selection rests, as a patch does, and REVERT (the first load
  // kept the whole sound) puts back the sound from before. The view opens on SOURCE All and the slot's own effect's
  // presets (TYPE All when the effect has none, or the slot is Off: any effect is a candidate). Under the lists the
  // slot's first FP_KNOBS parameters (the FX page's fx_p1..), each under its name for the effect (fx_pname_<n>).
  void fpScan() {
    auto &st = synth->storage;
    fpList.clear();
    if (!st.fxUserPreset) return;
    const KeyDef &ft = kKeys[P_FX_TYPE];       // (the types SurgeXXL has: not Spring Reverb)
    std::vector<FxPreset> factory;
    for (int t = 0; t < n_fx_types; ++t) {
      if (std::find(ft.vals, ft.vals + ft.nvals, t) == ft.vals + ft.nvals) continue;
      for (auto &p : st.fxUserPreset->getPresetsForSingleType(t)) {
        FxPreset f;
        f.p = p, f.src = p.isFactory ? "Factory" : "User", f.type = fx_type_names[t];
        f.sub = p.subPath.generic_string();
        (p.isFactory ? factory : fpList).push_back(f);
      }
    }
    fpList.insert(fpList.end(), factory.begin(), factory.end());
  }
  static std::string fxSlotName(int pos) {
    static const char *names[n_fx_slots] = {"A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4",
                                            "S1", "S2", "S3", "S4", "G1", "G2", "G3", "G4"};
    return names[clampi(pos, 0, n_fx_slots - 1)];
  }
  void fpOpen() {
    if (vpView == 6 || loading) return;
    if (pickOn) pickEnd();                       // (pick mode and the other pop-overs exclude each other)
    mlAsk = false, mlMsg.clear();
    if (!vpView) revertArmed = true, armBrowse = browse;
    fpPos = fxPos, fpLoaded = -1;
    vpView = 6;
    pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();
    Cat &c = cats[3];                            // the slot's own effect's presets, else (Off) every preset
    std::string type = fx_type_names[clampi(patch().fx[fxslot_order[fpPos]].type.val.i, 0, n_fx_types - 1)];
    bool has = std::find(c.typeNames.begin(), c.typeNames.end(), type) != c.typeNames.end();
    c.src = 0, c.wantType = has ? type : "All";
    pbFilter(3, c.wantType);
    c.fresh = false;
    pbShow(3, 2);
    sxxl::Diag::get().log("FX PRESETS: into %s (%s)", fxSlotName(fpPos).c_str(), type.c_str());
    bump();
  }
  void fpLoad(int pos) {
    if (pos < 0 || pos >= (int)fpList.size() || !synth->storage.fxUserPreset) return;
    keepRevert();
    int s = fxslot_order[clampi(fpPos, 0, n_fx_slots - 1)];
    synth->storage.fxUserPreset->loadPresetOnto(fpList[pos].p, &synth->storage, &synth->fxsync[s]);
    synth->fx_reload[s] = true;                  // (Surge's next block loads the slot from fxsync, as for a TYPE)
    synth->load_fx_needed = true;
    synth->switch_toggled_queued = true;
    fpLoaded = pos;
    sxxl::Diag::get().log("FX PRESET %s: %s", fxSlotName(fpPos).c_str(), fpList[pos].p.file.c_str());
    bump();
  }
  std::string fpTarget() {
    int s = fxslot_order[clampi(fpPos, 0, n_fx_slots - 1)];
    int type = fpLoaded >= 0 ? fpList[fpLoaded].p.type : patch().fx[s].type.val.i;   // (the load's, before Surge's
    return "into " + fxSlotName(fpPos) + ":  " + fx_type_names[clampi(type, 0, n_fx_types - 1)];   // block takes it)
  }
  // SAVE: the slot's effect as a user preset, named on the keyboard. The slot's own storage, or the preset just loaded
  // into it while Surge's block has yet to take it (fx_reload); nothing for an Off slot.
  FxStorage *fpSaveSource() {
    int s = fxslot_order[clampi(fpPos, 0, n_fx_slots - 1)];
    FxStorage *fx = synth->fx_reload[s] ? &synth->fxsync[s] : &patch().fx[s];
    return fx->type.val.i == fxt_off ? nullptr : fx;
  }
  // the name to save: no spaces at its ends, and no / or \ (Surge would take a part before one for a folder; factory
  // names have them: Basic 1/16)
  static std::string trimmed(std::string t) {
    for (char &ch : t)
      if (ch == '/' || ch == '\\') ch = '-';
    size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
    return a == std::string::npos ? "" : t.substr(a, b - a + 1);
  }
  // the user preset of the slot's effect with this name (case not counted: the MPC's drive doesn't), else -1
  int fpUserNamed(const std::string &name) {
    FxStorage *fx = fpSaveSource();
    if (!fx) return -1;
    for (int pos = 0; pos < (int)fpList.size(); ++pos)
      if (!fpList[pos].p.isFactory && fpList[pos].p.type == fx->type.val.i && lower(fpList[pos].p.name) == lower(name))
        return pos;
    return -1;
  }
  void fpSaveOpen() {
    if (vpView != 6 || loading || !synth->storage.fxUserPreset) return;
    if (!fpSaveSource()) {
      sxxl::Diag::get().log("FX PRESET SAVE: %s is Off", fxSlotName(fpPos).c_str());
      return;
    }
    int item = pbItem(3);                        // the preset loaded (or chosen) its name to start from
    kbText = item >= 0 && item < (int)fpList.size() ? trimmed(fpList[item].p.name) : "";
    if (kbText.size() > kKbMax) kbText.resize(kKbMax);
    kbShift = kbText.empty() ? 1 : 0, pbOpts = false;
    kbBack = 6, kbSave = KB_FX, vpView = 3;
    bump();
  }
  std::string fpSaveInfo() {
    FxStorage *fx = fpSaveSource();
    std::string type = fx ? fx_type_names[clampi(fx->type.val.i, 0, n_fx_types - 1)] : "";
    std::string name = trimmed(kbText);
    if (name.empty()) return "Name the " + type + " preset";
    if (fpUserNamed(name) >= 0) return "DONE replaces your preset";
    return "DONE saves the " + type + " preset";
  }
  // DONE: saved (Surge's saveFxIn: FX Presets/<effect>/<name>.srgfx, then its rescan) and selected; no name: not saved
  void fpSaveDone() {
    std::string name = trimmed(kbText);
    FxStorage *fx = fpSaveSource();
    kbSave = 0, vpView = 6;
    auto &st = synth->storage;
    if (!name.empty() && fx && st.fxUserPreset && Surge::Storage::isValidName(name)) {
      int old = fpUserNamed(name);
      if (old >= 0) name = fpList[old].p.name;   // (the file there: its own spelling)
      int type = fx->type.val.i;
      st.fxUserPreset->saveFxIn(&st, fx, name);
      fpScan();
      pbBuild(3);
      int found = -1;
      for (int pos = 0; pos < (int)fpList.size(); ++pos)
        if (!fpList[pos].p.isFactory && fpList[pos].p.type == type && fpList[pos].p.name == name) found = pos;
      if (auditionDue && auditionCat == 3) auditionDue = false;
      fpLoaded = fpBrowse = found;               // (the slot's sound is that preset now)
      Cat &c = cats[3];
      if (found >= 0) {
        if (c.src != 0 && c.posSource[found] != c.src) c.src = 0;   // a source and search that show it
        if (!pbMatch(3, found)) c.find.clear(), c.words.clear();
        c.wantType = c.typeNames[c.posType[found]];
        pbFilter(3, c.wantType);
        pbShow(3, 2);
      }
      sxxl::Diag::get().log("FX PRESET SAVE %s: %s (%s)", fxSlotName(fpPos).c_str(), name.c_str(),
                            found >= 0 ? fpList[found].p.file.c_str() : "not found after the save");
    }
    bump();
  }
  // the selected slot's parameter n's name for its effect ("" for one it doesn't use)
  std::string fxParamName(int n) {
    Parameter &p = patch().fx[fxSlot()].p[n];
    return p.ctrltype == ct_none ? "" : p.get_name();
  }

  // ---- Tuning ----
  // TUNING (PATCH's VOICE) shows the pop-over's view Tuning: the browser's lists on Surge's tuning library (the
  // package's data/tuning_library: Scala scales, keyboard mappings) and the user's Tuning Library folder. A scale
  // selected retunes, a mapping remaps (where the scale sits on the keys, the reference pitch), once the selection
  // rests; STANDARD puts back 12-TET on Concert C. As in Surge, the tuning is the instrument's, not the patch's: a patch
  // load keeps it, and it goes in the project's state (Surge's DAW extra state), so REVERT puts it back too.
  void tnScan() {
    tnList.clear();
    auto &st = synth->storage;
    std::error_code ec;
    // the files (.scl, .kbm) under root, sorted by type and name: Factory's types by their folder, User's by kind
    auto scan = [&](const fs::path &root, bool factory) {
      std::vector<TuningFile> out;
      if (!fs::is_directory(root, ec)) return out;
      for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
           it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string ext = lower(it->path().extension().generic_string());
        if (ext != ".scl" && ext != ".kbm") continue;
        TuningFile f;
        f.path = it->path().generic_string(), f.name = it->path().stem().generic_string(), f.kbm = ext == ".kbm";
        f.src = factory ? "Factory" : "User";
        fs::path rel = it->path().parent_path().lexically_relative(root);
        bool top = rel.empty() || rel == ".";
        if (factory) {
          std::string dir = top ? "" : rel.begin()->generic_string();
          f.type = f.kbm ? "Mappings" : dir == "SCL" ? "Scales" : dir.rfind("Equal Linear", 0) == 0 ? "Linear Temperaments" : dir;
        } else {
          f.type = f.kbm ? "Mappings" : "Scales";
          f.sub = top ? "" : rel.generic_string();
        }
        out.push_back(f);
      }
      std::sort(out.begin(), out.end(), [](const TuningFile &a, const TuningFile &b) {
        return a.type != b.type ? a.type < b.type : lessNoCase(a.name, b.name);
      });
      return out;
    };
    tnList = scan(fs::path(userDir) / "Tuning Library", false);   // (the user's first, as in the other lists)
    auto factory = scan(st.datapath / "tuning_library", true);
    tnList.insert(tnList.end(), factory.begin(), factory.end());
  }
  void tnOpen() {
    if (vpView == 7 || loading) return;
    if (pickOn) pickEnd();                       // (pick mode and the other pop-overs exclude each other)
    mlAsk = false, mlMsg.clear();
    if (!vpView) revertArmed = true, armBrowse = browse;
    tnLoaded = -1, tnErr.clear();
    vpView = 7;
    pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();
    Cat &c = cats[4];
    if (c.fresh) {                               // the first time: the scales
      c.src = 0, c.wantType = "Scales";
      pbFilter(4, c.wantType);
      c.fresh = false;
    }
    pbShow(4, 2);
    sxxl::Diag::get().log("TUNING: %s", tnNow().c_str());
    bump();
  }
  void tnLoad(int pos) {
    if (pos < 0 || pos >= (int)tnList.size()) return;
    keepRevert();
    auto &st = synth->storage;
    auto &f = tnList[pos];
    try {
      if (f.kbm) {
        auto k = Tunings::readKBMFile(f.path);
        k.name = f.name;
        st.remapToKeyboard(k);
      } else {
        st.retuneToScale(Tunings::readSCLFile(f.path));
      }
      tnErr.clear();
    } catch (const std::exception &e) {           // (Tunings::TuningError: a file it can't read; the tuning stays)
      tnErr = f.name + ": " + e.what();
    }
    tnLoaded = pos;
    sxxl::Diag::get().log("TUNING %s: %s", f.path.c_str(), tnErr.empty() ? "loaded" : tnErr.c_str());
    bump();
  }
  // STANDARD: 12-TET, middle C at 261.63 Hz (Surge's own)
  void tnStandard() {
    auto &st = synth->storage;
    if (auditionDue && auditionCat == 4) auditionDue = false;
    tnLoaded = tnBrowse = -1, tnErr.clear();
    if (!(st.isStandardScale && st.isStandardMapping)) {
      keepRevert();
      st.retuneTo12TETScaleC261Mapping();
      sxxl::Diag::get().log("TUNING: standard");
    }
    bump();
  }
  // the scale's name: the file it came from. Surge keeps only its text (from a state: "Scale from patch"), so a scale
  // not loaded here is looked up among the library's files by its text, once; else its description
  static std::string tnText(const std::string &t) {
    std::string o;
    for (char ch : t)
      if (ch != '\r') o += ch;
    while (!o.empty() && isspace((unsigned char)o.back())) o.pop_back();
    return o;
  }
  std::string tnScaleName() {
    auto &sc = synth->storage.currentScale;
    if (tnLoaded >= 0 && !tnList[tnLoaded].kbm) return tnList[tnLoaded].name;
    std::string key = tnText(sc.rawText);
    if (key != tnNameKey) {
      tnNameKey = key, tnNameVal.clear();
      for (auto &f : tnList) {
        if (f.kbm) continue;
        std::ifstream in(f.path, std::ios::binary);
        std::string t((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (tnText(t) == key) {
          tnNameVal = f.name;
          break;
        }
      }
    }
    return !tnNameVal.empty() ? tnNameVal : !sc.description.empty() ? sc.description : "Custom scale";
  }
  // the header: the scale and the mapping now
  std::string tnNow() {
    auto &st = synth->storage;
    std::string sc = st.isStandardScale ? "12-TET" : tnScaleName();
    std::string kb = st.isStandardMapping ? "Concert C" : st.currentMapping.name.empty() ? "Mapping" : st.currentMapping.name;
    return sc + "  /  " + kb;
  }
  // the lines under the lists: what the scale is, where the mapping puts it (or the file that couldn't be read)
  std::string tnScaleInfo() {
    if (!tnErr.empty()) return "Couldn't read " + tnErr;
    auto &st = synth->storage;
    if (st.isStandardScale) return "Scale: 12-tone equal temperament (standard)";
    auto &sc = st.currentScale;
    std::string d = sc.description.empty() ? sc.name : sc.description;
    return "Scale: " + d + " (" + std::to_string(sc.count) + (sc.count == 1 ? " tone)" : " tones)");
  }
  std::string tnMapInfo() {
    auto &st = synth->storage;
    if (st.isStandardMapping) return "Mapping: standard, middle C (60) at 261.63 Hz";
    auto &k = st.currentMapping;
    char b[200];
    snprintf(b, sizeof b, "Mapping: the scale from key %d, key %d at %.2f Hz", k.middleNote, k.tuningConstantNote,
             k.tuningFrequency);
    return b;
  }

  // ---- SAVE AS ----
  // PATCH's SAVE AS names the sound on the keyboard in four steps, each ended with DONE: its name (the loaded patch's
  // to start from), its category (the loaded patch's; none: SurgeXXL), its author (the one typed last time: author.conf
  // in the user folder, the same for every instance; the loaded patch's author is not kept, as the sound is now the
  // user's) and a comment of one line (the loaded patch's; left as it was, a longer one stays whole). The last DONE
  // saves it to the user's Patches/<category>/<name>.fxp (savePatchAs: one of that name there is replaced, the lines
  // say so first). DONE with no name saves nothing; CLOSE neither.
  void psOpen() {
    if (loading || vpView == 3) return;
    psStart();
    kbText = trimmed(patch().name);
    if (kbText.size() > kKbMax) kbText.resize(kKbMax);
    kbShift = kbText.empty() ? 1 : 0;
    kbSave = KB_NAME;
    bump();
  }
  // the keyboard opened for naming: pick mode ended, the view to go back to kept
  void psStart() {
    if (pickOn) pickEnd();                       // (pick mode and the pop-overs exclude each other)
    mlAsk = false, mlMsg.clear();
    psView = vpView == 1 || vpView == 2 ? vpView : 0;
    pbOpts = false;
    kbBack = 1, vpView = 3;                      // (the patch catalog under the keyboard)
    pbFocus = 0, touch = Touch(), fling = Fling();
  }
  // a category as typed: no spaces or / at its ends (a / inside is a folder in it, as Surge's own)
  static std::string psCategory(std::string t) {
    for (char &ch : t)
      if (ch == '\\') ch = '/';
    size_t a = t.find_first_not_of(" /"), b = t.find_last_not_of(" /");
    return a == std::string::npos ? "" : t.substr(a, b - a + 1);
  }
  static std::string spacesTrimmed(const std::string &t) {
    size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
    return a == std::string::npos ? "" : t.substr(a, b - a + 1);
  }
  void psNameDone() {
    std::string name = trimmed(kbText);
    if (name.empty()) {                          // no name: nothing saved
      kbSave = 0, vpView = psView;
      bump();
      return;
    }
    if (!Surge::Storage::isValidName(name)) return;   // (the line says why)
    psName = name;
    kbText = psCategory(patch().category);
    if (kbText.size() > kKbMax) kbText.resize(kKbMax);
    kbShift = 0, kbSave = KB_CATEGORY;
    bump();
  }
  void psCategoryDone() {
    psCat = psCategory(kbText);
    if (psCat.empty()) psCat = "SurgeXXL";
    kbText = authorConf();
    if (kbText.size() > kKbMax) kbText.resize(kKbMax);
    kbShift = kbText.empty() ? 1 : 0, kbSave = KB_AUTHOR;
    bump();
  }
  void psAuthorDone() {
    psAuthor = spacesTrimmed(kbText);
    if (psAuthor != authorConf()) setAuthorConf(psAuthor);
    // the comment: its first line, to start from
    std::string c = patch().comment;
    size_t nl = c.find_first_of("\r\n");
    if (nl != std::string::npos) c.resize(nl);
    for (char &ch : c)
      if (ch == '\t') ch = ' ';
    c = spacesTrimmed(c);
    if (c.size() > kKbMax) c.resize(kKbMax);
    psComment = kbText = c;
    kbShift = kbText.empty() ? 1 : 0, kbSave = KB_COMMENT;
    bump();
  }
  void psCommentDone() {
    std::string comment = kbText == psComment ? patch().comment : spacesTrimmed(kbText);   // (as it was: whole)
    kbSave = 0, vpView = psView;
    patch().author = psAuthor;
    patch().comment = comment;
    savePatchAs(psName, psCat);
    cats[0].fresh = true;                        // (BROWSE opens on it)
    sxxl::Diag::get().log("SAVE AS: %s / %s by %s", psCat.c_str(), psName.c_str(), psAuthor.c_str());
  }
  std::string psInfo() {
    if (kbSave == KB_NAME) {
      std::string name = trimmed(kbText);
      if (name.empty()) return "Name the patch";
      if (!Surge::Storage::isValidName(name)) return "A name needs a letter or digit";
      return "DONE: then its category";
    }
    if (kbSave == KB_CATEGORY) {
      std::string cat = psCategory(kbText);
      if (!psExisting(psName, cat.empty() ? "SurgeXXL" : cat).empty()) return "Your " + psName + " there is replaced";
      if (cat.empty()) return "No category: SurgeXXL";
      return "DONE: then the author";
    }
    if (kbSave == KB_AUTHOR) {
      std::string was = spacesTrimmed(patch().author);
      if (!was.empty() && lower(was) != lower(spacesTrimmed(kbText))) return "Before: " + was;
      return spacesTrimmed(kbText).empty() ? "No author: DONE" : "DONE: then a comment";
    }
    if (!psExisting(psName, psCat).empty()) return "DONE replaces your " + psName;
    return "DONE saves " + psName;
  }
  // author.conf (the user folder): SAVE AS's author, the one typed last
  std::string authorConf() {
    std::string a;
    if (FILE *f = fopen((userDir + "/author.conf").c_str(), "r")) {
      char line[256];
      while (fgets(line, sizeof line, f))
        if (!strncmp(line, "author =", 8)) {
          a = line + 8;
          while (!a.empty() && (a.back() == '\n' || a.back() == '\r')) a.pop_back();
          a = spacesTrimmed(a);
        }
      fclose(f);
    }
    return a;
  }
  void setAuthorConf(const std::string &a) {
    std::error_code ec;
    fs::create_directories(userDir, ec);
    if (FILE *f = fopen((userDir + "/author.conf").c_str(), "w")) {
      fprintf(f, "# SurgeXXL: the author SAVE AS starts from (the one typed last), the same for every instance\n"
                 "author = %s\n", a.c_str());
      fclose(f);
    }
  }

  // ---- A macro's name ----
  // A tap on a macro's name (PATCH, the pop-over's macros) names it on the keyboard (Surge's label, up to 19
  // characters); DONE with no name gives it back its own (MACRO 1...). Saved with the patch.
  void macroNameOpen(int m) {
    if (loading || vpView == 3) return;
    psStart();
    psMacro = m;
    const char *l = patch().CustomControllerLabel[m];
    kbText = !l[0] || !strcmp(l, "-") ? "" : l;
    kbShift = kbText.empty() ? 1 : 0;
    kbSave = KB_MACRO;
    bump();
  }
  void macroNameDone() {
    std::string n = spacesTrimmed(kbText);
    strxcpy(patch().CustomControllerLabel[psMacro], n.empty() ? "-" : n.c_str(), CUSTOM_CONTROLLER_LABEL_SIZE);
    patch().isDirty = true;
    kbSave = 0, vpView = psView;
    bump();
  }
  std::string macroNameInfo() {
    char b[48];
    if (spacesTrimmed(kbText).empty()) snprintf(b, sizeof b, "DONE: back to MACRO %d", psMacro + 1);
    else snprintf(b, sizeof b, "DONE names macro %d", psMacro + 1);
    return b;
  }

  // a host set of the pop-over's parameters (also while a patch loads: they don't touch the synth, but REVERT waits)
  bool vpSet(int i, float v) {
    int n = (int)lroundf(v);
    switch (i) {
      case P_VP_OPEN:                          // (over the wavetable browser, or a page without it: the patch pop-over)
        if (fires(i, v)) {
          if (pickOn) {
            if (!presetsShown()) vpView = 0;   // (the triangle in pick mode is DONE)
            pickEnd();
          } else if (catIdx() != 0) vpView = vpPage, pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling(), pbShow(0, 2), bump();
          else vpToggle(vpView == 0);
        }
        return true;
      case P_VP_CLOSE: if (fires(i, v)) vpToggle(false); return true;
      case P_VP_PAGE:
        vpPage = clampi(n + 1, 1, 2);
        if (vpView && pickOn) {                // (the preset browser's keyboard: BROWSE / VOICE end pick mode)
          pickEnd();
          vpToggle(true);
        } else if (vpView) {
          vpView = vpPage;
        }
        pbOpts = false;
        bump();
        return true;
      case P_VP_VIEW: case P_VP_SHOWN: case P_VP_BACK: case P_PB_POS: case P_PB_FOCUS: case P_PB_FIND:
      case P_PB_FIND_STATE: case P_PB_OPTS: case P_KB_TEXT: case P_KB_INFO: case P_KB_SHIFT:
      case P_PBS_BAR_END: case P_PBT_BAR_END: case P_PBP_BAR_END:
      case P_OSC_PNAME_1: case P_OSC_PNAME_2: case P_OSC_PNAME_3: case P_OSC_PNAME_4: case P_OSC_PNAME_5:
      case P_OSC_PNAME_6: case P_OSC_PNAME_7:
        return true;                           // the engine's to report
      case P_VP_REVERT: if (fires(i, v)) revert(); return true;
      case P_WT_BROWSE: case P_WT_PUSH: if (fires(i, v)) wbOpen(); return true;
      case P_WT_TAP: if (fires(i, v)) wtPad(1); return true;
      case P_WT_CAT_TAP: if (fires(i, v)) wtPad(2); return true;
      case P_WT_NAV: wtNav(v); return true;
      case P_MOD_PRESET: case P_MOD_PRESET_MORE: if (fires(i, v)) mpOpen(); return true;
      case P_MOD_BAR_SLOT: setSlot(n == 1); return true;
      case P_MP_TARGET: case P_MP_INFO: case P_MP_KNOBS: case P_MP_INFO_2: case P_MP_INFO_3: case P_MP_INFO_4:
        return true;   // the engine's to report
      case P_FX_PRESETS: if (fires(i, v)) fpOpen(); return true;
      case P_FP_SAVE: if (fires(i, v)) fpSaveOpen(); return true;
      case P_PATCH_SAVE_AS: if (fires(i, v)) psOpen(); return true;
      case P_OSC_COPY: if (fires(i, v)) oscCopy(); return true;
      case P_SETTINGS: if (fires(i, v)) stOpen(); return true;
      case P_MONO_PRIORITY: case P_MONO_ENV: case P_POLY_REPEAT: case P_SCENE_CLIP: case P_OUT_CLIP: case P_MPE: case P_MPE_BEND:
        return stSet(i, n);
      case P_ML_MUTED_1: case P_ML_MUTED_2: case P_ML_MUTED_3: case P_ML_MUTED_4: case P_ML_MUTED_5: case P_ML_MUTED_6:
      case P_ML_MUTED_7:
        return true;                             // the engine's to report
      case P_LFO_COPY: if (fires(i, v)) lfoCopy(); return true;
      case P_SCENE_COPY: if (fires(i, v)) sceneCopy(); return true;
      case P_FX_COPY: if (fires(i, v)) fxCopy(); return true;
      case P_OSC_PASTE_OK: case P_LFO_PASTE_OK: case P_SCENE_PASTE_OK: case P_FX_PASTE_OK: case P_FX_SWAP_OK:
        return true;                             // the engine's to report
      case P_MACRO_1_RENAME: case P_MACRO_2_RENAME: case P_MACRO_3_RENAME: case P_MACRO_4_RENAME:
      case P_MACRO_5_RENAME: case P_MACRO_6_RENAME: case P_MACRO_7_RENAME: case P_MACRO_8_RENAME:
        if (fires(i, v)) macroNameOpen(i - P_MACRO_1_RENAME);
        return true;
      case P_TUNING: if (fires(i, v)) tnOpen(); return true;
      case P_TN_STANDARD: if (fires(i, v)) tnStandard(); return true;
      case P_TN_NOW: case P_TN_SCALE: case P_TN_MAP: return true;   // the engine's to report
      case P_FP_TARGET: return true;             // the engine's to report
      default:
        if (i >= P_FX_PNAME_1 && i < P_FX_PNAME_1 + FP_KNOBS) return true;
        break;
    }
    if (loading && catIdx() == 1) return true; // (the wavetable lists read the oscillator: not while the load has it)
    switch (i) {
      case P_PB_NAV: pbNav(v); return true;
      case P_PB_PUSH: if (fires(i, v)) pbPush(); return true;
      case P_PB_FIND_OPEN: if (fires(i, v)) kbOpen(); return true;
      case P_PB_FIND_CLEAR: if (fires(i, v)) pbOpts = false, pbSetFind(""), bump(); return true;
      case P_PB_OPTS_TAP: if (fires(i, v)) pbOpts = !pbOpts && browsing(), bump(); return true;
      case P_PB_GROUP: case P_PB_INFO: case P_PB_MACROS: {
        bool &opt = i == P_PB_GROUP ? pbGroup : i == P_PB_INFO ? pbInfo : pbMacros;
        if (opt != (n != 0)) {
          opt = n != 0;
          for (int k = 0; k < 5; ++k) pbFilter(k, pbTypeName(k, cats[k].type));
          pbSaveConf();
          bump();
        }
        return true;
      }
      case P_KB_KEY:
        if (n >= 1 && n <= KB_KEY_COUNT) {
          kbKey(n);
          restDue[i] = restAny = true;                   // back to none: the next tap of the same key sets it again
        }
        return true;
      default: break;
    }
    if (i >= P_PBS_TAP_1 && i < P_PBS_TAP_1 + 3 * kPadStride) {
      int l = (i - P_PBS_TAP_1) / kPadStride, k = (i - P_PBS_TAP_1) % kPadStride;
      if (k == PB_ROWS + 1) pbSetBar(l, v);
      else if (fires(i, v)) k < PB_ROWS ? pbTap(l, k) : pbHead(l);
      return true;
    }
    {
      int l, r, k;
      bool tap;
      if (pbExtraRow(i, l, r, tap)) {
        if (tap && fires(i, v) && r < pbRows(catIdx())) pbTap(l, r);
        return true;                           // (a row's text: the engine's to report)
      }
      if (pbKindRow(i, k) >= 0) return true;   // the engine's to report
    }
    int l = pbListOf(i);
    if (l < 0) return false;
    if (i == pbSelParam(l) + 1 && fires(i, v)) pbPage(l, -1);
    else if (i == pbSelParam(l) + 2 && fires(i, v)) pbPage(l, 1);
    return true;                               // (a row's text, its selection: the engine's to report)
  }
  // what the pop-over's parameters read (-1: not one of them)
  int vpGet(int i, bool disp, char *buf, int len) {
    switch (i) {
      case P_VP_PAGE: return snprintf(buf, len, "%d", vpPage - 1);
      case P_VP_VIEW: return snprintf(buf, len, "%d", vpView);
      case P_VP_SHOWN: return snprintf(buf, len, "%d", vpView >= 1 && vpView <= 3 ? 1 : 0);
      case P_VP_BACK: return snprintf(buf, len, "%d", vpView && haveRevert ? 1 : 0);
      case P_OSC_COPY: case P_LFO_COPY: case P_SCENE_COPY: case P_FX_COPY: case P_SETTINGS:
        return snprintf(buf, len, "0");
      case P_MONO_PRIORITY: case P_MONO_ENV: case P_POLY_REPEAT: case P_SCENE_CLIP: case P_OUT_CLIP: case P_MPE: case P_MPE_BEND:
        return snprintf(buf, len, "%d", stGet(i));
      case P_ML_MUTED_1: case P_ML_MUTED_2: case P_ML_MUTED_3: case P_ML_MUTED_4: case P_ML_MUTED_5: case P_ML_MUTED_6:
      case P_ML_MUTED_7:
        return snprintf(buf, len, "%d", mlMuted(i - P_ML_MUTED_1) ? 1 : 0);
      case P_OSC_PASTE_OK: return snprintf(buf, len, "%d", pasteOk(cp_osc) ? 1 : 0);
      case P_LFO_PASTE_OK: return snprintf(buf, len, "%d", pasteOk(cp_lfo) ? 1 : 0);
      case P_SCENE_PASTE_OK: return snprintf(buf, len, "%d", pasteOk(cp_scene) ? 1 : 0);
      case P_FX_PASTE_OK: return snprintf(buf, len, "%d", Surge::FxClipboard::isPasteAvailable(fxClip) ? 1 : 0);
      case P_FX_SWAP_OK: return snprintf(buf, len, "%d", fxSwapOk() ? 1 : 0);
      case P_PB_POS: return put(buf, len, pbPos());
      case P_VP_OPEN: case P_VP_CLOSE: case P_VP_REVERT: case P_PB_PUSH: case P_PB_FIND_OPEN: case P_PB_FIND_CLEAR:
      case P_PB_OPTS_TAP: case P_KB_KEY: case P_WT_BROWSE: case P_WT_PUSH: case P_WT_TAP: case P_WT_CAT_TAP:
        return snprintf(buf, len, "0");
      case P_PB_NAV: return snprintf(buf, len, "%.6f", navHost);
      case P_WT_NAV: return snprintf(buf, len, "%.6f", wtNavHost);
      case P_PB_FOCUS: return snprintf(buf, len, "%d", browsing() ? pbFocus : 0);
      case P_PB_FIND: return put(buf, len, cur().find);
      case P_PB_FIND_STATE: return snprintf(buf, len, "%d", browsing() ? (cur().find.empty() ? 1 : 2) : 0);
      case P_PB_OPTS: return snprintf(buf, len, "%d", browsing() && pbOpts ? 1 : 0);
      case P_PB_GROUP: return snprintf(buf, len, "%d", pbGroup ? 1 : 0);
      case P_PB_INFO: return snprintf(buf, len, "%d", pbInfo ? 1 : 0);
      case P_PB_MACROS: return snprintf(buf, len, "%d", pbMacros ? 1 : 0);
      case P_KB_TEXT: {                        // (SAVE AS's steps, a macro's name: which it is)
        static const char *what[] = {"", "", "Name: ", "Category: ", "Author: ", "Comment: ", ""};
        std::string head = kbSaving() ? what[kbSave] : "";
        if (kbSaving() && kbSave == KB_MACRO) head = "Macro " + std::to_string(psMacro + 1) + ": ";
        return put(buf, len, head + kbText + "|");
      }
      case P_KB_INFO: return put(buf, len, kbInfo());
      case P_KB_SHIFT: return snprintf(buf, len, "%d", vpView == 3 ? kbShift + 1 : 0);
      case P_PBS_BAR_END: case P_PBT_BAR_END: case P_PBP_BAR_END:
        return snprintf(buf, len, "%.6f", cur().barEnd[i - P_PBS_BAR_END]);
      case P_MOD_PRESET: case P_MOD_PRESET_MORE: return snprintf(buf, len, "0");
      case P_MOD_BAR_SLOT: return snprintf(buf, len, "%d", slotPreset ? 1 : 0);
      case P_MP_TARGET: return put(buf, len, catIdx() == 2 ? mpTarget() : "");   // (only while the presets are up)
      case P_MP_INFO: return put(buf, len, catIdx() == 2 ? mpInfoLine(0) : "");
      case P_MP_INFO_2: case P_MP_INFO_3: case P_MP_INFO_4:
        return put(buf, len, catIdx() == 2 ? mpInfoLine(i - P_MP_INFO_2 + 1) : "");
      case P_MP_KNOBS: return snprintf(buf, len, "%d", vpView == 5 && mpKnobs() ? 1 : 0);
      case P_OSC_PNAME_1: case P_OSC_PNAME_2: case P_OSC_PNAME_3: case P_OSC_PNAME_4: case P_OSC_PNAME_5:
      case P_OSC_PNAME_6: case P_OSC_PNAME_7: {
        Parameter &p = oscData().p[i - P_OSC_PNAME_1];
        return put(buf, len, p.ctrltype == ct_none ? "" : p.get_name());
      }
      case P_FX_PRESETS: case P_FP_SAVE: case P_PATCH_SAVE_AS: case P_TUNING: case P_TN_STANDARD:
      case P_MACRO_1_RENAME: case P_MACRO_2_RENAME: case P_MACRO_3_RENAME: case P_MACRO_4_RENAME:
      case P_MACRO_5_RENAME: case P_MACRO_6_RENAME: case P_MACRO_7_RENAME: case P_MACRO_8_RENAME:
        return snprintf(buf, len, "0");
      case P_TN_NOW: return put(buf, len, tnNow());
      case P_TN_SCALE: return put(buf, len, tnScaleInfo());
      case P_TN_MAP: return put(buf, len, tnMapInfo());
      case P_FP_TARGET: return put(buf, len, catIdx() == 3 ? fpTarget() : "");   // (only while the presets are up)
      default:
        if (i >= P_FX_PNAME_1 && i < P_FX_PNAME_1 + FP_KNOBS) return put(buf, len, fxParamName(i - P_FX_PNAME_1));
        break;
    }
    if (i >= P_PBS_TAP_1 && i < P_PBS_TAP_1 + 3 * kPadStride) {
      int l = (i - P_PBS_TAP_1) / kPadStride, k = (i - P_PBS_TAP_1) % kPadStride;
      if (k == PB_ROWS + 1) return snprintf(buf, len, "%.6f", cur().barV[l]);
      return snprintf(buf, len, "0");
    }
    {
      int l, r, k;
      bool tap;
      if (pbExtraRow(i, l, r, tap)) {
        if (tap) return snprintf(buf, len, "0");
        return put(buf, len, r < pbRows(catIdx()) ? pbRowText(l, r) : "");
      }
    }
    int k, r = pbKindRow(i, k);
    if (r >= 0) {
      if (r >= pbRows(catIdx())) return k ? put(buf, len, "") : snprintf(buf, len, "0");
      if (k == 0) return snprintf(buf, len, "%d", pbKind(r));
      return put(buf, len, k == 1 ? pbHeadText(r) : pbInfoText(r));
    }
    int l = pbListOf(i);
    if (l < 0) return -1;
    if (i == pbSelParam(l)) {
      if (disp) return put(buf, len, pbRowText(l, pbSel(catIdx(), l) - cur().top[l]));
      return snprintf(buf, len, "%d", pbRow(l));
    }
    if (i > pbSelParam(l)) return snprintf(buf, len, "0");      // up, down
    return put(buf, len, pbRowText(l, i - (pbSelParam(l) - PB_ROWS)));
  }

  // ---- wavetables ----
  OscillatorStorage &oscData() { return patch().scene[scene()].osc[osc]; }
  int wtCurrent() {
    auto &w = oscData().wt;
    int pend = wtPend[scene()][osc].load(std::memory_order_relaxed);
    if (pend >= 0) return pend;                  // chosen, still loading (wtRequest)
    if (w.queue_id >= 0) return w.queue_id;
    auto &list = synth->storage.wt_list;
    if (w.current_id >= 0 && w.current_id < (int)list.size()) return w.current_id;   // (Surge sets it by name on a load)
    const std::string &name = oscData().wavetable_display_name;
    for (size_t i = 0; i < list.size(); ++i)
      if (list[i].name == name) return (int)i;
    return -1;
  }
  std::string wtName() {                       // the table chosen, while it loads too
    int pend = wtPend[scene()][osc].load(std::memory_order_relaxed);
    auto &list = synth->storage.wt_list;
    if (pend >= 0 && pend < (int)list.size()) return list[pend].name;
    return oscData().wavetable_display_name;
  }
  int wtPos() {
    int id = wtCurrent();
    auto &o = wtOrder;
    for (size_t i = 0; i < o.size(); ++i)
      if (o[i] == id) return (int)i;
    return 0;
  }
  int wtPosOrNone() {                          // the oscillator's table in wtOrder, -1 if it isn't there (a patch's own)
    int id = wtCurrent();
    for (size_t i = 0; i < wtOrder.size(); ++i)
      if (wtOrder[i] == id) return (int)i;
    return -1;
  }
  bool wtIsLoaded(int pos) {                   // the oscillator plays the table at pos already
    return pos >= 0 && pos < (int)wtOrder.size() && oscUsesWt() && wtOrder[pos] == wtCurrent();
  }
  // the wavetable browser's load: the table at pos into the selected oscillator (made a Wavetable one if its type plays
  // no table)
  void wtLoad(int pos) {
    if (pos < 0 || pos >= (int)wtOrder.size()) return;
    if (!oscUsesWt()) setInt(&oscData().type, ot_wavetable);
    wtSelectPos(pos);
    sxxl::Diag::get().log("WAVETABLE osc %d: %s", osc + 1, synth->storage.wt_list[wtOrder[pos]].path.generic_string().c_str());
  }
  bool oscUsesWt() {
    int t = oscData().type.val.i;
    return t == ot_wavetable || t == ot_window;
  }
  void wtSelectPos(int pos) {
    auto &o = wtOrder;
    if (o.empty()) return;          // any oscillator keeps a table (Surge loads it whatever the type); it sounds once
                                    // the type is Wavetable or Window
    wtRequest(o[clampi(pos, 0, (int)o.size() - 1)]);
    bump();
  }

  // A wavetable is read and built on a thread of its own, not on the audio thread. Surge loads a queued table
  // (wt.queue_id) inside process(): the file read and the build (mipmaps) took up to 9 blocks' time per table, so a
  // TABLE Q-Link turn, which queues a table per event, crackled (a Force, 2026-12-14), whatever the oscillator type
  // (every oscillator keeps a table). wtRequest() names the table at once (wtPend, shown by wtCurrent) and hands it to
  // the loader, which builds it into a Wavetable of its own; at the start of a block the audio thread swaps the built
  // table's buffers into the oscillator's (wtArrive: pointers, no copying) and gives the old ones back to the loader to
  // free. Only the last table chosen is loaded: one chosen while another loads replaces it, and a table that arrives
  // after another was chosen, or after a patch load (wtGen), is dropped.
  struct WtJob {
    int sc = -1, o = -1, id = -1;
    uint64_t gen = 0;
    std::string path, name;
    Wavetable *wt = nullptr;
  };
  std::mutex wtMx;
  std::condition_variable wtCv;
  pthread_t wtThread;
  bool wtRunning = false, wtQuit = false, wtHasReq = false;   // under wtMx
  WtJob wtReq;                                  // the latest request, for the loader (under wtMx)
  WtJob *wtDone = nullptr;                      // built, for the audio thread (under wtMx)
  std::vector<WtJob *> wtTrash;                 // swapped out or dropped, for the loader to free (under wtMx)
  std::atomic<bool> wtReady{false};             // wtDone is set: the audio thread looks only then
  std::atomic<int> wtPend[n_scenes][n_oscs];    // the table chosen for each oscillator while it loads, -1 none
  std::atomic<uint64_t> wtGen{0};

  void wtStart() {
    for (auto &sc : wtPend)
      for (auto &p : sc) p = -1;
    wtRunning = pthread_create(&wtThread, nullptr, wtMain, this) == 0;
    if (!wtRunning) sxxl::Diag::get().log("wavetables: no loader thread, Surge loads them in place");
  }
  void wtStop() {
    if (wtRunning) {
      {
        std::lock_guard<std::mutex> lk(wtMx);
        wtQuit = true;
      }
      wtCv.notify_one();
      pthread_join(wtThread, nullptr), wtRunning = false;
    }
    if (wtDone) wtTrash.push_back(wtDone), wtDone = nullptr;
    for (WtJob *j : wtTrash) delete j->wt, delete j;
    wtTrash.clear();
  }
  void wtRequest(int id) {
    auto &st = synth->storage;
    if (id < 0 || id >= (int)st.wt_list.size()) return;
    if (!wtRunning) {
      oscData().wt.queue_id = id;
      return;
    }
    wtPend[scene()][osc] = id;
    {
      std::lock_guard<std::mutex> lk(wtMx);
      wtReq.sc = scene(), wtReq.o = osc, wtReq.id = id, wtReq.gen = wtGen;
      wtReq.path = st.wt_list[id].path.generic_string(), wtReq.name = st.wt_list[id].name;
      wtHasReq = true;
    }
    wtCv.notify_one();
  }
  void wtForget() {                             // a patch load: nothing chosen before it arrives
    ++wtGen;
    for (auto &sc : wtPend)
      for (auto &p : sc) p = -1;
  }
  static void *wtMain(void *self) {
    sxxl::Diag::altStack();
    ((Inst *)self)->wtLoaderBody();
    return nullptr;
  }
  void wtLoaderBody() {
    std::unique_lock<std::mutex> lk(wtMx);
    for (;;) {
      wtCv.wait(lk, [this] { return wtQuit || wtHasReq || !wtTrash.empty(); });
      if (wtQuit) return;
      std::vector<WtJob *> trash;
      trash.swap(wtTrash);
      WtJob *job = nullptr;
      if (wtHasReq) job = new WtJob(wtReq), wtHasReq = false;
      lk.unlock();
      for (WtJob *j : trash) delete j->wt, delete j;
      if (job) {
        job->wt = new Wavetable();
        try {
          synth->storage.load_wt(job->path, job->wt, nullptr);   // the file and the build, here
        } catch (...) {
          job->wt->everBuilt = false;
        }
        if (!job->wt->everBuilt) sxxl::Diag::get().log("WAVETABLE: cannot load %s", job->path.c_str());
      }
      lk.lock();
      if (job) {
        if (wtHasReq) {
          wtTrash.push_back(job);               // another table was chosen meanwhile: that one next
        } else {
          if (wtDone) wtTrash.push_back(wtDone);
          wtDone = job;
          wtReady = true;
        }
      }
    }
  }
  // the audio thread, as a block starts: a built table into its oscillator
  void wtArrive() {
    if (!wtReady.load(std::memory_order_acquire)) return;
    std::unique_lock<std::mutex> lk(wtMx, std::try_to_lock);
    if (!lk.owns_lock()) return;                // the loader holds it a moment: next block
    WtJob *j = wtDone;
    wtDone = nullptr, wtReady = false;
    if (!j) return;
    bool wanted = j->gen == wtGen && wtPend[j->sc][j->o].load() == j->id;
    if (wanted && j->wt->everBuilt) {
      OscillatorStorage &os = patch().scene[j->sc].osc[j->o];
      Wavetable &d = os.wt, &s = *j->wt;
      if (d.everBuilt) patch().isDirty = true;
      std::swap(d.size, s.size), std::swap(d.n_tables, s.n_tables), std::swap(d.size_po2, s.size_po2);
      std::swap(d.flags, s.flags), std::swap(d.dt, s.dt), std::swap(d.everBuilt, s.everBuilt);
      std::swap(d.dataSizes, s.dataSizes), std::swap(d.TableF32Data, s.TableF32Data), std::swap(d.TableI16Data, s.TableI16Data);
      std::swap(d.TableF32WeakPointers, s.TableF32WeakPointers), std::swap(d.TableI16WeakPointers, s.TableI16WeakPointers);
      d.current_id = j->id, d.queue_id = -1, d.refresh_display = true;
      d.current_filename.clear();               // as Surge's load_wt(id) leaves it
      os.wavetable_display_name.swap(j->name);
    }
    if (wanted) wtPend[j->sc][j->o] = -1;       // loaded, or it could not be: the oscillator's own table shows
    wtTrash.push_back(j);                       // the old buffers (or the dropped table): freed by the loader
    lk.unlock();
    wtCv.notify_one();
    bump();
  }
  void wtStepFolder(int dir) {
    auto &st = synth->storage;
    auto &o = wtOrder;
    if (o.empty()) return;
    int pos = wtPos(), n = (int)o.size();
    int cur = st.wt_list[o[pos]].category;
    if (dir > 0) {
      while (pos < n - 1 && st.wt_list[o[pos]].category == cur) ++pos;
    } else {
      while (pos > 0 && st.wt_list[o[pos]].category == cur) --pos;
      int c = st.wt_list[o[pos]].category;
      while (pos > 0 && st.wt_list[o[pos - 1]].category == c) --pos;
    }
    wtSelectPos(pos);
  }
  std::string wtFolder() {
    auto &st = synth->storage;
    int id = wtCurrent();
    if (id < 0 || id >= (int)st.wt_list.size()) return "";
    int c = st.wt_list[id].category;
    if (c < 0 || c >= (int)st.wt_category.size()) return "";
    const char *root = c >= st.firstUserWTCategory ? "USER" : (c >= st.firstThirdPartyWTCategory ? "3RD PARTY" : "FACTORY");
    return std::string(root) + "  " + st.wt_category[c].name;
  }
  void wtRescan() {
    int id = wtCurrent();
    std::string keep = id >= 0 && id < (int)synth->storage.wt_list.size()
                           ? synth->storage.wt_list[id].path.generic_string() : "";
    synth->storage.refresh_wtlist();
    mapPictures();
    makeOrders();
    // the oscillators keep their tables; the list positions moved, so re-find each current id by its file
    (void)keep;
    bump();
  }

  // ---- modulation ----
  std::vector<ModSlot> modSlots() {
    std::vector<ModSlot> out;
    int sc = scene();
    auto &P = patch();
    for (auto *list : {&P.scene[sc].modulation_voice, &P.scene[sc].modulation_scene})
      for (auto &r : *list) out.push_back({(long)(P.scene_start[sc] + r.destination_id), r.source_id, sc, r.source_index});
    for (auto &r : P.modulation_global)
      if (r.source_scene < 0 || r.source_scene == sc) out.push_back({(long)r.destination_id, r.source_id, r.source_scene < 0 ? sc : r.source_scene, r.source_index});
    return out;
  }
  bool currentMod(ModSlot &m) {
    auto v = modSlots();
    if (modSlot < 0 || modSlot >= (int)v.size()) return false;
    m = v[modSlot];
    return true;
  }
  std::string paramName(long ptag) {
    if (ptag < 0 || ptag >= (long)patch().param_ptr.size()) return "";
    return patch().param_ptr[ptag]->get_full_name();
  }
  void learnTarget(Parameter *p) {
    learn = false;
    ModSlot m;
    int src = currentMod(m) ? m.src : modNewSrc;
    int idx = currentMod(m) ? m.index : 0;
    if (!synth->isValidModulation(p->id, (modsources)src)) {
      modMsg = std::string(modsource_names[src]) + " can't modulate " + p->get_full_name();
      bump();
      return;
    }
    float depth = 0.25f;
    if (currentMod(m)) {          // re-target the routing: its depth moves to the new target
      depth = synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index);
      synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    }
    synth->setModDepth01(p->id, (modsources)src, scene(), idx, depth);
    auto v = modSlots();
    for (size_t i = 0; i < v.size(); ++i)
      if (v[i].ptag == p->id && v[i].src == src) modSlot = (int)i;
    modMsg = "";
    bump();
  }

  // ---- Pick mode ----
  // the routing DEPTH and CLEAR act on: in pick mode only the one a plate's tap picked
  bool modLive(ModSlot &m) { return !(pickOn && !picked) && currentMod(m); }

  // source src picked from list parameter i (page t's): the active source. A control selected on that page gets a
  // routing from it (or its routing from it selected); otherwise nothing is selected and a tap on a plate routes it.
  void pickStart(int src, int i, int t) {
    bool route = pickOn && pickTgt > 0 && kTargetPage[pickTgt - 1] == t;
    pickSrc = src, pickOn = true, learn = false, asking = false, pickCC = false;
    pickPage = t;
    mlAsk = false, mlMsg.clear();               // (the MOD list's message: pick mode's prompt is on the bar)
    pickMsg.clear();
    pickUntil = frames;                         // a plate still lit goes out (changed())
    if (route) {
      pickTarget(pickTgt, false);
    } else {
      picked = false, pickTgt = 0;
      bump();
    }
  }

  // pick mode ended (DONE, either triangle, or a pop-over other than its preset browser opening): its preset browser
  // closes with it, an armed LEARN is cancelled
  void pickEnd() {
    if (presetsShown()) vpView = 0, pbFocus = 0, pbOpts = false, touch = Touch(), fling = Fling();
    cancelLearn();
    pickOn = picked = asking = pickCC = false, pickSrc = pickTgt = 0, pickMsg.clear(), pickUntil = frames;
    bump();
  }
  bool presetsShown() { return vpView == 5 || (vpView == 3 && kbBack == 5); }

  // the MOD triangle of page t (pick mode off): pick mode with no source. Starting it selects the control
  // last moved or picked on the page (lastTgt): MPC doesn't tell a plugin which control it has focused (the virtual Live
  // III, 2026-12-09: a tap that only focuses a control makes no host call), but a change of it (a drag, the data
  // wheel, a Q-Link) reaches the plugin.
  void pickBrowse(int t) {
    bool was = pickOn;
    pickOn = true, pickSrc = 0, pickTgt = 0, picked = false, pickCC = false, learn = false, asking = false;
    pickPage = t;
    mlAsk = false, mlMsg.clear();
    pickMsg.clear();
    pickUntil = frames;
    int n = lastTgt[t];
    Parameter *p = targetParamOf(n);
    if (!was && n > 0 && (macroOf(n) >= 0 || (p && p->ctrltype != ct_none))) return pickTarget(n, false);
    bump();
  }
  // MPC set parameter i (a drag, the data wheel, a Q-Link, its UNDO): if it is a target, the one last moved on its page
  void noteMoved(int i) {
    if (int n = tgtOfParam[i]) lastTgt[kTargetPage[n - 1]] = n;
  }

  // the page whose MOD triangle parameter i is (-1: not one)
  static int startPageOf(int i) {
    for (int t = 0; t < kPages; ++t)
      if (kStartParam[t] == i) return t;
    return -1;
  }

  // the page whose source list parameter i is (-1: not one)
  static int listPageOf(int i) {
    for (int t = 0; t < kPages; ++t)
      if (kListParam[t] == i) return t;
    return -1;
  }

  // a page's source list opened or closed (mpc_engine_popup): mod_pick_src is page 0's (OSC), mod_pick_src_<t> page t's.
  // A list opened in pick mode says which page is up: CL.ALL's THIS PAGE is that one from then on.
  void popup(const char *key, int open) {
    if (strncmp(key, "mod_pick_src", 12)) return;
    listPage = !open ? -1 : key[12] == '_' ? atoi(key + 13) : 0;
    if (listPage >= kPages) listPage = -1;
    if (pickOn && listPage >= 0) pickPage = listPage;
  }

  // the Surge parameters page t's targets show now (the selected oscillator, LFO and FX slot)
  std::vector<long> pageParams(int t) {
    std::vector<long> out;
    for (int j = 0; j < kTargets; ++j)
      if (kTargetPage[j] == t)
        if (Parameter *p = resolve(kKeys[targetParam[j]])) out.push_back(p->id);
    return out;
  }

  // the open list's mark on each source: 0 no list open or no routing, 1 routings on other pages only, 2 one on this
  // page at least; + 3 for pick mode's source
  const unsigned char *srcMarkStates() {
    if (srcMarksRev == rev && srcMarksPage == listPage) return srcMarks;
    srcMarksRev = rev, srcMarksPage = listPage;
    memset(srcMarks, 0, sizeof srcMarks);
    if (listPage < 0) return srcMarks;
    auto here = pageParams(listPage);
    for (auto &m : modSlots()) {
      if (m.src < 1 || m.src > kSources) continue;
      bool h = std::find(here.begin(), here.end(), m.ptag) != here.end();
      unsigned char &s = srcMarks[m.src - 1];
      s = std::max<unsigned char>(s, h ? 2 : 1);
    }
    if (pickOn && pickSrc >= 1 && pickSrc <= kSources) srcMarks[pickSrc - 1] += 3;
    return srcMarks;
  }

  // MORE's panel (mod_ask): what to clear, each with what it would remove (mod_n_ctl, mod_n_page, mod_n_src):
  // CONTROL, the selected control's routings from any source; PAGE, the routings to what pickPage shows (the active
  // source's only, when there is one); SOURCE, the routings from the active source (else the selected routing's) on
  // every page. CANCEL, or anything else done in pick mode, leaves them.
  // (srcNameOf: the MOD list's, below)
  std::string srcName() { return srcNameOf(pickSrc); }
  bool onPage(const ModSlot &m, const std::vector<long> &page) {
    return std::find(page.begin(), page.end(), m.ptag) != page.end();
  }
  Parameter *pickTgtParam() { return targetParamOf(pickTgt); }
  // the source SOURCE clears: the active one, else the selected routing's (0: none)
  int clearSrc() {
    ModSlot m;
    return pickSrc ? pickSrc : picked && currentMod(m) ? m.src : 0;
  }
  // the routings scope s (0 CONTROL, 1 PAGE, 2 SOURCE) would remove
  std::vector<ModSlot> scopeRoutings(int s) {
    std::vector<ModSlot> out;
    Parameter *p = pickTgtParam();
    auto page = pageParams(pickPage);
    int src = clearSrc();
    for (auto &m : modSlots())
      if (s == 0 ? p && m.ptag == p->id : s == 1 ? onPage(m, page) && (!pickSrc || m.src == pickSrc) : src && m.src == src)
        out.push_back(m);
    return out;
  }
  // what MORE's panel says beside scope s
  std::string scopeText(int s) {
    if (!pickOn) return "";
    std::string what;
    if (s == 0) {
      if (!pickTgt) return "No control selected";
      what = tgtName(pickTgt);
    } else if (s == 1) {
      what = (pickSrc ? srcName() : std::string("All")) + " on " + kPageNames[pickPage];
    } else {
      int src = clearSrc();
      if (!src) return "No source selected";
      what = srcNameOf(src) + ", all pages";
    }
    return what + "  (" + std::to_string(scopeRoutings(s).size()) + ")";
  }
  // MORE: its panel down, or up again
  void clearAsk() {
    if (asking) return disarm(), bump();
    asking = true;
    bump();
  }
  void clearScope(int s) {
    if (!asking) return;
    auto v = scopeRoutings(s);
    ModSlot sel;
    bool had = picked && currentMod(sel);
    for (auto &m : v) synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    asking = false;
    picked = false;                             // the selected routing, if it is still there
    if (had) {
      auto all = modSlots();
      for (size_t j = 0; j < all.size(); ++j)
        if (sameSlot(all[j], sel)) modSlot = (int)j, picked = true;
    }
    pickDropGone();
    int n = (int)v.size();
    pickMsg = n ? "Removed " + std::to_string(n) + (n == 1 ? " routing" : " routings") : "Nothing to clear";
    bump();
  }
  // routings removed (CLEAR, MORE's, the MOD list's CLEAR and CLEAR ALL): with a source picked, a control whose
  // selected routing went is no longer selected either: "LFO 1: tap a control" again, with the MOD list's pending row
  // (a control selected unseen on another page, under that prompt, was a state that looked like another)
  void pickDropGone() {
    ModSlot m;
    if (!pickOn || !pickSrc || !pickTgt) return;
    Parameter *tp = pickTgtParam();          // (currentMod() is by place: after a removal, maybe another's)
    if (!(picked && currentMod(m) && tp && m.ptag == tp->id)) pickTgt = 0, picked = false;
  }
  void disarm() {
    if (asking) asking = false, pickMsg.clear();
  }
  // ---- LEARN ----
  // MIDI learn with Surge's own: LEARN arms learn_param_from_cc with the selected control (learn_macro_from_cc with a
  // selected macro knob), and Surge gives the next CC to it (midictrl and midichan; controllers[] and controllers_chan[]
  // for a macro), with the channel it came on: from then on that CC sets its value (soft takeover as Surge's setting
  // has it). Unlike a routing, it sets the control itself: absolute, and MPC sees (and records) the change. A control
  // with a CC has a CC mark, and the CC is the last of its entries a tap on its plate steps through (pickCC): CLEAR
  // forgets it. MORE's MIDI CC rows: CLEAR, and CHANNEL (Omni, 1..16: the channel it answers). Surge ignores a CC it
  // keeps for itself (disallowedLearnCCs: 0, 6, 32, 38, 64, 74, 98-101, 120, 123) and stays armed; the bar says so.
  // Any other tap in pick mode disarms (tap()). The CCs go in the state (populateDawExtraState, stateString()).
  // Surge's macros come with CCs 41-48 learned (Omni).
  int macroOf(int n) const {                                    // target n's macro
    return n > kMacroFirst && n <= kMacroFirst + n_customcontrollers ? n - 1 - kMacroFirst : -1;
  }
  // target n can only learn a CC (a macro knob, the scene selector): no routing to it, no LFO made on it
  bool learnOnly(int n) const { return macroOf(n) >= 0 || n == kSceneTgt; }
  std::string noModMsg(int n) const {
    return n == kSceneTgt ? "The scene can't be modulated" : macroOf(n) >= 0 ? "A macro can't be modulated"
                                                                             : "This control can't be modulated";
  }
  Parameter *targetParamOf(int n) { return n > 0 && macroOf(n) < 0 ? resolve(kKeys[targetParam[n - 1]]) : nullptr; }
  std::string tgtName(int n) {
    if (int k = macroOf(n); k >= 0) return "Macro " + std::to_string(k + 1);
    Parameter *p = targetParamOf(n);
    return p ? std::string(p->get_full_name()) : std::string();
  }
  // target n's learned CC (Surge's encoding: NRPN, RPN above 0xffff) and channel (-1: Omni); false: none
  bool tgtCC(int n, int &cc, int &ch) {
    cc = ch = -1;
    if (int k = macroOf(n); k >= 0) cc = synth->storage.controllers[k], ch = synth->storage.controllers_chan[k];
    else if (Parameter *p = targetParamOf(n)) cc = p->midictrl, ch = p->midichan;
    return cc >= 0;
  }
  void setTgtCC(int n, int cc, int ch) {
    if (int k = macroOf(n); k >= 0) synth->storage.controllers[k] = cc, synth->storage.controllers_chan[k] = ch;
    else if (Parameter *p = targetParamOf(n)) p->midictrl = cc, p->midichan = ch;
  }
  bool hasCC(int n) {
    int cc, ch;
    return tgtCC(n, cc, ch);
  }
  void cancelLearn() {
    if (learnTag >= 0 || learnMacro >= 0) synth->learn_param_from_cc = -1, synth->learn_macro_from_cc = -1;
    learnTag = learnMacro = -1;
  }
  static std::string ccName(int cc) {
    if (cc >> 16) return ((cc >> 16) == 1 ? "NRPN " : "RPN ") + std::to_string(cc & 0xffff);
    return "CC " + std::to_string(cc);
  }
  static std::string chanName(int ch) { return ch < 0 ? "Omni" : "Ch " + std::to_string(ch + 1); }
  void learnArm() {
    if (learnTag >= 0 || learnMacro >= 0) {
      cancelLearn(), pickMsg = "LEARN cancelled";
      return bump();
    }
    asking = false;
    Parameter *p = pickTgtParam();
    int k = macroOf(pickTgt);
    if (pickOn && k >= 0) learnMacro = k, synth->learn_macro_from_cc = k, pickMsg.clear();
    else if (pickOn && p && p->ctrltype != ct_none) learnTag = p->id, synth->learn_param_from_cc = (int)p->id, pickMsg.clear();
    else pickMsg = "Tap a control first";
    bump();
  }
  // the selected control's CC forgotten: the bar's CLEAR (its CC entry selected) or MORE's
  void clearCC() {
    int cc, ch;
    asking = false;
    if (!pickOn || !tgtCC(pickTgt, cc, ch)) {
      pickMsg = "No MIDI CC to clear";
    } else {
      pickMsg = "Cleared " + ccName(cc) + ", " + chanName(ch) + " > " + tgtName(pickTgt);
      setTgtCC(pickTgt, -1, -1);
    }
    pickCC = false;
    bump();
  }
  // MORE's CHANNEL: the channel the selected control's CC answers, in turn Omni, 1..16 (the panel stays down)
  void stepChannel() {
    int cc, ch;
    if (!pickOn || !tgtCC(pickTgt, cc, ch)) {
      pickMsg = "No MIDI CC learned";
    } else {
      setTgtCC(pickTgt, cc, ch >= 15 ? -1 : ch + 1);
      pickMsg.clear();
    }
    bump();
  }
  // a learn done: the arming tap's UNDO step ends here (its UNDO forgets the CC, REDO learns it again)
  void learnDone() {
    if (undoSteps.empty()) return;
    Step &s = undoSteps.back();
    if (s.param != P_MOD_LEARN_CC && s.param != P_MOD_LEARN_MORE) return;
    s.after = routes(), s.pa = pickState(), s.ma = midiMap();
  }
  // a CC came while LEARN was armed (after Surge's channelController saw it): learned, the control's CC entry is
  // selected (the bar: "CC 21 sets Filter 1 Cutoff"), or still armed
  void midiLearned(int cc) {
    bool param = learnTag >= 0 && synth->learn_param_from_cc < 0, macro = learnMacro >= 0 && synth->learn_macro_from_cc < 0;
    if (param || macro) {
      learnTag = learnMacro = -1;
      pickMsg.clear();
      if (pickOn && pickTgt > 0 && hasCC(pickTgt)) pickCC = true, picked = false;
      learnDone();
    } else if ((learnTag >= 0 || learnMacro >= 0) && synth->disallowedLearnCCs.test(cc)) {
      pickMsg = "CC " + std::to_string(cc) + " is Surge's own: move another";
    }
    bump();
  }
  // a CC moved what it is learned to: those controls (and macro knobs) reported, so MPC's screen follows
  void ccMoved(int cc) {
    if (ccRev != rev) {
      ccRev = rev;
      for (auto &v : ccTargets) v.clear();
      for (int j = 0; j < kTargets; ++j)
        if (macroOf(j + 1) < 0)                 // (a macro's CC is Surge's macro learn, not the knob's)
          if (Parameter *p = resolve(kKeys[targetParam[j]]); p && p->midictrl >= 0 && p->midictrl < 128)
            ccTargets[p->midictrl].push_back(targetParam[j]);
    }
    auto mark = [&](int i) {
      if (!ccFlag[i]) ccFlag[i] = 1, ccDirty.push_back(i);
    };
    for (int i : ccTargets[cc]) mark(i);
    for (int k = 0; k < n_customcontrollers; ++k)
      if (synth->storage.controllers[k] == cc) mark(P_MACRO_1 + k);
  }
  // MORE's MIDI CC rows: the selected control's CC ("CC 21, Ch 1 > Filter 1 Cutoff"), the channel it answers
  std::string ccText() {
    if (!pickOn) return "";
    if (!pickTgt) return "No control selected";
    int cc, ch;
    if (!tgtCC(pickTgt, cc, ch)) return "No MIDI CC learned";
    return ccName(cc) + ", " + chanName(ch) + " > " + tgtName(pickTgt);
  }
  std::string chanText() {
    int cc, ch;
    if (!pickOn || !tgtCC(pickTgt, cc, ch)) return "";
    return ch < 0 ? "Omni: any channel" : "Channel " + std::to_string(ch + 1) + " only";
  }
  MidiMap midiMap() {
    MidiMap m;
    auto &P = patch();
    int n = n_global_params + n_scene_params * n_scenes;
    for (int i = 0; i < n; ++i)
      if (P.param_ptr[i]->midictrl >= 0) m.p.push_back({i, P.param_ptr[i]->midictrl, P.param_ptr[i]->midichan});
    for (int k = 0; k < n_customcontrollers; ++k)
      m.ctl[k] = synth->storage.controllers[k], m.chan[k] = synth->storage.controllers_chan[k];
    return m;
  }
  void applyMidi(const MidiMap &m) {
    auto &P = patch();
    int n = n_global_params + n_scene_params * n_scenes;
    for (int i = 0; i < n; ++i) P.param_ptr[i]->midictrl = -1, P.param_ptr[i]->midichan = -1;
    for (auto &q : m.p) P.param_ptr[q[0]]->midictrl = q[1], P.param_ptr[q[0]]->midichan = q[2];
    for (int k = 0; k < n_customcontrollers; ++k)
      synth->storage.controllers[k] = m.ctl[k], synth->storage.controllers_chan[k] = m.chan[k];
  }

  bool pickSelected(ModSlot &m) { return pickOn && picked && currentMod(m) && (!pickSrc || m.src == pickSrc); }

  // a tap on target n's plate (flash: the plate lights). The control is selected. With no active source, its routings
  // are: the first selected, then on each further tap the next (none: nothing is made). With one, the routing from it,
  // made at kNewDepth unless there is one already (then it is selected). DEPTH and CLEAR act on the selected routing.
  void pickTarget(int n, bool flash = true) {
    asking = false;
    pickPage = kTargetPage[n - 1];              // the page that is up: MORE's PAGE
    lastTgt[pickPage] = n;
    if (flash) pickShown = n, pickUntil = frames + kFlashFrames;
    Parameter *p = targetParamOf(n);
    bool again = pickTgt == n && (picked || pickCC), wasCC = pickCC;
    pickTgt = n, pickCC = false;
    if (learnOnly(n)) {                         // a macro knob or the scene: no routing to it; its CC, if it has one
      picked = false;
      pickCC = !pickSrc && hasCC(n);
      pickMsg = pickSrc ? noModMsg(n) : "";
      return bump();
    }
    if (!p || p->ctrltype == ct_none) {
      pickMsg = "This control can't be modulated";
      picked = false;
      bump();
      return;
    }
    if (!pickSrc) {
      auto v = modSlots();
      std::vector<int> on;
      for (size_t i = 0; i < v.size(); ++i)
        if (v[i].ptag == p->id) on.push_back((int)i);
      int total = (int)on.size() + (hasCC(n) ? 1 : 0), k = 0;   // the routings, then the CC
      ModSlot cur;
      if (again && wasCC) k = 0;
      else if (again && currentMod(cur))
        for (size_t j = 0; j < on.size(); ++j)
          if (sameSlot(v[on[j]], cur)) k = (int)(j + 1) % total;
      picked = false;
      if (k < (int)on.size()) picked = true, modSlot = on[k];
      else if (k < total) pickCC = true;
      pickMsg.clear();
      bump();
      return;
    }
    if (!synth->isValidModulation(p->id, (modsources)pickSrc)) {
      pickMsg = srcName() + " can't modulate " + p->get_full_name();
      picked = false;
      bump();
      return;
    }
    auto find = [&]() {
      auto v = modSlots();
      for (size_t i = 0; i < v.size(); ++i)
        if (v[i].ptag == p->id && v[i].src == pickSrc && v[i].index == 0) return (int)i;
      return -1;
    };
    int at = find();
    if (at < 0) {
      synth->setModDepth01(p->id, (modsources)pickSrc, scene(), 0, kNewDepth);
      at = find();
    }
    if (at >= 0) modSlot = at;
    picked = at >= 0;
    pickMsg.clear();
    bump();
  }

  // the prompt on the MOD page's bar: the controls to tap are on the other pages
  std::string pickPromptElsewhere() {
    std::string s = pickPrompt();
    if (s == "Tap a control" || (s.size() > 15 && s.compare(s.size() - 15, 15, ": tap a control") == 0))
      s += " on another page";
    return s;
  }
  std::string pickPrompt() {
    if (!pickOn) return "";
    if (!pickMsg.empty()) return pickMsg;
    if (learnTag >= 0) return "Move a MIDI control: " + paramName(learnTag);
    if (learnMacro >= 0) return "Move a MIDI control: Macro " + std::to_string(learnMacro + 1);
    // which of the selected control's entries (its routings, then its CC), when it has more than one
    auto pos = [&](int k, int n) { return n > 1 ? "  " + std::to_string(k) + "/" + std::to_string(n) : std::string(); };
    int cc, ch;
    Parameter *tp = pickTgtParam();
    int nOn = 0;
    if (tp)
      for (auto &o : modSlots()) nOn += o.ptag == tp->id;
    if (pickCC && tgtCC(pickTgt, cc, ch))       // a CC sets the control: "sets", not a routing's ">"
      return ccName(cc) + " sets " + tgtName(pickTgt) + pos(nOn + 1, nOn + 1);
    ModSlot m;
    if (picked && currentMod(m)) {
      std::string s = srcNameOf(m.src) + "  >  " + paramName(m.ptag);
      if (!pickSrc) {
        auto v = modSlots();
        int k = 0, n = 0;
        for (auto &o : v)
          if (o.ptag == m.ptag) k = sameSlot(o, m) ? n + 1 : k, ++n;
        if (tp && tp->id == m.ptag && hasCC(pickTgt)) ++n;
        s += pos(k, n);
      }
      return s;
    }
    if (learnOnly(pickTgt)) return tgtName(pickTgt) + ": no MIDI CC";
    if (tp && !pickSrc) return std::string(tp->get_full_name()) + ": no modulation";
    return pickSrc ? srcName() + ": tap a control" : std::string("Tap a control");
  }

  // what each target's mark shows, worked out again when the display changes (rev): the selected oscillator, LFO, FX
  // slot and scene change which Surge parameter a control is, and a routing made or cleared bumps rev too
  const unsigned char *markStates() {
    if (marksRev == rev) return marks;
    marksRev = rev;
    auto v = modSlots();
    ModSlot sel;
    Parameter *tp = pickOn ? pickTgtParam() : nullptr;     // the selected control, with a routing or not
    long selTag = pickSelected(sel) ? sel.ptag : tp ? tp->id : -1;
    for (int j = 0; j < kTargets; ++j) {
      if (learnOnly(j + 1)) {                   // a macro or the scene: not a target (veiled while a source is active), or selected
        marks[j] = !pickOn ? 0 : pickSrc ? 3 : pickTgt == j + 1 ? 4 : 0;
        continue;
      }
      Parameter *p = resolve(kKeys[targetParam[j]]);
      int s = 0;
      if (!p || p->ctrltype == ct_none) {
        s = pickOn ? 3 : 0;
      } else {
        bool any = false, mine = false;
        for (auto &m : v)
          if (m.ptag == p->id) any = true, mine = mine || (pickSrc && m.src == pickSrc);
        if (pickOn && pickSrc && !synth->isValidModulation(p->id, (modsources)pickSrc)) s = 3;
        else if (p->id == selTag) s = 4;
        else if (pickOn && mine) s = 2;
        else if (any) s = 1;
      }
      marks[j] = (unsigned char)s;
    }
    return marks;
  }

  // ---- The MOD list ----
  // The MOD page lists the routings modSlots() has (the edited scene's and the global ones it plays), sorted by target,
  // in the pages' order: Surge's control group (oscillators, mixer, filters, envelopes, LFOs, FX, then the global and
  // scene-wide ones the PATCH page has; Surge numbers those first), within it Surge's parameter order, then by source:
  // a routing re-routed from another source stays among its target's. kRows rows show from mlTop; the selection is a routing,
  // kept in view (paging moves it to the first row shown), and follows a touch of a row's source or depth.
  int mlGroup(long ptag) {
    if (ptag < 0 || ptag >= (long)patch().param_ptr.size()) return endCG;
    int g = patch().param_ptr[ptag]->ctrlgroup;
    return g == cg_GLOBAL ? endCG : g;           // PATCH's (the last page with targets) after FX
  }
  // the pending row: pick mode has a source and no control yet ("LFO 2: tap a control"): the routing it will make,
  // first in the list (ptag -1), selected when it appears; a tap on a control makes it, and the routing made is
  // selected; its source list changes the active source, CLEAR ends pick mode, it has no depth (ml_pending)
  bool mlPending() { return pickOn && pickSrc > 0 && !pickTgt; }
  std::vector<ModSlot> mlSlots(bool pending = true) {
    auto v = modSlots();
    std::stable_sort(v.begin(), v.end(), [this](const ModSlot &a, const ModSlot &b) {
      int ga = mlGroup(a.ptag), gb = mlGroup(b.ptag);
      return ga != gb ? ga < gb : a.ptag != b.ptag ? a.ptag < b.ptag : a.src != b.src ? a.src < b.src : a.index < b.index;
    });
    if (pending && mlPending()) v.insert(v.begin(), ModSlot{-1, pickSrc, scene(), 0});
    return v;
  }
  // row r's (0-based, on the page) routing
  bool mlRow(int r, ModSlot &m) {
    auto v = mlSlots();
    int at = mlTop + r;
    if (r < 0 || r >= kRows || at >= (int)v.size()) return false;
    m = v[at];
    return true;
  }
  // the selected routing's position in mlSlots() (-1: none), mlTop and the selection made to fit the list as it is now
  int mlFix() {
    auto v = mlSlots();
    int n = (int)v.size();
    bool pend = mlPending();
    if (pend != mlWasPending) {                  // the pending row appeared: selected; made: the routing selected
      ModSlot m;
      if (pend) mlSelM = v[0], mlHasSel = true, mlTop = 0;
      else if (mlHasSel && mlSelM.ptag < 0 && picked && currentMod(m)) mlSelM = m;
      mlWasPending = pend;
    }
    if (pend && mlHasSel && mlSelM.ptag < 0) mlSelM = v[0];   // (its source changed)
    mlTop = clampi(std::min(mlTop, n - 1), 0, std::max(0, n - 1));
    int at = -1;
    for (int j = 0; mlHasSel && j < n; ++j)
      if (sameSlot(v[j], mlSelM)) at = j;
    if (at < 0 && n) at = clampi(mlTop, 0, n - 1), mlSelM = v[at], mlHasSel = true;   // gone: the first row shown
    if (!n) mlHasSel = false;
    if (at >= 0 && (at < mlTop || at >= mlTop + kRows)) at = mlTop, mlSelM = v[at];
    return at;
  }
  void mlSelect(int r) {
    ModSlot m;
    if (mlRow(r, m) && !(mlHasSel && sameSlot(m, mlSelM))) mlSelM = m, mlHasSel = true, bump();
  }
  void mlPage(int dir) {
    int n = (int)mlSlots().size();
    int top = clampi(mlTop + dir * kRows, 0, std::max(0, (n - 1) / kRows * kRows));
    if (top == mlTop) return;
    mlTop = top;
    if (mlFix() >= 0 && mlTop < n) mlSelM = mlSlots()[mlTop];   // the first row shown
    bump();
  }
  static int mlRowOf(int i) { return i >= P_ML_ROW_1 && i < P_ML_ROW_1 + kRows * kRowStride ? (i - P_ML_ROW_1) / kRowStride : -1; }
  static bool mlSrcParam(int i) { return mlRowOf(i) >= 0 && (i - P_ML_ROW_1) % kRowStride == P_ML_SRC_1 - P_ML_ROW_1; }
  static int mlMuteRow(int i) { return i >= P_ML_MUTE_1 && i < P_ML_MUTE_1 + kRows ? i - P_ML_MUTE_1 : -1; }
  bool mlMuted(int r) {
    ModSlot m;
    return mlRow(r, m) && m.ptag >= 0 && synth->isModulationMuted(m.ptag, (modsources)m.src, m.srcScene, m.index);
  }
  // MUTE in row r: its routing muted (Surge's: it stays, with its depth, and does nothing) or unmuted
  void mlMute(int r) {
    mlAsk = false;
    ModSlot m;
    if (!mlRow(r, m) || m.ptag < 0) return bump();
    bool mute = !synth->isModulationMuted(m.ptag, (modsources)m.src, m.srcScene, m.index);
    synth->muteModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, mute);
    patch().isDirty = true;
    mlSelM = m, mlHasSel = true;
    mlMsg = std::string(mute ? "Muted " : "Unmuted ") + srcNameOf(m.src) + " > " + paramName(m.ptag);
    bump();
  }
  std::string srcNameOf(int src) {
    if (src >= 1 && src <= kSources) return kSourceNames[src - 1];
    return src >= 0 && src < n_modsources ? modsource_names[src] : "-";
  }
  // a pick in row r's source list: the routing from source src instead, at the same depth to the same target
  void mlReroute(int r, int src) {
    mlAsk = false;
    ModSlot m;
    if (!mlRow(r, m)) return;
    mlSelM = m, mlHasSel = true;
    if (src < 1 || src > kSources || src == m.src) return bump();
    if (m.ptag < 0) return pickStart(src, P_ML_SRC_1, pickPage);   // the pending row: another active source
    if (!synth->isValidModulation(m.ptag, (modsources)src)) {
      mlMsg = srcNameOf(src) + " can't modulate " + paramName(m.ptag);
      return bump();
    }
    for (auto &o : modSlots())
      if (o.ptag == m.ptag && o.src == src && o.index == 0) {
        mlMsg = srcNameOf(src) + " modulates it already";
        return bump();
      }
    float d = synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index);
    synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    synth->setModDepth01(m.ptag, (modsources)src, scene(), 0, d);
    for (auto &o : modSlots())
      if (o.ptag == m.ptag && o.src == src && o.index == 0) mlSelM = o;
    mlMsg = srcNameOf(m.src) + " > " + srcNameOf(src);
    bump();
  }
  void mlClear() {
    mlAsk = false;
    ModSlot m;
    if (mlFix() < 0 || !mlHasSel) return bump();
    m = mlSelM;
    if (m.ptag < 0) return pickEnd();            // the pending row: pick mode ends
    synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    mlMsg = "Removed " + srcNameOf(m.src) + " > " + paramName(m.ptag);
    pickDropGone();
    mlFix();
    bump();
  }
  void mlClearAll(bool yes) {
    auto v = mlSlots(false);
    if (!yes) {                                  // CLEAR ALL: the question first
      mlAsk = !v.empty();
      mlMsg = v.empty() ? "No routings" : "Clear all " + std::to_string(v.size()) + (v.size() == 1 ? " routing?" : " routings?");
      return bump();
    }
    if (!mlAsk) return;
    for (auto &m : v) synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    mlAsk = false, mlHasSel = false, mlTop = 0;
    pickDropGone();
    mlMsg = "Removed " + std::to_string(v.size()) + (v.size() == 1 ? " routing" : " routings");
    bump();
  }
  std::string mlInfo() { return mlMsg; }      // (pick mode's prompt is on the bar, the MOD page's too)

  // ---- triggers ----
  static bool isTrigger(int i) {
    switch (i) {
      case P_WT_PREV: case P_WT_NEXT: case P_WT_CAT_PREV: case P_WT_CAT_NEXT: case P_WT_RESCAN:
      case P_PATCH_PREV: case P_PATCH_NEXT: case P_CAT_PREV: case P_CAT_NEXT: case P_PATCH_LOAD: case P_PATCH_SAVE:
      case P_PANIC: case P_MOD_LEARN: case P_MOD_CLEAR: case P_MOD_DONE: case P_MOD_CLEAR_ALL:
      case P_MOD_CLEAR_HERE: case P_MOD_CLEAR_EVERY: case P_MOD_ASK_CANCEL: case P_WAVE_TAP:
      case P_ML_UP: case P_ML_DOWN: case P_ML_CLEAR: case P_ML_CLEAR_ALL: case P_ML_YES: case P_ML_NO:
      case P_MOD_CLEAR_CTL: case P_MOD_LEARN_CC: case P_MOD_FORGET_CC: case P_MOD_CC_CHAN: case P_MOD_LEARN_MORE:
      case P_OSC_PASTE: case P_LFO_PASTE: case P_SCENE_PASTE: case P_FX_PASTE: case P_FX_SWAP:
        return true;
      default:
        return startPageOf(i) >= 0 || mlMuteRow(i) >= 0;
    }
  }

  bool fires(int i, float v) {
    bool fire = v >= 0.5f && (trigLast[i] < 0.5f || frames - trigAt[i] > kGestureFrames);
    trigLast[i] = v;
    if (fire) trigAt[i] = frames;
    return fire;
  }

  void action(int i) {
    switch (i) {
      case P_WT_PREV: wtSelectPos(wtPos() - 1); break;
      case P_WT_NEXT: wtSelectPos(wtPos() + 1); break;
      case P_WT_CAT_PREV: wtStepFolder(-1); break;
      case P_WT_CAT_NEXT: wtStepFolder(1); break;
      case P_WT_RESCAN: wtRescan(); break;
      case P_PATCH_PREV: browse = clampi(browse - 1, 0, numPatches() - 1); bump(); break;
      case P_PATCH_NEXT: browse = clampi(browse + 1, 0, numPatches() - 1); bump(); break;
      case P_CAT_PREV: stepCategory(-1); break;
      case P_CAT_NEXT: stepCategory(1); break;
      case P_PATCH_LOAD: loadBrowsed(); break;
      case P_PATCH_SAVE: savePatch(); break;
      case P_PANIC: synth->allNotesOff(); break;
      case P_WAVE_TAP: waveTap(); break;
      case P_MOD_LEARN: learn = !learn; modMsg = learn ? "Touch a control to modulate" : ""; bump(); break;
      case P_MOD_CLEAR: {
        ModSlot m;
        if (pickOn) disarm();
        if (pickOn && pickCC) {                  // the selected CC entry: forgotten
          clearCC();
          break;
        }
        if (modLive(m)) {
          synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
          if (pickOn) picked = false, pickMsg = "Removed: " + paramName(m.ptag);
          pickDropGone();
        }
        bump();
        break;
      }
      case P_MOD_CLEAR_ALL: if (pickOn) clearAsk(); break;
      case P_MOD_CLEAR_CTL: clearScope(0); break;
      case P_MOD_LEARN_CC: learnArm(); break;
      case P_MOD_LEARN_MORE: asking = false, learnArm(); break;
      case P_MOD_FORGET_CC: clearCC(); break;
      case P_MOD_CC_CHAN: stepChannel(); break;
      case P_MOD_CLEAR_HERE: clearScope(1); break;
      case P_MOD_CLEAR_EVERY: clearScope(2); break;
      case P_MOD_ASK_CANCEL: disarm(); bump(); break;
      case P_MOD_DONE: pickEnd(); break;
      case P_ML_UP: mlPage(-1); break;
      case P_ML_DOWN: mlPage(1); break;
      case P_ML_CLEAR: mlClear(); break;
      case P_ML_CLEAR_ALL: mlClearAll(false); break;
      case P_ML_YES: mlClearAll(true); break;
      case P_ML_NO: mlAsk = false, mlMsg.clear(); bump(); break;
      case P_OSC_PASTE: partPaste(cp_osc); break;
      case P_LFO_PASTE: partPaste(cp_lfo); break;
      case P_SCENE_PASTE: partPaste(cp_scene); break;
      case P_FX_PASTE: fxPaste(); break;
      case P_FX_SWAP: fxSwap(); break;
      default:
        if (int t = startPageOf(i); t < 0) {
        } else if (pickOn) {
          pickEnd();                             // (the triangle in pick mode is DONE)
        } else {
          if (vpView) vpToggle(false);           // (pick mode and the other pop-overs exclude each other)
          pickBrowse(t);
        }
        break;
    }
  }

  // ---- Undo ----
  // MPC's UNDO (a Force, 2026-12-02) undoes a parameter a tap or a Q-Link changed by setting it back to its value before;
  // what the plugin reports itself it doesn't record. Pick mode's taps (a source in a list, a plate, CLEAR, CL.ALL and
  // its answers, DONE; the MOD page's CLEAR too) are reported back at a rest after each tap, so MPC's UNDO of one sets
  // it back to the rest it had before, and its REDO to the tap's value again. Each is a step here: the routings and pick
  // mode's state before and after it. MPC sends an UNDO only if it changes the value (a Force, 2026-12-02: rests of 0
  // every time, and UNDO never came), so the rests take turns: 0, a second and a third (restValue), the next one after
  // each tap. MPC's REDO sets the rest reported after the tap, not the tap's value (the virtual Live III, 2026-12-08); with
  // only two rests, after two taps of one parameter the UNDO of the first and the REDO of the second sent the same
  // value. A rest other than the one reported: the rest the last step had before it takes that step back, the one the
  // last undone step had after it redoes it, if they are that parameter's (the same rest is an echo). The tap's value
  // again, with the routings as that step found them, redoes it too (a new tap of the same thing would do the same). DEPTH is MPC's own: its UNDO sets the depth back, on the routing selected then, which the
  // steps after it put back first.
  static bool undoable(int i) {
    switch (i) {
      case P_MOD_PICK: case P_MOD_CLEAR: case P_MOD_CLEAR_ALL: case P_MOD_CLEAR_HERE: case P_MOD_CLEAR_EVERY:
      case P_MOD_ASK_CANCEL: case P_MOD_DONE: case P_MOD_CLEAR_CTL:
      case P_MOD_LEARN_CC: case P_MOD_FORGET_CC: case P_MOD_CC_CHAN: case P_MOD_LEARN_MORE:
      case P_ML_CLEAR: case P_ML_CLEAR_ALL: case P_ML_YES: case P_ML_NO:
      case P_OSC_PASTE: case P_LFO_PASTE: case P_SCENE_PASTE: case P_FX_PASTE: case P_FX_SWAP:   // (Copy / paste)
        return true;
      default:
        return listPageOf(i) >= 0 || startPageOf(i) >= 0 || mlSrcParam(i) || mlMuteRow(i) >= 0;
    }
  }

  std::vector<Route> routes() {
    std::vector<Route> out;
    for (auto &m : modSlots())
      out.push_back({m, synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index),
                     synth->isModulationMuted(m.ptag, (modsources)m.src, m.srcScene, m.index)});
    return out;
  }
  static bool sameSlot(const ModSlot &a, const ModSlot &b) {
    return a.ptag == b.ptag && a.src == b.src && a.srcScene == b.srcScene && a.index == b.index;
  }
  static bool sameRoutes(const std::vector<Route> &a, const std::vector<Route> &b) {
    if (a.size() != b.size()) return false;
    for (auto &r : a) {
      auto it = std::find_if(b.begin(), b.end(), [&](const Route &q) { return sameSlot(q.m, r.m); });
      if (it == b.end() || fabsf(it->depth - r.depth) > 1e-4f || it->muted != r.muted) return false;
    }
    return true;
  }
  // the routings from what step `from` left to what `to` had: those not in `to` cleared, the others at its depths
  void applyRoutes(const std::vector<Route> &from, const std::vector<Route> &to) {
    for (auto &r : from)
      if (std::none_of(to.begin(), to.end(), [&](const Route &q) { return sameSlot(q.m, r.m); }))
        synth->clearModulation(r.m.ptag, (modsources)r.m.src, r.m.srcScene, r.m.index, true);
    for (auto &r : to) {
      synth->setModDepth01(r.m.ptag, (modsources)r.m.src, r.m.srcScene, r.m.index, r.depth);
      synth->muteModulation(r.m.ptag, (modsources)r.m.src, r.m.srcScene, r.m.index, r.muted);
    }
  }
  PickState pickState() {
    PickState st{pickOn, false, asking, mlAsk, pickSrc, pickPage, pickTgt, {-1, 0, 0, 0}, pickMsg, learnTag, learnMacro,
                 pickCC};
    ModSlot m;
    if (picked && currentMod(m)) st.picked = true, st.sel = m;
    return st;
  }
  void setPickState(const PickState &st) {
    pickOn = st.on, asking = st.asking, mlAsk = st.mlAsk, pickSrc = st.src, pickPage = st.page, pickMsg = st.msg, picked = false;
    pickTgt = st.tgt;
    learnTag = st.learnTag, learnMacro = st.learnMacro, pickCC = st.cc;
    synth->learn_param_from_cc = learnTag, synth->learn_macro_from_cc = learnMacro;
    if (st.picked) {
      auto v = modSlots();
      for (size_t j = 0; j < v.size(); ++j)
        if (sameSlot(v[j], st.sel)) modSlot = (int)j, picked = true;
    }
    pickUntil = frames;                         // no plate lit
  }

  // a host set of an undoable parameter i: a tap (its step recorded), MPC's echo of the 0 reported (nothing), or MPC's
  // UNDO / REDO of a tap
  // what the engine made of every set of a pick mode parameter goes to host_events.log (src/hostlog.c, when log.conf
  // has it on), after the set itself: to see on a device what MPC's UNDO and REDO send
  void undoTrace(int i, float v, const char *what) {
    if (!hostlog_on()) return;
    char t[96];
    snprintf(t, sizeof t, "%s (steps %zu, redo %zu)", what, undoSteps.size(), redoSteps.size());
    (void)v;
    hostlog_verdict(i, t);
  }
  // an undoable parameter's rests 1 and 2 (0 is 0): a trigger's UNDO_REST and UNDO_REST2, a list's or mod_pick's last
  // two options ("Rest", "Rest 2")
  static int restOpt(int i) { return i == P_MOD_PICK ? kTargets + 1 : kSources + 1; }
  float restValue(int i) const {
    int k = restK[i];
    if (!k) return 0.f;
    return isTrigger(i) ? (k == 1 ? UNDO_REST : UNDO_REST2) : (float)(restOpt(i) + k - 1);
  }
  // which rest host value v of parameter i is (-1: not a rest)
  int restOf(int i, float v) const {
    if (isTrigger(i))
      return v >= 0.5f ? -1 : v < 0.5f * UNDO_REST ? 0 : v < 0.5f * (UNDO_REST + UNDO_REST2) ? 1 : 2;
    int n = (int)lroundf(v);
    return n == 0 ? 0 : n >= restOpt(i) && n <= restOpt(i) + 1 ? n - restOpt(i) + 1 : -1;
  }
  void undoableSet(int i, float v) {
    int n = (int)lroundf(v);
    bool trig = isTrigger(i);
    if (int k = restOf(i, v); k >= 0) {
      if (trig) trigLast[i] = v;
      if (k == restK[i]) return undoTrace(i, v, "echo");
      restK[i] = (unsigned char)k;
      if (!undoSteps.empty() && undoSteps.back().param == i && undoSteps.back().kBefore == k) {
        undoStep(i);
        return undoTrace(i, v, "UNDO");
      }
      if (!redoSteps.empty() && redoSteps.back().param == i && redoSteps.back().kAfter == k)
        return undoTrace(i, v, redoStep(i, redoSteps.back().value) ? "REDO" : "REDO, but the routings changed since");
      return undoTrace(i, v, "a rest, not the last step's");
    }
    if (trig ? !fires(i, v) : (i == P_MOD_PICK ? n > kTargets : n > kSources)) {
      restDue[i] = restAny = true;                         // MPC reads it at the tap's value: back to where it rests
      return undoTrace(i, v, "no tap");
    }
    undoTrace(i, v, !redoSteps.empty() && redoSteps.back().param == i ? "tap or REDO" : "tap");
    unsigned char k0 = restK[i], k1 = (unsigned char)((k0 + 1) % 3);
    if (!redoStep(i, n)) {
      Step s{i, n, k0, k1, routes(), {}, pickState(), {}, midiMap(), {}, {}};
      lastPaste.reset();
      tap(i, n);
      s.after = routes(), s.pa = pickState(), s.ma = midiMap();
      s.paste = std::move(lastPaste);
      bool paste = (bool)s.paste;
      undoSteps.push_back(std::move(s));
      if (undoSteps.size() > kMaxSteps) undoSteps.erase(undoSteps.begin());
      if (paste) prunePasteSteps();
      redoSteps.clear();
    }
    else
      k1 = undoSteps.back().kAfter;              // (a REDO by the tap's value: the rest that step had after it)
    restK[i] = k1, restDue[i] = restAny = true;            // changed() reports it at the next rest (a plate after its flash)
  }
  void tap(int i, int n) {
    if (i != P_MOD_LEARN_CC && i != P_MOD_LEARN_MORE) cancelLearn();   // anything else done in pick mode disarms LEARN
    if (i == P_MOD_PICK) {
      if (pickOn) pickTarget(n);
    } else if (int t = listPageOf(i); t >= 0) {
      pickStart(n, i, t);
    } else if (mlSrcParam(i)) {
      mlReroute(mlRowOf(i), n);
    } else if (mlMuteRow(i) >= 0) {
      mlMute(mlMuteRow(i));
    } else {
      action(i);
    }
  }
  void undoStep(int i) {
    if (undoSteps.empty() || undoSteps.back().param != i) return;
    Step s = std::move(undoSteps.back());
    undoSteps.pop_back();
    if (s.paste && !pasteStep(*s.paste, true)) {   // (changed since: left as it is)
      sxxl::Diag::get().log("UNDO of a paste: changed since, not undone");
      redoSteps.push_back(std::move(s));
      bump();
      return;
    }
    applyRoutes(s.after, s.before);
    applyMidi(s.mb);
    setPickState(s.pb);
    redoSteps.push_back(std::move(s));
    bump();
  }
  bool redoStep(int i, int n) {
    if (redoSteps.empty()) return false;
    Step &s = redoSteps.back();
    if (s.param != i || s.value != n || !sameRoutes(routes(), s.before) || !(midiMap() == s.mb)) return false;
    if (s.paste && !pasteStep(*s.paste, false)) return false;
    applyRoutes(s.before, s.after);
    applyMidi(s.ma);
    setPickState(s.pa);
    if (i == P_MOD_PICK && s.pa.on) pickShown = n, pickUntil = frames + kFlashFrames;   // the plate flashes again
    undoSteps.push_back(std::move(s));
    redoSteps.pop_back();
    bump();
    return true;
  }

  // ---- set ----
  void set(const char *key, const char *val) {
    auto it = keyIndex().find(key);
    int i = it == keyIndex().end() ? -1 : it->second;
    bool moved = i >= 0 && !loading && movesValue(i, key, (float)atof(val));
    setNow(key, val);
    if (moved && !loading) popAfterSet(i);
  }
  void setNow(const char *key, const char *val) {
    if (!strcmp(key, "state")) {
      finishLoad(true);
      sxxl::Diag::get().log("state: restoring %d bytes", (int)strlen(val));
      setState(val);
      haveRevert = auditionDue = false, cats[0].fresh = cats[1].fresh = true, fpLoaded = -1, tnLoaded = -1;
      sxxl::Diag::get().log("state: restored (%s)", loadedName.c_str());
      hostlog_note("state restored (a project or preset load; its name not logged)");
      return;
    }
    if (!strcmp(key, "test_crash") && getenv("SXXL_TEST_CRASH")) {   // the offline test of the crash log only
      volatile int *z = nullptr;
      *z = 1;
    }
    finishLoad(false);
    auto it = keyIndex().find(key);
    if (it != keyIndex().end() && vpSet(it->second, (float)atof(val))) return;   // (also while a patch loads)
    if (loading) return;                       // the load owns the synth (a Q-Link moved meanwhile is dropped)
    if (!strcmp(key, "lfo_bpm")) return;
    if (it == keyIndex().end()) return;
    int i = it->second;
    const KeyDef &k = kKeys[i];
    float v = (float)atof(val);
    if (k.bind != B_ENGINE) {
      Parameter *p = resolve(k);
      if (!p) return;
      noteMoved(i);
      if (learn && i != P_SCENE) {
        learnTarget(p);
      }
      switch (k.bind) {
        case B_CONT:
          if (!syncStep(p, clampf(v, 0.f, 1.f)))
            synth->setParameter01(synth->idForParameter(p), clampf(v, 0.f, 1.f), false, false);
          break;
        case B_INT: {
          int idx = clampi((int)lroundf(v), 0, k.nvals - 1);
          setInt(p, k.vals[idx]);
          break;
        }
        case B_BOOL: setInt(p, v >= 0.5f); break;
        case B_INTR: setInt(p, (int)lroundf(v)); break;
        default: break;
      }
      if (k.bind != B_CONT) bump();     // types, modes and the scene change what the pages show
      return;
    }
    if (undoable(i)) {
      undoableSet(i, v);
      return;
    }
    if (msegSet(i, v)) return;
    if (lview.owns(i)) return;                   // (display only)
    if (fsSet(i, v)) return;
    switch (i) {
      case P_OSC_SEL: osc = clampi((int)lroundf(v), 0, n_oscs - 1); wbOscChanged(); bump(); break;
      case P_LFO_SEL: lfo = clampi((int)lroundf(v), 0, n_lfos - 1); bump(); break;
      case P_FX_SEL: fxPos = clampi((int)lroundf(v), 0, n_fx_slots - 1); bump(); break;
      case P_WT: wtSelectPos((int)lroundf(v)); break;
      case P_PATCH: browse = clampi((int)lroundf(v), 0, std::max(0, numPatches() - 1)); bump(); break;
      case P_LFO_SYNC: {
        Parameter *r = resolve(kKeys[P_LFO_RATE]);
        if (r && r->can_temposync()) {
          r->temposync = v >= 0.5f;
          r->bound_value();                    // on: to the nearest note length, as Surge's own Tempo Sync
          bump();
        }
        break;
      }
      case P_FX_ON: {
        int bit = 1 << fxSlot();
        int d = patch().fx_disable.val.i;
        patch().fx_disable.val.i = v >= 0.5f ? (d & ~bit) : (d | bit);
        bump();
        break;
      }
      case P_SEQ_START: patch().stepsequences[scene()][lfoIndex()].loop_start = clampi((int)lroundf(v), 1, 16) - 1; break;
      case P_SEQ_END: patch().stepsequences[scene()][lfoIndex()].loop_end = clampi((int)lroundf(v), 1, 16) - 1; break;
      case P_MOD_SLOT: modSlot = clampi((int)lroundf(v), 1, 64) - 1; modSlot = std::min(modSlot, (int)modSlots().size()); bump(); break;
      case P_MOD_SRC: {
        int src = clampi((int)lroundf(v), 0, n_modsources - 2) + 1;
        ModSlot m;
        if (currentMod(m) && src != m.src) {          // re-route the slot from the new source
          if (synth->isValidModulation(m.ptag, (modsources)src)) {
            float d = synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index);
            synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
            synth->setModDepth01(m.ptag, (modsources)src, scene(), 0, d);
            auto vv = modSlots();
            for (size_t j = 0; j < vv.size(); ++j)
              if (vv[j].ptag == m.ptag && vv[j].src == src) modSlot = (int)j;
          } else {
            modMsg = std::string(modsource_names[src]) + " can't modulate " + paramName(m.ptag);
          }
        } else {
          modNewSrc = src;
        }
        bump();
        break;
      }

      case P_ML_SEL: mlSelect(clampi((int)lroundf(v), 0, kRows - 1)); break;
      case P_MOD_DEPTH: {
        ModSlot m;
        if (modLive(m)) {
          if (pickOn) disarm();
          // Surge deletes a routing set to depth 0: DEPTH turned through 0 (the data wheel, MPC's value overlay) lost the
          // routing and with it the selection, and could never go negative (a Force, 2026-12-02). 0 is kZeroDepth
          // instead, which shows as +0.0 % and is silent; only CLEAR removes a routing.
          float d = clampf(v, -1.f, 1.f);
          if (std::fabs(d) < kZeroDepth) d = std::signbit(d) ? -kZeroDepth : kZeroDepth;
          synth->setModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index, d);
        }
        break;
      }
      default:
        if (i >= P_SEQ_1 && i <= P_SEQ_16) {
          patch().stepsequences[scene()][lfoIndex()].steps[i - P_SEQ_1] = clampf(v, -1.f, 1.f);
        } else if (i >= P_SEQ_FEG_1 && i <= P_SEQ_FEG_16) {
          seqTrigSet(i - P_SEQ_FEG_1, true, v >= 0.5f);
        } else if (i >= P_SEQ_AEG_1 && i <= P_SEQ_AEG_16) {
          seqTrigSet(i - P_SEQ_AEG_1, false, v >= 0.5f);
        } else if (i >= P_MACRO_1 && i <= P_MACRO_8) {
          synth->setMacroParameter01(i - P_MACRO_1, clampf(v, 0.f, 1.f));
          noteMoved(i);
        } else if (int r = mlRowOf(i); r >= 0 && (i - P_ML_ROW_1) % kRowStride == P_ML_DEPTH_1 - P_ML_ROW_1) {
          ModSlot m;
          if (mlRow(r, m) && m.ptag >= 0) {      // as DEPTH: 0 keeps the routing, silent (kZeroDepth)
            float d = clampf(v, -1.f, 1.f);
            if (std::fabs(d) < kZeroDepth) d = std::signbit(d) ? -kZeroDepth : kZeroDepth;
            synth->setModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index, d);
            if (mlAsk) mlAsk = false, mlMsg.clear(), bump();
            mlSelect(r);
          }
        } else if (isTrigger(i) && fires(i, v)) {
          action(i);
        }
        break;
    }
  }

  // ---- get ----
  int put(char *buf, int len, const std::string &s) { return snprintf(buf, len, "%s", s.c_str()) > 0 ? (int)strlen(buf) : 1; }

  int get(const char *key, char *buf, int len) {
    if (len <= 0) return 0;
    buf[0] = 0;
    if (!strcmp(key, "display_rev")) return snprintf(buf, len, "%u", rev);
    if (!strcmp(key, "state")) return getState(buf, len);
    finishLoad(false);
    if (loading && strncmp(key, "pb", 2) && strncmp(key, "vp_", 3) && strncmp(key, "kb_", 3)) {   // the last answers, until the load is done
      if (!strncmp(key, "patch_name", 10)) return put(buf, len, "Loading...");
      auto c = textCache.find(key);
      return c == textCache.end() ? 0 : put(buf, len, c->second);
    }
    int n = getNow(key, buf, len);
    if (n > 0) textCache[key].assign(buf);
    return n;
  }
  // What a double tap puts a control back to (vst.json "double_tap": "reset"; the wrapper asks for "<key>_default"):
  // Surge's own default for the parameter the control shows now (the one Surge gives a DAW, get_default_value_f01),
  // in the units getNow() answers in. 0 (no answer) for the plugin's own controls: the wrapper then takes params.json's.
  int getDefault(const KeyDef &kd, char *buf, int len) {
    if (kd.bind == B_ENGINE) return 0;
    Parameter *p = resolve(kd);
    if (!p) return 0;
    if (p->ctrltype == ct_none) return getNow(kd.key, buf, len);   // a slot this type doesn't use: stays as it is
    switch (kd.bind) {
      case B_CONT: return snprintf(buf, len, "%.6f", p->get_default_value_f01());
      case B_INT:
        for (int j = 0; j < kd.nvals; ++j)
          if (kd.vals[j] == p->val_default.i) return snprintf(buf, len, "%d", j);
        return getNow(kd.key, buf, len);
      case B_BOOL: return snprintf(buf, len, "%d", p->val_default.b ? 1 : 0);
      case B_INTR: return snprintf(buf, len, "%d", clampi(p->val_default.i, (int)kd.lo, (int)kd.hi));
      default: return 0;
    }
  }

  int getNow(const char *key, char *buf, int len) {
    if (!strcmp(key, "state")) return getState(buf, len);
    if (!strcmp(key, "test_removed_fx")) return snprintf(buf, len, "%d", removedFx);
    if (!strcmp(key, "test_user_dir")) return put(buf, len, userDir);
    if (!strcmp(key, "test_author")) return put(buf, len, patch().author);
    if (!strcmp(key, "test_comment")) return put(buf, len, patch().comment);
    if (!strcmp(key, "test_macro_label")) return put(buf, len, patch().CustomControllerLabel[0]);
    if (!strcmp(key, "test_num_patches")) return snprintf(buf, len, "%d", numPatches());
    if (!strcmp(key, "test_num_wt")) return snprintf(buf, len, "%d", (int)wtOrder.size());
    if (!strcmp(key, "test_voices"))   // test/cpu_bench.cpp: the voices playing, both scenes
      return snprintf(buf, len, "%d", (int)(synth->voices[0].size() + synth->voices[1].size()));
    if (!strcmp(key, "test_wave_us")) return snprintf(buf, len, "%d", waveUs);
    std::string k(key);
    if (k.size() > 8 && k.compare(k.size() - 8, 8, "_default") == 0) {
      auto d = keyIndex().find(k.substr(0, k.size() - 8));
      return d == keyIndex().end() ? 0 : getDefault(kKeys[d->second], buf, len);
    }
    bool disp = false;
    if (k.size() > 8 && k.compare(k.size() - 8, 8, "_display") == 0) {
      disp = true;
      k.resize(k.size() - 8);
    }
    auto it = keyIndex().find(k);
    if (it == keyIndex().end()) return 0;
    int i = it->second;
    const KeyDef &kd = kKeys[i];
    if (kd.bind != B_ENGINE) {
      Parameter *p = resolve(kd);
      if (!p) return 0;
      if (disp) {
        if (p->ctrltype == ct_none) return put(buf, len, " ");
        char t[256];
        synth->getParameterDisplay(synth->idForParameter(p), t);
        return put(buf, len, compactValue(t));
      }
      switch (kd.bind) {
        case B_CONT: return snprintf(buf, len, "%.6f", p->get_value_f01());
        case B_INT: {
          int best = 0;
          for (int j = 0; j < kd.nvals; ++j)
            if (kd.vals[j] == p->val.i) best = j;
          return snprintf(buf, len, "%d", best);
        }
        case B_BOOL: return snprintf(buf, len, "%d", p->val.b ? 1 : 0);
        case B_INTR: return snprintf(buf, len, "%d", clampi(p->val.i, (int)kd.lo, (int)kd.hi));
        default: return 0;
      }
    }
    if (int n = vpGet(i, disp, buf, len); n >= 0) return n;
    if (int n = msegGet(i, disp, buf, len); n >= 0) return n;
    if (lview.owns(i)) return snprintf(buf, len, "%d", lview.value(i));
    if (int n = fsGet(i, disp, buf, len); n >= 0) return n;
    auto &st = synth->storage;
    switch (i) {
      case P_OSC_SEL: return snprintf(buf, len, "%d", osc);
      case P_VALUE_POP:
        if (disp) return put(buf, len, popShown ? kKeys[kFitTargets[popShown - 1].param].key : "Off");
        return snprintf(buf, len, "%d", popShown);
      case P_LFO_SEL: return snprintf(buf, len, "%d", lfo);
      case P_FX_SEL: return snprintf(buf, len, "%d", fxPos);
      case P_WT:
        if (disp) return put(buf, len, wtName());
        return snprintf(buf, len, "%d", wtPos());
      // as Surge's own display: a table's name and folder only for a type that plays one (Wavetable, Window); otherwise
      // the type's name (the oscillator still keeps a table, which < > and TABLE still pick)
      case P_WT_NAME:
        if (!oscUsesWt()) return put(buf, len, osc_type_names[clampi(oscData().type.val.i, 0, n_osc_types - 1)]);
        return put(buf, len, wtName());
      case P_WT_FOLDER: return put(buf, len, oscUsesWt() ? wtFolder() : std::string("No wavetable"));
      case P_WT_PIC: {
        int id = wtCurrent();
        int pic = id >= 0 && id < (int)wtPicOf.size() ? wtPicOf[id] : 0;
        if (disp) return snprintf(buf, len, "%d", pic);
        return snprintf(buf, len, "%d", pic);
      }
      case P_LFO_SYNC: {
        Parameter *r = resolve(kKeys[P_LFO_RATE]);
        return snprintf(buf, len, "%d", r && r->temposync ? 1 : 0);
      }
      case P_FX_ON: return snprintf(buf, len, "%d", (patch().fx_disable.val.i >> fxSlot() & 1) ? 0 : 1);
      case P_SEQ_START: return snprintf(buf, len, "%d", patch().stepsequences[scene()][lfoIndex()].loop_start + 1);
      case P_SEQ_END: return snprintf(buf, len, "%d", patch().stepsequences[scene()][lfoIndex()].loop_end + 1);
      case P_MOD_SLOT: {
        int n = (int)modSlots().size();
        if (disp) {
          char t[48];
          if (modSlot >= n) snprintf(t, sizeof t, "NEW (%d used)", n);
          else snprintf(t, sizeof t, "%d / %d", modSlot + 1, n);
          return put(buf, len, t);
        }
        return snprintf(buf, len, "%d", modSlot + 1);
      }
      case P_MOD_SRC: {
        ModSlot m;
        int src = currentMod(m) ? m.src : modNewSrc;
        return snprintf(buf, len, "%d", clampi(src - 1, 0, n_modsources - 2));
      }
      case P_MOD_DEPTH: {
        ModSlot m;
        float d = modLive(m) ? synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index) : 0.f;
        if (disp) {
          char t[32];
          snprintf(t, sizeof t, "%+.1f %%", d * 100.f);
          return put(buf, len, t);
        }
        return snprintf(buf, len, "%.6f", d);
      }
      case P_MOD_TARGET: {
        ModSlot m;
        if (learn) return put(buf, len, "LEARN: touch a control");
        return put(buf, len, currentMod(m) ? paramName(m.ptag) : std::string("(none: LEARN a target)"));
      }
      case P_MOD_INFO: return put(buf, len, modMsg);
      case P_MOD_MODE: return snprintf(buf, len, "%d", pickOn ? 1 : 0);
      case P_MOD_PICK: return snprintf(buf, len, "%d", pickShown ? pickShown : (int)restValue(i));
      case P_MOD_BAR: return put(buf, len, pickPrompt());
      case P_MOD_SEL: {
        ModSlot m;
        return snprintf(buf, len, "%d", pickSelected(m) ? 1 : 0);
      }
      case P_MOD_HAS: return snprintf(buf, len, "%d", pickOn && (!modSlots().empty() || pickTgt > 0) ? 1 : 0);
      case P_MOD_CLR: {
        ModSlot m;
        return snprintf(buf, len, "%d", pickSelected(m) || (pickOn && pickCC) ? 1 : 0);
      }
      case P_MOD_N_CTL: return put(buf, len, scopeText(0));
      case P_MOD_N_PAGE: return put(buf, len, scopeText(1));
      case P_MOD_N_SRC: return put(buf, len, scopeText(2));
      case P_MOD_TGT: return snprintf(buf, len, "%d", pickOn && (pickTgtParam() || macroOf(pickTgt) >= 0) ? 1 : 0);
      case P_MOD_CAN_CTL: case P_MOD_CAN_PAGE: case P_MOD_CAN_SRC:   // MORE's buttons: shown only when they do something
        return snprintf(buf, len, "%d", pickOn && asking && !scopeRoutings(i == P_MOD_CAN_CTL ? 0 : i == P_MOD_CAN_PAGE ? 1 : 2).empty());
      case P_MOD_CAN_CC: return snprintf(buf, len, "%d", pickOn && asking && hasCC(pickTgt) ? 1 : 0);
      case P_MOD_CAN_LEARN:
        return snprintf(buf, len, "%d", pickOn && asking && (pickTgtParam() || macroOf(pickTgt) >= 0) ? 1 : 0);
      case P_MOD_BAR_ML: return put(buf, len, pickPromptElsewhere());
      case P_ML_PENDING: return snprintf(buf, len, "%d", (mlFix(), mlPending() && mlTop == 0) ? 1 : 0);
      case P_MOD_N_CC: return put(buf, len, ccText());
      case P_MOD_N_CHAN: return put(buf, len, chanText());
      case P_MOD_N_MACRO: return put(buf, len, "");          // (VIA MACRO's, unused)
      case P_MOD_ASK: return snprintf(buf, len, "%d", pickOn && asking ? 1 : 0);
      case P_WAVE_INFO: return put(buf, len, waveInfo());
      case P_ML_SEL: return snprintf(buf, len, "%d", std::max(0, mlFix() - mlTop));
      case P_ML_POS: {
        int n = (int)mlSlots().size();         // (the pending row counted: it takes a row)
        char t[48];
        if (!n) snprintf(t, sizeof t, "none");
        else snprintf(t, sizeof t, "%d-%d / %d", mlTop + 1, std::min(n, mlTop + kRows), n);
        return put(buf, len, t);
      }
      case P_ML_INFO: return put(buf, len, mlInfo());
      case P_ML_ASK: return snprintf(buf, len, "%d", mlAsk ? 1 : 0);
      case P_PATCH: {
        if (disp) {
          int id = patchAt(browse);
          return put(buf, len, id >= 0 ? st.patch_list[id].name : std::string("-"));
        }
        return snprintf(buf, len, "%d", browse);
      }
      case P_PATCH_NAME: return put(buf, len, loading ? "Loading..." : loadedName);
      case P_PATCH_BROWSE: {
        int id = patchAt(browse);
        return put(buf, len, id >= 0 ? st.patch_list[id].name : std::string("-"));
      }
      case P_PATCH_CAT: {
        int id = patchAt(browse);
        return put(buf, len, id >= 0 ? categoryName(st.patch_list[id].category) : std::string(""));
      }
      default:
        if (i >= P_SEQ_1 && i <= P_SEQ_16) {
          float s = patch().stepsequences[scene()][lfoIndex()].steps[i - P_SEQ_1];
          if (disp) return snprintf(buf, len, "%+.2f", s);
          return snprintf(buf, len, "%.6f", s);
        }
        if (i >= P_SEQ_FEG_1 && i <= P_SEQ_FEG_16) return put(buf, len, seqTrig(i - P_SEQ_FEG_1, true) ? "1" : "0");
        if (i >= P_SEQ_AEG_1 && i <= P_SEQ_AEG_16) return put(buf, len, seqTrig(i - P_SEQ_AEG_1, false) ? "1" : "0");
        if (i >= P_MACRO_1 && i <= P_MACRO_8) {
          float m = synth->getMacroParameterTarget01(i - P_MACRO_1);   // where it is going (Surge smooths macros)
          if (disp) return snprintf(buf, len, "%d %%", (int)lroundf(m * 100.f));
          return snprintf(buf, len, "%.6f", m);
        }
        if (markOf[i] >= 0) return snprintf(buf, len, "%d", markStates()[markOf[i]]);
        if (ccMarkOf[i] >= 0) return snprintf(buf, len, "%d", hasCC(ccMarkOf[i] + 1) ? 1 : 0);
        if (i >= P_MSRC_FIRST && i < P_MSRC_FIRST + kSources) return snprintf(buf, len, "%d", srcShown[i - P_MSRC_FIRST]);
        if (i >= P_WF_1 && i <= P_WF_128) return snprintf(buf, len, "%d", shownTop[i - P_WF_1]);
        if (i >= P_WB_1 && i <= P_WB_128) return snprintf(buf, len, "%d", shownBot[i - P_WB_1]);
        if (i >= P_MACRO_1_NAME && i <= P_MACRO_8_NAME) {
          const char *n = patch().CustomControllerLabel[i - P_MACRO_1_NAME];
          if (!n[0] || !strcmp(n, "-")) {
            char t[16];
            snprintf(t, sizeof t, "MACRO %d", i - P_MACRO_1_NAME + 1);
            return put(buf, len, t);
          }
          return put(buf, len, n);
        }
        if (listPageOf(i) >= 0) return disp ? put(buf, len, "-") : snprintf(buf, len, "%d", (int)restValue(i));
        if (int r = mlRowOf(i); r >= 0) {
          ModSlot m;
          bool on = r < kRows && (mlFix(), mlRow(r, m));
          switch ((i - P_ML_ROW_1) % kRowStride) {
            case P_ML_ROW_1 - P_ML_ROW_1: return snprintf(buf, len, "%d", on ? 1 : 0);
            case P_ML_NUM_1 - P_ML_ROW_1:
              if (on && m.ptag < 0) return put(buf, len, "+");
              return on ? snprintf(buf, len, "%d", mlTop + r + (mlPending() ? 0 : 1)) : put(buf, len, "");
            case P_ML_SRC_1 - P_ML_ROW_1:     // the field shows the source; the value rests (UNDO, as a pick list's)
              if (disp) return put(buf, len, on ? srcNameOf(m.src) : std::string("-"));
              return snprintf(buf, len, "%d", (int)restValue(i));
            case P_ML_TGT_1 - P_ML_ROW_1:
              return put(buf, len, !on ? std::string("") : m.ptag < 0 ? std::string("tap a control") : paramName(m.ptag));
            default: {                        // depth
              on = on && m.ptag >= 0;
              float d = on ? synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index) : 0.f;
              if (disp) {
                char t[32];
                snprintf(t, sizeof t, "%+.1f %%", d * 100.f);
                return put(buf, len, on ? t : "");
              }
              return snprintf(buf, len, "%.6f", d);
            }
          }
        }
        return snprintf(buf, len, "%g", restValue(i));     // triggers rest at 0 (pick mode's: or UNDO_REST)
    }
  }

  // ---- state ----
  int getState(char *buf, int len) {
    finishLoad(false);
    if (loading) return 0;
    std::string s = stateString();
    if (s.empty() || (int)s.size() + 1 > len) return 0;     // never a cut state: the host keeps the last good one
    memcpy(buf, s.c_str(), s.size() + 1);
    return (int)s.size();
  }
  std::string stateString() {
    void *data = nullptr;
    synth->populateDawExtraState();            // the learned CCs (LEARN) go in the state with the patch
    unsigned n = synth->saveRaw(&data);
    char head[96];
    // (the LFO as 100 + Surge's index: a state from before the 12 LFOs has 0-5, LFO 1-3 and S-LFO 1-3)
    snprintf(head, sizeof head, "SXXL1 %d %d %d %d %d %d ", osc, 100 + lfo, fxPos, browse, modSlot, modNewSrc);
    // Surge's patch keeps an LFO's steps only while its shape is Step Seq; the STEP SEQ page edits any LFO's, so they
    // all go in the state too (restored after the patch)
    std::string steps = "STEPS";
    auto &P = patch();
    char t[48];
    for (int sc = 0; sc < n_scenes; ++sc)
      for (int l = 0; l < n_lfos; ++l) {
        auto &q = P.stepsequences[sc][l];
        for (int i = 0; i < n_stepseqsteps; ++i) snprintf(t, sizeof t, " %.6g", q.steps[i]), steps += t;
        snprintf(t, sizeof t, " %d %d %.6g %llu", q.loop_start, q.loop_end, q.shuffle, (unsigned long long)q.trigmask);
        steps += t;
      }
    // ... and its MSEG only while its shape is MSEG (SurgePatch.cpp), and the MSEG sub-page edits any LFO's: all of them
    // go in too, each its segment count, endpoint, edit and loop modes, loop start and end, then each segment's type,
    // duration, v0, nv1, control point (cpv, cpduration) and flags (useDeform, invertDeform, retriggers: bits 0..3)
    std::string msegs = " MSEGS";
    for (int sc = 0; sc < n_scenes; ++sc)
      for (int l = 0; l < n_lfos; ++l) {
        auto &m = P.msegs[sc][l];
        snprintf(t, sizeof t, " %d %d %d %d %d %d", m.n_activeSegments, (int)m.endpointMode, (int)m.editMode,
                 (int)m.loopMode, m.loop_start, m.loop_end);
        msegs += t;
        for (int i = 0; i < m.n_activeSegments; ++i) {
          auto &g = m.segments[i];
          char u[160];
          snprintf(u, sizeof u, " %d %.7g %.7g %.7g %.7g %.7g %d", (int)g.type, g.duration, g.v0, g.nv1, g.cpv,
                   g.cpduration, g.useDeform | g.invertDeform << 1 | g.retriggerFEG << 2 | g.retriggerAEG << 3);
          msegs += u;
        }
      }
    return std::string(head) + b64enc((const unsigned char *)data, n) + " " + steps + msegs;
  }
  void setState(const char *s) {
    int o, l, f, b, ms, mn, used = 0;
    if (sscanf(s, "SXXL1 %d %d %d %d %d %d %n", &o, &l, &f, &b, &ms, &mn, &used) != 6 || !used) return;
    std::vector<unsigned char> raw;
    std::string body(s + used), steps;
    std::string msegs;
    size_t mp = body.find(" MSEGS");
    if (mp != std::string::npos) msegs = body.substr(mp + 6), body.resize(mp);
    size_t sp = body.find(" STEPS");
    if (sp != std::string::npos) steps = body.substr(sp + 6), body.resize(sp);
    if (!b64dec(body.c_str(), raw) || raw.empty()) return;
    waveAbort();                               // the display oscillator belongs to the patch being replaced
    synth->loadRaw(raw.data(), (int)raw.size(), false);
    synth->loadFromDawExtraState();            // the learned CCs (a state saved before LEARN has none: nothing done)
    osc = clampi(o, 0, n_oscs - 1);
    lfo = l >= 100 ? clampi(l - 100, 0, n_lfos - 1) : clampi(l < 3 ? l : l + 3, 0, n_lfos - 1);
    fxPos = clampi(f, 0, n_fx_slots - 1);
    browse = clampi(b, 0, std::max(0, numPatches() - 1));
    loadedName = patch().name;
    if (!steps.empty()) {
      const char *q = steps.c_str();
      int nread = 0;
      for (int sc = 0; sc < n_scenes; ++sc)
        for (int l = 0; l < n_lfos; ++l) {
          auto &st = patch().stepsequences[sc][l];
          for (int i = 0; i < n_stepseqsteps; ++i) {
            float v;
            if (sscanf(q, " %f%n", &v, &nread) != 1) goto steps_done;
            st.steps[i] = v;
            q += nread;
          }
          int a, b;
          float sh;
          unsigned long long tm;
          if (sscanf(q, " %d %d %f %llu%n", &a, &b, &sh, &tm, &nread) != 4) goto steps_done;
          st.loop_start = clampi(a, 0, n_stepseqsteps - 1);
          st.loop_end = clampi(b, 0, n_stepseqsteps - 1);
          st.shuffle = sh;
          st.trigmask = tm;
          q += nread;
        }
    }
  steps_done:
    if (!msegs.empty()) setMsegs(msegs.c_str());
    afterPatchLoad();
    modSlot = clampi(ms, 0, 63);
    modNewSrc = clampi(mn, 1, n_modsources - 1);
  }

  // the state's MSEGs (stateString()); a state cut short leaves the rest as the patch had them
  void setMsegs(const char *q) {
    int nread = 0;
    for (int sc = 0; sc < n_scenes; ++sc)
      for (int l = 0; l < n_lfos; ++l) {
        int n, ep, em, lm, ls, le;
        if (sscanf(q, " %d %d %d %d %d %d%n", &n, &ep, &em, &lm, &ls, &le, &nread) != 6 || n < 0 || n > max_msegs) return;
        q += nread;
        MSEGStorage m = patch().msegs[sc][l];
        m.n_activeSegments = n;
        m.endpointMode = ep == MSEGStorage::LOCKED ? MSEGStorage::LOCKED : MSEGStorage::FREE;
        m.editMode = em == MSEGStorage::LFO ? MSEGStorage::LFO : MSEGStorage::ENVELOPE;
        m.loopMode = (MSEGStorage::LoopMode)clampi(lm, 1, 3);
        m.loop_start = ls, m.loop_end = le;
        for (int i = 0; i < n; ++i) {
          int ty, fl;
          float du, v0, v1, cv, cd;
          if (sscanf(q, " %d %f %f %f %f %f %d%n", &ty, &du, &v0, &v1, &cv, &cd, &fl, &nread) != 7) return;
          q += nread;
          auto &g = m.segments[i];
          g.type = (MSEGStorage::segment::Type)clampi(ty, 1, 13);
          g.duration = du, g.v0 = v0, g.nv1 = v1, g.cpv = cv, g.cpduration = cd;
          g.useDeform = fl & 1, g.invertDeform = fl >> 1 & 1, g.retriggerFEG = fl >> 2 & 1, g.retriggerAEG = fl >> 3 & 1;
        }
        if (n > 0) Surge::MSEG::rebuildCache(&m);
        patch().msegs[sc][l] = m;
      }
  }

  // ---- MIDI ----
  void midi(const uint8_t *m, int n) {
    if (n < 1 || loading) return;              // the load stops every voice anyway
    int st = m[0] & 0xf0, ch = m[0] & 0x0f;
    int d1 = n > 1 ? m[1] & 0x7f : 0, d2 = n > 2 ? m[2] & 0x7f : 0;
    switch (st) {
      case 0x90:
        if (d2) hostlog_mark(d1, d2);           // a pad hit: a step mark of a written procedure (host_events.log)
        if (d2) synth->playNote(ch, d1, d2, 0);
        else synth->releaseNote(ch, d1, 0);
        break;
      case 0x80: synth->releaseNote(ch, d1, d2); break;
      case 0xa0: synth->polyAftertouch(ch, d1, d2); break;
      case 0xb0:
        if (d1 == 120 || d1 == 123) synth->allNotesOff();
        else {
          bool armed = learnTag >= 0 || learnMacro >= 0;
          synth->channelController(ch, d1, d2);
          if (armed) midiLearned(d1);
          ccMoved(d1);
        }
        break;
      case 0xd0: synth->channelAftertouch(ch, d1); break;
      case 0xe0: synth->pitchBend(ch, (d2 << 7 | d1) - 8192); break;
      default: break;
    }
  }

  // ---- audio ----
  void songPos(double p, double b, int play, int nframes) {
    blockOpens(nframes);
    rxLive = sxxl_rx_block(&rx, nframes) != 0;
    if (loading) return;
    if (b > 0) bpm = b;
    playing = play;
    ppq = p;
    synth->time_data.tempo = bpm;
    if (p >= 0) synth->time_data.ppqPos = p;
  }

  void surgeBlock() {
    // Surge clears its input buffers itself when process_input is off: only a live link turns it on
    synth->process_input = rxLive && sxxl_rx_pull(&rx, synth->input[0], synth->input[1], BLOCK_SIZE);
    synth->process();
    for (int i = 0; i < BLOCK_SIZE_OS; ++i, ++capW)   // the input as Surge got it (zeros when there is none)
      capL[capW & (kCapLen - 1)] = synth->storage.audio_in[0][i], capR[capW & (kCapLen - 1)] = synth->storage.audio_in[1][i];
    if (!playing || ppq < 0) synth->time_data.ppqPos += BLOCK_SIZE * bpm / 60.0 / kSampleRate;
    memcpy(outL, synth->output[0], sizeof outL);
    memcpy(outR, synth->output[1], sizeof outR);
    outPos = 0;
    if (synth->patchChanged.exchange(false)) afterPatchLoad();
    sceneSwitched();
    if (revAgain > 0 && --revAgain == 0) ++rev;
  }
  // the scene changed in Surge's block (a learned CC sets it through Surge's control smoothing, after midi() saw the
  // CC): the pages show the other scene, and with a CC learned, MPC sees the A / B selector move
  int sceneSeen = -1;
  void sceneSwitched() {
    int s = scene();
    if (s == sceneSeen) return;
    bool first = sceneSeen < 0;
    sceneSeen = s;
    if (first) return;
    if (patch().scene_active.midictrl >= 0 && !ccFlag[P_SCENE]) ccFlag[P_SCENE] = 1, ccDirty.push_back(P_SCENE);
    bump();
  }

  void render(int16_t *out, int n) {
    ScopedDenormalDisable ftz;
    if ((int)bufL.size() < n) bufL.resize(n), bufR.resize(n);
    finishLoad(false);
    if (!loading) wtArrive();                   // (the patch loader owns the patch while it loads)
    auditionTick();
    pbTick(n);
    if (loading) {                             // silence while the patch loads
      memset(out, 0, sizeof(int16_t) * 2 * n);
      frames += n;
      return;
    }
    for (int i = 0; i < n; ++i) {
      if (outPos >= BLOCK_SIZE) surgeBlock();
      bufL[i] = outL[outPos];
      bufR[i] = outR[outPos];
      ++outPos;
    }
    for (int i = 0; i < n; ++i)
      if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i])) bufL[i] = bufR[i] = 0.f;   // never a NaN to MPC
    lim.Process(bufL.data(), bufR.data(), n, 0.0f, -0.3f, 100.0f, kSampleRate);
    for (int i = 0; i < n; ++i) {
      out[2 * i] = (int16_t)lroundf(clampf(bufL[i], -1.f, 1.f) * 32767.f);
      out[2 * i + 1] = (int16_t)lroundf(clampf(bufR[i], -1.f, 1.f) * 32767.f);
    }
    frames += n;
    waveTick(n);
    msegTick();
    fsTick();
    lview.budget = 0;                          // the LFO view: its run goes on (what it depends on looked at every 4th
    if (!loading) lview.tick(&synth->storage, scene(), lfoIndex(), (lvBlocks++ & 3) == 0);   // block)
    renderEnd = Clock::now();
  }
};

// ---- the engine interface ---------------------------------------------------------------------------------------
// No exception may leave the plugin (it would end MPC): each entry point catches, logs and carries on.
#define GUARD(WHERE_, FAIL_)                                                          \
  catch (const std::exception &ex_) {                                             \
    sxxl::Diag::get().log("%s: exception %s", WHERE_, ex_.what());                    \
    FAIL_;                                                                        \
  }                                                                               \
  catch (...) {                                                                   \
    sxxl::Diag::get().log("%s: unknown exception", WHERE_);                         \
    FAIL_;                                                                        \
  }
void *e_create(const char *dir) {
  try {
    Inst *s = new Inst();
    if (!s->init(dir)) {
      delete s;
      return nullptr;
    }
    return s;
  }
  GUARD("create", return nullptr)
}
void e_destroy(void *p) {
  try { delete (Inst *)p; }
  GUARD("destroy", return)
}
void e_midi(void *p, const uint8_t *m, int n) {
  try { ((Inst *)p)->midi(m, n); }
  GUARD("midi", return)
}
void e_set(void *p, const char *k, const char *v) {
  try { ((Inst *)p)->set(k, v); }
  GUARD(k, return)
}
int e_get(void *p, const char *k, char *b, int n) {
  try { return ((Inst *)p)->get(k, b, n); }
  GUARD(k, return 0)
}
void e_render(void *p, int16_t *o, int n) {
  try { ((Inst *)p)->render(o, n); }
  GUARD("render", memset(o, 0, sizeof(int16_t) * 2 * n); return)
}
void e_song_pos(void *p, double ppq, double bpm, int playing, int n) {
  try { ((Inst *)p)->songPos(ppq, bpm, playing, n); }
  GUARD("song_pos", return)
}

const mpc_engine_t kEngine = {e_create, e_destroy, e_midi, e_set, e_get, e_render, nullptr, e_song_pos};

}  // namespace

extern "C" const mpc_engine_t *mpc_engine(void) { return &kEngine; }

// the value pop-over and the waveform columns the sweep has just passed (wrapper/engine.h), one key per call, 0 when none is left this block
extern "C" int mpc_engine_changed(void *p, char *key, int len) {
  try { return p ? ((Inst *)p)->changed(key, len) : 0; }
  GUARD("engine_changed", return 0)
}

// a page's MOD source list opened or closed (wrapper/engine.h): its marks follow (changed())
extern "C" void mpc_engine_popup(void *p, const char *key, int open) {
  try { if (p) ((Inst *)p)->popup(key, open); }
  GUARD("engine_popup", return)
}
