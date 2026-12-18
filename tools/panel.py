#!/usr/bin/env python3
"""SurgeXXL's pages: where every control sits on MPC's plugin screen (1280 x 628), and how it looks.

    python3 tools/panel.py --write     (writes layout.conf from this file and qlinks.json)
    python3 tools/panel.py --check     (fails when layout.conf is stale)

The look is InterzoneXXL's (Valley's sliders and Rogan knobs, VCV's switches, white section frames with their titles in
a white tab, Titillium Web lettering on #282828), with LXRXXL BAZZLINE's mixer faders and lit keys, as in the page
mockups. layout.conf only carries the tabs, one framework widget per control (so mpc-vst-plugins builds the skin's
skeleton: tabs, Q-Links, popups, readouts) and the Q-Links; tools/panel_art.py then draws every page and control from
the descriptions here. Coordinates are page pixels (x 0..1280, y 0..628); layout.conf's are Force Shadow pixels
(y + 86).

Q-Links come from qlinks.json, the file the SurgeXXL Q-Link Map saves (format "qlink-map 1", as BAZZLINE's): per page,
number n = Q-Link page (n-1)//16 + 1, knob bank ((n-1)//8)%2 + 1 (the Force's KNOBS button), knob (n-1)%8 + 1. A page
missing from it gets the default order (DEFAULT_QLINKS).
"""
import json
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_params  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
Y0 = 86
W, H = 1280, 628
BG = (0x28, 0x28, 0x28)
QLINK_FILE = os.path.join(ROOT, "qlinks.json")
BANK = 8              # one knob bank: the Force's eight Q-Link knobs
QLINK_PAGE = 2 * BANK  # one Q-Link (sub-)page: MPC's 16 Q-Links, two knob banks the KNOBS button switches between

TABS = ["OSC", "MIXER", "FILTER", "ENV / LFO", "STEP SEQ", "MOD", "FX", "PATCH"]
PAGE_IDS = ["osc", "mixer", "filter", "envlfo", "stepseq", "mod", "fx", "patch"]

PARAMS = json.load(open(os.path.join(ROOT, "params.json")))["params"]
P = {p["key"]: p for p in PARAMS}
FACTS = json.load(open(os.path.join(ROOT, "tools", "surge_facts.json")))


def options(key):
    return P[key]["options"]


# ---------------------------------------------------------------------------------------------------- control helpers
# Every control: {"tab", "kind", "key", ...geometry...}. Kinds:
#   slider  Valley slider: x, y (top-left of its background), k (Valley px -> page px), handle colour, label (or
#           labels_by: a per-option label strip drawn by panel_art, see LABEL_STRIPS), value text under it
#   knob    Valley's orange Rogan knob: cx, cy, s (diameter), label; detents=True for an option list (one frame each)
#   ckss    VCV's CKSS switch (an Off/On option): x, y, k
#   fader   BAZZLINE's mixer fader: x, y, s (scale of its 40 x 182 px box)
#   lit     BAZZLINE's lit key (an Off/On option): x, y, size
#   seg     option buttons: rects [(x, y, w, h)] one per option, texts, font size; look="select": nothing drawn but an
#           orange frame round the selected one (a list's selected row, over its cell)
#   hslider a horizontal bipolar slider (the MOD list's DEPTH): x, y, w, h, value_rect (its value text), value_size
#   button  a trigger: x, y, w, h, text, style (dark / orange / red)
#   popup   a field that opens the option list (mpc-vst-plugins popup): x, y, w, h; face="TEXT": drawn as an orange
#           button (no value text); field="row": its box is part of the field, shown and hidden with it (when=)
#   readout live text: x, y, w, h, size, colour, align
#   wave    the live waveform: x, y, cols columns of col_w px, h tall (wf_1..wf_<cols>, one level per px)
#   pad     a touch pad over a readout (panel_art): a film knob on key with nothing to see, x, y, w, h; its touch sets
#           tap (a trigger), a push of the data wheel push; it takes MPC's focus (its ring shows) and the wheel turns
#           key (the OSC page's wavetable name and folder: wt_nav)
#   modbar  pick mode's prompt bar (modulation from the page, gen_params mod_pick): x, y, w, h, texts [(x, y, w, s,
#           size, colour, align)], faces [(x, y, w, h, text)]: its popups drawn as buttons (SOURCE), dims [("knob",
#           cx, cy, s) | ("button", x, y, w, h, text)]: the dimmed stand-ins drawn in its picture for controls shown
#           only sometimes, ask (x, y, w, h), ask_texts and ask_dims (its stand-ins): MORE's drop-down panel while mod_ask is On; shown while mod_mode is On, over the page, with its controls (when="mod_mode:On",
#           "mod_sel:On", "mod_has:On", "mod_ask:On"). A control with dimmed= (a condition) has a dimmed stand-in in a picture, seen
#           while that holds and its when= doesn't: a disabled button (tools/ui_explore.py counts it as shown). A page with a modbar also gets the MOD triangle (the button with tri=True)
#           and, from panel_art, a mark and a tap plate on each of its modulation targets (gen_params.PICK_TARGETS)
#   pop     value pop-overs (key: the option parameter that says which is up, 0 none, n gen_params.POP_KEYS[n - 1]): one
#           per keys[i], w wide, over that control's value text (its row, 12 px taller, at its size) and centred on it,
#           kept inside x0..x1 (default: the frame it is in)
C = []


# Named sub-pages (MPC's, as its Keygroup editor's: the page's tab switches between them, each its own screen and its own
# Q-Links): SUBPAGES[tab] = their names. Controls and art made while ON is set are only on those sub-pages (layout.conf's
# banks=, panel_art draws each sub-page's picture); with ON None, on all of the page's sub-pages. MPC tells the plugin
# nothing about which sub-page shows: whatever a sub-page needs is its own controls.
SUBPAGES = {4: ["STEP SEQ", "LOOP", "MSEG", "FORMULA"]}
# The names of the other pages' Q-Link pages, as MPC's page strip shows them (default: the page's name, numbered). The
# first is the page's own name: the strip shows it while another page is open. The rest name the part of the screen
# they turn (tools/panel.py DEFAULT_QLINKS).
QLINK_TITLES = {1: ["MIXER", "MUTE / SOLO", "SCENE"], 2: ["FILTER", "BLOCK / CONFIG"], 3: ["ENV / LFO", "LFO"],
                6: ["FX", "FX SLOTS"], 7: ["PATCH", "SCENE / PLAY"]}
ON = None


def on(*names):
    """the following controls and art: only on these sub-pages of their page (none: on all of them)"""
    global ON
    ON = tuple(names) or None


def on_sub(item_banks, sub):
    """whether something on sub-pages item_banks (None: all) is on sub-page sub (None: the page as one)"""
    return item_banks is None or sub is None or sub in item_banks


def add(tab, kind, key, **kw):
    d = {"tab": tab, "kind": kind, "key": key}
    if ON:
        d["banks"] = ON
    d.update(kw)
    assert key in P, key
    C.append(d)
    return d


def slider(tab, key, x, y, k, label="", colour="orange", fs=17, value=True, **kw):
    return add(tab, "slider", key, x=x, y=y, k=k, label=label, colour=colour, fs=fs, value=value, **kw)


def knob(tab, key, cx, cy, s, label="", fs=17, detents=False, value=True, **kw):
    return add(tab, "knob", key, cx=cx, cy=cy, s=s, label=label, fs=fs, detents=detents, value=value, **kw)


def seg(tab, key, rects, texts=None, fs=15):
    texts = texts or options(key)
    assert len(rects) == len(options(key)) == len(texts), key
    return add(tab, "seg", key, rects=rects, texts=texts, fs=fs)


