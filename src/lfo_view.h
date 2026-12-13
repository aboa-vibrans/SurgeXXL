// The LFO view: ENV / LFO's wave display. The selected LFO as it plays from a note on: a private copy of it
// (Surge's LFOModulationSource in display mode: its own Lua state for a formula, seeded noise) is run block by block
// from an attack, released after the gate time unless the EG's release is Forever, and each of the kCols columns keeps
// the lowest and highest output over its time. So a slow LFO shows its cycles, a fast one under a slow EG a band the
// EG's shape (a cycle under a few columns wide: each column spans a cycle, so the band is smooth). The time shown: the
// EG's delay, attack, hold and decay (decay only when it falls to a sustain under 100 %), then a pattern (2 cycles, the
// step sequence's loop, the MSEG; at least a quarter of the EG's time), then the release (unless Forever).
//
// Drawn as the OSC page's waveform (panel_art.wave_strips): per column its highest and lowest level of kLevels (1 px
// each, zero in the middle). Over it the EG's level times the amplitude as a line (panel_art.egline_strips: per column
// the rows from the column before's level to its own in the upper half, at most kSpan; mirrored below zero by the skin
// while the LFO is bipolar). The run is spread over host blocks (kSteps
// LFO blocks a host block, fewer for a formula: a Lua call each) and starts over when what it depends on changes
// (key()); changed() reports the columns MPC hasn't been told of, kPerBlock a block, as MsegEdit does.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <memory>

#include "SurgeStorage.h"
#include "dsp/modulators/LFOModulationSource.h"
#include "param_ids.h"

namespace sxxl {

struct LfoView {
  static constexpr int kCols = LV_COLS, kLevels = LV_LEVELS, kHalf = LV_LEVELS / 2, kSpan = LV_EG_SPAN, kParts = 3;
  static constexpr int kPerBlock = 16;          // columns reported per host block
  static constexpr int kSteps = 512, kStepsFormula = 48;   // LFO blocks run per host block
  static constexpr float kMaxSeconds = 12.f;
  static constexpr int kPartFirst[kParts] = {P_LVT_1, P_LVB_1, P_LVE_1};

  uint16_t want[kParts][kCols], shown[kParts][kCols];   // (the EG line's up to 1 + kHalf * kSpan)
  int cursor = 0, budget = 0;

  // the run: what it shows (key), how far it is
  std::unique_ptr<LFOModulationSource> src;
  pdata local[n_scene_params];
  uint64_t key = 0, drawn = 0;
  bool running = false, formula = false;
  int done = 0, total = 0, releaseAt = 0, spread = 0;
  float hi[kCols], lo[kCols], last = 0.f;
  float ehi[kCols], elo[kCols], lastE = 0.f, magn = 1.f;
  bool mirror = true, mirrorWant = true, mirrorShown = true;   // the EG line under zero too (lv_mirror)   // the EG line: its level (times the amplitude) per column

  LfoView() {
    clear(want), clear(shown);
    memset(local, 0, sizeof local);
  }
  static void clear(uint16_t a[kParts][kCols]) {
    for (int c = 0; c < kCols; ++c) a[0][c] = a[1][c] = kHalf - 1, a[2][c] = 0;   // a flat zero line, no EG
  }

