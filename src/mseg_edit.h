// SPDX-License-Identifier: GPL-3.0-or-later
// The MSEG editor: STEP SEQ's MSEG sub-page edits the selected LFO's MSEG (Surge's MSEGStorage, the one the patch
// keeps for that LFO, so it plays as edited when the LFO's shape is MSEG). tools/gen_params.py ("the MSEG editor")
// lists its parameters, tools/panel.py lays them out.
//
// Points: each segment's start (point i: segments[i].v0 at segmentStart[i]), then the end (point n: the last segment's
// nv1, or, with Surge's endpoint locked, the first point's value again). The selected point (sel) is what VALUE and a
// drag move; its segment (seg(): the one it starts, the last for the end point) is what TIME, BEND and CURVE change. ADD
// splits that segment at its middle (the new point on the curve, so it sounds the same) and selects the new point;
// DELETE removes the selected point (Surge's unsplitSegment: its two segments become one; the end point: the last
// segment goes), never the first. TIME: in LFO mode (Surge's: the MSEG is one cycle, its durations add up to 1) the
// segment's share of it and its neighbour's (the next one's, the last segment's the one before), whose sum stays; in
// Envelope mode the segment's own length, 0..kEnvMax cycles (the knob squared, for fine short ones), the rest moving
// along. BEND is Surge's control point value (-1..1), CURVE the segment's type, LOOP and MODE the MSEG's.
//
// The curve as MPC can show it: kCols columns, each two bands of kBand levels (above and below zero, 1 px each), a
// band's top and bottom row of the curve inside the column (kBand: none in it), drawn by panel_art.py; under them the
// point marks. It is worked out again when the MSEG, the selection or the LFO's deform change (key()), sampled as Surge
// plays it once through (valueAt, one-shot); changed() reports the columns MPC hasn't been told of, kPerBlock a block (the
// wrapper looks each key up by name in every parameter: hundreds in one block would cost a Force its audio).
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>

#include "SurgeStorage.h"
#include "dsp/modulators/MSEGModulationHelper.h"
#include "param_ids.h"

namespace sxxl {

struct MsegEdit {
  static constexpr int kCols = MSEG_COLS, kBand = MSEG_BAND, kPads = MSEG_PADS;
  static constexpr int kPerBlock = 16;          // columns reported per host block
  static constexpr float kEnvMax = 8.f;         // Envelope mode: TIME's longest segment, in cycles
  static constexpr float kMinDur = 0.001f;
  static constexpr int kParts = 5;              // upper top, upper bottom, lower top, lower bottom, marks
  static constexpr int kPartFirst[kParts] = {P_MSUT_1, P_MSUB_1, P_MSLT_1, P_MSLB_1, P_MSM_1};

  int sel = 0;                                  // the selected point: 0..n (n: the end)
  unsigned char want[kParts][kCols], shown[kParts][kCols];
  uint64_t drawn = 0;                           // key() of what want shows
  int cursor = 0, budget = 0;

  MsegEdit() { clear(want), clear(shown); }
  static void clear(unsigned char a[kParts][kCols]) {
    for (int c = 0; c < kCols; ++c) a[0][c] = kBand, a[1][c] = kBand - 1, a[2][c] = kBand, a[3][c] = kBand - 1, a[4][c] = 0;
  }

  // ---- points and segments ----
  static int count(const MSEGStorage *ms) { return ms->n_activeSegments; }
  static bool locked(const MSEGStorage *ms) { return ms->endpointMode == MSEGStorage::LOCKED; }
  // an MSEG with no segments (none in a patch from before MSEGs) gets Surge's initial one at the first edit
  static void ensure(MSEGStorage *ms, bool scene) {
    if (ms->n_activeSegments > 0) return;
    if (scene) Surge::MSEG::createInitSceneMSEG(ms);
    else Surge::MSEG::createInitVoiceMSEG(ms);
    Surge::MSEG::rebuildCache(ms);
  }
  void fix(const MSEGStorage *ms) { sel = std::max(0, std::min(sel, count(ms))); }
  int seg(const MSEGStorage *ms) const { return std::max(0, std::min(sel, count(ms) - 1)); }
  static float total(const MSEGStorage *ms) { return ms->totalDuration > 0 ? ms->totalDuration : 1.f; }
  static float pointTime(const MSEGStorage *ms, int i) {
    return i >= count(ms) ? total(ms) : ms->segmentStart[i];
  }
  static float pointValue(const MSEGStorage *ms, int i) {
    int n = count(ms);
    if (n <= 0) return 0.f;
    if (i < n) return ms->segments[i].v0;
    return locked(ms) ? ms->segments[0].v0 : ms->segments[n - 1].nv1;
  }
  float value(const MSEGStorage *ms) const { return pointValue(ms, sel); }
  void setValue(MSEGStorage *ms, float v) {
    int n = count(ms);
    if (n <= 0) return;
    v = std::max(-1.f, std::min(1.f, v));
    if (sel >= n) {
      if (locked(ms)) ms->segments[0].v0 = v;
      else ms->segments[n - 1].nv1 = v;
    } else {
      ms->segments[sel].v0 = v;
      if (sel > 0) ms->segments[sel - 1].nv1 = v;
    }
    Surge::MSEG::rebuildCache(ms);
  }

