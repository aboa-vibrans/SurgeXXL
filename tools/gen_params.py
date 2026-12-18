#!/usr/bin/env python3
"""The single source of SurgeXXL's parameter list: writes params.json (for mpc-vst-plugins' gen_vst.py),
src/param_table.inc (how the engine binds each key to Surge) and src/param_ids.h (P_<KEY> index constants).

    python3 tools/gen_params.py

MPC stores automation and saved values by parameter INDEX, so this list is append-only: never reorder, rename a key or
remove a parameter that has shipped, and never change the number of options of a shipped option list.

Most controls are Surge's own parameters for what the pages are showing: the edited scene (A/B, Surge's own "Active
Scene"), the selected oscillator, LFO and FX slot. Their option lists and labels come from Surge itself
(tools/surge_facts.json, dumped from the vendored engine by test/dump_facts.cpp), so a value means here what it means
in Surge XT. Binding patterns (src/engine.cpp, resolve()):
    %s  the edited scene's letter (a/b)      %o  the selected oscillator (1-3)
    %l  the selected LFO's Surge index (0-2 voice LFOs 1-3, 6-8 scene LFOs 1-3)
    %x  the selected FX slot's Surge storage number (fx1..fx16, in Surge's slot order)
"""
import io
import json
import os

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FACTS = json.load(open(os.path.join(ROOT, "tools", "surge_facts.json")))
SURGE = {p["storage"]: p for p in FACTS["scene"] + FACTS["global"] if "storage" in p}

# FX types SurgeXXL leaves out: Spring Reverb (Surge's own CMake flags it as not working in 32-bit Linux builds). A
# patch that uses it loads with that slot off. Surge's own type numbers (fx_type_names in SurgeStorage.h).
REMOVED_FX = {"Spring Reverb": 27}
FX_TYPES = [(i, t["name"]) for i, t in enumerate(FACTS["fx_types"]) if i not in REMOVED_FX.values()]
FX_SLOT_NAMES = ["A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4", "S1", "S2", "S3", "S4", "G1", "G2", "G3", "G4"]
LFO_NAMES = ["LFO %d" % i for i in range(1, 7)] + ["S-LFO %d" % i for i in range(1, 7)]   # Surge's lfo0-11
MIX_CHANNELS = [("o1", "Osc 1"), ("o2", "Osc 2"), ("o3", "Osc 3"), ("r12", "Ring 1x2"), ("r23", "Ring 2x3"),
                ("noise", "Noise")]
MIX_SURGE = {"o1": "o1", "o2": "o2", "o3": "o3", "r12": "ring12", "r23": "ring23", "noise": "noise"}
PLAY_MODES = ["Poly", "Mono", "Mono ST", "Mono FP", "Mono ST+FP", "Latch"]   # Surge's 6, short for the buttons
MOD_SOURCES = FACTS["mod_sources"][1:]          # Surge's modsources after "Off" (index = Surge's number - 1)
# the two longest, shortened so the MOD page's SOURCE field can show every name whole at a readable size
MOD_SOURCES = [{"Polyphonic Aftertouch": "Poly Aftertouch", "Channel Aftertouch": "Ch. Aftertouch"}.get(n, n)
               for n in MOD_SOURCES]


def factory_patches():
    data = os.path.join(ROOT, "third_party", "surge", "resources", "data")
    n = 0
    for top in ("patches_factory", "patches_3rdparty"):
        for _, _, files in os.walk(os.path.join(data, top)):
            n += sum(1 for f in files if f.lower().endswith(".fxp"))
    return n


# The browse lists' ranges: exactly the shipped patches and wavetables, so every value of the knob is a real entry
# (mpc-vst-plugins' stepping of a long list assumes that). The user's own come FIRST in the browse order
# (src/engine.cpp), so the knob always reaches them; with user files added, the last shipped entries are reached with
# the < > / FOLDER / CAT buttons.
MAX_PATCHES = None
MAX_WT = None


def wt_pictures():
    """the factory and third-party wavetables that get a picture (tools/wt_art.py draws them in this order)"""
    data = os.path.join(ROOT, "third_party", "surge", "resources", "data")
    out = []
    for top in ("wavetables", "wavetables_3rdparty"):
        for d, _, files in os.walk(os.path.join(data, top)):
            for f in files:
                if f.lower().endswith((".wt", ".wav")):
                    out.append(os.path.relpath(os.path.join(d, f), data).replace(os.sep, "/"))
    return sorted(out, key=lambda s: s.lower())


def surge(storage):
    p = SURGE[storage]
    return p


def cont(key, name, pattern, **kw):
    """a continuous Surge parameter, 0..1 as Surge's own normalised value; the value text is Surge's"""
    p = {"key": key, "name": name, "min": 0.0, "max": 1.0, "default": 0.0, "dynamic_display": True,
         "bind": ["cont", pattern]}
    p.update(kw)
    return p


def opt(key, name, pattern, labels=None, values=None, **kw):
    """a Surge int parameter as an option list: option i sets Surge's value values[i]"""
    sp = surge(pattern.replace("%s", "a").replace("%o", "1").replace("%l", "0").replace("%x", "1"))
    if values is None:
        values = list(range(sp["min"], sp["max"] + 1))
    if labels is None:
        labels = [sp["opts"][v - sp["min"]] for v in values]
    assert len(labels) == len(values)
    p = {"key": key, "name": name, "options": labels, "default": values.index(sp["def"]) if sp["def"] in values else 0,
         "bind": ["int", pattern, values]}
    p.update(kw)
    return p


def onoff(key, name, pattern, **kw):
    p = {"key": key, "name": name, "options": ["Off", "On"], "default": 0, "bind": ["bool", pattern]}
    p.update(kw)
    return p


def intrange(key, name, pattern, lo, hi, **kw):
    """a Surge int parameter as a whole number lo..hi (the value text is Surge's)"""
    p = {"key": key, "name": name, "min": lo, "max": hi, "default": lo, "display": "int", "dynamic_display": True,
         "bind": ["intr", pattern]}
    p.update(kw)
    return p


def eng_opts(key, name, options, default=0, **kw):
    p = {"key": key, "name": name, "options": options, "default": default, "bind": ["engine"]}
    p.update(kw)
    return p


# reset=False: a double tap on the control keeps MPC's value overlay instead of setting it back to its default (vst.json
# "double_tap"): for a position in a list (a wavetable, a patch, a routing), where a default means nothing
def eng_num(key, name, lo, hi, default, **kw):
    p = {"key": key, "name": name, "min": lo, "max": hi, "default": default, "dynamic_display": True,
         "bind": ["engine"]}
    p.update(kw)
    return p


def trigger(key, name):
    return {"key": key, "name": name, "min": 0.0, "max": 1.0, "momentary": True, "type": "trigger", "default": 0.0,
            "bind": ["engine"]}


# Pick mode's buttons and lists are steps of MPC's UNDO history (src/engine.cpp, undoableSet). UNDO sets a parameter back
# to what MPC read before the tap, and sends nothing if that is what it reads now (a Force, 2026-12-02), so after a tap
# the engine reports each at the other of two rests (UNDO_REST): a trigger 0 or 0.25, a list or mod_pick option 0 or
# its last ("Rest", no cell or plate). These triggers are the engine's to report (not momentary: the wrapper would put
# them back to 0).
UNDO_REST = 0.25
# Three rests, in turn (src/engine.cpp, Undo): with two, after two taps of the same parameter MPC's UNDO of the first and
# its REDO of the second sent the same value (a REDO sends the rest reported after the tap, not the tap's value: the
# virtual Live III, 2026-12-08). A trigger's are 0, UNDO_REST and UNDO_REST2 (all below 0.5: no tap); a list's and
# mod_pick's option 0 and their last two (REST_OPTS: no cell, no plate).
UNDO_REST2 = 0.4
REST_OPTS = ["Rest", "Rest 2"]


def pick_trigger(key, name):
    p = trigger(key, name)
    p["momentary"] = False
    return p


def readout(key, name):
    return {"key": key, "name": name, "min": 0.0, "max": 1.0, "default": 0.0, "display": "string", "type": "readout",
            "bind": ["engine"]}


P = []
# ---- 0.1.0 -----------------------------------------------------------------------------------------------------------
# what the pages show
P += [
    opt("scene", "Edit Scene", "scene_active", ["A", "B"]),
    eng_opts("osc_sel", "Oscillator", ["1", "2", "3"]),
    eng_opts("lfo_sel", "LFO", LFO_NAMES),
    eng_opts("fx_sel", "FX Slot", FX_SLOT_NAMES),
]
# STEP SEQ (the selected LFO's step sequencer)
P += [eng_num("seq_%d" % (i + 1), "Step %d" % (i + 1), -1.0, 1.0, 0.0) for i in range(16)]
P += [eng_num("seq_start", "Loop Start", 1, 16, 1, display="int"), eng_num("seq_end", "Loop End", 1, 16, 16,
                                                                            display="int")]
