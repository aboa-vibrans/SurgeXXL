#!/usr/bin/env python3
"""Brute-force layouts for ENV / LFO's LFO panel: 12 LFO buttons, 10 shapes, 4 knobs, trigger + unipolar, the 6 EG
sliders and a waveform display. Random guillotine trees over element variants, sized from the real controls'
footprints (tools/panel.py, panel_art), scored, the best of each family drawn as schematic mockups.

    python3 tools/lfo_layouts.py [N] [rules] [col]   -> build/lfo_layouts/[rules/|col/]lfo_sheet.png, lfo_best_K.png

N random trees (default 200000). The rules ENV / LFO was built from (2026-12-13) are in score(): the LFO choice top
left (reading order), the LFO and S-LFO groups apart (GG, sel_rects), the wave at least WAVE_ASPECT times as wide as
tall; "col" keeps only layouts with the knobs in a column. The chosen one (E1 reordered: TRIGGER, UNIPOLAR and the
shapes, then the knob column, then the EG) was placed by hand in tools/panel.py.
"""
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(ROOT, "art", "fonts", "BarlowCondensed-SemiBold.ttf")
LIVE = os.path.join(ROOT, "art", "fonts", "TitilliumWeb-SemiBold.ttf")
OUT = os.path.join(ROOT, "build", "lfo_layouts")

X0, X1, Y0, Y1 = 512, 1250, 52, 606          # the LFO frame's inside (frame 496..1268)
BAR_BOTTOM = 74                                # pick mode's bar: no modulation target above
G = 12                                         # gap between blocks
GG = 8                                         # more between the LFO and the S-LFO groups
WAVE_ASPECT = 3.0                              # the wave display at least this much wider than tall
SEL_LAB = ["LFO %d" % i for i in range(1, 7)] + ["S-LFO %d" % i for i in range(1, 7)]
SHAPES = ["Sine", "Triangle", "Square", "Sawtooth", "Noise", "S&H", "Envelope", "Step Seq", "MSEG", "Formula"]
KNOBS = ["Rate", "Phase", "Amplitude", "Deform"]
KVAL = ["2.223 Hz", "0 %", "100 %", "0 %"]
EG = ["Delay", "Attack", "Hold", "Decay", "Sustain", "Release"]
EGV = ["0 ms", "0 ms", "0 ms", "1 s", "100 %", "Forever"]


class V:
    """an element variant: its minimum size, whether it stretches, a score bonus, a name"""
    def __init__(self, el, name, w, h, fw=False, fh=False, bonus=0.0, target=False, **kw):
        self.el, self.name, self.w, self.h, self.fw, self.fh, self.bonus, self.target = el, name, w, h, fw, fh, bonus, \
            target
        self.kw = kw