def grid(x, y, w, h, cols, n, gx=6, gy=6):
    return [(x + (i % cols) * (w + gx), y + (i // cols) * (h + gy), w, h) for i in range(n)]


def button(tab, key, x, y, w, h, text, style="dark", fs=16):
    return add(tab, "button", key, x=x, y=y, w=w, h=h, text=text, style=style, fs=fs)


def readout(tab, key, x, y, w, h, size=20, colour="fb9013", align="left"):
    return add(tab, "readout", key, x=x, y=y, w=w, h=h, size=size, colour=colour, align=align)


def popup(tab, key, x, y, w, h, **kw):
    return add(tab, "popup", key, x=x, y=y, w=w, h=h, **kw)


def wheel_popup(c):
    """an option field the data wheel steps (the framework's popup wheel=1): a tap gives it MPC's focus, the wheel then
    steps its option and a push of the wheel opens its list. Not the MOD triangle / NEW (face=: a button), nor the MOD
    list's source fields (their lists are grids whose first and Rest options have no cell)"""
    return not c.get("face") and c["key"] not in gen_params.GRID_LIST_KEYS


# Pick mode: the MOD triangle in the top right corner of every page with modulation targets (gen_params.MOD_PAGES, a
# button: gen_params.mod_start_key) shows the bar across the top (BAR): the prompt, SOURCE (that page's source list,
# gen_params.mod_list_key: MOD_LIST, 7 columns of 58 px tall cells under their headings, over the whole page below the
# bar), LEARN, DEPTH, CLEAR and MORE, and away from them DONE. LEARN is shown while a control is selected (mod_tgt),
# DEPTH and CLEAR while a routing is (mod_sel), MORE while there is a routing or a control selected (mod_has);
# otherwise the bar's picture has them dimmed (the modbar's dims). MORE's panel (mod_ask) drops down from the bar's
# right end (the modbar's ask): CONTROL, PAGE and SOURCE, each with its count; CLEAR and CHANNEL (MIDI CC), each
# with what it would do; the one of LEARN and PRESET the bar hasn't, ON BAR (mod_bar_slot: which it has), CANCEL. mod_corner() builds the same corner and bar on
# every such page (after the page's own controls: main() checks that the bar and the triangle cover no modulation
# target, which pick mode must be able to tap). The bar may cover other controls while pick mode is on (ENV / LFO's
# LFO buttons, FX's slot buttons, MIXER's fader names, FILTER's config): it starts right of the pop-over's triangle
# (x 62) and ends left of FILTER's Drive (x 1184),
# and its DEPTH knob is MOD_DEPTH_S px, big enough to turn with a finger.
MOD_LIST_GROUPS = [("MIDI", 6), ("MACROS", 8), ("ENVELOPES", 2), ("VOICE LFO", 6), ("SCENE LFO", 6),
                   ("RANDOM / MPE", 6), ("CC / KEYS", 6)]
MOD_LIST = {"x": 13, "y": 60, "cw": 170, "rh": 58, "gap": 8, "vgap": 6, "pad": 8, "head": 40}
MOD_BLUE = (0x4a, 0xa8, 0xff)
MOD_BAR_H = 70
MOD_TRI = 56
MOD_DEPTH_S = 60
BAR = (62, 2, 1118, MOD_BAR_H)


def mod_corner(tab, own=True):
    """page tab's MOD corner: the triangle and pick mode's bar; own=False (the MOD page, whose NEW is its source list
    and which has no targets): the bar alone, without SOURCE, so pick mode shows on every page"""
    """the MOD triangle and pick mode's bar on page tab"""
    if own:
        button(tab, gen_params.mod_start_key(tab), W - 2 - MOD_TRI, 0, MOD_TRI, MOD_TRI, "", style="clear").update(tri=True)
    x, y, w, h = BAR
    by, bh = y + 9, h - 18                           # the buttons
    source = (x + 358, by, 122, bh)
    learn = (x + 486, by, 100, bh)
    knob_cx, knob_cy, knob_s = x + 680, y + h // 2, MOD_DEPTH_S
    clear = (x + 816, by, 86, bh)
    more = (x + 908, by, 86, bh)
    done = (x + w - 94, by, 86, bh)
    # MORE's panel, dropped down from the bar's right end: a heading, a row per scope (its button, what it would
    # remove); a heading, the MIDI CC rows (CLEAR the control's CC, CHANNEL it answers: the button, its text); CANCEL
    aw, rh, rg, hh = 560, 56, 8, 34
    ax, ay = x + w - aw, y + h - 2
    rows = [ay + 10 + hh + r * (rh + rg) for r in range(3)]
    head2 = rows[-1] + rh + rg
    rows += [head2 + hh + r * (rh + rg) for r in range(3)]
    ah = rows[-1] + rh + 10 - ay
    grey = (0xcf, 0xcf, 0xcf)
    add(tab, "modbar", "mod_mode", x=x, y=y, w=w, h=h, ask=(ax, ay, aw, ah),
        ask_texts=[(ax + 14, ay + 8, aw - 28, "CLEAR THE ROUTINGS OF", 22, grey, "left"),
                   (ax + 14, head2 + 4, aw - 28, "MIDI CC", 22, grey, "left"),
                   (ax + 166, rows[5] + 8, 52, "ON", 18, grey, "center"),
                   (ax + 166, rows[5] + 28, 52, "BAR", 18, grey, "center")],
        texts=[(x + 590, knob_cy - 13, 56, "DEPTH", 20, grey, "right")],
        faces=[source + ("SOURCE",)] if own else [],
        dims=[("knob", knob_cx, knob_cy, knob_s), ("button",) + learn + ("LEARN",), ("button",) + clear + ("CLEAR",)],
        slot_dims=[],    # (MORE and PRESET show all through pick mode since 2026-12-10: no dimmed faces for them)
        ask_dims=[("button", ax + 10, rows[r], 150, rh, text) for r, text in
                  enumerate(("CONTROL", "PAGE", "SOURCE", "CLEAR", "CHANNEL", "LEARN"))])
    readout(tab, "mod_bar" if own else "mod_bar_ml", x + 12, y + 4, 340 if own else 460, h - 8, size=38,
            colour="7cc4ff").update(when="mod_mode:On")
    if own:
        popup(tab, gen_params.mod_list_key(tab), *source, face="SOURCE", when="mod_mode:On")
    # the slot: LEARN or PRESET (mod_bar_slot); MORE's last row has the other one and the switch
    button(tab, "mod_learn_cc", *learn, "LEARN", style="dark", fs=24).update(when="mod_tgt:On", also="mod_bar_slot:Learn")
    button(tab, "mod_preset", *learn, "PRESET", style="dark", fs=24).update(when="mod_mode:On", also="mod_bar_slot:Preset")
    knob(tab, "mod_depth", knob_cx, knob_cy, knob_s, "", value=True, value_side="right", vw=98, value_size=34,
         when="mod_sel:On")
    button(tab, "mod_clear", *clear, "CLEAR", style="red", fs=24).update(when="mod_clr:On")   # (a routing or the CC)
    button(tab, "mod_clear_all", *more, "MORE", style="dark", fs=24).update(when="mod_mode:On")
    button(tab, "mod_done", *done, "DONE", style="orange", fs=26).update(when="mod_mode:On")
    for r, (key, text, style, n, can) in enumerate((("mod_clear_ctl", "CONTROL", "red", "mod_n_ctl", "mod_can_ctl"),
                                                    ("mod_clear_here", "PAGE", "red", "mod_n_page", "mod_can_page"),
                                                    ("mod_clear_every", "SOURCE", "red", "mod_n_src", "mod_can_src"),
                                                    ("mod_forget_cc", "CLEAR", "red", "mod_n_cc", "mod_can_cc"),
                                                    ("mod_cc_chan", "CHANNEL", "dark", "mod_n_chan", "mod_can_cc"))):
        # (the button while it would do something, its can flag; otherwise its dimmed stand-in in MORE's picture,
        # ask_dims: shown, so the user sees the function exists, and its text says why not now)
        button(tab, key, ax + 10, rows[r], 150, rh, text, style=style, fs=24).update(when=can + ":On",
                                                                                    dimmed="mod_ask:On")
        readout(tab, n, ax + 168, rows[r], aw - 176, rh, size=34, colour="ffffff").update(when="mod_ask:On")
    button(tab, "mod_preset_more", ax + 10, rows[5], 150, rh, "PRESET", style="dark", fs=24).update(
        when="mod_ask:On", also="mod_bar_slot:Learn")
    button(tab, "mod_learn_more", ax + 10, rows[5], 150, rh, "LEARN", style="dark", fs=24).update(
        when="mod_can_learn:On", also="mod_bar_slot:Preset", dimmed="mod_ask:On")   # (PRESET covers its stand-in)
    seg(tab, "mod_bar_slot", [(ax + 222, rows[5], 96, rh), (ax + 322, rows[5], 96, rh)], ["LEARN", "PRESET"],
        fs=20).update(when="mod_ask:On", seg_when=True)
    button(tab, "mod_ask_cancel", ax + aw - 140, rows[5], 130, rh, "CANCEL", style="dark", fs=24).update(when="mod_ask:On")


# Baked (static) artwork: frames with a title tab, sub-headers, text, LCD windows, lines.
ART = {t: [] for t in range(len(TABS))}
ART_ON = {t: [] for t in range(len(TABS))}   # each ART item's sub-pages (ON when it was made)


def _art(tab, item):
    ART[tab].append(item)
    ART_ON[tab].append(ON)


def art_of(tab, sub=None):
    """the page's art on sub-page sub (None: all of it)"""
    return [a for a, b in zip(ART[tab], ART_ON[tab]) if on_sub(b, sub)]


def frame(tab, x, y, w, h, title):
    _art(tab, ("frame", x, y, w, h, title))


def header(tab, x, y, w, text):
    _art(tab, ("header", x, y, w, text))


def text(tab, x, y, w, s, size=16, colour=(255, 255, 255), align="center"):
    _art(tab, ("text", x, y, w, s, size, colour, align))


def text_ink(tab, cx, cy, s, size=16, colour=(255, 255, 255)):
    """lettering whose ink (not its font line box) is centred on (cx, cy)"""
    _art(tab, ("ink", cx, cy, s, size, colour))


def dial_labels(tab, p, cx, cy, r, sweep, texts, size=26, colour=(255, 255, 255)):
    """an option knob's option names around it, each at r px out along the angle its frame's pointer points (the
    knob's frames: -sweep .. +sweep degrees from straight up, options evenly spaced, as panel_art.knob_frames)"""
    n = len(p["options"])
    assert len(texts) == n
    for i, s in enumerate(texts):
        a = math.radians(-sweep + 2 * sweep * i / (n - 1))
        text_ink(tab, cx + r * math.sin(a), cy - r * math.cos(a), s, size, colour)


def dim_button(tab, x, y, w, h, s, fs=22):
    """a button's dimmed face in the page's picture: under one shown only when it can be used (when=)"""
    _art(tab, ("dimbutton", x, y, w, h, s, fs))


def lit_when(tab, key, x, y, w, h, s, when, fs=22, style="dark"):
    """a button shown only when it can be used (when), its dimmed face under it otherwise"""
    dim_button(tab, x, y, w, h, s, fs)
    return button(tab, key, x, y, w, h, s, style=style, fs=fs).update(when=when)


def lcd(tab, x, y, w, h):
    _art(tab, ("lcd", x, y, w, h))


def line(tab, x, y, w, h, colour=(0x3e, 0x3e, 0x3e)):
    _art(tab, ("line", x, y, w, h, colour))


# ---------------------------------------------------------------------------------------------------------- 0 OSC
T = 0
# Sized for the Force's ~215 ppi screen (tools/text_audit.py): drawn lettering in Barlow Condensed, 22-30 px; live text
# (MPC font heights, ~1.52 x a font px): values 38-40, the wavetable name 56. The sliders are 100 px apart so their
# values and two-line names fit; the Pitch / Octave column gave up the room.
frame(T, 12, 26, 1256, 590, "OSCILLATORS")
line(T, 268, 52, 2, 540)
line(T, 980, 52, 2, 540)
header(T, 36, 50, 222, "OSC")
seg(T, "osc_sel", grid(36, 86, 70, 50, 3, 3), fs=30)
header(T, 36, 150, 222, "TYPE")
seg(T, "osc_type", grid(32, 186, 110, 36, 2, 12), fs=26)
add(T, "ckss", "osc_keytrack", x=66, y=460, k=3)
add(T, "ckss", "osc_retrig", x=182, y=460, k=3)
text(T, 32, 436, 110, "ON", 22, (0xcf, 0xcf, 0xcf))
text(T, 148, 436, 110, "ON", 22, (0xcf, 0xcf, 0xcf))
text(T, 32, 526, 110, "Keytrack", 26)
text(T, 148, 526, 110, "Retrigger", 26)
# the oscillator shown: COPY, PASTE (lit once an oscillator is copied)
button(T, "osc_copy", 32, 568, 110, 38, "COPY", fs=24)
lit_when(T, "osc_paste", 148, 568, 110, 38, "PASTE", "osc_paste_ok:On", fs=24)
# the wavetable: name and folder, the live waveform, browsing
lcd(T, 292, 52, 668, 140)
readout(T, "wt_name", 302, 54, 380, 64, size=56)
readout(T, "wt_folder", 302, 118, 380, 40, size=40, colour="c97a1c")
# the selected oscillator's waveform, live: WAVE_COLS columns of col_w px, each a filmstrip of its levels (panel_art)
add(T, "wave", "wf_1", x=692, y=58, col_w=2, cols=gen_params.WAVE_COLS, h=gen_params.WAVE_LEVELS)
# a tap on it steps its speed (a clear button over it); the line under it: the speed and the plugin's timing
button(T, "wave_tap", 692, 58, 2 * gen_params.WAVE_COLS, gen_params.WAVE_LEVELS, "", style="clear")
readout(T, "wave_info", 692, 166, 2 * gen_params.WAVE_COLS, 25, size=28, colour="8a6a3a")
# the name and folder are pads (panel_art): a touch gives one the data wheel (MPC's focus ring round it), which then
# steps the table or the folder; a push of the wheel opens the browser. BROWSE WAVETABLES opens it too (the pop-over's
# Tables view, WB_ below); the < > and FOLDER buttons it replaced stay parameters (wt_prev...).
add(T, "pad", "wt_nav", x=296, y=56, w=390, h=62, tap="wt_tap", push="wt_push")
add(T, "pad", "wt_nav", x=296, y=120, w=390, h=40, tap="wt_cat_tap", push="wt_push")
button(T, "wt_browse", 292, 202, 528, 44, "BROWSE WAVETABLES", fs=26)
knob(T, "wt", 932, 224, 44, "", value=False)
text(T, 830, 213, 72, "TABLE", 22, (0xcf, 0xcf, 0xcf), align="right")
# the type's seven parameters (their names per type, two lines: panel_art's per-type strips)
for i in range(7):
    slider(T, "osc_p%d" % (i + 1), 290 + i * 100, 262, 2.7, labels_by="osc_type", lfs=26, llines=2, lmaxw=96,
           value_size=38)
# a value MPC would cut ("Inharmo...") shown whole for a second after its slider is set, kept between the column lines
add(T, "pop", "value_pop", keys=["osc_p%d" % (i + 1) for i in range(7)], w=240, x0=274, x1=976)
knob(T, "osc_pitch", 1124, 140, 130, "Pitch", fs=30, value_size=40)
# Octave: its seven detents 45 degrees apart (not Rogan's +-149.4 sweep), so -2 / +2 sit level with the knob's centre
# and -3 / +3 on the diagonals; each option's number centred (by its ink) on the line its pointer points along
knob(T, "osc_octave", 1124, 404, 96, "", detents=True, value=False, sweep=135)
dial_labels(T, P["osc_octave"], 1124, 404, 80, 135, options("osc_octave"), 26)
text(T, 1064, 512, 120, "Octave", 30)

# ---------------------------------------------------------------------------------------------------------- 1 MIXER
# All pages are sized as the OSC page (tools/text_audit.py): lettering 22 px ALL CAPS or 24-26 px, values at MPC height
# 34-38, headers 24.
T = 1
DIM = (0xcf, 0xcf, 0xcf)
frame(T, 12, 26, 896, 590, "MIXER")
frame(T, 924, 26, 344, 590, "SCENE")
# the sources first (OSC 1-3 and NOISE: one Q-Link group of faders), then the ring modulators and the pre-filter gain
CH = [("o1", "OSC 1"), ("o2", "OSC 2"), ("o3", "OSC 3"), ("noise", "NOISE"), ("r12", "RING 1x2"), ("r23", "RING 2x3"),
      ("pfg", "PRE-FILTER")]
for i, (k, name) in enumerate(CH):
    x0 = 30 + i * 124
    if i:
        line(T, x0 - 7, 52, 2, 546, (0x3a, 0x3a, 0x3a))
    text(T, x0, 48, 112, name, 22)
    add(T, "fader", "mix_%s" % k, x=x0 + 26, y=84, s=1.5, lcd=(x0 + 4, 364, 104, 38), lcd_size=38)
    if k == "pfg":
        text(T, x0, 416, 112, "GAIN", 22, DIM)
        continue
    add(T, "lit", "mute_%s" % k, x=x0 + 10, y=414, size=40)
    add(T, "lit", "solo_%s" % k, x=x0 + 62, y=414, size=40)
    text(T, x0 - 4, 460, 68, "MUTE", 22, DIM)
    text(T, x0 + 48, 460, 68, "SOLO", 22, DIM)
    text(T, x0, 496, 112, "ROUTE", 22, DIM)
    seg(T, "route_%s" % k, [(x0 - 4, 524, 32, 44), (x0 + 30, 524, 52, 44), (x0 + 84, 524, 32, 44)], fs=22)
header(T, 944, 50, 304, "FM ROUTING")
seg(T, "fm_routing", grid(944, 88, 150, 40, 2, 4), fs=26)
knob(T, "fm_depth", 990, 238, 64, "FM Depth", fs=24, value_size=36)
knob(T, "noise_color", 1096, 238, 64, "Noise Color", fs=24, value_size=36)
knob(T, "osc_drift", 1202, 238, 64, "Osc Drift", fs=24, value_size=36)
header(T, 944, 344, 304, "OUTPUT")
text(T, 930, 380, 112, "VOLUME", 22)
add(T, "fader", "sc_volume", x=966, y=410, s=1.0, lcd=None)
knob(T, "sc_pan", 1112, 444, 64, "Pan", fs=24, value_size=36)
knob(T, "sc_width", 1210, 444, 64, "Width", fs=24, value_size=36)

# ---------------------------------------------------------------------------------------------------------- 2 FILTER
T = 2
frame(T, 12, 26, 860, 128, "CONFIG")
frame(T, 888, 26, 380, 128, "WAVESHAPER")
frame(T, 12, 190, 470, 426, "FILTER 1")
frame(T, 498, 190, 284, 426, "BLOCK")
frame(T, 798, 190, 470, 426, "FILTER 2")
seg(T, "fb_config", grid(30, 60, 98, 56, 8, 8), fs=26)
popup(T, "ws_type", 906, 60, 260, 56)
knob(T, "ws_drive", 1210, 84, 52, "", value=False)
text(T, 1160, 116, 100, "DRIVE", 22, DIM)
for n, x0 in ((1, 12), (2, 798)):
    popup(T, "f%d_type" % n, x0 + 18, 214, 250, 50)
    knob(T, "f%d_subtype" % n, x0 + 406, 236, 40, "", value=True, vw=90, value_size=30)
    text(T, x0 + 270, 228, 90, "SUB", 22, DIM, align="right")
    for i, (k, lab) in enumerate((("cutoff", "Cutoff"), ("res", "Resonance"), ("env", "FEG Amt"), ("ktrk", "Keytrack"))):
        slider(T, "f%d_%s" % (n, k), x0 + 32 + i * 110, 296, 2.3, lab, fs=26, value_size=36)
add(T, "pop", "value_pop", keys=["f1_subtype", "f2_subtype"], w=270)    # "High -> High -> High, Second"
add(T, "lit", "f2_linkres", x=818, y=572, size=34)
text(T, 858, 578, 150, "LINK RESONANCE", 22, align="left")
add(T, "lit", "f2_offset", x=1016, y=572, size=34)
text(T, 1056, 578, 210, "FILTER 2 OFFSET MODE", 22, align="left")
for i, (k, lab) in enumerate((("feedback", "Feedback"), ("f_balance", "Balance"), ("highpass", "Highpass"))):
    slider(T, k, 518 + i * 90, 296, 2.3, lab, colour="yellow", fs=24, value_size=32)

# ---------------------------------------------------------------------------------------------------------- 3 ENV / LFO
T = 3
# ENVELOPES narrowed (2026-12-11) to give the LFO frame the room: the sliders 72 px apart, DIGITAL / ANALOG smaller,
# each curve shape a list (A / D / R, a popup) instead of a knob and its value. A popup's value is MPC height 26 in
# w - 44 px (the arrow has the rest): 124 px fits "Quadratic"
ENV_W = 468
LX = 12 + ENV_W + 16                 # the LFO frame's left edge
LW = 1268 - LX                       # and its width
LI = LX + 16                         # its inside's left edge
LIW = LW - 34                        # and width
frame(T, 12, 26, ENV_W, 590, "ENVELOPES")
frame(T, LX, 26, LW, 590, "LFO")
# the two envelopes one above the other (side by side their eight sliders were too close for readable values)
for gi, (pre, title, col) in enumerate((("aeg", "AMP EG", "red"), ("feg", "FILTER EG", "yellow"))):
    y0 = 50 + gi * 286
    header(T, 30, y0, ENV_W - 36, title)
    for i, k in enumerate("adsr"):
        slider(T, "%s_%s" % (pre, k), 34 + i * 72, y0 + 38, 1.5, k.upper(), colour=col, fs=30, value_size=34)
    seg(T, "%s_mode" % pre, [(334, y0 + 40, 124, 38), (334, y0 + 82, 124, 38)], ["DIGITAL", "ANALOG"], fs=22)
    for i, (k, lab) in enumerate((("ash", "A"), ("dsh", "D"), ("rsh", "R"))):
        text(T, 308, y0 + 140 + i * 48, 24, lab, 24, DIM, align="left")
        popup(T, "%s_%s" % (pre, k), 334, y0 + 134 + i * 48, 124, 40)
# The LFO frame (2026-12-13, chosen from tools/lfo_layouts.py's searches): in reading order, the LFO (all 12: LFO 1-6,
# S-LFO 1-6, the groups apart and the S-LFOs on a tinted plate), the LFO view across the frame (its wave through its EG,
# src/lfo_view.h), then left to right what makes it: TRIGGER and UNIPOLAR over the shapes, the shape's parameters (a
# column of knobs, each name and value beside it), the EG it goes through last.
LFO_GRP = 14                          # px more between the LFO and S-LFO groups
LFO_TINT = (0x30, 0x36, 0x42)         # the S-LFO group's plate


def lfo_buttons(tab, x, y, w, h, texts, fs, heads=None):
    """lfo_sel's 12 buttons in a row: LFO 1-6, a gap, S-LFO 1-6 on a tinted plate; heads: a heading over each group"""
    cw = (w - LFO_GRP - 10 * 4) / 12
    rects = [(round(x + i * (cw + 4) + (LFO_GRP if i >= 6 else 0)), y, round(cw), h) for i in range(12)]
    gx = rects[6][0]
    line(tab, gx - 5, y - 5 - (28 if heads else 0), x + w - gx + 10, h + 10 + (28 if heads else 0), LFO_TINT)
    if heads:
        text(tab, x, y - 28, rects[5][0] + rects[5][2] - x, heads[0], 22, DIM)
        text(tab, gx, y - 28, x + w - gx, heads[1], 22, (0xa8, 0xb8, 0xd0))
    return seg(tab, "lfo_sel", rects, texts, fs=fs)


LV_X, LV_Y = LI, 132
lfo_buttons(T, LI, 80, LIW, 40, [str(i % 6 + 1) for i in range(12)], 28, heads=("LFO", "S-LFO"))
lcd(T, LV_X, LV_Y, LIW, 104)
_lvx = LV_X + (LIW - gen_params.LV_COLS * gen_params.LV_COL_W) // 2
_lvy = LV_Y + (104 - gen_params.LV_LEVELS) // 2
add(T, "wave", "lvt_1", bot="lvb_1", x=_lvx, y=_lvy, col_w=gen_params.LV_COL_W, cols=gen_params.LV_COLS,
    h=gen_params.LV_LEVELS)
add(T, "egline", "lve_1", x=_lvx, y=_lvy, col_w=gen_params.LV_COL_W, cols=gen_params.LV_COLS,
    half=gen_params.LV_LEVELS // 2, span=gen_params.LV_EG_SPAN, mirror_when=("lv_mirror", 1, 2))
# left: TRIGGER (a list) and UNIPOLAR over the shapes
text(T, LI, 250, 170, "TRIGGER", 22, DIM, align="left")
popup(T, "lfo_trig", LI, 278, 170, 44)
add(T, "lit", "lfo_uni", x=LI, y=334, size=36)
text(T, LI + 44, 340, 120, "UNIPOLAR", 22, align="left")
seg(T, "lfo_shape", grid(LI, 382, 112, 40, 2, 10, gx=6, gy=6), fs=24)
# middle: the shape's parameters
for i, (k, lab) in enumerate((("lfo_rate", "Rate"), ("lfo_phase", "Phase"), ("lfo_amp", "Amplitude"),
                              ("lfo_deform", "Deform"))):
    cx, cy = LI + 250 + 25, 248 + 33 + i * 74
    knob(T, k, cx, cy, 50, "", value=True, value_side="right", vw=136, value_size=36, value_dy=14)
    text(T, cx + 31, cy - 32, 136, lab, 26, align="left")
# Rate's SYNC (in note lengths: Surge's Tempo Sync), right of its name. Touch only: the LFO's Q-Link groups are full
add(T, "lit", "lfo_sync", x=LI + 362, y=252, size=28)
text(T, LI + 394, 254, 64, "SYNC", 22, align="left")
# the LFO shown: COPY, PASTE (lit once an LFO is copied), under its knobs
button(T, "lfo_copy", LI + 250, 560, 100, 44, "COPY", fs=24)
lit_when(T, "lfo_paste", LI + 356, 560, 100, 44, "PASTE", "lfo_paste_ok:On", fs=24)
# right: the EG, last
EG_X = 1250 - 276
header(T, EG_X, 248, 276, "LFO EG")
for i, k in enumerate(("delay", "attack", "hold", "decay", "sustain", "release")):
    slider(T, "lfo_%s" % k, round(EG_X + 46 - 12 + (i % 3) * 92), 284 + (i // 3) * 160, 1.1, k.capitalize(), fs=24,
           value_size=32)

# ---------------------------------------------------------------------------------------------------------- 4 STEP SEQ
T = 4
# Sub-pages (SUBPAGES): STEP SEQ and LOOP show the step sequencer (LOOP: its loop and the LFO on the Q-Links), MSEG and
# FORMULA their editors (to come; for now a frame saying so). The LFO's buttons are on all of them.
on("STEP SEQ", "LOOP")
frame(T, 12, 26, 1256, 590, "STEP SEQUENCER")
text(T, 30, 52, 600, "The selected LFO plays these steps", 22, DIM, align="left")
text(T, 30, 78, 600, "when its shape is Step Seq.", 22, DIM, align="left")
for i in range(16):
    slider(T, "seq_%d" % (i + 1), 34 + i * 74, 116, 2.5, str(i + 1), colour="orange", fs=26, bipolar=True,
           value_size=38)
# each step's envelope retriggers (Surge's trigmask): F the Filter EG, A the Amp EG, under the step's value
for i in range(16):
    for j, (k, lab) in enumerate((("seq_feg", "F"), ("seq_aeg", "A"))):
        add(T, "lit", "%s_%d" % (k, i + 1), x=31 + i * 74 + j * 34, y=416, size=30)
        text(T, 31 + i * 74 + j * 34, 450, 30, lab, 22, DIM)
text(T, 520, 500, 240, "RETRIGGER (LFO 1-6)", 22, DIM)
text(T, 520, 528, 240, "F: Filter EG   A: Amp EG", 22, DIM)
knob(T, "seq_start", 480, 524, 50, "", value=True, value_size=32)
knob(T, "seq_end", 800, 524, 50, "", value=True, value_size=32)
text(T, 280, 512, 160, "LOOP START", 24, align="right")
text(T, 840, 512, 160, "LOOP END", 24, align="left")
# MSEG: the selected LFO's MSEG (src/mseg_edit.h, gen_params "the MSEG editor"). Its curve (MS_CURVE: two bands of
# MSEG_BAND px, above and below zero) and the point marks under it; touch strips over both (a tap selects the nearest
# point, a drag moves it, the wheel steps); under them the selected point and its segment, ADD / DELETE, LOOP and MODE.
on("MSEG")
frame(T, 12, 26, 1256, 590, "MSEG")
readout(T, "ms_info", 70, 52, 570, 44, size=34, colour="cfcfcf")
MS_X, MS_Y = 40, 112
MS_W, MS_CURVE, MS_MARK = gen_params.MSEG_COLS * gen_params.MSEG_COL_W, 2 * gen_params.MSEG_BAND, 24
lcd(T, MS_X - 8, MS_Y - 8, MS_W + 16, MS_CURVE + MS_MARK + 16)
add(T, "mseg", "msut_1", x=MS_X, y=MS_Y, cols=gen_params.MSEG_COLS, col_w=gen_params.MSEG_COL_W,
    band=gen_params.MSEG_BAND, mark_h=MS_MARK)
_pw = MS_W // gen_params.MSEG_PADS
for i in range(gen_params.MSEG_PADS):
    add(T, "pad", "ms_drag", x=MS_X + i * _pw, y=MS_Y, w=_pw, h=MS_CURVE + MS_MARK, tap="ms_tap_%d" % (i + 1),
        push="ms_tap_%d" % (i + 1), kh=gen_params.MSEG_DRAG_PX)
button(T, "ms_prev", 30, 430, 64, 60, "<", fs=30)
knob(T, "ms_point", 152, 458, 64, "Point", fs=26, value_size=36)
button(T, "ms_next", 210, 430, 64, 60, ">", fs=30)
for _k, _lab, _x in (("ms_value", "Value", 384), ("ms_time", "Time", 524), ("ms_bend", "Bend", 664)):
    knob(T, _k, _x, 458, 64, _lab, fs=26, value_size=36)
text(T, 752, 404, 230, "CURVE", 22, DIM, align="left")
popup(T, "ms_type", 752, 432, 230, 50)
button(T, "ms_add", 752, 510, 110, 50, "ADD", fs=24)
button(T, "ms_del", 872, 510, 110, 50, "DELETE", fs=24)
text(T, 1012, 404, 230, "LOOP", 22, DIM, align="left")
seg(T, "ms_loop", grid(1012, 432, 76, 50, 3, 3, gx=4), ["ONCE", "LOOP", "GATED"], fs=22)
text(T, 1012, 494, 230, "MODE", 22, DIM, align="left")
seg(T, "ms_mode", grid(1012, 522, 116, 50, 2, 2, gx=4), ["LFO", "ENVELOPE"], fs=22)
# FORMULA: the selected LFO's formula, read only (gen_params "the formula view"): FS_LINES lines, each its number (only
# on a line's first part) and its text; a pad over them (a drag scrolls, the wheel a line a click); UP / DOWN a page,
# where it is, SCROLL (the Q-Link)
on("FORMULA")
frame(T, 12, 26, 1256, 590, "FORMULA")
readout(T, "fs_info", 70, 52, 570, 44, size=34, colour="cfcfcf")
FS_Y, FS_P = 112, gen_params.FS_LINE_PX
lcd(T, 32, FS_Y - 8, 1216, gen_params.FS_LINES * FS_P + 16)
for i in range(gen_params.FS_LINES):
    readout(T, "fs_num_%d" % (i + 1), 40, FS_Y + i * FS_P, 60, FS_P - 2, size=34, colour="7a7a7a", align="center")   # (MPC ignores right)
    readout(T, "fs_line_%d" % (i + 1), 114, FS_Y + i * FS_P, 1126, FS_P - 2, size=38, colour="e6e6e6")
add(T, "pad", "fs_drag", x=32, y=FS_Y - 8, w=1216, h=gen_params.FS_LINES * FS_P + 16, tap="fs_tap", push="fs_tap",
    kh=gen_params.FS_DRAG_PX)
_by = FS_Y + gen_params.FS_LINES * FS_P + 22
button(T, "fs_up", 30, _by, 110, 52, "UP", fs=24)
button(T, "fs_down", 150, _by, 110, 52, "DOWN", fs=24)
readout(T, "fs_pos", 280, _by + 4, 500, 44, size=30, colour="cfcfcf")
text(T, 960, _by + 12, 180, "SCROLL", 22, DIM, align="right")
knob(T, "fs_scroll", 1190, _by + 26, 44, "", value=False)
on()
lfo_buttons(T, 650, 50, 598, 44, [str(i + 1) for i in range(6)] + ["S%d" % (i + 1) for i in range(6)], 26)

# ---------------------------------------------------------------------------------------------------------- 5 MOD
# The edited scene's routings as a list (src/engine.cpp, The MOD list), as the desktop Surge XT's: ML_ROWS rows of
# number, SOURCE (a popup of the sources, MOD_LIST's grid: a pick re-routes the row), TARGET (a tap selects the row: a
# radio group over the target cells, lit round the selected one) and DEPTH (a horizontal slider, its value beside it);
# under them NEW (the MOD page's own source list: pick mode, the target tapped on another page), CLEAR (the selected
# row), CLEAR ALL (asks: YES / CANCEL), what was done (ml_info), and the rows shown with UP / DOWN. A row's controls are
# shown while it has a routing (ml_row_r). The rows' depths are the page's Q-Links.
T = 5
ML = {"x": 24, "y": 84, "rh": 58, "pitch": 64}
ML_COLS = {"num": (24, 56), "src": (88, 250), "tgt": (350, 362), "mute": (718, 88), "depth": (814, 300),
           "value": (1120, 140)}
ML_BAR_Y, ML_BAR_H = 546, 54


def ml_row_y(r):
    return ML["y"] + r * ML["pitch"]


frame(T, 12, 26, 1256, 590, "MODULATION")
for name, (x, w) in (("#", ML_COLS["num"]), ("SOURCE", ML_COLS["src"]), ("TARGET", ML_COLS["tgt"]),
                     ("MUTE", ML_COLS["mute"]), ("DEPTH", ML_COLS["depth"])):
    text(T, x + (8 if name not in ("#", "MUTE") else 0), 46, w, name, 22, DIM,
         align="center" if name in ("#", "MUTE") else "left")
line(T, 24, 78, 1232, 2, (0x4a, 0x4a, 0x4a))
for r in range(gen_params.ML_ROWS):
    y = ml_row_y(r)
    _art(T, ("band", 20, y, 1240, ML["rh"]))      # the row's band (panel_art), empty or not
    n = r + 1
    readout(T, "ml_num_%d" % n, ML_COLS["num"][0], y, ML_COLS["num"][1], ML["rh"], size=34, colour="cfcfcf",
            align="center").update(when="ml_row_%d:On" % n)
    popup(T, "ml_src_%d" % n, ML_COLS["src"][0], y + 3, ML_COLS["src"][1], ML["rh"] - 6, when="ml_row_%d:On" % n,
          field="row")
    readout(T, "ml_tgt_%d" % n, ML_COLS["tgt"][0] + 6, y, ML_COLS["tgt"][1] - 12, ML["rh"], size=38,
            colour="ffffff").update(when="ml_row_%d:On" % n)
    # MUTE: its light, and a tap zone over the cell (an UNDO step: ml_mute)
    mx, mw = ML_COLS["mute"]
    add(T, "lit", "ml_muted_%d" % n, x=mx + (mw - 36) // 2, y=y + (ML["rh"] - 36) // 2, size=36,
        when="ml_row_%d:On" % n)
    button(T, "ml_mute_%d" % n, mx, y, mw, ML["rh"], "", style="clear").update(when="ml_row_%d:On" % n)
    add(T, "hslider", "ml_depth_%d" % n, x=ML_COLS["depth"][0], y=y, w=ML_COLS["depth"][1], h=ML["rh"],
        value_rect=(ML_COLS["value"][0], y, ML_COLS["value"][1], ML["rh"]), value_size=36,
        when="ml_row_%d:On" % n, qlink=True, **({"also": "ml_pending:Off"} if n == 1 else {}))
# the selection: a radio group over the target cells (a tap selects the row), the selected one outlined
add(T, "seg", "ml_sel", rects=[(ML_COLS["tgt"][0], ml_row_y(r), ML_COLS["tgt"][1], ML["rh"])
                               for r in range(gen_params.ML_ROWS)], texts=[""] * gen_params.ML_ROWS, fs=22,
    look="select", when="ml_row_1:On")
line(T, 24, ML_BAR_Y - 10, 1232, 2, (0x4a, 0x4a, 0x4a))
by, bh = ML_BAR_Y, ML_BAR_H
popup(T, gen_params.mod_list_key(T), 24, by, 130, bh, face="NEW")
button(T, "ml_clear", 164, by, 130, bh, "CLEAR", style="red", fs=26)
button(T, "ml_clear_all", 304, by, 170, bh, "CLEAR ALL", style="red", fs=26)
readout(T, "ml_info", 486, by, 470, bh, size=30, colour="7cc4ff")
button(T, "ml_yes", 740, by, 96, bh, "YES", style="red", fs=26).update(when="ml_ask:On")
button(T, "ml_no", 844, by, 112, bh, "CANCEL", style="dark", fs=26).update(when="ml_ask:On")
readout(T, "ml_pos", 960, by, 116, bh, size=30, colour="cfcfcf", align="center")
button(T, "ml_up", 1080, by, 84, bh, "UP", fs=26)
button(T, "ml_down", 1170, by, 90, bh, "DOWN", fs=26)

# ---------------------------------------------------------------------------------------------------------- 6 FX
T = 6
frame(T, 12, 26, 452, 590, "FX SLOTS")
frame(T, 480, 26, 788, 590, "EFFECT")
# FX SLOTS is the chain (the slots, FX CHAIN, the sends and returns: the second Q-Link page), EFFECT the selected
# slot's effect (its type and ON over its 12 knobs, three rows of 4: the first Q-Link page, a row a group)
for r, name in enumerate(("A INSERT", "B INSERT", "SEND", "GLOBAL")):
    text(T, 26, 68 + r * 70, 92, name, 22, DIM, align="left")
seg(T, "fx_sel", grid(120, 52, 62, 56, 4, 16, gx=6, gy=14), fs=26)
# the selected slot: COPY, PASTE (lit once an effect is copied), SWAP (with the slot copied), right of the slots
button(T, "fx_copy", 386, 52, 66, 56, "COPY", fs=22)
lit_when(T, "fx_paste", 386, 122, 66, 56, "PASTE", "fx_paste_ok:On", fs=22)
lit_when(T, "fx_swap", 386, 192, 66, 56, "SWAP", "fx_swap_ok:On", fs=22)
text(T, 26, 336, 92, "FX CHAIN", 22, DIM, align="left")
popup(T, "fx_bypass", 120, 326, 328, 46)
header(T, 28, 384, 420, "SENDS (SCENE)")
for i in range(4):
    knob(T, "send_%d" % (i + 1), 80 + i * 104, 440, 44, "Send %d" % (i + 1), fs=22, value=False)
header(T, 28, 496, 420, "RETURNS")
for i in range(4):
    knob(T, "ret_%d" % (i + 1), 80 + i * 104, 552, 44, "Return %d" % (i + 1), fs=22, value=False)
popup(T, "fx_type", 500, 54, 300, 58)
add(T, "lit", "fx_on", x=944, y=64, size=38)
text(T, 990, 70, 60, "ON", 24, align="left")
button(T, "fx_presets", 1082, 58, 166, 50, "PRESETS", fs=26)    # the FX presets (the pop-over's view Effects)
for i in range(12):
    knob(T, "fx_p%d" % (i + 1), 578 + (i % 4) * 197, 162 + (i // 4) * 163, 60, "", labels_by="fx_type", value=True,
         lfs=24, llines=2, lmaxw=184, value_size=34, vw=184)
add(T, "pop", "value_pop", keys=["fx_p%d" % (i + 1) for i in range(12)], w=250)    # "Crunchy Groove Wear"

# ---------------------------------------------------------------------------------------------------------- 7 PATCH
T = 7
frame(T, 12, 26, 760, 590, "PATCH")
frame(T, 788, 26, 480, 590, "VOICE")
lcd(T, 30, 54, 724, 104)
readout(T, "patch_browse", 44, 56, 696, 64, size=56)
readout(T, "patch_cat", 44, 118, 696, 38, size=38, colour="c97a1c")
button(T, "patch_prev", 30, 168, 56, 48, "<", fs=30)
button(T, "patch_next", 92, 168, 56, 48, ">", fs=30)
button(T, "cat_prev", 158, 168, 96, 48, "< CAT", fs=24)
button(T, "cat_next", 260, 168, 96, 48, "CAT >", fs=24)
knob(T, "patch", 386, 192, 34, "", value=False)
button(T, "patch_load", 420, 168, 104, 48, "LOAD", style="orange", fs=26)
button(T, "patch_save", 530, 168, 100, 48, "SAVE", fs=26)
button(T, "patch_save_as", 636, 168, 118, 48, "SAVE AS", fs=24)
text(T, 30, 230, 120, "LOADED", 22, DIM, align="left")
readout(T, "patch_name", 124, 222, 630, 40, size=38, colour="ffffff")
header(T, 30, 268, 724, "MACROS")
for i in range(8):
    cx = 74 + i * 90
    knob(T, "macro_%d" % (i + 1), cx, 346, 66, "", value=True, value_dy=34, value_size=34)
    readout(T, "macro_%d_name" % (i + 1), cx - 44, 381, 88, 30, size=26, colour="ffffff", align="center")
    button(T, "macro_%d_rename" % (i + 1), cx - 44, 381, 88, 30, "", style="clear")   # (a tap names it)
# the edited scene's transpose and output, its keytrack root, and the patch's Character (Surge's global one)
header(T, 30, 448, 560, "SCENE")
for i, (k, lab) in enumerate((("scene_octave", "Octave"), ("scene_pitch", "Pitch"), ("vca_gain", "Gain"),
                              ("vca_vel", "Vel > Gain"), ("ktrk_root", "Root Key"))):
    knob(T, k, 84 + i * 112, 516, 56, lab, fs=24, value_size=32)
header(T, 612, 448, 142, "CHARACTER")
seg(T, "character", grid(612, 484, 142, 36, 1, 3), fs=24)
header(T, 806, 50, 120, "SCENE")
seg(T, "scene", [(806, 86, 60, 44), (872, 86, 60, 44)], fs=26)
# the edited scene: COPY, PASTE (lit once a scene is copied): A copied, B shown, PASTE makes B the same
button(T, "scene_copy", 806, 134, 70, 32, "COPY", fs=22)
lit_when(T, "scene_paste", 882, 134, 70, 32, "PASTE", "scene_paste_ok:On", fs=22)
header(T, 960, 50, 290, "SCENE MODE")
seg(T, "scene_mode", grid(960, 86, 142, 38, 2, 4), ["Single", "Key Split", "Dual", "Ch. Split"], fs=26)
header(T, 806, 172, 444, "PLAY MODE")
seg(T, "play_mode", grid(806, 208, 143, 38, 3, 6), fs=26)
# two rows, each one Q-Link group: the voice (Volume first), then the keys (the bends and the split)
for i, (k, lab) in enumerate((("volume", "Volume"), ("poly_limit", "Poly Limit"), ("portamento", "Portamento"))):
    knob(T, k, 872 + i * 156, 336, 70, lab, fs=26, value_size=38)
for i, (k, lab) in enumerate((("bend_up", "Bend Up"), ("bend_dn", "Bend Down"), ("split_key", "Split Point"))):
    knob(T, k, 872 + i * 156, 472, 70, lab, fs=26, value_size=38)
button(T, "tuning", 806, 578, 134, 32, "TUNING", fs=24)
button(T, "settings", 946, 578, 140, 32, "SETTINGS", fs=24)     # (voice and MIDI: the pop-over's Settings view)
button(T, "panic", 1092, 578, 138, 32, "PANIC", style="red", fs=24)

# ---------------------------------------------------------------------------------------------------------- SCENE corner
# A / B on every page, right of the pop-over's triangle: the scene the pages edit, one tap from anywhere (as PATCH's
# SCENE and the pop-over's VOICE). It sits on the page frame's top line like a panel's title; pick mode's bar, added
# after it, covers it while pick mode is on. corner=True: not a Q-Link control (panel_art leaves it out of the
# Q-Link outlines, where PATCH's own SCENE is the one), nor a pick mode target (LEARN for the scene is on PATCH's
# SCENE: gen_params.SCENE_TARGETS), the same on every page.
SCENE_CORNER = [(62, 3, 52, 44), (118, 3, 52, 44)]
on()                                     # on every sub-page
for _t in range(len(TABS)):
    seg(_t, "scene", SCENE_CORNER, fs=28).update(corner=True)

# ---------------------------------------------------------------------------------------------------------- MOD corners
for _t in gen_params.MOD_PAGES:
    mod_corner(_t)
mod_corner(gen_params.MOD_PAGE_NAMES.index("MOD"), own=False)

# ---------------------------------------------------------------------------------------------------------- VOICE / PATCH
# The pop-over (src/engine.cpp, The pop-over): the triangle in every page's top left corner (vp_open) opens it over the
# whole page; panel_art draws its pictures (VP_ART: the header of all, the macro strip of BROWSE and VOICE, then
# BROWSE's, VOICE's or the keyboard's own parts), shown by vp_view, which take every touch the pop-over's controls don't.
# Its controls are on every page, with vp=True (panel_art: drawn over the pop-over's picture, not the page, shared by all
# pages) and view: "browse", "voice", "keys" or None (all). The header (vp_shown): the sub-page tabs (vp_page), the
# loaded patch, REVERT (vp_back; dimmed in the picture otherwise), OPTIONS (BROWSE's) and CLOSE.
# BROWSE: SOURCE, TYPE and the patches, VP_ROWS rows each, with a title row (the column's name, a page up / down; the
# patches' also the search field, its X, the count). panel_art adds what layout.conf can't say (vp_pads(): the same on
# every page): a touch pad over each row and title (pb<x>_tap_<r>, pb<x>_head; their value pb_nav: they take the data
# wheel), a scroll bar right of each column's rows (pb<x>_bar), and the pictures the engine shows by its parameters: the
# selected row's frame (pb<x>_sel), the patch rows' source boxes (pbp_kind_<r>), the frame round the wheel's column
# (pb_focus), the search's placeholder (pb_find_state), the OPTIONS panel (pb_opts, VP_OPTS) under its two switches.
# The keyboard (vp_view Keys, the search field's tap): the text, a line about it, the keys (kb_key; SHIFT's look by
# kb_shift, panel_art). The macros along the bottom of BROWSE and VOICE: BROWSE's don't take the data wheel (nofocus),
# so a tap on one leaves it on the browser. OPTIONS' macro knobs Off (pb_macros) gives BROWSE's lists their place: rows
# VP_ROWS + 1 .. VP_ROWS_MAX, shown only then (a control's also=: a second condition, panel_art adds it), and a picture
# of its own (VP_ART "rows": BROWSE without the macro strip, every row's band).
VP_TRI = 56
VP_HEAD = 60                  # the header's height
VP_ROWS = gen_params.PB_ROWS
VP_ROWS_MAX = gen_params.PB_ROWS_MAX
VP_MACROS_ON, VP_MACROS_OFF = "pb_macros:On", "pb_macros:Off"
VP_COLS = {"s": (12, 286, "SOURCE"), "t": (308, 270, "TYPE"), "p": (588, 680, "PATCHES")}
VP_ROW_Y, VP_ROW_P, VP_ROW_H = 114, 55, 51
VP_BAR_W = 34                 # a column's scroll bar, right of its rows
VP_TITLE = (64, 44)           # the title row: y, height
VP_HEAD_W = {"s": 150, "t": 134, "p": 112}    # the title's pad (the column's name), from the column's left
VP_FIND = (704, 66, 260, 40)  # the search field
VP_INFO_W = 206               # a patch row's source / type, at its right
VP_MACRO_Y = 500              # the macro strip: from here to the bottom
VP_REVERT = (868, 8, 150, 44)
VP_OPTS = (628, 62, 640, 236)                 # the OPTIONS panel
VP_OPTS_ROWS = [("pb_group", "Group the patches by source"), ("pb_info", "Source and type on each patch"),
                ("pb_macros", "Macro knobs under the lists")]
VP_KEYS_Y, VP_KEY_P, VP_KEY_H = 150, 94, 86   # the keyboard's rows
VP_ART = {"head": [], "browse": [], "voice": [], "keys": [], "tables": [], "mods": [], "modsbare": [], "effects": [],
          "tuning": [], "settings": []}
VP_VIEW_WHEN = {"browse": "vp_view:Browse", "voice": "vp_view:Voice", "keys": "vp_view:Keys", "tables": "vp_view:Tables",
                "mods": "vp_view:Mods", "effects": "vp_view:Effects", "tuning": "vp_view:Tuning", "settings": "vp_view:Settings",
                None: "vp_shown:On"}


def vp_rows(x, n=VP_ROWS_MAX, cols=None):
    """the first n rows of column x (of BROWSE, or of cols): [(x, y, w, h)] (left of its scroll bar)"""
    cx0, cw, _ = (cols or VP_COLS)[x]
    return [(cx0, VP_ROW_Y + r * VP_ROW_P, cw - VP_BAR_W - 4, VP_ROW_H) for r in range(n)]


def vp_bar(x, n=VP_ROWS, cols=None):
    """column x's scroll bar (x, y, w, h) along n rows"""
    cx0, cw, _ = (cols or VP_COLS)[x]
    return (cx0 + cw - VP_BAR_W, VP_ROW_Y, VP_BAR_W, (n - 1) * VP_ROW_P + VP_ROW_H)


def vp_also(c, r):
    """row r's (0-based) controls past VP_ROWS: only without the macros"""
    if r >= VP_ROWS:
        c["also"] = VP_MACROS_OFF
    return c


def vp_head(x, cols=None, head_w=None):
    """column x's title pad (x, y, w, h)"""
    return ((cols or VP_COLS)[x][0], VP_TITLE[0], (head_w or VP_HEAD_W)[x], VP_TITLE[1])


def vp_keys():
    """the keyboard's keys: [(x, y, w, h)], in kb_key's order (gen_params.KB_ROWS)"""
    unit = (W - 24 + 6) / 11.0
    out = []
    for r, row in enumerate(gen_params.KB_ROWS):
        u = 0
        for _, span in row:
            out.append((int(round(12 + u * unit)), VP_KEYS_Y + r * VP_KEY_P, int(round(span * unit - 6)), VP_KEY_H))
            u += span
    return out


def vp_corner(tab):
    """the VOICE / PATCH pop-over on page tab"""
    def vp(c, view=None, when=True):
        c.update(vp=True, view=view)
        if when:
            c["when"] = VP_VIEW_WHEN[view]
        return c

    vp(button(tab, "vp_open", 2, 0, VP_TRI, VP_TRI, "", style="clear"), when=False)
    vp(seg(tab, "vp_page", [(70, 6, 180, 48), (256, 6, 180, 48)], ["BROWSE", "VOICE"], fs=28))
    vp(readout(tab, "patch_name", 452, 4, 404, VP_HEAD - 8, size=40, colour="ffffff"))
    vp(button(tab, "vp_revert", *VP_REVERT, "REVERT", style="red", fs=26)).update(when="vp_back:On")
    vp(button(tab, "pb_opts_tap", 1026, 8, 102, 44, "OPTIONS", fs=22), "browse")
    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    ty, th = VP_TITLE
    for x, (cx0, cw, title) in VP_COLS.items():
        vp(button(tab, "pb%s_up" % x, cx0 + cw - 132, ty, 64, th, "UP", fs=22), "browse")
        vp(button(tab, "pb%s_dn" % x, cx0 + cw - 64, ty, 64, th, "DOWN", fs=22), "browse")
        for r, (rx, ry, rw, rh) in enumerate(vp_rows(x)):
            if x == "p":
                vp_also(vp(readout(tab, "pbp_%d" % (r + 1), rx + 12, ry, rw - 24 - VP_INFO_W, rh, size=36,
                                   colour="ffffff"), "browse"), r)
                vp_also(vp(readout(tab, "pbp_info_%d" % (r + 1), rx + rw - 12 - VP_INFO_W, ry, VP_INFO_W, rh, size=26,
                                   colour="9a9a9a", align="right"), "browse"), r)
                vp_also(vp(readout(tab, "pbp_head_%d" % (r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="fb9013"),
                           "browse"), r)
            else:
                vp_also(vp(readout(tab, "pb%s_%d" % (x, r + 1), rx + 12, ry, rw - 24, rh, size=34, colour="e8e8e8"),
                           "browse"), r)
    # the patches' title row: the search field (a tap: the keyboard), its X, the count
    fx, fy, fw, fh = VP_FIND
    vp(readout(tab, "pb_find", fx + 40, fy, fw - 44, fh, size=30, colour="ffffff"), "browse")
    vp(button(tab, "pb_find_open", fx, fy, fw, fh, "", style="clear"), "browse")
    vp(button(tab, "pb_find_clear", fx + fw + 4, fy, 44, fh, "X", fs=24), "browse").update(when="pb_find_state:Text",
                                                                                         also="vp_view:Browse")
    vp(readout(tab, "pb_pos", fx + fw + 50, ty, 1132 - (fx + fw + 50) - 4, th, size=30, colour="cfcfcf", align="right"),
       "browse")
    # OPTIONS: its panel (panel_art) and its switches
    ox, oy, ow, oh = VP_OPTS
    for i, (key, _) in enumerate(VP_OPTS_ROWS):
        y = oy + 62 + i * 56
        vp(seg(tab, key, [(ox + ow - 236, y, 108, 46), (ox + ow - 122, y, 108, 46)], ["OFF", "ON"], fs=26),
           "browse").update(when="pb_opts:On")
    # the macros: the patch's name for each over it, the knob, its value beside it; BROWSE's leave the wheel where it is
    for view in ("browse", "voice"):
        for i in range(8):
            x0 = 12 + i * 157
            also = {"also": VP_MACROS_ON} if view == "browse" else {}
            vp(readout(tab, "macro_%d_name" % (i + 1), x0 + 4, VP_MACRO_Y + 8, 149, 32, size=30, colour="ffffff",
                       align="center"), view).update(also)
            vp(button(tab, "macro_%d_rename" % (i + 1), x0 + 4, VP_MACRO_Y + 8, 149, 32, "", style="clear"),
               view).update(also)
            vp(knob(tab, "macro_%d" % (i + 1), x0 + 40, VP_MACRO_Y + 74, 60, "", value=True, value_side="right", vw=86,
                    value_size=32, nofocus=view == "browse"), view).update(also)
    # VOICE: the scenes, play mode (as PATCH's VOICE frame)
    vp(seg(tab, "scene", [(32, 134, 120, 60), (160, 134, 120, 60)], fs=36), "voice")
    vp(knob(tab, "split_key", 368, 160, 64, "Split Point", fs=24, value_size=32), "voice")
    vp(seg(tab, "scene_mode", grid(32, 298, 194, 52, 2, 4), ["Single", "Key Split", "Dual", "Ch. Split"], fs=28),
       "voice")
    vp(seg(tab, "play_mode", grid(472, 136, 252, 48, 3, 6), fs=28), "voice")
    for i, (k, lab) in enumerate((("poly_limit", "Poly Limit"), ("portamento", "Portamento"), ("bend_up", "Bend Up"),
                                  ("bend_dn", "Bend Down"), ("volume", "Volume"))):
        vp(knob(tab, k, 548 + i * 150, 318, 68, lab, fs=26, value_size=36), "voice")
    vp(button(tab, "panic", 1084, 436, 166, 46, "PANIC", style="red", fs=26), "voice")
    # the keyboard: the text and its line, the keys (option 0, none, has no key)
    vp(readout(tab, "kb_text", 28, 72, 880, 64, size=50, colour="ffffff"), "keys")
    vp(readout(tab, "kb_info", 912, 72, 344, 64, size=30, colour="cfcfcf", align="right"), "keys")
    keys = gen_params.KB_KEYS
    vp(add(tab, "seg", "kb_key", rects=vp_keys(), texts=keys, fss=[40 if len(k) == 1 else 28 for k in keys], fs=40,
           first=1), "keys")


# the pop-over's pictures (panel_art draws them under its controls)
VP_ART["head"] += [("line", 0, VP_HEAD, W, 2, (0x4a, 0x4a, 0x4a))]
VP_ART["voice"] += [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a))]
for _x, (_cx, _cw, _title) in VP_COLS.items():
    VP_ART["browse"].append(("text", _cx + 4, 72, 200, _title, 24, (0xcf, 0xcf, 0xcf), "left"))
VP_ART["browse"].append(("field",) + VP_FIND)
# BROWSE without the macros (pb_macros Off): its own picture, every row's band and no macro strip
VP_ART["rows"] = list(VP_ART["browse"]) + [("band",) + _r for _x in VP_COLS for _r in vp_rows(_x)]
VP_ART["browse"] = [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a))] + VP_ART["browse"] + \
    [("band",) + _r for _x in VP_COLS for _r in vp_rows(_x, VP_ROWS)]
VP_ART["voice"] += [("frame", 12, 76, 424, 414, "SCENE"), ("frame", 452, 76, 816, 414, "PLAY"),
                    ("header", 32, 96, 248, "EDIT SCENE"), ("header", 32, 262, 388, "SCENE MODE"),
                    ("header", 472, 98, 776, "PLAY MODE")]
VP_ART["keys"] += [("lcd", 12, 70, W - 24, 68)]

for _t in range(len(TABS)):
    vp_corner(_t)

# ---------------------------------------------------------------------------------------------------------- WAVETABLES
# The wavetable browser (src/engine.cpp, The wavetable browser): the pop-over's view Tables, on the OSC page only (its
# BROWSE WAVETABLES, or a push of the wheel on the name or folder). Its own header: WAVETABLES, the oscillator (OSC 1
# 2 3: osc_sel again), RESCAN, then REVERT, OPTIONS and CLOSE where the patch pop-over has them. The patch browser's
# lists on the same parameters (the engine fills them with the wavetables) in WB_COLS: SOURCE, FOLDER, TABLES (with the
# search and the count), WB_ROWS rows each (the knobs under them are always there); panel_art adds their pads, scroll
# bars, frames and boxes as for BROWSE (vp_pads). Right of them the oscillator's table as the OSC page's LCD shows it:
# name, folder, the live waveform (wf_ / wb_ again). Along the bottom where BROWSE has the macros: the oscillator's
# seven parameters and Pitch, each under its name for the type (osc_pname_<n>), as the OSC page's first eight Q-Links.
WB_COLS = {"s": (12, 214, "SOURCE"), "t": (234, 250, "FOLDER"), "p": (492, 500, "TABLES")}
WB_HEAD_W = {"s": 150, "t": 140, "p": 92}
WB_ROWS = VP_ROWS
WB_FIND = (588, 66, 180, 40)
WB_INFO_W = 170
WB_LCD = (1002, 64, 266, 432)
WB_WAVE = (1007, 214)          # the waveform's top left (gen_params.WAVE_COLS columns of 2 px, WAVE_LEVELS tall)
WB_HEADER = [(70, 30, "WAVETABLES"), (262, 22, "OSC")]   # (x, size, text) left in the header
WB_OSC = [(306 + i * 66, 6, 60, 48) for i in range(3)]
WB_RESCAN = (528, 8, 132, 44)


def wb_view(tab):
    """the wavetable browser on page tab (the OSC page)"""
    def vp(c):
        c.update(vp=True, view="tables", when=VP_VIEW_WHEN["tables"])
        return c

    vp(seg(tab, "osc_sel", WB_OSC, fs=30))
    vp(button(tab, "wt_rescan", *WB_RESCAN, "RESCAN", fs=24))
    vp(button(tab, "pb_opts_tap", 1026, 8, 102, 44, "OPTIONS", fs=22))
    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    ty, th = VP_TITLE
    for x, (cx0, cw, title) in WB_COLS.items():
        vp(button(tab, "pb%s_up" % x, cx0 + cw - 112, ty, 56, th, "UP", fs=22))
        vp(button(tab, "pb%s_dn" % x, cx0 + cw - 56, ty, 56, th, "DOWN", fs=22))
        for r, (rx, ry, rw, rh) in enumerate(vp_rows(x, WB_ROWS, WB_COLS)):
            if x == "p":
                vp(readout(tab, "pbp_%d" % (r + 1), rx + 12, ry, rw - 24 - WB_INFO_W, rh, size=34, colour="ffffff"))
                vp(readout(tab, "pbp_info_%d" % (r + 1), rx + rw - 12 - WB_INFO_W, ry, WB_INFO_W, rh, size=24,
                           colour="9a9a9a", align="right"))
                vp(readout(tab, "pbp_head_%d" % (r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="fb9013"))
            else:
                vp(readout(tab, "pb%s_%d" % (x, r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="e8e8e8"))
    fx, fy, fw, fh = WB_FIND
    vp(readout(tab, "pb_find", fx + 40, fy, fw - 44, fh, size=30, colour="ffffff"))
    vp(button(tab, "pb_find_open", fx, fy, fw, fh, "", style="clear"))
    vp(button(tab, "pb_find_clear", fx + fw + 4, fy, 40, fh, "X", fs=24)).update(when="pb_find_state:Text",
                                                                                also="vp_view:Tables")
    up = WB_COLS["p"][0] + WB_COLS["p"][1] - 112
    vp(readout(tab, "pb_pos", fx + fw + 48, VP_TITLE[0], up - (fx + fw + 48) - 6, VP_TITLE[1], size=28, colour="cfcfcf",
               align="right"))
    # the oscillator's table, as on the OSC page
    lx, ly, lw, lh = WB_LCD
    vp(readout(tab, "wt_name", lx + 10, ly + 8, lw - 20, 56, size=40))
    vp(readout(tab, "wt_folder", lx + 10, ly + 66, lw - 20, 40, size=28, colour="c97a1c"))
    vp(add(tab, "wave", "wf_1", x=WB_WAVE[0], y=WB_WAVE[1], col_w=2, cols=gen_params.WAVE_COLS,
           h=gen_params.WAVE_LEVELS))
    # the oscillator's parameters and Pitch: the page's first eight Q-Links; a touch leaves the wheel on the lists
    for i in range(8):
        x0 = 12 + i * 157
        if i < 7:
            vp(readout(tab, "osc_pname_%d" % (i + 1), x0 + 4, VP_MACRO_Y + 8, 149, 32, size=30, colour="ffffff",
                       align="center"))
        key = "osc_p%d" % (i + 1) if i < 7 else "osc_pitch"
        vp(knob(tab, key, x0 + 40, VP_MACRO_Y + 74, 60, "", value=True, value_side="right", vw=86, value_size=32,
                nofocus=True))


wb_view(0)
VP_ART["tables"] += [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a)), ("lcd",) + WB_LCD, ("field",) + WB_FIND]
VP_ART["tables"] += [("text", x, 14 if size > 24 else 18, 200, t, size, (0xff, 0xff, 0xff) if size > 24 else
                      (0xcf, 0xcf, 0xcf), "left") for x, size, t in WB_HEADER]
for _x, (_cx, _cw, _title) in WB_COLS.items():
    VP_ART["tables"].append(("text", _cx + 4, 72, 200, _title, 24, (0xcf, 0xcf, 0xcf), "left"))
VP_ART["tables"] += [("band",) + _r for _x in WB_COLS for _r in vp_rows(_x, WB_ROWS, WB_COLS)]
VP_ART["tables"] += [("text", 12 + 7 * 157 + 4, VP_MACRO_Y + 11, 149, "Pitch", 20, (0xff, 0xff, 0xff), "center"),
                     ("text", WB_LCD[0] + 10, WB_WAVE[1] + gen_params.WAVE_LEVELS + 24, WB_LCD[2] - 20,
                      "Q-Links: the knobs below", 22, (0x8a, 0x8a, 0x8a), "center")]

# ---------------------------------------------------------------------------------------------------------- LFO PRESETS
# The modulator presets (src/engine.cpp, Modulator presets): the pop-over's view Mods, from pick mode's PRESET on any
# page with the bar. Its header: LFO PRESETS, the LFO and the control they load into (mp_target), REVERT where the patch
# pop-over has it, CLOSE. BROWSE's lists in BROWSE's columns on the same parameters (the engine fills them with the
# presets): SOURCE, TYPE, PRESETS (the search, the count), VP_ROWS rows each. SOURCE has at most three (All, Factory,
# User): under them a box, THE LFO, says what else it modulates (mp_info, mp_info_2..: a line each, the engine wraps
# them). Under the lists where BROWSE has the macros: the LFO's knobs (the ENV / LFO page's: shown with their names
# only while mp_knobs is On, the picture "mods"; "modsbare" without the names).
MP_HEADER = (70, 30, "LFO PRESETS")
MP_TARGET = (300, 4, 560, VP_HEAD - 8)
MP_SRC_ROWS = 3                       # SOURCE's rows the presets can fill; the box under them
MP_BOX = (12, VP_ROW_Y + MP_SRC_ROWS * VP_ROW_P + 4, VP_COLS["s"][1] - VP_BAR_W - 4,
          VP_MACRO_Y - 8 - (VP_ROW_Y + MP_SRC_ROWS * VP_ROW_P + 4))
MP_LINE_Y, MP_LINE_P = MP_BOX[1] + 34, 40
MP_KNOB_Y = VP_MACRO_Y + 74           # the knobs' centre (as BROWSE's macros): their names over them


def mp_view(tab):
    """the modulator presets on page tab"""
    def vp(c):
        c.update(vp=True, view="mods", when=VP_VIEW_WHEN["mods"])
        return c

    vp(readout(tab, "mp_target", *MP_TARGET, size=32, colour="ffffff"))
    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    ty, th = VP_TITLE
    for x, (cx0, cw, title) in VP_COLS.items():
        vp(button(tab, "pb%s_up" % x, cx0 + cw - 132, ty, 64, th, "UP", fs=22))
        vp(button(tab, "pb%s_dn" % x, cx0 + cw - 64, ty, 64, th, "DOWN", fs=22))
        for r, (rx, ry, rw, rh) in enumerate(vp_rows(x, VP_ROWS)):
            if x == "p":
                vp(readout(tab, "pbp_%d" % (r + 1), rx + 12, ry, rw - 24 - VP_INFO_W, rh, size=36, colour="ffffff"))
                vp(readout(tab, "pbp_info_%d" % (r + 1), rx + rw - 12 - VP_INFO_W, ry, VP_INFO_W, rh, size=26,
                           colour="9a9a9a", align="right"))
                vp(readout(tab, "pbp_head_%d" % (r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="fb9013"))
            else:
                vp(readout(tab, "pb%s_%d" % (x, r + 1), rx + 12, ry, rw - 24, rh, size=34, colour="e8e8e8"))
    fx, fy, fw, fh = VP_FIND
    vp(readout(tab, "pb_find", fx + 40, fy, fw - 44, fh, size=30, colour="ffffff"))
    vp(button(tab, "pb_find_open", fx, fy, fw, fh, "", style="clear"))
    vp(button(tab, "pb_find_clear", fx + fw + 4, fy, 44, fh, "X", fs=24)).update(when="pb_find_state:Text",
                                                                                also="vp_view:Mods")
    vp(readout(tab, "pb_pos", fx + fw + 50, ty, 1132 - (fx + fw + 50) - 4, th, size=30, colour="cfcfcf", align="right"))
    bx, by, bw, bh = MP_BOX
    for n in range(gen_params.MP_INFO_LINES):
        vp(readout(tab, "mp_info" if n == 0 else "mp_info_%d" % (n + 1), bx + 12, MP_LINE_Y + n * MP_LINE_P, bw - 24,
                   MP_LINE_P - 2, size=34, colour="ffc23d"))
    for i, (key, _) in enumerate(gen_params.MP_KNOBS):
        x0 = 12 + i * 157
        vp(knob(tab, key, x0 + 40, MP_KNOB_Y, 60, "", value=True, value_side="right", vw=86, value_size=32,
                nofocus=True)).update(also="mp_knobs:On")


for _t in gen_params.MOD_PAGES:
    mp_view(_t)
VP_ART["mods"] += [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a)), ("field",) + VP_FIND,
                   ("text", MP_HEADER[0], 14, 220, MP_HEADER[2], MP_HEADER[1], (0xff, 0xff, 0xff), "left")]
for _x, (_cx, _cw, _title) in VP_COLS.items():
    VP_ART["mods"].append(("text", _cx + 4, 72, 200, "PRESETS" if _x == "p" else _title, 24, (0xcf, 0xcf, 0xcf),
                           "left"))
VP_ART["mods"] += [("band",) + _r for _x in VP_COLS for _r in vp_rows(_x, MP_SRC_ROWS if _x == "s" else VP_ROWS)]
VP_ART["mods"] += [("lcd",) + MP_BOX, ("text", MP_BOX[0] + 12, MP_BOX[1] + 8, MP_BOX[2] - 24, "THE LFO", 22,
                                       (0xcf, 0xcf, 0xcf), "left")]
VP_ART["modsbare"] = list(VP_ART["mods"])
VP_ART["mods"] += [("text", 12 + i * 157 + 4, VP_MACRO_Y + 11, 149, _n, 26, (0xff, 0xff, 0xff), "center")
                   for i, (_k, _n) in enumerate(gen_params.MP_KNOBS)]

# ---------------------------------------------------------------------------------------------------------- FX PRESETS
# The FX presets (src/engine.cpp, FX presets): the pop-over's view Effects, on the FX page only (its PRESETS). Its
# header: FX PRESETS, the slot and effect they load into (fp_target), SAVE (the keyboard names the slot as a user
# preset), REVERT where the patch pop-over has it, CLOSE.
# BROWSE's lists in BROWSE's columns on the same parameters (the engine fills them with the presets): SOURCE, TYPE (the
# effects), PRESETS (the search, the count), VP_ROWS rows each. Under them where BROWSE has the macros: the slot's first
# FP_KNOBS parameters (the FX page's fx_p1..), each under its name for the effect (fx_pname_<n>).
FP_HEADER = (70, 30, "FX PRESETS")
FP_TARGET = (300, 4, 420, VP_HEAD - 8)
FP_SAVE = (728, 8, 132, 44)   # SAVE: the slot as a user preset, named on the keyboard


def fp_view(tab):
    """the FX presets on page tab (the FX page)"""
    def vp(c):
        c.update(vp=True, view="effects", when=VP_VIEW_WHEN["effects"])
        return c

    vp(readout(tab, "fp_target", *FP_TARGET, size=32, colour="ffffff"))
    vp(button(tab, "fp_save", *FP_SAVE, "SAVE", fs=24))
    vp(button(tab, "pb_opts_tap", 1026, 8, 102, 44, "OPTIONS", fs=22))
    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    ty, th = VP_TITLE
    for x, (cx0, cw, title) in VP_COLS.items():
        vp(button(tab, "pb%s_up" % x, cx0 + cw - 132, ty, 64, th, "UP", fs=22))
        vp(button(tab, "pb%s_dn" % x, cx0 + cw - 64, ty, 64, th, "DOWN", fs=22))
        for r, (rx, ry, rw, rh) in enumerate(vp_rows(x, VP_ROWS)):
            if x == "p":
                vp(readout(tab, "pbp_%d" % (r + 1), rx + 12, ry, rw - 24 - VP_INFO_W, rh, size=36, colour="ffffff"))
                vp(readout(tab, "pbp_info_%d" % (r + 1), rx + rw - 12 - VP_INFO_W, ry, VP_INFO_W, rh, size=26,
                           colour="9a9a9a", align="right"))
                vp(readout(tab, "pbp_head_%d" % (r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="fb9013"))
            else:
                vp(readout(tab, "pb%s_%d" % (x, r + 1), rx + 12, ry, rw - 24, rh, size=34, colour="e8e8e8"))
    fx, fy, fw, fh = VP_FIND
    vp(readout(tab, "pb_find", fx + 40, fy, fw - 44, fh, size=30, colour="ffffff"))
    vp(button(tab, "pb_find_open", fx, fy, fw, fh, "", style="clear"))
    vp(button(tab, "pb_find_clear", fx + fw + 4, fy, 44, fh, "X", fs=24)).update(when="pb_find_state:Text",
                                                                                also="vp_view:Effects")
    vp(readout(tab, "pb_pos", fx + fw + 50, ty, 1132 - (fx + fw + 50) - 4, th, size=30, colour="cfcfcf", align="right"))
    # the slot's parameters: the FX page's knobs (its Q-Links turn the same ones); a touch leaves the wheel on the lists
    for i in range(gen_params.FP_KNOBS):
        x0 = 12 + i * 157
        vp(readout(tab, "fx_pname_%d" % (i + 1), x0 + 4, VP_MACRO_Y + 8, 149, 32, size=30, colour="ffffff",
                   align="center"))
        vp(knob(tab, "fx_p%d" % (i + 1), x0 + 40, VP_MACRO_Y + 74, 60, "", value=True, value_side="right", vw=86,
                value_size=32, nofocus=True))


fp_view(TABS.index("FX"))
VP_ART["effects"] += [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a)), ("field",) + VP_FIND,
                      ("text", FP_HEADER[0], 14, 220, FP_HEADER[2], FP_HEADER[1], (0xff, 0xff, 0xff), "left")]
for _x, (_cx, _cw, _title) in VP_COLS.items():
    VP_ART["effects"].append(("text", _cx + 4, 72, 200, "PRESETS" if _x == "p" else _title, 24, (0xcf, 0xcf, 0xcf),
                              "left"))
VP_ART["effects"] += [("band",) + _r for _x in VP_COLS for _r in vp_rows(_x, VP_ROWS)]

# ---------------------------------------------------------------------------------------------------------- TUNING
# The tuning browser (src/engine.cpp, Tuning): the pop-over's view Tuning, on PATCH only (its TUNING). Its header:
# TUNING, the scale and mapping now (tn_now), STANDARD (12-TET on Concert C), REVERT where the patch pop-over has it,
# OPTIONS, CLOSE. BROWSE's lists in BROWSE's columns on the same parameters: SOURCE, TYPE (Scales, Linear
# Temperaments, Mappings), the files (the search, the count), VP_ROWS rows each. Under them where BROWSE has the
# macros: what the scale is (tn_scale) and where the mapping puts it (tn_map).
TN_HEADER = (70, 30, "TUNING")
TN_NOW = (250, 4, 470, VP_HEAD - 8)
TN_STANDARD = (728, 8, 132, 44)


def tn_view(tab):
    """the tuning browser on page tab (PATCH)"""
    def vp(c):
        c.update(vp=True, view="tuning", when=VP_VIEW_WHEN["tuning"])
        return c

    vp(readout(tab, "tn_now", *TN_NOW, size=32, colour="ffffff"))
    vp(button(tab, "tn_standard", *TN_STANDARD, "STANDARD", fs=22))
    vp(button(tab, "pb_opts_tap", 1026, 8, 102, 44, "OPTIONS", fs=22))
    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    ty, th = VP_TITLE
    for x, (cx0, cw, title) in VP_COLS.items():
        vp(button(tab, "pb%s_up" % x, cx0 + cw - 132, ty, 64, th, "UP", fs=22))
        vp(button(tab, "pb%s_dn" % x, cx0 + cw - 64, ty, 64, th, "DOWN", fs=22))
        for r, (rx, ry, rw, rh) in enumerate(vp_rows(x, VP_ROWS)):
            if x == "p":
                vp(readout(tab, "pbp_%d" % (r + 1), rx + 12, ry, rw - 24 - VP_INFO_W, rh, size=36, colour="ffffff"))
                vp(readout(tab, "pbp_info_%d" % (r + 1), rx + rw - 12 - VP_INFO_W, ry, VP_INFO_W, rh, size=26,
                           colour="9a9a9a", align="right"))
                vp(readout(tab, "pbp_head_%d" % (r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="fb9013"))
            else:
                vp(readout(tab, "pb%s_%d" % (x, r + 1), rx + 12, ry, rw - 24, rh, size=34, colour="e8e8e8"))
    fx, fy, fw, fh = VP_FIND
    vp(readout(tab, "pb_find", fx + 40, fy, fw - 44, fh, size=30, colour="ffffff"))
    vp(button(tab, "pb_find_open", fx, fy, fw, fh, "", style="clear"))
    vp(button(tab, "pb_find_clear", fx + fw + 4, fy, 44, fh, "X", fs=24)).update(when="pb_find_state:Text",
                                                                                also="vp_view:Tuning")
    vp(readout(tab, "pb_pos", fx + fw + 50, ty, 1132 - (fx + fw + 50) - 4, th, size=30, colour="cfcfcf", align="right"))
    vp(readout(tab, "tn_scale", 24, VP_MACRO_Y + 24, W - 48, 44, size=32, colour="ffffff"))
    vp(readout(tab, "tn_map", 24, VP_MACRO_Y + 74, W - 48, 44, size=32, colour="cfcfcf"))


tn_view(TABS.index("PATCH"))

# The Settings view (2026-12-18; the engine's Voice and MIDI settings), PATCH's SETTINGS: left the edited scene's
# (Scene A / B to choose it), right the output's and MPE (the instrument's, kept with the project)
ST_L, ST_R, ST_Y, ST_H = (16, 604), (636, 628), 84, 528


def st_view(tab):
    def vp(c):
        c.update(vp=True, view="settings", when=VP_VIEW_WHEN["settings"])
        return c

    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    lx = ST_L[0] + 18
    vp(seg(tab, "scene", [(lx + 168, 104, 100, 48), (lx + 276, 104, 100, 48)], ["A", "B"], fs=30))
    vp(seg(tab, "mono_priority", grid(lx, 202, 136, 50, 4, 4, gx=8), fs=26))
    vp(seg(tab, "mono_env", grid(lx, 298, 280, 50, 2, 2, gx=8), ["From Zero", "Continue"], fs=26))
    vp(seg(tab, "poly_repeat", grid(lx, 394, 280, 50, 2, 2, gx=8), fs=26))
    vp(seg(tab, "scene_clip", grid(lx, 490, 184, 50, 3, 3, gx=8), fs=26))
    rx = ST_R[0] + 18
    vp(seg(tab, "out_clip", grid(rx, 138, 184, 50, 2, 2, gx=8), fs=26))
    vp(seg(tab, "mpe", grid(rx, 252, 120, 50, 2, 2, gx=8), ["OFF", "ON"], fs=26))
    vp(seg(tab, "mpe_bend", grid(rx, 366, 110, 50, 5, 5, gx=8), fs=26))


st_view(TABS.index("PATCH"))
_lx, _rx = ST_L[0] + 18, ST_R[0] + 18
VP_ART["settings"] += [
    ("text", 70, 14, 400, "VOICE SETTINGS", 30, (0xff, 0xff, 0xff), "left"),
    ("frame", ST_L[0], ST_Y, ST_L[1], ST_H, "SCENE"), ("frame", ST_R[0], ST_Y, ST_R[1], ST_H, "OUTPUT AND MPE"),
    ("text", _lx, 116, 160, "EDIT SCENE", 26, (0xcf, 0xcf, 0xcf), "left"),
    ("header", _lx, 166, 568, "MONO NOTE PRIORITY"), ("header", _lx, 262, 568, "MONO ENVELOPES"),
    ("header", _lx, 358, 568, "POLY REPEATED KEY"), ("header", _lx, 454, 568, "HARD CLIP"),
    ("text", _lx, 552, 568, "Mono: Mono modes and Latch. Continue: legato doesn't restart them.", 22,
     (0x9a, 0x9a, 0x9a), "left"),
    ("text", _lx, 580, 568, "Same Voice: a key played again reuses its voice (Poly).", 22, (0x9a, 0x9a, 0x9a),
     "left"),
    ("header", _rx, 102, 590, "OUTPUT HARD CLIP"), ("header", _rx, 216, 590, "MPE"),
    ("header", _rx, 330, 590, "MPE BEND RANGE"),
    ("text", _rx, 446, 590, "MPE: each note on its own MIDI channel, from an", 22, (0x9a, 0x9a, 0x9a), "left"),
    ("text", _rx, 474, 590, "MPE controller. MPE and its range are kept with the", 22, (0x9a, 0x9a, 0x9a), "left"),
    ("text", _rx, 502, 590, "project, the same for every patch.", 22, (0x9a, 0x9a, 0x9a), "left"),
    ("text", _rx, 558, 590, "The scene settings and hard clip are saved with the patch.", 22, (0x9a, 0x9a, 0x9a), "left")]
VP_ART["tuning"] += [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a)), ("field",) + VP_FIND,
                     ("text", TN_HEADER[0], 14, 170, TN_HEADER[2], TN_HEADER[1], (0xff, 0xff, 0xff), "left")]