# OSC
P += [opt("osc_type", "Osc Type", "%s_osc%o_type")]
P += [cont("osc_p%d" % (i + 1), "Osc Param %d" % (i + 1), "%%s_osc%%o_param%d" % i) for i in range(7)]
P += [
    opt("osc_octave", "Osc Octave", "%s_osc%o_octave", ["-3", "-2", "-1", "0", "+1", "+2", "+3"]),
    cont("osc_pitch", "Osc Pitch", "%s_osc%o_pitch"),
    onoff("osc_keytrack", "Osc Keytrack", "%s_osc%o_keytrack"),
    onoff("osc_retrig", "Osc Retrigger", "%s_osc%o_retrigger"),
    eng_num("wt", "Wavetable", 0, len(wt_pictures()) - 1, 0, display="int", nudge_pct=10, poll=False, reset=False),
    trigger("wt_prev", "Wavetable Prev"), trigger("wt_next", "Wavetable Next"),
    trigger("wt_cat_prev", "WT Folder Prev"), trigger("wt_cat_next", "WT Folder Next"),
    trigger("wt_rescan", "WT Rescan"),
    readout("wt_name", "Wavetable Name"), readout("wt_folder", "Wavetable Folder"),
    eng_num("wt_pic", "Wavetable Picture", 0, len(wt_pictures()), 0, display="int", poll=False),
]
# MIXER
P += [cont("mix_%s" % k, "%s Level" % n, "%%s_level_%s" % MIX_SURGE[k]) for k, n in MIX_CHANNELS]
P += [cont("mix_pfg", "Pre-Filter Gain", "%s_level_pfg")]
P += [onoff("mute_%s" % k, "%s Mute" % n, "%%s_mute_%s" % MIX_SURGE[k]) for k, n in MIX_CHANNELS]
P += [onoff("solo_%s" % k, "%s Solo" % n, "%%s_solo_%s" % MIX_SURGE[k]) for k, n in MIX_CHANNELS]
P += [opt("route_%s" % k, "%s Route" % n, "%%s_route_%s" % MIX_SURGE[k], ["F1", "BOTH", "F2"]) for k, n in MIX_CHANNELS]
P += [
    opt("fm_routing", "FM Routing", "%s_fm_switch"),
    cont("fm_depth", "FM Depth", "%s_fm_depth"),
    cont("noise_color", "Noise Color", "%s_noisecol"),
    cont("osc_drift", "Osc Drift", "%s_drift"),
    cont("sc_volume", "Scene Volume", "%s_volume"),
    cont("sc_pan", "Scene Pan", "%s_pan"),
    cont("sc_width", "Scene Width", "%s_pan2"),
]
# FILTER
P += [opt("fb_config", "Filter Config", "%s_fb_config")]
for n in (1, 2):
    P += [
        opt("f%d_type" % n, "Filter %d Type" % n, "%%s_filter%d_type" % n),
        intrange("f%d_subtype" % n, "Filter %d Subtype" % n, "%%s_filter%d_subtype" % n, 0, 7),
        cont("f%d_cutoff" % n, "Filter %d Cutoff" % n, "%%s_filter%d_cutoff" % n),
        cont("f%d_res" % n, "Filter %d Resonance" % n, "%%s_filter%d_resonance" % n),
        cont("f%d_env" % n, "Filter %d FEG Amount" % n, "%%s_filter%d_envmod" % n),
        cont("f%d_ktrk" % n, "Filter %d Keytrack" % n, "%%s_filter%d_keytrack" % n),
    ]
P += [
    onoff("f2_offset", "Filter 2 Offset Mode", "%s_f2_cf_is_offset"),
    onoff("f2_linkres", "Link Resonance", "%s_f2_link_resonance"),
    cont("feedback", "Feedback", "%s_feedback"),
    cont("f_balance", "Filter Balance", "%s_f_balance"),
    cont("highpass", "Highpass", "%s_lowcut"),
    opt("ws_type", "Waveshaper Type", "%s_ws_type"),
    cont("ws_drive", "Waveshaper Drive", "%s_ws_drive"),
]
# ENVELOPES (Surge: env1 = Amp EG, env2 = Filter EG)
for pre, n, nm in (("aeg", 1, "Amp EG"), ("feg", 2, "Filter EG")):
    P += [
        cont("%s_a" % pre, "%s Attack" % nm, "%%s_env%d_attack" % n),
        cont("%s_d" % pre, "%s Decay" % nm, "%%s_env%d_decay" % n),
        cont("%s_s" % pre, "%s Sustain" % nm, "%%s_env%d_sustain" % n),
        cont("%s_r" % pre, "%s Release" % nm, "%%s_env%d_release" % n),
        opt("%s_ash" % pre, "%s Attack Shape" % nm, "%%s_env%d_attack_shape" % n),
        opt("%s_dsh" % pre, "%s Decay Shape" % nm, "%%s_env%d_decay_shape" % n),
        opt("%s_rsh" % pre, "%s Release Shape" % nm, "%%s_env%d_release_shape" % n),
        opt("%s_mode" % pre, "%s Mode" % nm, "%%s_env%d_mode" % n),
    ]
# LFO (the selected one)
P += [
    opt("lfo_shape", "LFO Shape", "%s_lfo%l_shape", ["Sine", "Triangle", "Square", "Sawtooth", "Noise", "S&H",
                                                     "Envelope", "Step Seq", "MSEG", "Formula"]),
    cont("lfo_rate", "LFO Rate", "%s_lfo%l_rate"),
    cont("lfo_phase", "LFO Phase", "%s_lfo%l_phase"),
    cont("lfo_amp", "LFO Amplitude", "%s_lfo%l_magnitude"),
    cont("lfo_deform", "LFO Deform", "%s_lfo%l_deform"),
    opt("lfo_trig", "LFO Trigger", "%s_lfo%l_trigmode"),
    onoff("lfo_uni", "LFO Unipolar", "%s_lfo%l_unipolar"),
    cont("lfo_delay", "LFO EG Delay", "%s_lfo%l_delay"),
    cont("lfo_attack", "LFO EG Attack", "%s_lfo%l_attack"),
    cont("lfo_hold", "LFO EG Hold", "%s_lfo%l_hold"),
    cont("lfo_decay", "LFO EG Decay", "%s_lfo%l_decay"),
    cont("lfo_sustain", "LFO EG Sustain", "%s_lfo%l_sustain"),
    cont("lfo_release", "LFO EG Release", "%s_lfo%l_release"),
]
# MOD (the edited scene's modulation routings, and the global ones)
P += [
    eng_num("mod_slot", "Mod Slot", 1, 64, 1, display="int", reset=False),
    eng_opts("mod_src", "Mod Source", MOD_SOURCES, 0),
    eng_num("mod_depth", "Mod Depth", -1.0, 1.0, 0.0),
    trigger("mod_learn", "Mod Learn"), pick_trigger("mod_clear", "Mod Clear"),
    readout("mod_target", "Mod Target"), readout("mod_info", "Mod Info"),
]
# FX (the selected slot)
P += [
    {"key": "fx_type", "name": "FX Type", "options": [n for _, n in FX_TYPES], "default": 0,
     "bind": ["int", "fx%x_type", [i for i, _ in FX_TYPES]]},
]
P += [cont("fx_p%d" % (i + 1), "FX Param %d" % (i + 1), "fx%%x_p%d" % i) for i in range(12)]
P += [eng_opts("fx_on", "FX On", ["Off", "On"], 1)]
P += [cont("send_%d" % (i + 1), "Send %d" % (i + 1), "%%s_send_fx_%d" % (i + 1)) for i in range(4)]
P += [cont("ret_%d" % (i + 1), "Return %d" % (i + 1), "volume_FX%d" % (i + 1)) for i in range(4)]
P += [opt("fx_bypass", "FX Chain", "fx_bypass", ["All FX", "No Send", "No Send/Glb", "All Off"])]
# PATCH / VOICE
P += [
    eng_num("patch", "Patch", 0, factory_patches() - 1, 0, display="int", nudge_pct=10, poll=False, reset=False),
    trigger("patch_prev", "Patch Prev"), trigger("patch_next", "Patch Next"),
    trigger("cat_prev", "Category Prev"), trigger("cat_next", "Category Next"),
    trigger("patch_load", "Load Patch"), trigger("patch_save", "Save Patch"),
    readout("patch_name", "Loaded Patch"), readout("patch_browse", "Browse"), readout("patch_cat", "Category"),
    opt("play_mode", "Play Mode", "%s_polymode", PLAY_MODES),
    intrange("poly_limit", "Poly Limit", "polylimit", 2, 32, default=16, qlink_ticks=1),
    cont("portamento", "Portamento", "%s_portamento"),
    intrange("bend_up", "Bend Up", "%s_pbrange_up", 0, 24, default=2),
    intrange("bend_dn", "Bend Down", "%s_pbrange_dn", 0, 24, default=2),
    opt("scene_mode", "Scene Mode", "scenemode"),
    intrange("split_key", "Split Point", "splitkey", 0, 127, default=60),
    cont("volume", "Volume", "volume"),
    trigger("panic", "Panic"),
]
# MACROS (Surge's 8 macro controls, with the patch's own names)
P += [eng_num("macro_%d" % (i + 1), "Macro %d" % (i + 1), 0.0, 1.0, 0.0) for i in range(8)]
P += [readout("macro_%d_name" % (i + 1), "Macro %d Name" % (i + 1)) for i in range(8)]
# ---- 0.3.0 -----------------------------------------------------------------------------------------------------------
# The OSC page's live waveform: one cycle of the selected oscillator as WAVE_COLS columns. Each column is the highest
# (wf_N) and the lowest (wb_N) level the cycle reaches inside it, 0..WAVE_LEVELS-1 (the middle one is zero), which the
# engine sets and reports itself (mpc_engine_changed); panel_art draws a filmstrip for each of the two that every
# column shows, stacked. Display only: the engine ignores a host write.
WAVE_COLS, WAVE_LEVELS = 128, 109   # 109 levels of 1 px: a 109 px tall strip of 109 frames (11881 px)
P += [eng_num("wf_%d" % (i + 1), "Wave Top %d" % (i + 1), 0, WAVE_LEVELS - 1, (WAVE_LEVELS - 1) // 2, display="int",
              poll=False) for i in range(WAVE_COLS)]