  // TIME: 0..1 (see the top of this file)
  int partner(const MSEGStorage *ms) const {
    int s = seg(ms), n = count(ms);
    return n < 2 ? -1 : s + 1 < n ? s + 1 : s - 1;
  }
  float time(const MSEGStorage *ms) const {
    if (count(ms) <= 0) return 0.f;
    int s = seg(ms);
    float d = ms->segments[s].duration;
    if (ms->editMode == MSEGStorage::LFO) {
      int p = partner(ms);
      if (p < 0) return 1.f;
      float span = d + ms->segments[p].duration;
      return span > 0 ? d / span : 0.f;
    }
    return sqrtf(std::max(0.f, std::min(1.f, d / kEnvMax)));
  }
  void setTime(MSEGStorage *ms, float v) {
    if (count(ms) <= 0) return;
    v = std::max(0.f, std::min(1.f, v));
    int s = seg(ms);
    if (ms->editMode == MSEGStorage::LFO) {
      int p = partner(ms);
      if (p < 0) return;
      float span = ms->segments[s].duration + ms->segments[p].duration;
      float d = std::max(kMinDur, std::min(span - kMinDur, v * span));
      ms->segments[s].duration = d;
      ms->segments[p].duration = span - d;
    } else {
      ms->segments[s].duration = std::max(kMinDur, v * v * kEnvMax);
    }
    Surge::MSEG::rebuildCache(ms);
  }
  // "25 %" of the cycle (LFO mode), "0.250" cycles (Envelope mode)
  void timeText(const MSEGStorage *ms, char *buf, int len) const {
    if (count(ms) <= 0) {
      snprintf(buf, len, "-");
      return;
    }
    float d = ms->segments[seg(ms)].duration;
    if (ms->editMode == MSEGStorage::LFO) snprintf(buf, len, "%.1f %%", 100.f * d / total(ms));
    else snprintf(buf, len, "%.3f", d);
  }
  float bend(const MSEGStorage *ms) const { return count(ms) > 0 ? ms->segments[seg(ms)].cpv : 0.f; }
  void setBend(MSEGStorage *ms, float v) {
    if (count(ms) <= 0) return;
    ms->segments[seg(ms)].cpv = std::max(-1.f, std::min(1.f, v));
    Surge::MSEG::rebuildCache(ms);
  }
  static constexpr int kTypes[] = MSEG_TYPE_VALUES;   // CURVE's options: Surge's segment types
  static const int *typeValues() { return kTypes; }
  static int typeCount() { return (int)(sizeof kTypes / sizeof kTypes[0]); }
  int type(const MSEGStorage *ms) const {
    if (count(ms) <= 0) return 0;
    for (int j = 0; j < typeCount(); ++j)
      if (typeValues()[j] == (int)ms->segments[seg(ms)].type) return j;
    return 0;
  }
  void setType(MSEGStorage *ms, int j) {
    if (count(ms) <= 0) return;
    auto &sg = ms->segments[seg(ms)];
    auto t = (MSEGStorage::segment::Type)typeValues()[std::max(0, std::min(j, typeCount() - 1))];
    if (t == sg.type) return;
    sg.type = t;
    Surge::MSEG::resetControlPoint(ms, seg(ms));   // (a Bezier's control point is a value, the others' a bend)
    Surge::MSEG::rebuildCache(ms);
  }

  // the value Surge plays at time t, once through
  static float at(MSEGStorage *ms, float t, float deform) {
    Surge::MSEG::EvaluatorState es;
    es.seed(1);
    return Surge::MSEG::valueAt((int)t, t - (int)t, deform, ms, &es, true);
  }
  // ADD: false when the MSEG is full
  bool add(MSEGStorage *ms, float deform) {
    int n = count(ms);
    if (n <= 0 || n >= max_msegs) return false;
    int s = seg(ms);
    float t = ms->segmentStart[s] + ms->segments[s].duration * 0.5f;
    float v = at(ms, t, deform);
    Surge::MSEG::splitSegment(ms, t, v);
    Surge::MSEG::rebuildCache(ms);
    sel = s + 1;
    return true;
  }
  // DELETE: false for the first point (or a single segment's end)
  bool del(MSEGStorage *ms) {
    int n = count(ms);
    if (sel <= 0 || n < 2) return false;
    if (sel >= n) Surge::MSEG::deleteSegment(ms, n - 1);
    else Surge::MSEG::unsplitSegment(ms, ms->segmentStart[sel]);
    Surge::MSEG::rebuildCache(ms);
    sel = std::min(sel, count(ms));
    return true;
  }
  void step(const MSEGStorage *ms, int d) { sel = std::max(0, std::min(sel + d, count(ms))); }