for _x, (_cx, _cw, _title) in VP_COLS.items():
    VP_ART["tuning"].append(("text", _cx + 4, 72, 200, "FILES" if _x == "p" else _title, 24, (0xcf, 0xcf, 0xcf),
                             "left"))
VP_ART["tuning"] += [("band",) + _r for _x in VP_COLS for _r in vp_rows(_x, VP_ROWS)]

# ---------------------------------------------------------------------------------------------------------- Q-Links
# The first order of each page's knobs (16 per Q-Link page, two banks of 8); qlinks.json (the Q-Link Map) replaces it. "-": empty knob.
# Each 4 knobs (1-4, 5-8, 9-12, 13-16) are one of MPC's Q-Link columns, which MPC outlines on the page (the box with the
# "Q", panel_art.qlink_outlines) and the Live III's 4 Q-Links turn at a time: so each 4 are controls that sit together
# on the page and belong together, in reading order, a short group padded with "-". The page's main controls come first
# (the OSC type's parameters, the filters' sliders, the effect's knobs, the macros) where reading order would put a
# selector first.
DEFAULT_QLINKS = {
    "osc": ["osc_p1", "osc_p2", "osc_p3", "osc_p4", "osc_p5", "osc_p6", "osc_p7", "wt",      # TABLE: over Width 2..
            "osc_sel", "osc_type", "osc_keytrack", "osc_retrig", "osc_pitch", "osc_octave"],
    "mixer": ["mix_o1", "mix_o2", "mix_o3", "mix_noise", "mix_r12", "mix_r23", "mix_pfg", "-",    # MIXER 1: faders,
              "route_o1", "route_o2", "route_o3", "route_noise", "route_r12", "route_r23", "-", "-",   # routes
              "mute_o1", "solo_o1", "mute_o2", "solo_o2", "mute_o3", "solo_o3", "mute_noise", "solo_noise",  # 2: mute,
              "mute_r12", "solo_r12", "mute_r23", "solo_r23", "-", "-", "-", "-",                         # solo
              "fm_routing", "fm_depth", "noise_color", "osc_drift", "sc_volume", "sc_pan", "sc_width"],   # 3: SCENE
    "filter": ["f1_cutoff", "f1_res", "f1_env", "f1_ktrk", "f2_cutoff", "f2_res", "f2_env", "f2_ktrk",
               "f1_type", "f1_subtype", "-", "-", "f2_type", "f2_subtype", "-", "-",
               "feedback", "f_balance", "highpass", "-", "fb_config", "ws_type", "ws_drive", "-",
               "f2_linkres", "f2_offset"],
    "envlfo": ["aeg_a", "aeg_d", "aeg_s", "aeg_r", "feg_a", "feg_d", "feg_s", "feg_r",       # ENV / LFO 1: ENVELOPES
               "aeg_mode", "aeg_ash", "aeg_dsh", "aeg_rsh", "feg_mode", "feg_ash", "feg_dsh", "feg_rsh",
               "lfo_sel", "lfo_trig", "lfo_uni", "lfo_shape", "lfo_rate", "lfo_phase", "lfo_amp", "lfo_deform",
               "lfo_delay", "lfo_attack", "lfo_hold", "-", "lfo_decay", "lfo_sustain", "lfo_release"],   # 2: LFO
    "stepseq": ["seq_%d" % (i + 1) for i in range(16)] +
               ["seq_start", "seq_end", "-", "-", "lfo_sel"] + ["-"] * 11 +
               ["ms_point", "ms_value", "ms_time", "ms_bend", "ms_type", "ms_loop", "ms_mode", "-", "lfo_sel"] +
               ["-"] * 7 + ["fs_scroll", "-", "-", "-", "lfo_sel"],    # STEPS, LOOP, MSEG, FORMULA (SUBPAGES)
    "mod": ["ml_depth_%d" % (r + 1) for r in range(gen_params.ML_ROWS)],
    "fx": ["fx_p%d" % (i + 1) for i in range(12)] + ["fx_type", "fx_on", "-", "-",            # FX 1: EFFECT
           "fx_sel", "fx_bypass", "-", "-", "send_1", "send_2", "send_3", "send_4",                    # FX 2: FX SLOTS
           "ret_1", "ret_2", "ret_3", "ret_4"],
    "patch": ["macro_%d" % (i + 1) for i in range(8)] +
             ["volume", "poly_limit", "portamento", "-", "bend_up", "bend_dn", "split_key", "-",
              "scene", "scene_mode", "play_mode", "-",
              "scene_octave", "scene_pitch", "vca_gain", "vca_vel", "ktrk_root", "character"],     # PATCH 2: SCENE row
}