P += [eng_num("wb_%d" % (i + 1), "Wave Bottom %d" % (i + 1), 0, WAVE_LEVELS - 1, (WAVE_LEVELS - 1) // 2,
              display="int", poll=False) for i in range(WAVE_COLS)]
# a tap on the waveform steps its speed (OFF and the sweep's paces); the line under it shows the speed and the plugin's
# own timing (its peak share of an audio block, late blocks), counted from the tap
P += [trigger("wave_tap", "Wave Speed"), readout("wave_info", "Wave Info")]
# Value pop-overs: MPC cuts a value text too wide for its box ("Inharmo..."), so after the host sets one of these to a
# value MPC would cut, the whole text pops up over the value row for a second (src/engine.cpp, Value pop-overs). Which
# one is up (0: none, n: POP_KEYS[n - 1]): the engine sets and reports it itself (mpc_engine_changed); the skin shows
# pop-over n while it is at n (IndexedEnabling). Display only: a host write is ignored. POP_KEYS: every control whose
# value text is Surge's own words (the survey of all pages, 2026-11-29: OSC, FILTER and FX; the others' numbers fit).
POP_KEYS = (["osc_p%d" % (i + 1) for i in range(7)] + ["f1_subtype", "f2_subtype"] +
            ["fx_p%d" % (i + 1) for i in range(12)])
P += [eng_opts("value_pop", "Value Pop-over", ["Off"] + POP_KEYS)]
# Modulation from any page (src/engine.cpp, Pick mode). Before 2026-12 (see mod_start_key below for what changed): the
# MOD triangle in a page's corner opened the source list (mod_pick_src, a popup); picking a source turns pick mode on (mod_mode, which the engine sets and reports: it shows the
# prompt bar and a tap plate over every control that can be a target). The engine puts mod_pick_src back to its option 0
# (no source, no cell for it in the list) right after a pick, so no cell stays lit and a tap on any cell, the same source
# again too, is a change MPC sends. A tap on a plate sets mod_pick to that control's number (MOD_TARGETS[n - 1]): the
# routing from the source to it is made (or, made already, selected), and the bar's DEPTH (mod_depth) and CLEAR
# (mod_clear) act on it; the engine puts mod_pick back to 0 a moment later (the plate's lit image is the flash). CL.ALL
# (mod_clear_all) asks (mod_ask): THIS PAGE (mod_clear_here) removes the source's routings to what the page shows, ALL
# PAGES (mod_clear_every) all of them, CANCEL (mod_ask_cancel) neither. DONE (mod_done) ends pick mode. mod_sel: a routing
# is selected (DEPTH and CLEAR shown, else dimmed); mod_has: the source has a routing (CLEAR ALL shown, else dimmed).
# mm_<key>: what each target's mark shows (None; Mod: some routing targets it; Source: the picked source does; Can't:
# the picked source can't modulate it; Selected: the routing DEPTH and CLEAR act on). msrc_<n>: the mark on source n's
# cell in the open list (Off while no list is open; Other: it has routings, none on this page; Here: one on this page
# at least; the same three with "Pick": it is pick mode's source). All these the engine sets and reports; they are
# display only: a host write that isn't a tap is ignored.
MOD_TARGETS = [p["key"] for p in P if p["bind"][0] == "cont"]
# pick mode's plates: the modulation targets, then the PATCH page's macro knobs (2026-12-09: selected for LEARN, a CC
# learned to a macro; a source can't modulate a macro, so with one active their plates are veiled, Can't). mod_pick's
# options 1.. are PICK_TARGETS; the macros' marks mm_macro_<k> are appended (MOD_MARK_KEYS: every plate's mark).
MACRO_TARGETS = ["macro_%d" % (i + 1) for i in range(8)]
# then the scene selector (2026-12-16): LEARN only, as Surge's own MIDI learn of Active Scene (a CC under 64: A, else B);
# a source can't modulate it (veiled, Can't). Its plate is on PATCH's SCENE (not the corner A / B of every page, nor
# the pop-over's); its marks mm_scene and mcc_scene are appended at the end (params.lock).
SCENE_TARGETS = ["scene"]
# The scene's and the patch's parameters on PATCH's SCENE row (2026-12-16, appended at the end of P: params.lock): the
# scene's Octave and Pitch (Surge's scene transpose), VCA Gain and Velocity > VCA Gain (the Amp EG's output and how much
# a soft note lowers it), Keytrack Root Key (the key where keytrack is 0: filter keytrack, the Keytrack source), and
# Character (global: the Classic and other oscillators' tone, Warm / Neutral / Bright). Its continuous ones are
# modulation targets after the scene (SCENE_ROW_TARGETS; their marks appended too).
SCENE_ROW = [opt("scene_octave", "Scene Octave", "%s_octave", ["-3", "-2", "-1", "0", "+1", "+2", "+3"]),
             cont("scene_pitch", "Scene Pitch", "%s_pitch"),
             cont("vca_gain", "VCA Gain", "%s_vca_level"),
             cont("vca_vel", "Velocity > VCA Gain", "%s_vca_velsense"),
             intrange("ktrk_root", "Keytrack Root Key", "%s_ktrkroot", 0, 127, default=60),
             opt("character", "Character", "character")]
SCENE_ROW_TARGETS = [p["key"] for p in SCENE_ROW if p["bind"][0] == "cont"]
PICK_TARGETS = MOD_TARGETS + MACRO_TARGETS + SCENE_TARGETS + SCENE_ROW_TARGETS
# the source list's names: Surge's, short enough for its cells; its group headings in panel.py (MOD_LIST_GROUPS)
MOD_PICK_NAMES = (["Velocity", "Keytrack", "Poly AT", "Channel AT", "Pitch Bend", "Mod Wheel"] +
                  ["Macro %d" % (i + 1) for i in range(8)] + ["Amp EG", "Filter EG"] +
                  ["LFO %d" % (i + 1) for i in range(6)] + ["S-LFO %d" % (i + 1) for i in range(6)] +
                  ["Timbre", "Rel. Velocity", "Random Bi", "Random Uni", "Altern. Bi", "Altern. Uni", "Breath",
                   "Expression", "Sustain", "Lowest Key", "Highest Key", "Latest Key"])
assert len(MOD_PICK_NAMES) == len(MOD_SOURCES)
MARK_STATES = ["None", "Mod", "Source", "Can't", "Selected"]
SRC_MARK_STATES = ["Off", "Other", "Here", "Pick", "Pick Other", "Pick Here"]
P += [eng_opts("mod_pick_src", "Mod Pick Source", ["-"] + MOD_PICK_NAMES + REST_OPTS, 0),
      eng_opts("mod_mode", "Mod Pick Mode", ["Off", "On"]),
      eng_opts("mod_pick", "Mod Pick Target", ["None"] + PICK_TARGETS + REST_OPTS),
      pick_trigger("mod_done", "Mod Pick Done"),
      readout("mod_bar", "Mod Pick Prompt")]
P += [eng_opts("mm_%s" % k, "Mod Mark %s" % next(p["name"] for p in P if p["key"] == k), MARK_STATES)
      for k in MOD_TARGETS]
P += [eng_opts("mod_sel", "Mod Pick Selected", ["Off", "On"]),
      eng_opts("mod_has", "Mod Pick Has Routings", ["Off", "On"]),
      pick_trigger("mod_clear_all", "Mod Pick Clear All")]
P += [eng_opts("msrc_%d" % (i + 1), "Mod Source Mark %s" % n, SRC_MARK_STATES) for i, n in enumerate(MOD_PICK_NAMES)]
P += [eng_opts("mod_ask", "Mod Pick Clear Ask", ["Off", "On"]),
      pick_trigger("mod_clear_here", "Mod Pick Clear Page"), pick_trigger("mod_clear_every", "Mod Pick Clear Every"),
      pick_trigger("mod_ask_cancel", "Mod Pick Clear Cancel")]
# the page each target is on (panel.py checks it against the layout): the source list's "Here" marks
MOD_PAGE_PREFIX = [("osc_p", 0), ("mix_", 1), ("fm_", 1), ("noise_", 1), ("osc_drift", 1), ("sc_", 1), ("f1_", 2),
                   ("f2_", 2), ("feedback", 2), ("f_balance", 2), ("highpass", 2), ("ws_", 2), ("aeg_", 3), ("feg_", 3),
                   ("lfo_", 3), ("send_", 6), ("ret_", 6), ("fx_", 6), ("portamento", 7), ("volume", 7), ("macro_", 7),
                   ("scene", 7), ("vca_", 7)]