def variants():
    v = {"sel": [], "shape": [], "knobs": [], "trig": [], "eg": [], "wave": []}
    # the 12 LFOs (labels "S-LFO 6" at 24 px need ~78 px a cell)
    # grids split by group (LFO / S-LFO): GG px more between the groups, and the S-LFO cells tinted (sel_rects)
    v["sel"] += [V("sel", "2x6", 6 * 84 + 25, 2 * 40 + 5 + GG, fw=True, bonus=6, rows=2, cols=6, split="row"),
                 V("sel", "1x12", 12 * 52 + 11 * 4 + 14, 28 + 40, fw=True, bonus=2, rows=1, cols=12, split="col"),
                 V("sel", "3x4", 4 * 96 + 15 + GG, 3 * 40 + 10, fw=True, bonus=3, rows=3, cols=4, split="col"),
                 V("sel", "4x3", 3 * 96 + 10, 4 * 40 + 15 + GG, fw=True, bonus=2, rows=4, cols=3, split="row"),
                 V("sel", "6x2", 2 * 96 + 5 + GG, 6 * 40 + 25, bonus=3, rows=6, cols=2, split="col"),
                 V("sel", "12x1", 112, 12 * 38 + 11 * 4 + GG, bonus=0, rows=12, cols=1, split="row")]
    v["shape"] += [V("shape", "2x5", 5 * 104 + 20, 2 * 40 + 6, fw=True, bonus=8, cols=5),
                   V("shape", "3x4", 4 * 104 + 15, 3 * 40 + 12, fw=True, bonus=7, cols=4),
                   V("shape", "5x2", 2 * 112 + 6, 5 * 40 + 24, bonus=7, cols=2),
                   V("shape", "10x1", 124, 10 * 38 + 9 * 4, bonus=6, cols=1),
                   V("shape", "popup", 226, 30 + 44, bonus=0, pop=True)]
    for s in (68, 58, 50):
        kh = s + 26 * 1.3 + 30
        sb = (s - 50) * 0.4
        v["knobs"] += [V("knobs", "row%d" % s, 4 * 116, kh, fw=True, bonus=sb, target=True, s=s, cols=4),
                       V("knobs", "2x2_%d" % s, 2 * 118 + 8, 2 * kh + 6, bonus=sb, target=True, s=s, cols=2),
                       V("knobs", "col%d" % s, 120, 4 * kh + 12, bonus=sb - 2, target=True, s=s, cols=1),
                       V("knobs", "colside%d" % s, s + 12 + 130, 4 * max(s, 66) + 3 * 8, bonus=sb, target=True, s=s,
                         cols=1, side=True)]
    v["trig"] += [V("trig", "row", 100 + 348 + 16 + 150, 40, fw=True, bonus=4, mode="row"),
                  V("trig", "2row", 348, 26 + 40 + 8 + 40, bonus=4, mode="2row"),
                  V("trig", "stack", 150, 26 + 3 * 40 + 8 + 8 + 40, bonus=3, mode="stack"),
                  V("trig", "pop+uni", 170 + 12 + 150, 30 + 44, bonus=0, mode="popside"),
                  V("trig", "pop/uni", 170, 30 + 44 + 8 + 40, bonus=0, mode="popstack")]
    for s_ in (50, 58):
        v["eg"].append(V("eg", "knobs%d" % s_, 6 * 96, 30 + 8 + s_ + 26 * 1.3 + 30, fw=True, bonus=(s_ - 50) * 0.3 - 3,
                         target=True, s=s_, cols=6, knobs=True))
    for k in (1.1,):
        bh = 87.5 * k
        sh = 30 + bh + 24 + 10 + 28
        kb = (k - 0.8) * 30
        v["eg"] += [V("eg", "row%.2f" % k, 6 * 84, sh, fw=True, bonus=kb, target=True, k=k, cols=6),
                    V("eg", "2x3_%.2f" % k, 3 * 92, 2 * (sh - 30) + 30 + 8, bonus=kb - 1, target=True, k=k, cols=3)]
    v["wave"] += [V("wave", "wave", 220, 96, fw=True, fh=True)]
    return v


# ---- guillotine trees: ("leaf", variant) or ("H"|"V", a, b): H stacks a over b, V puts a left of b
def rand_tree(els, rnd):
    if len(els) == 1:
        return ("leaf", els[0])
    rnd.shuffle(els)
    k = rnd.randint(1, len(els) - 1)
    return (rnd.choice("HV"), rand_tree(els[:k], rnd), rand_tree(els[k:], rnd))


def minsize(t):
    if t[0] == "leaf":
        return t[1].w, t[1].h
    (aw, ah), (bw, bh) = minsize(t[1]), minsize(t[2])
    return (max(aw, bw), ah + G + bh) if t[0] == "H" else (aw + G + bw, max(ah, bh))


def has(t, el):
    return t[1].el == el if t[0] == "leaf" else has(t[1], el) or has(t[2], el)


def flex(t, axis):
    if t[0] == "leaf":
        return t[1].fw if axis == 0 else t[1].fh
    return flex(t[1], axis) or flex(t[2], axis)