def default_qlinks(tab):
    keys = DEFAULT_QLINKS[PAGE_IDS[tab]]
    have = set(c["key"] for c in controls(tab))
    for k in keys:
        assert k == "-" or k in have, "DEFAULT_QLINKS: %s is not on %s" % (k, TABS[tab])
    return list(keys)


def qlink_map_json():
    """qlinks.json as the Q-Link Map saves it (format "qlink-map 1"), from the present order of every page"""
    names = {}
    for c in C:
        names.setdefault(c["key"], P[c["key"]]["name"])
    out = {"plugin": "SurgeXXL", "format": "qlink-map 1", "pages": {}}
    for t, pid in enumerate(PAGE_IDS):
        order = qlink_order(t)
        out["pages"][pid] = {"name": TABS[t], "knobs": [
            {"n": i + 1, "qlinkPage": i // QLINK_PAGE + 1, "bank": i // BANK % 2 + 1, "knob": i % BANK + 1,
             "key": None if k == "-" else k,
             "name": None if k == "-" else names[k]} for i, k in enumerate(order)]}
    return out


def controls(tab):
    return [c for c in C if c["tab"] == tab]


def qlink_order(tab):
    """the page's knob order (keys, "-" for an empty knob): qlinks.json, else the default"""
    allowed = set(c["key"] for c in controls(tab) if c["kind"] not in ("readout", "picture", "button", "wave", "pop", "pad", "mseg", "egline",
                                                                         "modbar") and (not c.get("when") or c.get("qlink"))
                  and not c.get("tri") and not c.get("face") and c["key"] not in gen_params.ML_SRC_KEYS)
    if os.path.exists(QLINK_FILE):
        data = json.load(open(QLINK_FILE))
        pg = data.get("pages", {}).get(PAGE_IDS[tab])
        if pg:
            slots = []
            for k in sorted(pg["knobs"], key=lambda k: k["n"]):
                while len(slots) < k["n"] - 1:
                    slots.append("-")
                key = k.get("key") or "-"
                if key != "-" and key not in allowed:
                    raise SystemExit("qlinks.json: %s is not a control of %s" % (key, TABS[tab]))
                first = (k["n"] - 1) // QLINK_PAGE * QLINK_PAGE   # (a key may be on each Q-Link page once)
                if key != "-" and key in slots[first:]:
                    raise SystemExit("qlinks.json: %s is on two knobs of %s" % (key, TABS[tab]))
                slots.append(key)
            while slots and slots[-1] == "-":
                slots.pop()
            return slots
    return default_qlinks(tab)