MOD_TARGET_PAGE = [next(t for pre, t in MOD_PAGE_PREFIX if k.startswith(pre)) for k in PICK_TARGETS]
# Every page with a target has the MOD triangle (panel.mod_corner) and its own source list: mod_pick_src on page 0 (OSC,
# the first), mod_pick_src_<t> on page t (appended later), so the engine knows the page a source was picked on. The
# page names (panel.py TABS, which checks them) go into CL.ALL's question.
MOD_PAGES = sorted(set(MOD_TARGET_PAGE))
MOD_PAGE_NAMES = ["OSC", "MIXER", "FILTER", "ENV/LFO", "STEP SEQ", "MOD", "FX", "PATCH"]


def mod_list_key(t):
    """page t's source list parameter"""
    return "mod_pick_src" if t == 0 else "mod_pick_src_%d" % t


P += [eng_opts(mod_list_key(t), "Mod Pick Source %s" % MOD_PAGE_NAMES[t].title(), ["-"] + MOD_PICK_NAMES + REST_OPTS, 0)
      for t in MOD_PAGES if t]
# The MOD page as a list of the edited scene's routings (src/engine.cpp, The MOD list), as the desktop Surge XT's
# modulation list: ML_ROWS rows at a time, sorted by target in the pages' order (src/engine.cpp mlSlots), then source.
# Per row r: ml_row_r (the row has a routing: its controls shown), ml_num_r (its number in the list), ml_src_r (its
# source: a popup of MOD_PICK_NAMES whose field shows the source; a pick re-routes it from that source, keeping target
# and depth; the value rests as a pick mode list's does, so each pick is a step of MPC's UNDO), ml_tgt_r (the target's
# name), ml_depth_r (depth and polarity, -1..1: a horizontal slider). ml_sel: the selected row (a tap on a target, or
# a touch of a row's controls), which CLEAR removes. ml_up / ml_down: a page of rows up / down; ml_pos what the rows
# show ("1-7 / 12"). NEW (mod_pick_src_5) is the MOD page's own source list: a pick starts
# pick mode, as from a page's MOD triangle, and its target is tapped on another page. CLEAR ALL (ml_clear_all) asks
# (ml_ask, the question in ml_info): YES (ml_yes) removes every routing in the list, CANCEL (ml_no) none. ml_info: what
# was done, or pick mode's prompt. The engine sets and reports all but the taps; a host write of the rest is ignored.
ML_ROWS = 7
MOD_LIST_PAGES = MOD_PAGES + [5]
P += [eng_opts(mod_list_key(5), "Mod New Source", ["-"] + MOD_PICK_NAMES + REST_OPTS, 0)]
MOD_LIST_KEYS = [mod_list_key(t) for t in MOD_LIST_PAGES]
for r in range(1, ML_ROWS + 1):
    P += [eng_opts("ml_row_%d" % r, "Mod List Row %d" % r, ["Off", "On"]),
          readout("ml_num_%d" % r, "Mod List Number %d" % r),
          eng_opts("ml_src_%d" % r, "Mod List Source %d" % r, ["-"] + MOD_PICK_NAMES + REST_OPTS, 0,
                   dynamic_display=True),
          readout("ml_tgt_%d" % r, "Mod List Target %d" % r),
          eng_num("ml_depth_%d" % r, "Mod List Depth %d" % r, -1.0, 1.0, 0.0)]
P += [eng_opts("ml_sel", "Mod List Selected", [str(r) for r in range(1, ML_ROWS + 1)]),
      trigger("ml_up", "Mod List Up"), trigger("ml_down", "Mod List Down"),
      readout("ml_pos", "Mod List Position"), readout("ml_info", "Mod List Info"),
      pick_trigger("ml_clear", "Mod List Clear"), pick_trigger("ml_clear_all", "Mod List Clear All"),
      eng_opts("ml_ask", "Mod List Clear Ask", ["Off", "On"]),
      pick_trigger("ml_yes", "Mod List Clear Yes"), pick_trigger("ml_no", "Mod List Clear Cancel")]
ML_SRC_KEYS = ["ml_src_%d" % r for r in range(1, ML_ROWS + 1)]
# the popups drawn as the MOD source list (panel_art: MOD_LIST's grid, its group headings, option 0 and Rest no cell)
GRID_LIST_KEYS = MOD_LIST_KEYS + ML_SRC_KEYS
# The VOICE / PATCH pop-over (src/engine.cpp, The pop-over), over every page from the triangle in its top left corner
# (vp_open, a tap opens or closes it; CLOSE: vp_close). Its sub-pages (vp_page, the tabs in its header): BROWSE, the
# patch browser, and VOICE, the scenes and play mode. vp_view (Closed, the sub-page shown, or Keys: the on-screen
# keyboard over BROWSE), vp_shown (open at all) and vp_back (REVERT can take the sound back) the engine sets and
# reports; the skin shows the pop-over's parts by them.
# The browser: three lists side by side, PB_ROWS rows each: SOURCE (All, Factory, User, the third-party authors), TYPE
# (All and the types the source has: the patch folders' names) and the patches of that source and type (and of the
# search text). Per list x in s, t, p: pb<x>_<r> the row's text, pb<x>_sel the row lit as selected (None: none shown;
# the engine's to report), pb<x>_up / pb<x>_dn a page of rows up / down. pb_pos: how many patches the list has.
PB_ROWS = 7
PB_ROWS_MAX = 9            # without the macro knobs (OPTIONS: pb_macros Off), two rows more (their params at the end)
PB_LISTS = ("s", "t", "p")
VP_VIEWS = ["Closed", "Browse", "Voice", "Keys", "Tables", "Mods", "Effects", "Tuning", "Settings"]   # Tables: the wavetable
# browser (WB_ below), the OSC page's; Mods: the modulator presets (MP_ below), from pick mode's PRESET; Effects: the FX
# presets (FP_ below), the FX page's; Tuning: the tuning browser (tuning below), PATCH's
P += [trigger("vp_open", "Voice Patch Pop-over"), trigger("vp_close", "Voice Patch Close"),
      eng_opts("vp_page", "Voice Patch Sub-page", VP_VIEWS[1:3]),
      eng_opts("vp_view", "Voice Patch View", VP_VIEWS),
      eng_opts("vp_shown", "Voice Patch Shown", ["Off", "On"]),
      eng_opts("vp_back", "Voice Patch Can Revert", ["Off", "On"]),
      trigger("vp_revert", "Patch Revert")]
for x, name in zip(PB_LISTS, ("Source", "Type", "Patch")):
    P += [readout("pb%s_%d" % (x, r), "Browser %s %d" % (name, r)) for r in range(1, PB_ROWS + 1)]
    P += [eng_opts("pb%s_sel" % x, "Browser %s Row" % name, ["None"] + [str(r) for r in range(1, PB_ROWS_MAX + 1)]),
          trigger("pb%s_up" % x, "Browser %s Up" % name), trigger("pb%s_dn" % x, "Browser %s Down" % name)]
P += [readout("pb_pos", "Browser Position")]
# The rows and the columns' titles are touch pads (panel_art: a film knob with nothing to see, over the row's text):
# a pad's touch (Mouse Down) sets its trigger, pb<x>_tap_<r> (a row: it selects that row) or pb<x>_head (a title: the
# column takes the data wheel, nothing changes), and gives MPC's focus to the pad, whose value is pb_nav, the same for
# every pad. pb_nav's moves are the data wheel (one selection step a click, in the column that has it, pb_focus, framed)
# or, close after a touch, the finger dragging (the rows scroll with it, and the touch's selection is taken back).
# A push of the wheel on a pad (pb_push): SOURCE and TYPE hand the wheel to the next column, PATCHES loads the selected
# patch at once. pb<x>_bar: each column's scroll bar (a slider: its thumb where the rows shown are, the arrows at its
# ends when there are more rows above or below; dragged, it scrolls).
PB_FOCUS = ["None", "Source", "Type", "Patches"]
PB_BAR_FRAMES = 32         # a scroll bar's filmstrips: frame 0 nothing (the rows fit), then 31 edge positions
# MPC turns a knob by a drag over its whole range in the knob's own height, and takes no value from the plugin while the
# finger is down (measured on a virtual MPC Live III, 2026-12-06). A 51 px pad would run out after ~25 px of finger, so
# each pad's knob is PB_DRAG_ROWS rows tall (over the pad's neighbours; a touch still lands on the pad itself): pb_nav
# moves 1 / PB_DRAG_ROWS for each row of finger travel, and a drag has PB_DRAG_ROWS / 2 rows of room either way.
PB_DRAG_ROWS = 20
P += [eng_num("pb_nav", "Browser Wheel", 0.0, 1.0, 0.5, reset=False), trigger("pb_push", "Browser Push"),
      eng_opts("pb_focus", "Browser Focus", PB_FOCUS)]
for x, name in zip(PB_LISTS, ("Source", "Type", "Patch")):
    P += [trigger("pb%s_tap_%d" % (x, r), "Browser %s Tap %d" % (name, r)) for r in range(1, PB_ROWS + 1)]
    P += [trigger("pb%s_head" % x, "Browser %s Title" % name),
          eng_num("pb%s_bar" % x, "Browser %s Scroll" % name, 0.0, 1.0, 0.0, reset=False)]
