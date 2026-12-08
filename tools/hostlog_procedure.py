#!/usr/bin/env python3
"""The host event log's written procedure (docs/HOST_EVENTS.md): the same steps on every MPC, each one started by a pad
hit, so that the logs (host_events.log) line up by MARK and tools/hostlog_compare.py can diff them.

    python3 tools/hostlog_procedure.py            the steps, as a person does them (the table in docs/HOST_EVENTS.md)
    python3 tools/hostlog_procedure.py --vm       do them on the virtual Live III (../lab-tools/mpc.py): SurgeXXL open
                                                  on a plugin track, a fresh instance, its FILTER page showing
    python3 tools/hostlog_procedure.py --vm --from N   start at step N

STEPS is the one list: the text of a step and what the VM does for it. Change both together, and the doc's table
(it is this script's output).
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

# (what a person does, what the VM does). The actions: ("drag", key, dy) the control's middle, dy screen pixels
# (negative: up); ("tap", key) its middle; ("opt", key, i) option i of a row of buttons; ("tri",) the page's corner
# triangle; ("press", BUTTON) a hardware button (SHIFT+UNDO: REDO); ("turn", KNOB, counts) one count at a time
# (a real Q-Link is continuous: turned a little, it sends a stream of one-count messages, one set each); ("source", name) the
# bar's SOURCE, then name in the source grid it opens.
STEPS = [
    ("Drag Filter 1's Cutoff up by about a third", ("drag", "f1_cutoff", -70)),
    ("UNDO", ("press", "UNDO")),
    ("REDO (SHIFT + UNDO)", ("press", "SHIFT+UNDO")),
    ("Tap Serial 2 (the filter configuration, top left)", ("opt", "fb_config", 1)),
    ("UNDO", ("press", "UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
    ("Turn Q-Link 1 a little clockwise, an eighth of a turn or less (in Screen mode: Filter 1's Cutoff)",
     ("turn", "QLINK 1", 5)),
    ("UNDO", ("press", "UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
    ("Tap the triangle in the page's top right corner (pick mode opens)", ("tri",)),
    ("Tap Filter 1's Keytrack (the bar: \"Keytrack: no modulation\")", ("tap", "f1_ktrk")),
    ("Tap SOURCE and choose LFO 2", ("source", "LFO 2")),
    ("Tap Balance (in BLOCK): routes LFO 2 to it", ("tap", "f_balance")),
    ("Tap Filter 1's Resonance: routes LFO 2 to it", ("tap", "f1_res")),
    ("UNDO (Resonance's routing goes)", ("press", "UNDO")),
    ("UNDO (Balance's routing goes)", ("press", "UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
    ("Tap CLEAR (the selected control's routing goes)", ("tap", "mod_clear")),
    ("UNDO", ("press", "UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
    ("Tap MORE (a panel opens under it)", ("tap", "mod_clear_all")),
    ("Tap PAGE in that panel (the page's routings go)", ("tap", "mod_clear_here")),
    ("UNDO", ("press", "UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
    ("Tap DONE (pick mode closes)", ("tap", "mod_done")),
    ("UNDO", ("press", "UNDO")),
    ("REDO", ("press", "SHIFT+UNDO")),
]

PAGE = "FILTER"
Y0 = 110            # the plugin's area on the Live III's screen starts here
PAD = "PAD 1"


def where(key, opt=None):
    """a control's middle on the screen"""
    import panel
    t = panel.TABS.index(PAGE)
    c = next(c for c in panel.controls(t) if c.get("key") == key)
    if opt is not None:
        x, y, w, h = c["rects"][opt]
    else:
        x, y, w, h = panel.touch_box(c)
    if c.get("tri"):
        return x + w * 0.68, Y0 + y + h * 0.32
    return x + w / 2, Y0 + y + h / 2


def tri_key():
    import gen_params
    import panel
    return gen_params.mod_start_key(panel.TABS.index(PAGE))


def source_choice(name):
    """the bar's SOURCE, then name in the source grid it opens (the plugin's own, panel_art.mod_list_rects)"""
    import gen_params
    import panel
    import panel_art
    import mpc
    mpc.tap(*where(gen_params.mod_list_key(panel.TABS.index(PAGE))))
    time.sleep(1.5)
    x, y, w, h = panel_art.mod_list_rects()[1][gen_params.MOD_PICK_NAMES.index(name)]
    mpc.tap(x + w / 2, Y0 + y + h / 2)


def run_vm(first=1):
    sys.path.insert(0, "/home/yzi/mpc/lab-tools")
    import mpc
    if first == 1:
        # the Q-Links on the screen's controls (Q-Link 1: Filter 1's Cutoff). On the virtual Live III, SCREEN
        # pressed in Screen mode leaves it (PROGRAM first makes it a choice), and the first turn after the mode
        # is chosen does nothing: a click to wake it, before MARK 1.
        mpc.press("QLINK_PROGRAM")
        time.sleep(1.0)
        mpc.press("QLINK_SCREEN")
        time.sleep(1.0)
        mpc.turn("QLINK 1", 1)
        time.sleep(2.0)
    for n, (text, act) in enumerate(STEPS, 1):
        if n < first:
            continue
        print("%2d  %s" % (n, text), flush=True)
        mpc.press(PAD, 0.15, 100)
        time.sleep(1.0)
        k = act[0]
        if k == "drag":
            x, y = where(act[1])
            mpc.drag(x, y, x, y + act[2], 600, 30)
        elif k == "tap":
            mpc.tap(*where(act[1]))
        elif k == "opt":
            mpc.tap(*where(act[1], act[2]))
        elif k == "tri":
            mpc.tap(*where(tri_key()))
        elif k == "press":
            mpc.press(act[1])
        elif k == "turn":
            for _ in range(abs(act[2])):
                mpc.turn(act[1], 1 if act[2] > 0 else -1)
                time.sleep(0.12)
        elif k == "source":
            source_choice(act[1])
        time.sleep(1.5)
        mpc.shot("hostlog_%02d" % n)


def table():
    print("| Step | Do (after hitting pad 1) |")
    print("|-----:|--------------------------|")
    for n, (text, _) in enumerate(STEPS, 1):
        print("| %d | %s |" % (n, text))


if __name__ == "__main__":
    if "--vm" in sys.argv:
        first = int(sys.argv[sys.argv.index("--from") + 1]) if "--from" in sys.argv else 1
        run_vm(first)
    else:
        table()