def qlink_pages(tab):
    """the page's Q-Link pages: 16 Q-Links each, knobs 1-8 on bank 1 and 9-16 on bank 2 (the Force's KNOBS button, the
    MPC One's Q-Link button, or a tap on a control switches banks); "-" keeps a knob empty"""
    order = qlink_order(tab)
    pages = [order[i:i + QLINK_PAGE] for i in range(0, len(order), QLINK_PAGE)]
    if tab in SUBPAGES:                  # named sub-pages: one Q-Link page each, empty or not
        assert len(pages) <= len(SUBPAGES[tab]), "%s: more Q-Link pages than sub-pages" % TABS[tab]
        return pages + [[] for _ in range(len(SUBPAGES[tab]) - len(pages))]
    return [p for p in pages if any(k != "-" for k in p)] or [[]]


def qlink_names(tab):
    if tab in SUBPAGES:
        return list(SUBPAGES[tab])
    n = len(qlink_pages(tab))
    if tab in QLINK_TITLES:
        assert len(QLINK_TITLES[tab]) == n, "QLINK_TITLES: %s has %d Q-Link pages" % (TABS[tab], n)
        return list(QLINK_TITLES[tab])
    return [TABS[tab] if n == 1 else "%s %d" % (TABS[tab], i + 1) for i in range(n)]