# The patch list grouped by source (OPTIONS: pb_group; with SOURCE All and a TYPE or a search): each source's patches
# under a title row, in a box. pbp_kind_<r>: what row r is (Plain: no box; Title: a source's, pbp_head_<r> its text;
# Member: a patch in a box; Last: the box's last). pbp_info_<r>: the row's source and type, where the lists don't say
# them (OPTIONS: pb_info), right of the name: four factory and third-party patches are all called "Clarinet".
PB_KINDS = ["Plain", "Title", "Member", "Last"]
for r in range(1, PB_ROWS + 1):
    P += [eng_opts("pbp_kind_%d" % r, "Browser Row %d Kind" % r, PB_KINDS),
          readout("pbp_head_%d" % r, "Browser Group %d" % r), readout("pbp_info_%d" % r, "Browser Patch Info %d" % r)]
# The search: the field over the patch list (pb_find_open: a tap opens the keyboard), its text (pb_find), what it shows
# (pb_find_state: Hidden while BROWSE isn't shown, Empty: the "SEARCH" placeholder, Text: the text and the X,
# pb_find_clear). OPTIONS (pb_opts_tap) shows the options panel (pb_opts) with pb_group and pb_info, kept in the user
# folder's browser.conf.
P += [readout("pb_find", "Browser Search"), eng_opts("pb_find_state", "Browser Search Shown", ["Hidden", "Empty", "Text"]),
      trigger("pb_find_open", "Browser Search Edit"), trigger("pb_find_clear", "Browser Search Clear"),
      trigger("pb_opts_tap", "Browser Options"), eng_opts("pb_opts", "Browser Options Shown", ["Off", "On"]),
      eng_opts("pb_group", "Browser Group by Source", ["Off", "On"], 1),
      eng_opts("pb_info", "Browser Source and Type", ["Off", "On"], 1)]
# The on-screen keyboard (vp_view Keys, for the search now; SAVE AS and the patch's name and notes later): its keys a
# radio group (kb_key, option 0 none: the engine reports it back there after each key), the text (kb_text, with the
# cursor at its end), a line about it (kb_info: the patches it finds), SHIFT's state (kb_shift: Hidden while no keyboard
# is shown, Off, Shift: the next letter a capital, Caps: every letter). KB_ROWS: the keys, row by row, with their
# widths in key units (11 a row).
KB_ROWS = [[("1", 1), ("2", 1), ("3", 1), ("4", 1), ("5", 1), ("6", 1), ("7", 1), ("8", 1), ("9", 1), ("0", 1),
            ("DEL", 1)],
           [("Q", 1), ("W", 1), ("E", 1), ("R", 1), ("T", 1), ("Y", 1), ("U", 1), ("I", 1), ("O", 1), ("P", 1),
            ("-", 1)],
           [("A", 1), ("S", 1), ("D", 1), ("F", 1), ("G", 1), ("H", 1), ("J", 1), ("K", 1), ("L", 1), ("'", 1),
            ("&", 1)],
           [("SHIFT", 1), ("Z", 1), ("X", 1), ("C", 1), ("V", 1), ("B", 1), ("N", 1), ("M", 1), (",", 1), (".", 1),
            ("_", 1)],
           [("CLEAR", 2), ("SPACE", 7), ("DONE", 2)]]
KB_KEYS = [k for row in KB_ROWS for k, _ in row]
assert len(KB_KEYS) == len(set(KB_KEYS)) and all(sum(w for _, w in row) == 11 for row in KB_ROWS)
P += [eng_opts("kb_key", "Keyboard Key", ["None"] + KB_KEYS), readout("kb_text", "Keyboard Text"),
      readout("kb_info", "Keyboard Info"), eng_opts("kb_shift", "Keyboard Shift", ["Hidden", "Off", "Shift", "Caps"])]
# The scroll bars' thumbs are as long as the share of the list shown: pb<x>_bar's filmstrip draws the thumb from its top
# down to the bar's end, pb<x>_bar_end's (over it, display only) the track again from the thumb's bottom down
P += [eng_num("pb%s_bar_end" % x, "Browser %s Scroll End" % name, 0.0, 1.0, 0.0, reset=False)
      for x, name in zip(PB_LISTS, ("Source", "Type", "Patch"))]
# OPTIONS: pb_macros, the macro knobs under the pop-over (Off: the lists take their place, PB_ROWS_MAX rows each). The
# rows past PB_ROWS, appended (params.lock): per list its rows' texts and taps, then the patch list's rows' kinds.
P += [eng_opts("pb_macros", "Browser Macros", ["Off", "On"], 1)]
for x, name in zip(PB_LISTS, ("Source", "Type", "Patch")):
    P += [readout("pb%s_%d" % (x, r), "Browser %s %d" % (name, r)) for r in range(PB_ROWS + 1, PB_ROWS_MAX + 1)]
    P += [trigger("pb%s_tap_%d" % (x, r), "Browser %s Tap %d" % (name, r)) for r in range(PB_ROWS + 1, PB_ROWS_MAX + 1)]
for r in range(PB_ROWS + 1, PB_ROWS_MAX + 1):
    P += [eng_opts("pbp_kind_%d" % r, "Browser Row %d Kind" % r, PB_KINDS),
          readout("pbp_head_%d" % r, "Browser Group %d" % r), readout("pbp_info_%d" % r, "Browser Patch Info %d" % r)]
# The wavetable browser (src/engine.cpp, The wavetable browser): the pop-over's view Tables (vp_view), over the OSC page
# only, from its BROWSE button (wt_browse) or a push of the data wheel on the wavetable's name or folder. Its lists are
# the patch browser's own parameters (pbs_/pbt_/pbp_ rows, pads, scroll bars, pb_nav, pb_focus, the search), placed again
# for it on the OSC page: the engine fills them with the wavetables' sources, folders and tables while Tables is shown.
# Beside them the selected oscillator's table, name, folder and live waveform (wt_name, wt_folder, wf_/wb_), and under
# them its seven parameters and Pitch as knobs (the OSC page's Q-Links turn the same ones), each under its name for the
# oscillator's type (osc_pname_<n>). Its header's own
# controls (CLOSE, OPTIONS, the OSC buttons, RESCAN) are shown by vp_view Tables; vp_shown is the patch pop-over's.
# The OSC page's wavetable name and folder are pads (wt_tap, wt_cat_tap) on wt_nav: a touch gives that one MPC's focus,
# and the data wheel (and +/-) then steps the table or the folder; a push of the wheel (wt_push) opens the browser.
P += [trigger("wt_browse", "Wavetable Browser"), eng_num("wt_nav", "Wavetable Wheel", 0.0, 1.0, 0.5, reset=False),
      trigger("wt_tap", "Wavetable Name Touch"), trigger("wt_cat_tap", "Wavetable Folder Touch"),
      trigger("wt_push", "Wavetable Push")]
P += [readout("osc_pname_%d" % (i + 1), "Osc Param %d Name" % (i + 1)) for i in range(7)]
# Pick mode from the control (TODO.md, in-page modulation, step 1): the MOD triangle no longer opens the source list
# but starts pick mode with no source (mod_start on OSC, mod_start_<t> on page t: the engine knows the page), and
# starts it over when it is on. The source list is the bar's SOURCE (the same mod_pick_src / mod_pick_src_<t>). A tap
# on a plate selects that control: its routings one after another on further taps, or none; SOURCE routes the source
# to it. CL.ALL is MORE (mod_clear_all, the key kept): it drops down a panel (mod_ask) of what to clear: the selected
# control's routings (mod_clear_ctl), the page's (mod_clear_here), the source's on every page (mod_clear_every), each
# with what it would remove beside it (mod_n_ctl, mod_n_page, mod_n_src), and CANCEL.
def mod_start_key(t):
    """page t's MOD triangle"""
    return "mod_start" if t == 0 else "mod_start_%d" % t


P += [pick_trigger(mod_start_key(t), "Mod Pick Start %s" % MOD_PAGE_NAMES[t].title()) for t in MOD_PAGES]
P += [pick_trigger("mod_clear_ctl", "Mod Pick Clear Control"), readout("mod_n_ctl", "Mod Pick Control Count"),
      readout("mod_n_page", "Mod Pick Page Count"), readout("mod_n_src", "Mod Pick Source Count")]
# LEARN (TODO.md, in-page modulation step 2): MIDI learn on the selected control, with Surge's own (learn_param_from_cc:
# the next CC sets the control's value from then on; learn_macro_from_cc for a macro knob: the CC turns the macro).
# LEARN on the bar (mod_learn_cc; shown while a control or macro is selected, mod_tgt) arms it, or disarms it; the
# next CC is learned. MORE's panel has two rows more (step 2b, 2026-12-09): CLEAR (mod_forget_cc, the key kept) the
# selected control's CC, beside it the CC, its channel and what it sets (mod_n_cc); CHANNEL (mod_cc_chan) steps the
# channel it answers: Omni, 1..16 (mod_n_chan). A control with a learned CC has a CC mark (mcc_<key>, PICK_TARGETS'
# order), and a tap on its plate steps through its routings and then its CC: with the CC selected (mod_clr On,
# mod_sel Off) DEPTH is dimmed and CLEAR forgets the CC. mod_macro_cc and mod_n_macro (VIA MACRO, step 2) are unused.
P += [pick_trigger("mod_learn_cc", "Mod Pick MIDI Learn"), eng_opts("mod_tgt", "Mod Pick Control Selected", ["Off", "On"]),
      pick_trigger("mod_forget_cc", "Mod Pick Clear CC"), pick_trigger("mod_macro_cc", "Mod Pick Unused"),
      readout("mod_n_cc", "Mod Pick Control CC"), readout("mod_n_macro", "Mod Pick Unused Text")]