  // a tap on strip k (0..kPads-1): the point nearest its middle; when that is selected already, the next one in the strip
  void tap(const MSEGStorage *ms, int k) {
    int n = count(ms);
    if (n <= 0) return;
    float T = total(ms), lo = T * k / kPads, hi = T * (k + 1) / kPads, mid = (lo + hi) * 0.5f;
    int best = 0;
    for (int i = 1; i <= n; ++i)
      if (fabsf(pointTime(ms, i) - mid) < fabsf(pointTime(ms, best) - mid)) best = i;
    if (best == sel) {                          // again: the next point in the strip, round to its first
      if (sel + 1 <= n && pointTime(ms, sel + 1) <= hi) {
        sel = sel + 1;
        return;
      }
      for (int i = 0; i < sel; ++i)
        if (pointTime(ms, i) >= lo) {
          sel = i;
          return;
        }
    }
    sel = best;
  }

  // ---- the curve ----
  static uint64_t mix(uint64_t h, uint64_t v) { return (h ^ v) * 1099511628211ull; }
  static uint64_t bits(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
  }
  uint64_t key(const MSEGStorage *ms, float deform) const {
    uint64_t h = 1469598103934665603ull;
    h = mix(h, count(ms)), h = mix(h, sel), h = mix(h, ms->endpointMode), h = mix(h, ms->editMode);
    h = mix(h, bits(deform));
    for (int i = 0; i < count(ms); ++i) {
      auto &s = ms->segments[i];
      h = mix(h, s.type), h = mix(h, bits(s.duration)), h = mix(h, bits(s.v0)), h = mix(h, bits(s.nv1));
      h = mix(h, bits(s.cpv)), h = mix(h, bits(s.cpduration)), h = mix(h, s.useDeform), h = mix(h, s.invertDeform);
    }
    return h | 1;
  }
  static int row(float v) {                     // 0 (top, +1) .. 2 * kBand - 1 (bottom, -1)
    int r = (int)lroundf((1.f - std::max(-1.f, std::min(1.f, v))) * 0.5f * (2 * kBand - 1));
    return std::max(0, std::min(2 * kBand - 1, r));
  }
  void draw(MSEGStorage *ms, float deform) {
    uint64_t k = key(ms, deform);
    if (k == drawn) return;
    drawn = k;
    clear(want);
    int n = count(ms);
    if (n <= 0) return;
    float T = total(ms);
    constexpr int kSub = 6;                     // samples per column
    Surge::MSEG::EvaluatorState es;
    es.seed(1);
    for (int c = 0; c < kCols; ++c) {
      float hi = -2.f, lo = 2.f;                // (sample 0 is the column before's last: the curve stays joined)
      for (int j = 0; j <= kSub; ++j) {
        double t = T * (c + (double)j / kSub) / kCols;
        if (t >= T) t = T * 0.99999;
        float v = Surge::MSEG::valueAt((int)t, (float)(t - (int)t), deform, ms, &es, true);
        hi = std::max(hi, v), lo = std::min(lo, v);
      }
      int top = row(hi), bot = row(lo);
      if (top < kBand) want[0][c] = (unsigned char)top, want[1][c] = (unsigned char)std::min(bot, kBand - 1);
      if (bot >= kBand) want[2][c] = (unsigned char)(std::max(top, kBand) - kBand), want[3][c] = (unsigned char)(bot - kBand);
    }
    for (int i = 0; i <= n; ++i) {
      int c = std::min(kCols - 1, (int)(pointTime(ms, i) / T * kCols));
      if (want[4][c] < 2) want[4][c] = i == sel ? 2 : 1;
    }
  }

  // the parameters' values: the curve as it is now (only the reports are paced: MPC reads the value it is told changed,
  // and a host reading them all, as MPC's STOP does, finds them settled the block after a change)
  bool owns(int i) const { return i >= P_MSUT_1 && i < P_MSM_1 + kCols; }
  int value(int i) const {
    for (int p = 0; p < kParts; ++p)
      if (i >= kPartFirst[p] && i < kPartFirst[p] + kCols) return want[p][i - kPartFirst[p]];
    return 0;
  }
  // mpc_engine_changed: the parameter of the next column part MPC doesn't show yet, while this block's budget lasts
  // (-1: none)
  int changed() {
    for (int tried = 0; budget > 0 && tried < kParts * kCols; ++tried) {
      int p = cursor / kCols, c = cursor % kCols;
      cursor = (cursor + 1) % (kParts * kCols);
      if (shown[p][c] == want[p][c]) continue;
      shown[p][c] = want[p][c];
      --budget;
      return kPartFirst[p] + c;
    }
    return -1;
  }
};

}  // namespace sxxl