# ---------------------------------------------------------------------------------------------------------- layout.conf
def touch_box(c):
    """the control's touch area on the page (x, y, w, h)"""
    k = c["kind"]
    if k == "slider":
        bw, bh = 22.8 * c["k"], 87.5 * c["k"]
        return (int(c["x"]), int(c["y"]), int(bw), int(bh))
    if k == "knob":
        s = c["s"]
        return (int(c["cx"] - s / 2), int(c["cy"] - s / 2), s, s)
    if k == "fader":
        return (c["x"], c["y"], int(40 * c["s"]), int(182 * c["s"]))
    if k == "ckss":
        return (c["x"], c["y"], int(14 * c["k"]), int(20.64 * c["k"]))
    if k == "lit":
        return (c["x"], c["y"], c["size"], c["size"])
    if k in ("button", "popup", "readout", "picture", "hslider", "pad"):
        return (c["x"], c["y"], c["w"], c["h"])
    if k == "wave":
        return (c["x"], c["y"], c["cols"] * c["col_w"], c["h"])
    if k == "mseg":
        return (c["x"], c["y"], c["cols"] * c["col_w"], 2 * c["band"] + c["mark_h"])
    if k == "egline":
        return (c["x"], c["y"], c["cols"] * c["col_w"], 2 * c["half"])
    raise SystemExit("touch_box: %s" % k)