# step 2b (2026-12-09): the macros' marks, the CC marks (Off, On: a learned CC moves it), CLEAR shown (mod_clr: a
# routing or the CC selected), CHANNEL and its text
P += [eng_opts("mm_%s" % k, "Mod Mark Macro %s" % k[6:], MARK_STATES) for k in MACRO_TARGETS]
P += [eng_opts("mcc_%s" % k, "CC Mark %s" % next(p["name"] for p in P if p["key"] == k), ["Off", "On"])
      for k in MOD_TARGETS + MACRO_TARGETS]
P += [eng_opts("mod_clr", "Mod Pick Clear Shown", ["Off", "On"]), pick_trigger("mod_cc_chan", "Mod Pick CC Channel"),
      readout("mod_n_chan", "Mod Pick CC Channel Text")]
MOD_MARK_KEYS = ["mm_" + k for k in PICK_TARGETS]
# Modulator presets (TODO.md, in-page modulation step 3, 2026-12-10; src/engine.cpp, Modulator presets): Surge's
# .modpreset files (data/modulator_presets: Envelope, Formula, LFO, MSEG, Step Seq; the user's Modulator Presets), each
# a whole LFO. PRESET (mod_preset, on the bar while a control is selected) shows the pop-over's view Mods: the patch
# browser's lists on the same parameters (SOURCE, TYPE, PRESETS), a preset selected loads into the selected routing's
# LFO once the selection rests (or, when the selected entry is no LFO's routing, into the first LFO with no routings,
# routed to the control at the first load), REVERT puts the sound back. mp_target: the header's "into LFO 2 > Cutoff";
# mp_info: what else the LFO modulates (the preset changes those too), the first of its lines; mp_knobs: the LFO is one the ENV / LFO page
# shows (all 12, in the scene shown): its knobs under the lists. The bar's slot (mod_bar_slot, browser.conf bar_button): LEARN or
# PRESET; MORE's last row has the other (mod_learn_more, mod_preset_more) and the switch.
P += [trigger("mod_preset", "Mod Pick Preset"), eng_opts("mod_bar_slot", "Mod Pick Bar Button", ["Learn", "Preset"]),
      pick_trigger("mod_learn_more", "Mod Pick MIDI Learn More"), trigger("mod_preset_more", "Mod Pick Preset More"),
      readout("mp_target", "Mod Preset Target"), readout("mp_info", "Mod Preset Info"),
      eng_opts("mp_knobs", "Mod Preset Knobs", ["Off", "On"])]
# (2026-12-10, after the first rendering: the line under the lists didn't fit: what else the LFO modulates is a box in
# SOURCE's rows 4-7, which the presets never fill (All, Factory, User): mp_info and mp_info_2..4, its lines)
P += [readout("mp_info_%d" % n, "Mod Preset Info %d" % n) for n in (2, 3, 4)]
MP_INFO_LINES = 4
# UI pruning/simplification: no control shown that does nothing, pick mode never unseen.
# MORE shows in pick mode with no control selected too (its PRESET: a preset into a free LFO,
# which a tap on a control then routes); its buttons each show only when they would do something:
# CONTROL, PAGE, SOURCE while they have routings to clear (mod_can_ctl, mod_can_page, mod_can_src),
# the CC's CLEAR and CHANNEL while the control has a CC (mod_can_cc), LEARN while a control is 
# selected (mod_can_learn). The MOD page's bar has its own prompt (mod_bar_ml: "LFO 2: tap a control
# on another page"). The MOD list's pending row (ml_pending: row 1 is it): pick mode's source with no
# control yet, the routing a tap will make.
P += [eng_opts(k, n, ["Off", "On"]) for k, n in (("mod_can_ctl", "Mod Pick Can Clear Control"),
                                                 ("mod_can_page", "Mod Pick Can Clear Page"),
                                                 ("mod_can_src", "Mod Pick Can Clear Source"),
                                                 ("mod_can_cc", "Mod Pick Has CC"),
                                                 ("mod_can_learn", "Mod Pick Can Learn"),
                                                 ("ml_pending", "Mod List Pending Row"))]
P += [readout("mod_bar_ml", "Mod Pick Prompt Mod Page")]
MP_KNOBS = [("lfo_rate", "Rate"), ("lfo_phase", "Phase"), ("lfo_amp", "Amplitude"), ("lfo_deform", "Deform"),
            ("lfo_attack", "Attack"), ("lfo_decay", "Decay"), ("lfo_sustain", "Sustain"), ("lfo_release", "Release")]
# a drag on the OSC page's name or folder: a step for every WT_DRAG_PX px of finger (its pad's knob WT_DRAG_STEPS
# steps tall: the whole of wt_nav's range)
WT_DRAG_STEPS, WT_DRAG_PX = 20, 40

# ---- the MSEG editor (STEP SEQ's MSEG sub-page; src/mseg_edit.h) ---------------------------------------------------------
# The selected LFO's MSEG. Its points: each segment's start, then the end. The selected point (ms_point) is what VALUE
# moves; its segment (the one it starts, the last one for the end point) is what TIME, BEND and CURVE change; ADD splits
# that segment in two at its middle, DELETE removes the point (not the first). The curve: MSEG_COLS columns, each two
# bands (above zero, msu_t/msu_b; below, msl_t/msl_b) of MSEG_BAND levels, one per px (as the OSC page's waveform: MPC's
# image limit, 16384 px, keeps a filmstrip of 1-px levels to ~128 px, so two of them stack), MSEG_BAND meaning nothing in
# the band; under it a row of point marks (msm_: none, a point, the selected point). MSEG_PADS touch strips over them
# (ms_tap_N on ms_drag): a tap selects the point nearest the strip (again: the next one in it), a vertical drag moves the
# selected point (MSEG_DRAG_PX px of finger over ms_drag's whole range: the point follows the finger), the data wheel
# steps the selection.
MSEG_COLS, MSEG_COL_W, MSEG_BAND, MSEG_PADS, MSEG_DRAG_PX = 100, 12, 120, 20, 480
# Surge's segment types (MSEGStorage::segment::Type: name, value; 11 is unused)
MSEG_TYPES = [("Linear", 1), ("Bezier", 2), ("S-Curve", 3), ("Sine", 4), ("Stairs", 5), ("Brownian", 6), ("Square", 7),
              ("Triangle", 8), ("Hold", 9), ("Sawtooth", 10), ("Bump", 12), ("Smooth Stairs", 13)]
P += [readout("ms_info", "MSEG Info"),
      eng_num("ms_point", "MSEG Point", 1, 129, 1, display="int", reset=False),
      eng_num("ms_value", "MSEG Value", -1.0, 1.0, 0.0),
      eng_num("ms_time", "MSEG Time", 0.0, 1.0, 0.5, reset=False),
      eng_num("ms_bend", "MSEG Bend", -1.0, 1.0, 0.0),
      eng_opts("ms_type", "MSEG Curve", [n for n, _ in MSEG_TYPES]),
      eng_opts("ms_loop", "MSEG Loop", ["One-shot", "Loop", "Gated"], 1),
      eng_opts("ms_mode", "MSEG Mode", ["LFO", "Envelope"]),
      trigger("ms_prev", "MSEG Previous Point"), trigger("ms_next", "MSEG Next Point"),
      trigger("ms_add", "MSEG Add Point"), trigger("ms_del", "MSEG Delete Point"),
      eng_num("ms_drag", "MSEG Drag", 0.0, 1.0, 0.5, reset=False)]
P += [trigger("ms_tap_%d" % (i + 1), "MSEG Touch %d" % (i + 1)) for i in range(MSEG_PADS)]
for _b, _bn in (("u", "Upper"), ("l", "Lower")):
    P += [eng_num("ms%st_%d" % (_b, i + 1), "MSEG %s Top %d" % (_bn, i + 1), 0, MSEG_BAND, MSEG_BAND, display="int",
                  poll=False) for i in range(MSEG_COLS)]
    P += [eng_num("ms%sb_%d" % (_b, i + 1), "MSEG %s Bottom %d" % (_bn, i + 1), 0, MSEG_BAND, MSEG_BAND - 1,
                  display="int", poll=False) for i in range(MSEG_COLS)]
P += [eng_num("msm_%d" % (i + 1), "MSEG Mark %d" % (i + 1), 0, 2, 0, display="int", poll=False)
      for i in range(MSEG_COLS)]

# ---- the formula view (STEP SEQ's FORMULA sub-page) -------------------------------------------------------------------
# The selected LFO's formula (Surge's Lua code), read only: FS_LINES lines at a time (fs_line_N, each a line or a part of
# one: a line longer than FS_CHARS wraps, its number fs_num_N only on its first part), scrolled by fs_scroll (the first
# line shown; a Q-Link), UP / DOWN (a page) or a drag over the code (fs_drag, its pad's touch fs_tap: FS_DRAG_PX px of
# finger over fs_drag's range, a line per FS_LINE_PX px) and the data wheel there (a line a click).
FS_LINES, FS_CHARS, FS_LINE_PX, FS_DRAG_PX = 10, 62, 42, 800   # 62: the wrapper hands MPC 63 characters at most (PARAM_TEXT_MAX)
P += [readout("fs_info", "Formula Info"), readout("fs_pos", "Formula Lines"),
      eng_num("fs_scroll", "Formula Scroll", 0, 999, 0, display="int", nudge_pct=10, reset=False),
      trigger("fs_up", "Formula Page Up"), trigger("fs_down", "Formula Page Down"),
      eng_num("fs_drag", "Formula Drag", 0.0, 1.0, 0.5, reset=False), trigger("fs_tap", "Formula Touch")]