def place(t, x, y, w, h, out):
    if t[0] == "leaf":
        vv = t[1]
        ww = w if vv.fw else vv.w
        hh = h if vv.fh else vv.h
        if vv.el == "wave":
            ww, hh = w, min(h, int(w / WAVE_ASPECT))
        out.append((vv, x + (w - ww) // 2 if not vv.fw else x, y, ww, hh))
        return
    a, b = t[1], t[2]
    (aw, ah), (bw, bh) = minsize(a), minsize(b)
    if t[0] == "V":
        extra = w - (aw + G + bw)
        # the extra width: to the side with the wave, else to whichever stretches, else split
        if has(a, "wave") and not has(b, "wave"):
            ea = extra
        elif has(b, "wave") and not has(a, "wave"):
            ea = 0
        elif flex(a, 0) and not flex(b, 0):
            ea = extra
        elif flex(b, 0) and not flex(a, 0):
            ea = 0
        else:
            ea = extra // 2
        place(a, x, y, aw + ea, h, out)
        place(b, x + aw + ea + G, y, w - aw - ea - G, h, out)
    else:
        extra = h - (ah + G + bh)
        if has(a, "wave") and not has(b, "wave"):
            ea = extra
        elif has(b, "wave") and not has(a, "wave"):
            ea = 0
        else:
            ea = 0                                 # (others top-aligned: the rest at the bottom)
        place(a, x, y, w, ah + ea, out)
        place(b, x, y + ah + ea + G, w, h - ah - ea - G, out)


def near(a, b, d=G + 4):
    """two boxes side by side or one over the other, within d px"""
    (_, ax, ay, aw, ah), (_, bx, by, bw, bh) = a, b
    gapx = max(bx - (ax + aw), ax - (bx + bw))
    gapy = max(by - (ay + ah), ay - (by + bh))
    return (gapx <= d and gapy < 0) or (gapy <= d and gapx < 0)


def score(boxes):
    s = 0.0
    el = {b[0].el: b for b in boxes}
    sel = el["sel"]
    if sel[1] > X0 + 2 or sel[2] > Y0 + 2:
        return None                                # the LFO choice first: top left (reading order)
    if near(el["shape"], el["wave"]):
        s += 6                                     # the shape beside the picture of it
    if near(el["knobs"], el["wave"]):
        s += 3
    if near(el["trig"], el["eg"]) or near(el["trig"], el["knobs"]):
        s += 2
    for vv, x, y, w, h in boxes:
        s += vv.bonus
        if vv.target and y < BAR_BOTTOM:
            return None
        if vv.el == "wave":
            eh = min(h, 200)                           # (h is already at most w / WAVE_ASPECT)
            s += w * eh / 1500.0 + w / 20.0            # width counts double: the EG's time beside the cycle
            if h < 96 or w < 400:
                return None
    return s


ONLY_COL = "col" in sys.argv


def search(n, seed=1):
    rnd = random.Random(seed)
    V_ = variants()
    W, H = X1 - X0, Y1 - Y0
    best = {}
    for _ in range(n):
        els = [rnd.choice(V_[e]) for e in ("sel", "shape", "knobs", "trig", "eg", "wave")]
        if ONLY_COL and not els[2].name.startswith("col"):
            continue
        t = rand_tree(els, rnd)
        mw, mh = minsize(t)
        if mw > W or mh > H:
            continue
        boxes = []
        place(t, X0, Y0, W, H, boxes)
        sc = score(boxes)
        if sc is None:
            continue
        fam = (els[0].name, els[1].name, els[3].name[:3], els[2].name[:3], els[4].name[:3])
        if fam not in best or sc > best[fam][0]:
            best[fam] = (sc, t, boxes)
    return sorted(best.values(), key=lambda r: -r[0])


# ---- mockups
def F(px, live=False):
    return ImageFont.truetype(LIVE if live else FONT, int(px))


def ctext(d, cx, cy, s, px, fill=(255, 255, 255), live=False):
    f = F(px, live)
    d.text((cx, cy), s, font=f, fill=fill, anchor="mm")


def cells(d, x, y, w, h, labels, cols, ch=40, gap=5, fs=24, sel=0):
    rows = (len(labels) + cols - 1) // cols
    cw = (w - (cols - 1) * gap) / cols
    for i, s in enumerate(labels):
        cx, cy = x + (i % cols) * (cw + gap), y + (i // cols) * (ch + gap + (1 if cols < 3 else 1))
        on = i == sel
        d.rounded_rectangle((cx, cy, cx + cw, cy + ch), 4, fill=(0xf2, 0x9a, 0x2e) if on else (0x1c, 0x1c, 0x1c))
        ctext(d, cx + cw / 2, cy + ch / 2, s, fs if cw > 70 else fs - 2, (0x11, 0x11, 0x11) if on else (230, 230, 230))
    return rows


def knob(d, cx, cy, s, lab, val):
    d.ellipse((cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2), fill=(0x55, 0x55, 0x55))
    d.ellipse((cx - s * .36, cy - s * .36, cx + s * .36, cy + s * .36), fill=(0xf2, 0x9a, 0x2e))
    ctext(d, cx, cy + s / 2 + 18, lab, 26)
    ctext(d, cx, cy + s / 2 + 44, val, 36 / 1.52, (220, 220, 220), live=True)


def slider(d, cx, y, k, lab, val):
    bw, bh = 22.8 * k, 87.5 * k
    d.rounded_rectangle((cx - bw / 2, y, cx + bw / 2, y + bh), 3, fill=(0x1c, 0x1c, 0x1c))
    for j in range(9):
        ty = y + 6 + j * (bh - 12) / 8
        d.line((cx - bw / 2 - 12, ty, cx - bw / 2 - 4, ty), fill=(200, 200, 200), width=2)
        d.line((cx + bw / 2 + 4, ty, cx + bw / 2 + 12, ty), fill=(200, 200, 200), width=2)
    d.rectangle((cx - bw / 2 + 2, y + bh * .6, cx + bw / 2 - 2, y + bh * .6 + 10), fill=(0xf2, 0x9a, 0x2e))
    ctext(d, cx, y + bh + 16, lab, 24)
    ctext(d, cx, y + bh + 40, val, 32 / 1.52, (220, 220, 220), live=True)


def sel_rects(vv, x, y, w):
    """the 12 LFO buttons: ((x, y, w, h), label, group) with the groups apart by GG and in their own rows / columns"""
    rows, cols, split = vv.kw["rows"], vv.kw["cols"], vv.kw["split"]
    ch = 38 if rows == 12 else 40
    gx, gy = 5, (4 if rows == 12 else 5)
    cw = (w - (cols - 1) * gx - (GG if split == "col" else 0)) / cols
    out = []
    for g in range(2):
        for i in range(6):
            if split == "row":                     # the group's rows: rows // 2 of them
                gr = rows // 2
                r, c = g * gr + i // cols, i % cols
            else:                                  # the group's columns: cols // 2 of them
                gc = cols // 2
                r, c = i // gc, g * gc + i % gc
            rx = x + c * (cw + gx) + (GG if split == "col" and c >= cols // 2 else 0)
            ry = y + r * (ch + gy) + (GG if split == "row" and r >= rows // 2 else 0)
            out.append(((rx, ry, cw, ch), SEL_LAB[g * 6 + i], g))
    return out


def draw(boxes, title=""):
    import math
    im = Image.new("RGB", (1280 - 480, 628), (0x2a, 0x2a, 0x2a))
    d = ImageDraw.Draw(im)
    ox = 480
    d.rectangle((496 - ox, 26, 1268 - ox, 614), outline=(255, 255, 255), width=3)
    d.rectangle((560 - ox + 270, 10, 560 - ox + 360, 42), fill=(255, 255, 255))
    ctext(d, 560 - ox + 315, 26, "LFO", 26, (0, 0, 0))
    d.rectangle((0, 0, 1280 - ox, BAR_BOTTOM - 2), outline=(90, 40, 40), width=1)   # pick mode's bar, faint
    for vv, x, y, w, h in boxes:
        x -= ox
        kw = vv.kw
        if vv.el == "sel":
            if vv.name == "1x12":
                cw = (w - 14 - 11 * 4) / 12
                ctext(d, x + 3 * (cw + 4), y + 12, "LFO", 22, (160, 160, 160))
                ctext(d, x + 14 + 9 * (cw + 4), y + 12, "S-LFO", 22, (160, 160, 160))
                for i in range(12):
                    cx = x + i * (cw + 4) + (14 if i >= 6 else 0)
                    on = i == 0
                    d.rounded_rectangle((cx, y + 28, cx + cw, y + 68), 4,
                                        fill=(0xf2, 0x9a, 0x2e) if on else (0x1c, 0x1c, 0x1c))
                    ctext(d, cx + cw / 2, y + 48, str(i % 6 + 1), 26, (0x11, 0x11, 0x11) if on else (230, 230, 230))
            else:
                for (rx, ry, rw, rh), lab, grp in sel_rects(vv, x, y, w):
                    on = lab == "LFO 1"
                    fill = (0xf2, 0x9a, 0x2e) if on else ((0x1c, 0x1c, 0x1c) if grp == 0 else (0x1a, 0x20, 0x2a))
                    d.rounded_rectangle((rx, ry, rx + rw, ry + rh), 4, fill=fill)
                    ctext(d, rx + rw / 2, ry + rh / 2, lab, 24 if rw > 80 else 22,
                          (0x11, 0x11, 0x11) if on else ((230, 230, 230) if grp == 0 else (200, 215, 235)))
        elif vv.el == "shape":
            if kw.get("pop"):
                d.text((x, y), "SHAPE", font=F(22), fill=(160, 160, 160))
                d.rounded_rectangle((x, y + 30, x + w, y + 74), 4, fill=(0x1c, 0x1c, 0x1c), outline=(80, 80, 80))
                d.text((x + 14, y + 52), "Sine", font=F(26), fill=(0xf2, 0x9a, 0x2e), anchor="lm")
                d.polygon([(x + w - 30, y + 46), (x + w - 12, y + 46), (x + w - 21, y + 58)], fill=(0xf2, 0x9a, 0x2e))
            else:
                ch = 38 if kw["cols"] == 1 else 40
                cells(d, x, y, w, h, SHAPES, kw["cols"], ch=ch, gap=4 if kw["cols"] == 1 else 6)
        elif vv.el == "knobs":
            s, cols = kw["s"], kw["cols"]
            kh = s + 26 * 1.3 + 30
            cw = w / cols
            if kw.get("side"):
                rh = max(s, 66) + 8
                for i in range(4):
                    cx, cy = x + s / 2, y + s / 2 + i * rh + (max(s, 66) - s) / 2
                    d.ellipse((cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2), fill=(0x55, 0x55, 0x55))
                    d.ellipse((cx - s * .36, cy - s * .36, cx + s * .36, cy + s * .36), fill=(0xf2, 0x9a, 0x2e))
                    d.text((x + s + 12, cy - 4), KNOBS[i], font=F(26), fill=(255, 255, 255), anchor="ls")
                    d.text((x + s + 12, cy + 2), KVAL[i], font=F(36 / 1.52, True), fill=(220, 220, 220), anchor="lt")
                continue
            for i in range(4):
                cx = x + cw / 2 + (i % cols) * cw
                cy = y + s / 2 + (i // cols) * (kh + 6)
                knob(d, cx, cy, s, KNOBS[i], KVAL[i])
        elif vv.el == "trig":
            m = kw["mode"]
            def segs(sx, sy, vertical=False):
                for i, (s, ww) in enumerate((("Freerun", 110), ("Keytrigger", 130), ("Random", 108))):
                    if vertical:
                        r = (sx, sy + i * 44, sx + 140, sy + i * 44 + 40)
                    else:
                        r = (sx, sy, sx + ww, sy + 40)
                        sx += ww + 6
                    d.rounded_rectangle(r, 4, fill=(0xf2, 0x9a, 0x2e) if i == 1 else (0x1c, 0x1c, 0x1c))
                    ctext(d, (r[0] + r[2]) / 2, (r[1] + r[3]) / 2, s, 24, (0x11,) * 3 if i == 1 else (230,) * 3)
            def uni(ux, uy):
                d.ellipse((ux, uy + 2, ux + 36, uy + 38), fill=(0x55, 0x55, 0x55))
                d.text((ux + 44, uy + 20), "UNIPOLAR", font=F(22), fill=(255, 255, 255), anchor="lm")
            def pop(px_, py_):
                d.text((px_, py_), "TRIGGER", font=F(22), fill=(160, 160, 160))
                d.rounded_rectangle((px_, py_ + 30, px_ + 170, py_ + 74), 4, fill=(0x1c, 0x1c, 0x1c), outline=(80,) * 3)
                d.text((px_ + 12, py_ + 52), "Keytrigger", font=F(26), fill=(0xf2, 0x9a, 0x2e), anchor="lm")
            if m == "row":
                d.text((x, y + 20), "TRIGGER", font=F(22), fill=(160, 160, 160), anchor="lm")
                segs(x + 100, y)
                uni(x + 100 + 348 + 20, y)
            elif m == "2row":
                d.text((x, y), "TRIGGER", font=F(22), fill=(160, 160, 160))
                segs(x, y + 26)
                uni(x, y + 74)
            elif m == "stack":
                d.text((x, y), "TRIGGER", font=F(22), fill=(160, 160, 160))
                segs(x, y + 26, True)
                uni(x, y + 26 + 132 + 8)
            elif m == "popside":
                pop(x, y)
                uni(x + 182, y + 32)
            else:
                pop(x, y)
                uni(x, y + 82)
        elif vv.el == "eg":
            k, cols = kw.get("k"), kw["cols"]
            d.text((x, y + 4), "LFO EG", font=F(24), fill=(255, 255, 255))
            d.line((x, y + 28, x + w, y + 28), fill=(200, 200, 200), width=2)
            cw = w / cols
            if kw.get("knobs"):
                for i in range(6):
                    knob(d, x + cw / 2 + i * cw, y + 38 + kw["s"] / 2, kw["s"], EG[i], EGV[i])
                continue
            sh = 87.5 * k + 24 + 10 + 28
            for i in range(6):
                slider(d, x + cw / 2 + (i % cols) * cw, y + 38 + (i // cols) * (sh + 8), k, EG[i], EGV[i])
        elif vv.el == "wave":
            d.rounded_rectangle((x, y, x + w, y + h), 4, fill=(0x12, 0x12, 0x12), outline=(60, 60, 60))
            mid = y + h / 2
            d.line((x + 6, mid, x + w - 6, mid), fill=(70, 70, 70))
            pts = [(x + 6 + i, mid - (h / 2 - 10) * math.sin(2 * math.pi * 2 * i / (w - 12))) for i in range(int(w - 12))]
            d.line(pts, fill=(0xf2, 0x9a, 0x2e), width=3)
            d.text((x + 8, y + 4), "%dx%d" % (w, h), font=F(18), fill=(120, 120, 120))
    if title:
        d.text((24, 596), title, font=F(18), fill=(255, 255, 0))
    return im


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 200000
    global OUT
    os.makedirs(OUT, exist_ok=True)
    if "rules" in sys.argv:
        OUT = os.path.join(OUT, "rules")
        os.makedirs(OUT, exist_ok=True)
    if ONLY_COL:
        OUT = os.path.join(OUT, "col")
        os.makedirs(OUT, exist_ok=True)
    res = search(n)
    print("%d families" % len(res))
    # the best, but no two with the same LFO + shape variants among the first ones shown (variety)
    shown, seen = [], {}
    for sc, t, boxes in res:
        key = tuple(vv.name for vv, *_ in sorted(boxes, key=lambda b: b[0].el) if vv.el in ("sel", "shape"))
        if seen.get(key, 0) >= 1:
            continue
        seen[key] = seen.get(key, 0) + 1
        shown.append((sc, boxes))
        if len(shown) == 12:
            break
    tw, th = 400, 314
    sheet = Image.new("RGB", (3 * tw + 2 * 10, 4 * th + 3 * 10), (16, 16, 16))
    for i, (sc, boxes) in enumerate(shown):
        desc = " ".join("%s:%s" % (vv.el, vv.name) for vv, *_ in sorted(boxes, key=lambda b: b[0].el))
        print("%2d  %6.1f  %s" % (i + 1, sc, desc))
        im = draw(boxes, "#%d  %.0f  %s" % (i + 1, sc, desc))
        im.save(os.path.join(OUT, "lfo_best_%d.png" % (i + 1)))
        sheet.paste(im.resize((tw, th), Image.LANCZOS), ((i % 3) * (tw + 10), (i // 3) * (th + 10)))
    sheet.save(os.path.join(OUT, "lfo_sheet.png"))


if __name__ == "__main__":
    main()