  // ---- what the picture depends on ----
  static uint64_t mix(uint64_t h, uint64_t v) { return (h ^ v) * 1099511628211ull; }
  static uint64_t bits(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
  }
  static int params(LFOStorage *l, Parameter **p) {   // the LFO's parameters the run reads
    Parameter *q[] = {&l->rate, &l->shape, &l->start_phase, &l->magnitude, &l->deform, &l->trigmode, &l->unipolar,
                      &l->delay, &l->hold, &l->attack, &l->decay, &l->sustain, &l->release};
    for (int i = 0; i < 13; ++i) p[i] = q[i];
    return 13;
  }
  static uint64_t keyOf(SurgeStorage *st, int sc, int lf) {
    auto &P = st->getPatch();
    LFOStorage *l = &P.scene[sc].lfo[lf];
    uint64_t h = 1469598103934665603ull;
    h = mix(h, sc * 16 + lf + 1);
    Parameter *p[13];
    int n = params(l, p);
    for (int i = 0; i < n; ++i)
      h = mix(mix(mix(h, bits(p[i]->val.f)), p[i]->temposync), p[i]->deform_type);
    if (l->rate.temposync) h = mix(h, bits(st->temposyncratio));
    switch (l->shape.val.i) {
      case lt_stepseq: {
        auto &q = P.stepsequences[sc][lf];
        for (int i = 0; i < n_stepseqsteps; ++i) h = mix(h, bits(q.steps[i]));
        h = mix(mix(mix(h, q.loop_start), q.loop_end), q.trigmask);
        break;
      }
      case lt_mseg: {
        auto &m = P.msegs[sc][lf];
        h = mix(mix(mix(h, m.n_activeSegments), m.loopMode), m.editMode);
        for (int i = 0; i < m.n_activeSegments; ++i) {
          auto &g = m.segments[i];
          h = mix(mix(mix(mix(mix(mix(h, g.type), bits(g.duration)), bits(g.v0)), bits(g.nv1)), bits(g.cpv)),
                  bits(g.cpduration));
        }
        break;
      }
      case lt_formula: h = mix(h, P.formulamods[sc][lf].formulaHash); break;
      default: break;
    }
    return h | 1;
  }