P += [readout("fs_line_%d" % (i + 1), "Formula Line %d" % (i + 1)) for i in range(FS_LINES)]
P += [readout("fs_num_%d" % (i + 1), "Formula Line Number %d" % (i + 1)) for i in range(FS_LINES)]

# ---- the LFO view (ENV / LFO's wave display, src/lfo_view.h) ---------------------------------------------------------
# The selected LFO as it plays from a note on: its wave through its EG (delay .. decay, then the release unless it is
# Forever), over at least a pattern (2 cycles, the step sequence, the MSEG). Drawn as the OSC page's waveform is
# (panel_art.wave_strips): LV_COLS columns of LV_COL_W px, each its highest level (lvt_N) and lowest (lvb_N) of
# LV_LEVELS (1 px each, zero in the middle). Over it the EG (its level times the amplitude) as a line (lve_N,
# panel_art.egline_strips): 0 none, else 1 + top * LV_EG_SPAN + (span - 1), the line's top row in the upper half
# (LV_LEVELS // 2 rows) and how many rows it spans down from it in the column (joined to the column before); mirrored
# below zero while the LFO is bipolar. Display only.
LV_COLS, LV_COL_W, LV_LEVELS, LV_EG_SPAN = 242, 3, 96, 6
P += [eng_num("lvt_%d" % (i + 1), "LFO View Top %d" % (i + 1), 0, LV_LEVELS - 1, LV_LEVELS // 2 - 1, display="int",
              poll=False) for i in range(LV_COLS)]
P += [eng_num("lvb_%d" % (i + 1), "LFO View Bottom %d" % (i + 1), 0, LV_LEVELS - 1, LV_LEVELS // 2 - 1, display="int",
              poll=False) for i in range(LV_COLS)]