def layout_lines():
    L = ["# SurgeXXL -- page layout (mpc-vst-plugins layout.conf syntax: tools/shadow_skin.py, docs/SKIN_STUDIO.md).",
         "# GENERATED by tools/panel.py from its pages and qlinks.json: edit those, then run `python3 tools/panel.py --write`.",
         "# tools/panel_art.py then draws every page and control. Coordinates are Force Shadow pixels (y 86..714).",
         "scale_names=1", "label_scale=1.0",
         "theme_bg=282828", "theme_panel=282828", "theme_line=ffffff", "theme_ink=ffffff", "theme_ink_dim=cfcfcf",
         "theme_ink_faint=6a6a6a", "theme_accent=f29a2e", "theme_accent_hi=ffffff", "theme_knob_face=1c1c1c",
         "theme_knob_ring=f29a2e", "theme_knob_dot=ffffff", "theme_bar=282828", "theme_seg_active=f29a2e",
         "theme_seg_inactive=1c1c1c", "theme_seg_active_tx=111111", "theme_btn_text=ffffff", "theme_tab_on=ffffff",
         "theme_tab_on_tx=111111", "theme_lcd=1c1c1c", "theme_box=1c1c1c",
         "qlink_bounds=column",   # MPC outlines the Q-Link column in use, a "Q" in its corner (as Profit-5 and Mono-101)
         ""]
    for t, name in enumerate(TABS):
        L.append("[tab %s]" % name)
        for c in controls(t):
            k = c["kind"]
            if k in ("picture", "wave", "pop", "modbar", "pad", "mseg", "egline"):
                continue
            n0 = len(L)
            if k == "seg":
                xs = [r[0] for r in c["rects"]]
                ys = [r[1] for r in c["rects"]]
                x0, y0 = min(xs), min(ys)
                x1 = max(r[0] + r[2] for r in c["rects"])
                y1 = max(r[1] + r[3] for r in c["rects"])
                L.append('enum_h cx=%d cy=%d w=%d h=%d label="" key=%s' % ((x0 + x1) // 2, (y0 + y1) // 2 + Y0,
                                                                         x1 - x0, y1 - y0, c["key"]))
                if c.get("vp") or c.get("seg_when"):   # (the pop-over's: hidden with it; MOD's row selection never had
                    L[-1] += " when=%s" % c["when"]       # its when=; MORE's bar switch is hidden with MORE: seg_when)
                if c.get("banks"):
                    L[-1] += ' banks="%s"' % "|".join(c["banks"])
                continue
            x, y, w, h = touch_box(c)
            cx, cy = x + w // 2, y + h // 2 + Y0
            if k == "slider" or k == "fader":
                L.append('slider_v cx=%d cy=%d w=%d h=%d label="" key=%s ns=0 bw=%d' % (cx, cy, w, h, c["key"], w))
            elif k == "hslider":
                L.append('slider_h cx=%d cy=%d w=%d h=%d label="" key=%s ns=0 bw=%d' % (cx, cy, w, h, c["key"], w))
            elif k == "knob":
                L.append('knob cx=%d cy=%d r=%d label="" key=%s ns=0 bw=%d' % (cx, cy, max(8, w // 2), c["key"], w))
            elif k in ("ckss", "lit"):
                L.append('toggle cx=%d cy=%d label="" key=%s ns=0 bw=%d' % (cx, cy, c["key"], w))
            elif k == "button":
                L.append('button cx=%d cy=%d label="%s" key=%s' % (cx, cy, c["text"], c["key"]))
            elif k == "popup":
                L.append('popup cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
                if wheel_popup(c):
                    L[-1] += " wheel=1"   # the field's Data is the option itself: a tap focuses it, the wheel steps it
            elif k == "readout":
                L.append('readout cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
            if c.get("when") and len(L) > n0:
                L[-1] += " when=%s" % c["when"]
            if c.get("banks") and len(L) > n0:
                L[-1] += ' banks="%s"' % "|".join(c["banks"])
        for name_, keys in zip(qlink_names(t), qlink_pages(t)):
            L.append('qlinks "%s" = %s' % (name_, ",".join(keys)))
        L.append("")
    return L


def check_mod_pages():
    """gen_params.MOD_TARGET_PAGE (the engine's: which page each target is on) against where the layout puts them"""
    for t in range(len(TABS)):
        for c in controls(t):
            if c["key"] in gen_params.PICK_TARGETS and not c.get("vp") and not c.get("corner"):   # (the pop-over's
                # and the corner A / B are on every page)
                want = gen_params.MOD_TARGET_PAGE[gen_params.PICK_TARGETS.index(c["key"])]
                if want != t:
                    raise SystemExit("panel: %s is on page %d, gen_params.MOD_PAGE_PREFIX says %d" % (c["key"], t, want))
    names = [n.replace(" ", "") for n in gen_params.MOD_PAGE_NAMES]
    if names != [n.replace(" ", "") for n in TABS]:
        raise SystemExit("panel: gen_params.MOD_PAGE_NAMES %s are not the TABS" % gen_params.MOD_PAGE_NAMES)
    # the bar and the triangle cover no modulation target (a covered one couldn't be tapped in pick mode); other
    # controls they may cover
    for t in gen_params.MOD_PAGES:
        tri = next(touch_box(c) for c in controls(t) if c.get("tri"))
        for c in controls(t):
            if c["key"] not in gen_params.PICK_TARGETS or c.get("when") or c.get("vp") or c.get("corner"):
                continue
            for r in (c["rects"] if c["kind"] == "seg" else [touch_box(c)]):
                for name, b in (("bar", BAR), ("MOD triangle", tri)):
                    if r[0] < b[0] + b[2] and b[0] < r[0] + r[2] and r[1] < b[1] + b[3] and b[1] < r[1] + r[3]:
                        raise SystemExit("panel: the pick mode %s covers %s on %s" % (name, c["key"], TABS[t]))


def check_vp_corner():
    """the pop-over's triangle covers no control of any page (it is on top of them all)"""
    for t in range(len(TABS)):
        tri = next(touch_box(c) for c in controls(t) if c["key"] == "vp_open")
        for c in controls(t):
            if c.get("vp"):
                continue
            for r in (c["rects"] if c["kind"] == "seg" else [touch_box(c)] if c["kind"] not in ("pop", "modbar") else []):
                if r[0] < tri[0] + tri[2] and tri[0] < r[0] + r[2] and r[1] < tri[1] + tri[3] and tri[1] < r[1] + r[3]:
                    raise SystemExit("panel: the VOICE / PATCH triangle covers %s on %s" % (c["key"], TABS[t]))


def main():
    check_mod_pages()
    check_vp_corner()
    if "--qlinks-json" in sys.argv:       # write qlinks.json from the present order (first time, or to reset it)
        json.dump(qlink_map_json(), open(QLINK_FILE, "w"), indent=1)
        print("panel: qlinks.json written")
        return
    out = "\n".join(layout_lines()) + "\n"
    path = os.path.join(ROOT, "layout.conf")
    if "--check" in sys.argv:
        if not os.path.exists(path) or open(path).read() != out:
            raise SystemExit("layout.conf is stale: run python3 tools/panel.py --write")
        return
    open(path, "w").write(out)
    print("panel: %d controls on %d pages -> layout.conf" % (len(C), len(TABS)))


if __name__ == "__main__":
    main()