  // ---- the run ----
  static float envSeconds(const Parameter &p) { return p.val.f <= p.val_min.f ? 0.f : powf(2.f, p.val.f); }
  void start(SurgeStorage *st, int sc, int lf, uint64_t k) {
    auto &P = st->getPatch();
    LFOStorage *l = &P.scene[sc].lfo[lf];
    Parameter *p[13];
    int n = params(l, p);
    for (int i = 0; i < n; ++i) local[p[i]->param_id_in_scene] = p[i]->val;
    if (!src) src = std::make_unique<LFOModulationSource>();
    src->assign(st, l, local, nullptr, &P.stepsequences[sc][lf], &P.msegs[sc][lf], &P.formulamods[sc][lf], true);
    // the time: the EG to its sustain, at least a pattern, then the release
    int shape = l->shape.val.i;
    float hz = powf(2.f, l->rate.val.f) * (l->rate.temposync ? st->temposyncratio : 1.f);
    float cycle = 1.f / std::max(hz, 1e-3f), cycles = 2.f;
    if (shape == lt_stepseq) {
      auto &q = P.stepsequences[sc][lf];
      cycles = q.loop_end >= q.loop_start ? q.loop_end - q.loop_start + 1 : n_stepseqsteps;
    } else if (shape == lt_mseg) {
      cycles = std::max(1.f, P.msegs[sc][lf].totalDuration);
    } else if (shape == lt_envelope) {
      cycles = 0.f;
    }
    float env = envSeconds(l->delay) + envSeconds(l->attack) + envSeconds(l->hold) +
                (l->sustain.val.f < 0.999f ? envSeconds(l->decay) : 0.f);
    float gate = env + std::max(cycles * cycle, 0.25f * env);   // (a pattern after the EG has settled)
    if (gate <= 0.f) gate = 0.5f;
    gate = std::min(gate, kMaxSeconds);
    bool forever = l->release.val.f >= l->release.val_max.f;
    float rel = forever ? 0.f : std::min(envSeconds(l->release), std::max(gate, 0.25f));
    float T = std::min(gate + rel, kMaxSeconds);
    float perBlock = (float)BLOCK_SIZE / std::max(1.f, st->samplerate);
    total = std::max(2 * kCols, (int)ceilf(T / perBlock));
    releaseAt = forever ? -1 : (int)(total * gate / T);
    formula = shape == lt_formula;
    // a cycle shorter than a few columns can't be drawn: each column then spans a cycle (a band the EG's shape)
    float colSeconds = T / kCols;
    spread = cycles > 0.f && cycle < 4.f * colSeconds ? (int)ceilf(0.5f * cycle / colSeconds) : 0;
    for (int c = 0; c < kCols; ++c) hi[c] = ehi[c] = -2.f, lo[c] = elo[c] = 2.f;
    magn = std::min(1.f, fabsf(l->magnitude.get_extended(l->magnitude.val.f)));
    mirror = !l->unipolar.val.b && shape != lt_envelope;
    done = 0, key = k, running = true;
    src->attack();
    src->process_block();                       // (the first block: the value the column 0 starts from)
    last = src->get_output(0);
    lastE = src->env_val * magn;
  }
  void step(int blocks) {
    for (; running && blocks > 0; --blocks) {
      if (done == releaseAt) src->release();
      src->process_block();
      float v = src->get_output(0), e = std::max(0.f, src->env_val) * magn;
      int c = (int)((int64_t)done * kCols / total);
      int c2 = (int)((int64_t)(done + 1) * kCols / total);
      for (int cc = c; cc <= std::min(c2, kCols - 1); ++cc) {   // (joined to the value before: no gaps)
        hi[cc] = std::max(hi[cc], std::max(v, last));
        lo[cc] = std::min(lo[cc], std::min(v, last));
        ehi[cc] = std::max(ehi[cc], std::max(e, lastE));
        elo[cc] = std::min(elo[cc], std::min(e, lastE));
      }
      last = v, lastE = e;
      if (++done >= total) finish();
    }
  }
  static int level(float v) {                   // 0 (-1) .. kLevels - 1 (+1)
    int k = (int)lroundf((std::max(-1.f, std::min(1.f, v)) + 1.f) * 0.5f * (kLevels - 1));
    return std::max(0, std::min(kLevels - 1, k));
  }
  void finish() {
    running = false, drawn = key, mirrorWant = mirror;
    clear(want);
    if (spread > 0) {                           // (each column over the columns a cycle wide round it)
      float h2[kCols], l2[kCols];
      for (int c = 0; c < kCols; ++c) {
        h2[c] = -2.f, l2[c] = 2.f;
        for (int d = std::max(0, c - spread); d <= std::min(kCols - 1, c + spread); ++d)
          h2[c] = std::max(h2[c], hi[d]), l2[c] = std::min(l2[c], lo[d]);
      }
      std::copy(h2, h2 + kCols, hi), std::copy(l2, l2 + kCols, lo);
    }
    for (int c = 0; c < kCols; ++c) {
      if (hi[c] < lo[c]) continue;
      want[0][c] = (uint16_t)level(hi[c]), want[1][c] = (uint16_t)level(lo[c]);
      // the EG line: rows (from the top) in the upper half, the top one and how many down from it
      int top = std::min(kHalf - 1, kLevels - 1 - level(ehi[c])), bot = std::min(kHalf - 1, kLevels - 1 - level(elo[c]));
      int n = std::max(1, std::min(kSpan, bot - top + 1));
      want[2][c] = (uint16_t)(1 + top * kSpan + (n - 1));
    }
  }
  // a host block: start over if the LFO changed, else go on with the run; then this block's report budget
  void tick(SurgeStorage *st, int sc, int lf, bool check) {
    budget = kPerBlock;
    if (check) {
      uint64_t k = keyOf(st, sc, lf);
      if (k != (running ? key : drawn)) start(st, sc, lf, k);
    }
    if (running) step(formula ? kStepsFormula : kSteps);
  }

  // ---- the parameters (as MsegEdit's: the value is the picture now; only the reports are paced) ----
  bool owns(int i) const { return (i >= P_LVT_1 && i < P_LVE_1 + kCols) || i == P_LV_MIRROR; }
  int value(int i) const {
    if (i == P_LV_MIRROR) return mirrorWant;
    for (int p = 0; p < kParts; ++p)
      if (i >= kPartFirst[p] && i < kPartFirst[p] + kCols) return want[p][i - kPartFirst[p]];
    return 0;
  }
  int changed() {
    if (budget > 0 && mirrorShown != mirrorWant) return mirrorShown = mirrorWant, --budget, P_LV_MIRROR;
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