P += [eng_num("lve_%d" % (i + 1), "LFO View EG %d" % (i + 1), 0, (LV_LEVELS // 2) * LV_EG_SPAN, 0, display="int",
              poll=False) for i in range(LV_COLS)]
# the EG line mirrored below zero: while the LFO's output goes below zero (bipolar, and a shape other than Envelope)
P += [eng_opts("lv_mirror", "LFO View EG Mirror", ["Off", "On"], 1, poll=False)]

# ENV / LFO: the selected LFO's Rate in note lengths (Surge's Tempo Sync on the rate: a flag of the parameter, so the
# engine's; the rate then snaps to whole, triplet and dotted lengths, src/engine.cpp syncStep)
P += [eng_opts("lfo_sync", "LFO Rate Sync", ["Off", "On"], 0)]
# the scene selector as a LEARN target (SCENE_TARGETS, 2026-12-16): its mark and its CC mark
P += [eng_opts("mm_scene", "Mod Mark Scene", MARK_STATES), eng_opts("mcc_scene", "CC Mark Edit Scene", ["Off", "On"])]
# FX presets (2026-12-16; src/engine.cpp, FX presets): Surge's .srgfx files (data/fx_presets, the user's FX Presets),
# each one effect's type and parameters. The FX page's PRESETS (fx_presets) shows the pop-over's view Effects: the patch
# browser's lists on the same parameters (SOURCE, TYPE: the effect, PRESETS), a preset selected loads into the slot
# selected when the view opened (FX SLOTS), once the selection rests; REVERT puts the sound back. fp_target: the
# header's "into A1: Delay"; under the lists the slot's first eight parameters as knobs (fx_p1..8, the FX page's), each
# under its name for the effect (fx_pname_<n>).
FP_KNOBS = 8
P += [trigger("fx_presets", "FX Presets"), readout("fp_target", "FX Preset Target")]
P += [readout("fx_pname_%d" % (i + 1), "FX Param %d Name" % (i + 1)) for i in range(FP_KNOBS)]
# SAVE (fp_save, 2026-12-16): the keyboard (vp_view Keys) names the slot's effect as a user preset; DONE writes it to the
# user's FX Presets/<effect>/<name>.srgfx (Surge's own save) and selects it in the lists, DONE with no name doesn't
P += [trigger("fp_save", "FX Preset Save")]
# PATCH's SCENE row (SCENE_ROW above), its modulation targets' marks and CC marks
P += SCENE_ROW
P += [eng_opts("mm_%s" % k, "Mod Mark %s" % next(p["name"] for p in P if p["key"] == k), MARK_STATES)
      for k in SCENE_ROW_TARGETS]
P += [eng_opts("mcc_%s" % k, "CC Mark %s" % next(p["name"] for p in P if p["key"] == k), ["Off", "On"])
      for k in SCENE_ROW_TARGETS]
# Tuning (2026-12-17; src/engine.cpp, Tuning): PATCH's TUNING (tuning) shows the pop-over's view Tuning, the patch
# browser's lists on the tuning library's Scala files (the package's data/tuning_library, the user's Tuning Library):
# SOURCE, TYPE (Scales, Linear Temperaments, Mappings), the files. A scale selected retunes Surge, a keyboard mapping
# remaps it, once the selection rests; STANDARD (tn_standard) is 12-TET on Concert C. tn_now: the header's "scale /
# mapping"; tn_scale, tn_map: the two lines under the lists (what the scale is, where the mapping puts it).
P += [trigger("tuning", "Tuning"), readout("tn_now", "Tuning Now"), trigger("tn_standard", "Tuning Standard"),
      readout("tn_scale", "Tuning Scale"), readout("tn_map", "Tuning Mapping")]
# SAVE AS (2026-12-17; src/engine.cpp, SAVE AS): PATCH's SAVE AS names the sound on the keyboard (the patch's name,
# its category, author and comment) and saves it to the user's Patches/<category>/<name>.fxp; SAVE keeps its
# SurgeXXL 001, 002... A tap on a macro's name (macro_N_rename, a tap zone over it) names it on the keyboard.
P += [trigger("patch_save_as", "Save Patch As")]
P += [trigger("macro_%d_rename" % (i + 1), "Rename Macro %d" % (i + 1)) for i in range(8)]

# Copy / paste (2026-12-18; src/engine.cpp, Copy / paste): COPY / PASTE on OSC (the oscillator), ENV / LFO (the LFO),
# PATCH's VOICE (the edited scene), FX (the slot; SWAP with the slot copied). *_ok: PASTE / SWAP lit (what was copied fits).
# PASTE and SWAP are MPC UNDO steps, as pick mode's taps (pick_trigger: their rests take turns)
P += [trigger("osc_copy", "Copy Oscillator"), pick_trigger("osc_paste", "Paste Oscillator"),
      trigger("lfo_copy", "Copy LFO"), pick_trigger("lfo_paste", "Paste LFO"),
      trigger("scene_copy", "Copy Scene"), pick_trigger("scene_paste", "Paste Scene"),
      trigger("fx_copy", "Copy FX"), pick_trigger("fx_paste", "Paste FX"), pick_trigger("fx_swap", "Swap FX"),
      eng_opts("osc_paste_ok", "Oscillator Paste Ready", ["Off", "On"]),
      eng_opts("lfo_paste_ok", "LFO Paste Ready", ["Off", "On"]),
      eng_opts("scene_paste_ok", "Scene Paste Ready", ["Off", "On"]),
      eng_opts("fx_paste_ok", "FX Paste Ready", ["Off", "On"]),
      eng_opts("fx_swap_ok", "FX Swap Ready", ["Off", "On"])]

# Voice and MIDI settings (2026-12-18; src/engine.cpp, Voice and MIDI settings): PATCH's SETTINGS opens the pop-over's
# Settings view: the edited scene's mono note priority, mono envelopes and hard clip; the output's hard clip; MPE and
# its bend range
P += [trigger("settings", "Voice Settings"),
      eng_opts("mono_priority", "Mono Note Priority", ["Latest", "Highest", "Lowest", "Legacy"]),
      eng_opts("mono_env", "Mono Envelopes", ["From Zero", "Continue"]),
      eng_opts("scene_clip", "Scene Hard Clip", ["+18 dBFS", "0 dBFS", "Off"]),
      eng_opts("out_clip", "Output Hard Clip", ["+18 dBFS", "0 dBFS"]),
      eng_opts("mpe", "MPE", ["Off", "On"]),
      eng_opts("mpe_bend", "MPE Bend Range", ["2 st", "12 st", "24 st", "48 st", "96 st"])]
# the MOD list's MUTE (2026-12-18): per row, a tap on it (ml_mute_r, an MPC UNDO step as the row's source list) mutes
# or unmutes the row's routing; ml_muted_r: its light
P += [pick_trigger("ml_mute_%d" % r, "Mod List Mute %d" % r) for r in range(1, ML_ROWS + 1)]
P += [eng_opts("ml_muted_%d" % r, "Mod List Muted %d" % r, ["Off", "On"]) for r in range(1, ML_ROWS + 1)]
# STEP SEQ's envelope retriggers (2026-12-18; src/engine.cpp P_SEQ_FEG_1): per step, Surge's trigmask as two toggles, the
# Filter EG's and the Amp EG's (both on: Surge's "both" bit). Only a voice LFO (LFO 1-6) retriggers the envelopes
P += [eng_opts("seq_feg_%d" % i, "Step %d Filter EG Retrigger" % i, ["Off", "On"]) for i in range(1, 17)]
P += [eng_opts("seq_aeg_%d" % i, "Step %d Amp EG Retrigger" % i, ["Off", "On"]) for i in range(1, 17)]
# SETTINGS: the scene's repeated key mode (Surge's polyVoiceRepeatedKeyMode, in the patch): Poly's key played again
P += [eng_opts("poly_repeat", "Poly Repeated Key", ["New Voice", "Same Voice"])]

# ---- checks --------------------------------------------------------------------------------------------------------
keys = [p["key"] for p in P]
assert len(keys) == len(set(keys)), "duplicate key"
for p in P:
    assert "__" not in p["key"]

# ---- write ---------------------------------------------------------------------------------------------------------
KIND = {"cont": "B_CONT", "int": "B_INT", "bool": "B_BOOL", "intr": "B_INTR", "engine": "B_ENGINE"}


class Out(io.StringIO):
    """a generated file, written only when its text changed: an unchanged source keeps its time, so ninja doesn't
    recompile the engine (and relink Surge) on every build"""

    def __init__(self, path):
        super().__init__()
        self.path = path

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        if exc[0] is None:
            text = self.getvalue()
            if not os.path.exists(self.path) or open(self.path).read() != text:
                with open(self.path, "w") as f:
                    f.write(text)


def main():
    out = [dict((k, v) for k, v in p.items() if k != "bind") for p in P]
    json.dump({"name": "SurgeXXL", "params": out}, open(os.path.join(ROOT, "params.json"), "w"), indent=1)
    with Out(os.path.join(ROOT, "src", "param_ids.h")) as f:
        f.write("// GENERATED by tools/gen_params.py -- do not edit. VST parameter indices (append-only).\n#pragma once\n")
        for i, k in enumerate(keys):
            f.write("#define P_%s %d\n" % (k.upper(), i))
        f.write("#define P_COUNT %d\n" % len(keys))
        f.write("// pick mode's plates (PICK_TARGETS, mod_pick's options 1..): the modulation targets, then the macros from\n"
                "// MOD_MACRO_FIRST; each one's mark mm_<key> and CC mark mcc_<key>\n")
        f.write("#define MOD_TARGET_COUNT %d\n#define MOD_MACRO_FIRST %d\n#define P_MM_FIRST P_MM_%s\n" % (
            len(PICK_TARGETS), len(MOD_TARGETS), MOD_TARGETS[0].upper()))
        f.write("#define MOD_SCENE_TARGET %d   // (0-based) the scene selector: LEARN only\n" % PICK_TARGETS.index("scene"))
        f.write("#define MOD_MARK_PARAMS {%s}\n" % ", ".join("P_%s" % k.upper() for k in MOD_MARK_KEYS))
        f.write("#define MOD_CC_MARK_PARAMS {%s}\n" % ", ".join("P_MCC_%s" % k.upper() for k in PICK_TARGETS))
        f.write("// the page (panel.py TABS) each target is on, and the source list's marks msrc_<n> (mod_pick_src's options 1..)\n")
        f.write("#define MOD_TARGET_PAGES {%s}\n" % ", ".join(str(t) for t in MOD_TARGET_PAGE))
        f.write("#define MOD_SOURCE_COUNT %d\n#define P_MSRC_FIRST P_MSRC_1\n" % len(MOD_PICK_NAMES))
        f.write("// the MOD list's rows on the page\n#define ML_ROWS %d\n" % ML_ROWS)
        f.write("// the modulator presets' box (THE LFO): its lines mp_info, mp_info_2..\n#define MP_INFO_LINES %d\n" %
                MP_INFO_LINES)
        f.write("// the FX presets' knobs under the lists (fx_p1.., their names fx_pname_1..)\n#define FP_KNOBS %d\n" % FP_KNOBS)
        f.write("// pick mode's rests 1 and 2 (UNDO_REST, UNDO_REST2): a trigger's; a list's and mod_pick's are their last two options\n")
        f.write("#define UNDO_REST %gf\n#define UNDO_REST2 %gf\n" % (UNDO_REST, UNDO_REST2))
        f.write("// the pop-over's browser: rows per list (with the macro knobs shown, without)\n#define PB_ROWS %d\n"
                "#define PB_ROWS_MAX %d\n" % (PB_ROWS, PB_ROWS_MAX))
        f.write("// the browser's scroll bars: frames (0: none; then the thumb's top from the bottom up, its end from the top down)\n"
                "#define PB_BAR_FRAMES %d\n" % PB_BAR_FRAMES)
        f.write("// a pad's knob: rows of finger travel over pb_nav's whole range\n#define PB_DRAG_ROWS %d\n" % PB_DRAG_ROWS)
        f.write("// the OSC page's wavetable name and folder pads: wt_nav's whole range is this many steps of a drag\n"
                "#define WT_DRAG_STEPS %d\n" % WT_DRAG_STEPS)
        f.write("// the formula view: lines shown, characters a line, a line's px, its pad's knob px\n#define FS_LINES %d\n"
                "#define FS_CHARS %d\n#define FS_LINE_PX %d\n#define FS_DRAG_PX %d\n" % (FS_LINES, FS_CHARS, FS_LINE_PX,
                                                                                    FS_DRAG_PX))
        f.write("// the MSEG editor (src/mseg_edit.h): the curve's columns, levels per band, touch strips, a strip's drag\n"
                "#define MSEG_COLS %d\n#define MSEG_BAND %d\n#define MSEG_PADS %d\n#define MSEG_DRAG_PX %d\n"
                "#define MSEG_TYPE_VALUES {%s}\n" % (MSEG_COLS, MSEG_BAND, MSEG_PADS, MSEG_DRAG_PX, ", ".join(str(v) for _, v in MSEG_TYPES)))
        f.write("// the LFO view (src/lfo_view.h): columns, levels, the EG line's longest span in a column\n"
                "#define LV_COLS %d\n#define LV_LEVELS %d\n#define LV_EG_SPAN %d\n" % (LV_COLS, LV_LEVELS, LV_EG_SPAN))
        f.write("// the on-screen keyboard's keys (kb_key's options 1..)\n#define KB_KEYS {%s}\n#define KB_KEY_COUNT %d\n" %
                (", ".join('"%s"' % k.replace("\\", "\\\\").replace('"', '\\"') for k in KB_KEYS), len(KB_KEYS)))
        f.write("// the sources' short names (the list's), for the bar's prompt\n#define MOD_SOURCE_NAMES {%s}\n" %
                ", ".join('"%s"' % n for n in MOD_PICK_NAMES))
        f.write("// per page (panel.py TABS): its source list parameter (-1: none; MOD's is NEW) and its name\n")
        f.write("#define MOD_PAGE_COUNT %d\n#define MOD_LIST_PARAMS {%s}\n#define MOD_PAGE_NAMES {%s}\n" % (
            len(MOD_PAGE_NAMES), ", ".join("P_%s" % mod_list_key(t).upper() if t in MOD_LIST_PAGES else "-1"
                                           for t in range(len(MOD_PAGE_NAMES))),
            ", ".join('"%s"' % n for n in MOD_PAGE_NAMES)))
        f.write("// per page: its MOD triangle (-1: none)\n#define MOD_START_PARAMS {%s}\n" % ", ".join(
            "P_%s" % mod_start_key(t).upper() if t in MOD_PAGES else "-1" for t in range(len(MOD_PAGE_NAMES))))
    with Out(os.path.join(ROOT, "src", "param_table.inc")) as f:
        f.write("// GENERATED by tools/gen_params.py -- do not edit. {key, binding, Surge storage-name pattern, option\n"
                "// count, the Surge value of each option (B_INT), min, max (VST units)}\n")
        for p in P:
            b = p["bind"]
            pat = b[1] if len(b) > 1 else ""
            vals = b[2] if b[0] == "int" else []
            nopt = len(p.get("options", []))
            lo, hi = (0.0, float(max(nopt - 1, 1))) if p.get("options") else (float(p["min"]), float(p["max"]))
            f.write('{"%s", %s, "%s", %d, {%s}, %sf, %sf},\n' % (p["key"], KIND[b[0]], pat, len(vals),
                                                                ", ".join(str(v) for v in vals), repr(lo), repr(hi)))
    with Out(os.path.join(ROOT, "src", "wt_pictures.inc")) as f:
        f.write("// GENERATED by tools/gen_params.py -- do not edit. Factory and third-party wavetables with a picture\n"
                "// (index + 1 = the wt_pic value that shows it; tools/wt_art.py draws them).\n")
        for rel in wt_pictures():
            f.write('"%s",\n' % rel.replace("\\", "\\\\").replace('"', '\\"'))
    print("gen_params: %d parameters, %d wavetable pictures" % (len(P), len(wt_pictures())))


if __name__ == "__main__":
    main()
