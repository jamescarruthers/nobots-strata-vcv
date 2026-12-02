#!/usr/bin/env python3
"""Generate the Strata panel artwork, component graphics and C++ layout header.

VCV Rack's SVG renderer (nanosvg) cannot draw <text>, patterns, clip paths or
dashed strokes, so every label is converted to a path here and every texture is
drawn as plain geometry.

Usage:
    pip install fonttools
    python3 tools/make_panel.py [FONT_DIR]

The panel typeface is Brother 1816 (commercial; licensed separately, never
committed). FONT_DIR should hold Brother-1816-{Light,Regular,Bold,Black}.otf.
If those are missing the script falls back to Ubuntu-{Light,Regular,Medium,Bold}.ttf
(Ubuntu Font Licence; https://github.com/google/fonts). FONT_DIR defaults to
tools/fonts, which git ignores. The script writes:
    res/Strata.svg
    res/components/*.svg
    src/layout.hpp
"""

import math
import os
import sys

from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT_DIR = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "tools", "fonts")

# --------------------------------------------------------------------------
# Geometry (millimetres). 38 HP x 3U.
# --------------------------------------------------------------------------
W = 38 * 5.08  # 193.04
H = 128.5

LEFT_X1 = 70.2       # left / middle boundary
MID_X1 = 133.65      # middle / right boundary

ROW_Y = [15.56 + i * 13.72 for i in range(8)]
STEP_SWITCH_X = 6.8
STEP_BOLT_X = 16.4
STEP_SLIDER_X = 37.2
STEP_SLIDER_LEN = 35.5
STEP_DOT_X = 57.9
STEP_NUM_X = 61.75
STEP_LED_X = 65.6

CH_DY = [0.0, 37.5, 75.2]
CH_SEP_Y = [46.3, 83.4, 121.7]
TOP_BAND_Y1 = 6.76

# Middle section, channel 1 (others offset by CH_DY)
START_KNOB = (80.4, 21.6)
LENGTH_KNOB = (101.5, 36.0)
CLKDIV_KNOB = (122.7, 21.6)
RND_SWITCH = (101.5, 18.6)
DIR_SWITCH = (77.0, 39.5)
OUT_TRIM = (121.5, 40.6)

# Right section, channel 1
JACK_X = [139.6, 150.2, 161.6, 173.4, 185.3]
JACK_Y = [21.1, 39.2]
GATE_LED = (177.8, 29.0)

KNOB_R = 7.0
TRIM_R = 3.25

INK = "#1e1e1e"
CH_COLORS = ["#d42a1e", "#11801f", "#1846c8"]
CH_COLORS_DARK = ["#8a140c", "#0a5212", "#0d2a80"]


def f(v):
    s = f"{v:.3f}".rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


# --------------------------------------------------------------------------
# Text to path
# --------------------------------------------------------------------------
class Font:
    def __init__(self, path):
        self.tt = TTFont(path)
        self.gs = self.tt.getGlyphSet()
        self.cmap = self.tt.getBestCmap()
        self.upm = self.tt["head"].unitsPerEm
        self.hmtx = self.tt["hmtx"]

    def width(self, text, size, spacing=0.0):
        s = size / self.upm
        w = 0.0
        for ch in text:
            g = self.cmap.get(ord(ch))
            if g is None:
                continue
            w += self.hmtx[g][0] * s + spacing
        return w - spacing if text else 0.0

    def path(self, text, x, y, size, anchor="middle", spacing=0.0):
        """Return SVG path data for text with its baseline at y."""
        s = size / self.upm
        w = self.width(text, size, spacing)
        if anchor == "middle":
            x -= w / 2
        elif anchor == "end":
            x -= w
        out = []
        for ch in text:
            g = self.cmap.get(ord(ch))
            if g is None:
                continue
            pen = SVGPathPen(self.gs, ntos=f)
            tpen = TransformPen(pen, (s, 0, 0, -s, x, y))
            self.gs[g].draw(tpen)
            out.append(pen.getCommands())
            x += self.hmtx[g][0] * s + spacing
        return "".join(out)


FONTS = {}


# Role -> (Brother 1816 file, Ubuntu fallback file)
FONT_FILES = {
    "Light": ("Brother-1816-Light.otf", "Ubuntu-Light.ttf"),
    "Regular": ("Brother-1816-Regular.otf", "Ubuntu-Regular.ttf"),
    "Medium": ("Brother-1816-Bold.otf", "Ubuntu-Medium.ttf"),
    "Bold": ("Brother-1816-Black.otf", "Ubuntu-Bold.ttf"),
}


def font(weight):
    if weight not in FONTS:
        for name in FONT_FILES[weight]:
            path = os.path.join(FONT_DIR, name)
            if os.path.exists(path):
                FONTS[weight] = Font(path)
                print(f"font {weight}: {name}")
                break
        else:
            sys.exit(f"no font for '{weight}' in {FONT_DIR}: need one of {FONT_FILES[weight]}")
    return FONTS[weight]


# --------------------------------------------------------------------------
# Panel
# --------------------------------------------------------------------------
class Svg:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.defs = []
        self.body = []

    def add(self, s):
        self.body.append(s)

    def text(self, text, x, y, size, weight="Medium", anchor="middle", fill=INK, spacing=0.0):
        d = font(weight).path(text, x, y, size, anchor, spacing)
        self.add(f'<path fill="{fill}" d="{d}"/>')

    def render(self):
        return (
            '<?xml version="1.0" encoding="UTF-8"?>\n'
            f'<svg xmlns="http://www.w3.org/2000/svg" width="{f(self.w)}mm" height="{f(self.h)}mm" '
            f'viewBox="0 0 {f(self.w)} {f(self.h)}">\n'
            + ("<defs>\n" + "\n".join(self.defs) + "\n</defs>\n" if self.defs else "")
            + "\n".join(self.body)
            + "\n</svg>\n"
        )


def dot_band(x0, y0, x1, y1, pitch=0.8, size=0.3, fill="#2a2a2a"):
    """A field of small squares on a staggered grid, as one path."""
    d = []
    row = 0
    y = y0 + pitch / 2
    while y < y1 - size / 2:
        x = x0 + pitch / 2 + (pitch / 2 if row % 2 else 0)
        while x < x1 - size / 2:
            d.append(f"M{f(x - size / 2)} {f(y - size / 2)}h{f(size)}v{f(size)}h{f(-size)}z")
            x += pitch
        y += pitch / 2
        row += 1
    return f'<path fill="{fill}" d="{"".join(d)}"/>'


def zigzag(x0, y0, x1, y1, period=2.2, amp=0.55, gap=1.15, stroke="#2a2a2a", width=0.32):
    lines = []
    y = y0 + amp + 0.3
    while y < y1 - amp:
        pts = []
        x = x0
        i = 0
        while x <= x1 + 1e-6:
            pts.append(f"{f(x)},{f(y + (amp if i % 2 else -amp))}")
            x += period / 2
            i += 1
        lines.append(f'<polyline fill="none" stroke="{stroke}" stroke-width="{width}" '
                     f'stroke-linejoin="miter" points="{" ".join(pts)}"/>')
        y += gap
    return "\n".join(lines)


def dotted_line(p0, p1, spacing=0.75, r=0.2, fill="#333"):
    (x0, y0), (x1, y1) = p0, p1
    n = max(1, int(math.hypot(x1 - x0, y1 - y0) / spacing))
    out = []
    for i in range(n + 1):
        t = i / n
        out.append(f'<circle cx="{f(x0 + (x1 - x0) * t)}" cy="{f(y0 + (y1 - y0) * t)}" r="{f(r)}" fill="{fill}"/>')
    return "\n".join(out)


def arc_path(cx, cy, r, a0, a1):
    """Arc from angle a0 to a1 (radians, 0 = up, clockwise)."""
    x0, y0 = cx + r * math.sin(a0), cy - r * math.cos(a0)
    x1, y1 = cx + r * math.sin(a1), cy - r * math.cos(a1)
    large = 1 if abs(a1 - a0) > math.pi else 0
    sweep = 1 if a1 > a0 else 0
    return f"M{f(x0)} {f(y0)}A{f(r)} {f(r)} 0 {large} {sweep} {f(x1)} {f(y1)}"


def knob_ticks(cx, cy, n, r=8.2, width=0.55, span_deg=11.0, emphasis=None):
    out = []
    amax = 0.75 * math.pi
    for i in range(n):
        a = -amax + 2 * amax * i / (n - 1)
        h = math.radians(span_deg) / 2
        w = width * (1.5 if emphasis is not None and i == emphasis else 1.0)
        out.append(f'<path fill="none" stroke="{INK}" stroke-width="{f(w)}" d="{arc_path(cx, cy, r, a - h, a + h)}"/>')
    return "\n".join(out)


def hatch_ring(cx, cy, r_in, r_out, spacing=0.78, width=0.3, stroke="#222"):
    """45 degree hatching inside an annulus, computed without clip paths."""
    segs = []
    # Lines x - y = c, i.e. direction (1, 1)/sqrt2, offset c along the normal.
    k = int(r_out / spacing) + 1
    for i in range(-k, k + 1):
        c = i * spacing  # signed distance from centre
        if abs(c) >= r_out:
            continue
        ho = math.sqrt(r_out * r_out - c * c)
        hi = math.sqrt(r_in * r_in - c * c) if abs(c) < r_in else None
        # point on line at parameter t: centre + c*n + t*u
        nx, ny = 1 / math.sqrt(2), -1 / math.sqrt(2)
        ux, uy = 1 / math.sqrt(2), 1 / math.sqrt(2)
        ranges = [(-ho, -hi), (hi, ho)] if hi is not None else [(-ho, ho)]
        for t0, t1 in ranges:
            x0, y0 = cx + c * nx + t0 * ux, cy + c * ny + t0 * uy
            x1, y1 = cx + c * nx + t1 * ux, cy + c * ny + t1 * uy
            segs.append(f"M{f(x0)} {f(y0)}L{f(x1)} {f(y1)}")
    return f'<path fill="none" stroke="{stroke}" stroke-width="{width}" d="{"".join(segs)}"/>'


def skip_icon(cx, cy, s=1.0):
    """Curved 'skip' arrow (anticlockwise loop with arrowhead)."""
    r = 0.95 * s
    d = arc_path(cx, cy, r, math.radians(-40), math.radians(220))
    ax, ay = cx + r * math.sin(math.radians(-40)), cy - r * math.cos(math.radians(-40))
    head = (f"M{f(ax - 0.75 * s)} {f(ay - 0.25 * s)}L{f(ax + 0.05 * s)} {f(ay + 0.05 * s)}"
            f"L{f(ax - 0.15 * s)} {f(ay - 0.85 * s)}z")
    return (f'<path fill="none" stroke="{INK}" stroke-width="{f(0.32 * s)}" d="{d}"/>'
            f'<path fill="{INK}" d="{head}"/>')


def mute_icon(cx, cy, s=1.0):
    h = 0.75 * s
    return (f'<path fill="none" stroke="{INK}" stroke-width="{f(0.35 * s)}" '
            f'd="M{f(cx - h)} {f(cy - h)}L{f(cx + h)} {f(cy + h)}M{f(cx + h)} {f(cy - h)}L{f(cx - h)} {f(cy + h)}"/>')


def arrow(cx, cy, direction, length=2.6):
    """Small arrow pointing right (+1) or left (-1)."""
    d = direction
    x0, x1 = cx - d * length / 2, cx + d * length / 2
    return (f'<path fill="none" stroke="{INK}" stroke-width="0.32" d="M{f(x0)} {f(cy)}L{f(x1 - d * 0.6)} {f(cy)}"/>'
            f'<path fill="{INK}" d="M{f(x1)} {f(cy)}L{f(x1 - d * 0.9)} {f(cy - 0.55)}L{f(x1 - d * 0.9)} {f(cy + 0.55)}z"/>')


def make_panel():
    p = Svg(W, H)
    p.defs.append(
        '<linearGradient id="gl" x1="0" y1="0" x2="1" y2="0">'
        '<stop offset="0" stop-color="#d9d9d9"/><stop offset="0.35" stop-color="#ececec"/>'
        '<stop offset="1" stop-color="#e2e2e2"/></linearGradient>')
    p.defs.append(
        '<linearGradient id="gm" x1="0" y1="0" x2="1" y2="0">'
        '<stop offset="0" stop-color="#f4f4f4"/><stop offset="1" stop-color="#e9e9e9"/></linearGradient>')
    p.defs.append(
        '<linearGradient id="gr" x1="0" y1="0" x2="1" y2="0">'
        '<stop offset="0" stop-color="#e9e9e9"/><stop offset="1" stop-color="#dedede"/></linearGradient>')

    # Section backgrounds
    p.add(f'<rect x="0" y="0" width="{f(W)}" height="{f(H)}" fill="#e6e6e6"/>')
    p.add(f'<rect x="0" y="0" width="{f(LEFT_X1)}" height="{f(H)}" fill="url(#gl)"/>')
    p.add(f'<rect x="{f(LEFT_X1)}" y="0" width="{f(MID_X1 - LEFT_X1)}" height="{f(H)}" fill="url(#gm)"/>')
    p.add(f'<rect x="{f(MID_X1)}" y="0" width="{f(W - MID_X1)}" height="{f(H)}" fill="url(#gr)"/>')
    # Section edges
    p.add(f'<rect x="{f(LEFT_X1 - 0.35)}" y="0" width="0.35" height="{f(H)}" fill="#b5b5b5"/>')
    p.add(f'<rect x="{f(LEFT_X1)}" y="0" width="0.25" height="{f(H)}" fill="#fafafa"/>')
    p.add(dotted_line((MID_X1, TOP_BAND_Y1), (MID_X1, H), spacing=0.6, r=0.12, fill="#555"))

    # ---------------- Left: steps ----------------
    p.text("STRATA", LEFT_X1 - 3.4, 7.1, 6.9, weight="Light", anchor="end", spacing=0.25)

    for icon_y in (10.65, 116.9):
        p.add(mute_icon(STEP_SWITCH_X - 3.4, icon_y, 0.85))
        p.add(skip_icon(STEP_SWITCH_X, icon_y, 0.85))
        p.add(f'<circle cx="{f(STEP_SWITCH_X + 3.4)}" cy="{f(icon_y)}" r="0.85" fill="{INK}"/>')

    # Dotted dividers between rows
    for i in range(7):
        yc = (ROW_Y[i] + ROW_Y[i + 1]) / 2
        p.add(dot_band(0, yc - 0.85, LEFT_X1 - 0.4, yc + 0.85))

    tick_xs = [STEP_SLIDER_X - STEP_SLIDER_LEN / 2 + 1.6 + i * (STEP_SLIDER_LEN - 3.2) / 16 for i in range(17)]
    for i, y in enumerate(ROW_Y):
        # Bolt-style markers either side of the fader
        for bx in (STEP_BOLT_X, STEP_DOT_X):
            p.add(f'<circle cx="{f(bx)}" cy="{f(y)}" r="0.95" fill="#9a9a9a" stroke="#6a6a6a" stroke-width="0.2"/>')
            p.add(f'<circle cx="{f(bx)}" cy="{f(y)}" r="0.45" fill="#5a5a5a"/>')
        # Fader ticks
        d = []
        for j, tx in enumerate(tick_xs):
            ln = 0.9 if j % 4 == 0 else 0.55
            d.append(f"M{f(tx)} {f(y - 2.35)}v{f(-ln)}M{f(tx)} {f(y + 2.35)}v{f(ln)}")
        p.add(f'<path fill="none" stroke="{INK}" stroke-width="0.22" d="{"".join(d)}"/>')
        # Step number
        p.text(str(i + 1), STEP_NUM_X, y + 1.05, 3.0, weight="Medium")
        # LED bezel
        p.add(f'<circle cx="{f(STEP_LED_X)}" cy="{f(y)}" r="2.05" fill="#3a3a3a" stroke="#9a9a9a" stroke-width="0.35"/>')

    p.add(zigzag(0, 119.6, LEFT_X1 - 0.4, H))

    # ---------------- Middle: channel controls ----------------
    p.add(dot_band(LEFT_X1 + 0.3, 0, MID_X1, TOP_BAND_Y1))
    for y in CH_SEP_Y:
        p.add(f'<rect x="{f(LEFT_X1 + 0.25)}" y="{f(y - 0.15)}" width="{f(W - LEFT_X1 - 0.25)}" height="0.3" fill="#8f8f8f"/>')
        p.add(f'<rect x="{f(LEFT_X1 + 0.25)}" y="{f(y + 0.15)}" width="{f(W - LEFT_X1 - 0.25)}" height="0.25" fill="#fbfbfb"/>')

    for c, dy in enumerate(CH_DY):
        sk = (START_KNOB[0], START_KNOB[1] + dy)
        lk = (LENGTH_KNOB[0], LENGTH_KNOB[1] + dy)
        ck = (CLKDIV_KNOB[0], CLKDIV_KNOB[1] + dy)
        p.text("START", sk[0], sk[1] - 9.55, 2.55, weight="Medium")
        p.text("LENGTH", lk[0], lk[1] - 9.75, 2.55, weight="Medium")
        p.text("CLK DIV", ck[0], ck[1] - 9.55, 2.55, weight="Medium")
        p.add(knob_ticks(*sk, 8))
        p.add(knob_ticks(*lk, 8))
        p.add(knob_ticks(*ck, 15, span_deg=7.0, emphasis=7))
        # Dotted links START -> LENGTH -> CLK DIV
        for a, b in ((sk, lk), (lk, ck)):
            ang = math.atan2(b[1] - a[1], b[0] - a[0])
            p0 = (a[0] + 9.4 * math.cos(ang), a[1] + 9.4 * math.sin(ang))
            p1 = (b[0] - 9.4 * math.cos(ang), b[1] - 9.4 * math.sin(ang))
            p.add(dotted_line(p0, p1, spacing=0.7, r=0.16))

        rs = (RND_SWITCH[0], RND_SWITCH[1] + dy)
        p.text("RND STRT", rs[0], rs[1] - 6.3, 2.55, weight="Medium")

        ds = (DIR_SWITCH[0], DIR_SWITCH[1] + dy)
        p.text("DIR", ds[0] - 0.6, ds[1] - 6.9, 2.55, weight="Medium")
        p.add(arrow(ds[0] + 5.1, ds[1] - 2.3, +1))
        p.add(arrow(ds[0] + 5.1, ds[1] + 2.3, -1))

        ot = (OUT_TRIM[0], OUT_TRIM[1] + dy)
        p.text("OUT", ot[0] + 0.5, ot[1] - 6.0, 2.55, weight="Medium")
        # Dots growing clockwise around the trimmer
        n = 13
        amax = 0.75 * math.pi
        for i in range(n):
            a = -amax + 2 * amax * i / (n - 1)
            r = 0.12 + 0.36 * i / (n - 1)
            p.add(f'<circle cx="{f(ot[0] + 4.7 * math.sin(a))}" cy="{f(ot[1] - 4.7 * math.cos(a))}" r="{f(r)}" fill="{INK}"/>')

    # Logo
    logo_y = 126.6
    p.text("NOBOTS", 101.5, logo_y, 4.1, weight="Bold", spacing=0.12)
    lw = font("Bold").width("NOBOTS", 4.1, 0.12)
    for side in (-1, 1):
        x = 101.5 + side * (lw / 2 + 1.0)
        p.add(f'<path fill="{INK}" d="M{f(x + side * 0.9)} {f(logo_y - 1.45)}L{f(x)} {f(logo_y - 2.35)}'
              f'L{f(x)} {f(logo_y - 0.55)}z"/>')
        p.add(f'<rect x="{f(x + (0.9 if side > 0 else -1.8))}" y="{f(logo_y - 1.6)}" width="0.9" height="0.3" fill="{INK}"/>')

    # ---------------- Right: jacks ----------------
    p.text("multi-channel sequencer", MID_X1 + 2.8, 5.6, 3.3, weight="Regular", anchor="start")
    labels_top = ["CLK", "START", "LENGTH", "SCALE", "CV"]
    labels_bot = ["RST", "DIR", None, "DIV", "GATE"]
    for c, dy in enumerate(CH_DY):
        y0, y1 = JACK_Y[0] + dy, JACK_Y[1] + dy
        for x in (JACK_X[4],):
            p.add(hatch_ring(x, y0, 4.7, 6.0))
            p.add(hatch_ring(x, y1, 4.7, 6.0))
        for i, lbl in enumerate(labels_top):
            ly = y0 - 6.3 if i < 4 else y0 - 6.35
            p.text(lbl, JACK_X[i], ly, 2.55, weight="Medium")
        for i, lbl in enumerate(labels_bot):
            if lbl is None:
                continue
            ly = y1 - 6.3 if i < 4 else y1 - 6.25
            p.text(lbl, JACK_X[i] + (0.9 if i == 4 else 0), ly, 2.55, weight="Medium")
        p.text("RND", JACK_X[2], y1 - 9.3, 2.55, weight="Medium")
        p.text("STRT", JACK_X[2], y1 - 6.3, 2.55, weight="Medium")
        # Link between CLK and START jacks
        p.add(f'<rect x="{f(JACK_X[0] + 4.4)}" y="{f(y0 - 0.15)}" width="{f(JACK_X[1] - JACK_X[0] - 8.8)}" height="0.3" fill="{INK}"/>')
        # Gate LED bezel
        gx, gy = GATE_LED[0], GATE_LED[1] + dy
        p.add(f'<circle cx="{f(gx)}" cy="{f(gy)}" r="2.05" fill="#3a3a3a" stroke="#9a9a9a" stroke-width="0.35"/>')

    p.add(zigzag(MID_X1 + 0.3, 119.6, W, H))

    # Mounting holes
    for hx, hy in ((7.6, 3.0), (185.3, 3.0), (7.6, 125.5), (185.3, 125.5)):
        p.add(f'<circle cx="{f(hx)}" cy="{f(hy)}" r="1.65" fill="#111"/>')

    return p.render()


# --------------------------------------------------------------------------
# Components
# --------------------------------------------------------------------------
def comp(w, h, body, defs=""):
    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{f(w)}mm" height="{f(h)}mm" viewBox="0 0 {f(w)} {f(h)}">\n'
        + (f"<defs>{defs}</defs>\n" if defs else "")
        + body
        + "\n</svg>\n"
    )


def knob_fg(r):
    """Black knurled skirt, white cap, pointer at 12 o'clock."""
    s = 2 * r
    c = r
    cap = r * 0.6
    knurl = []
    for i in range(40):
        a = 2 * math.pi * i / 40
        knurl.append(f"M{f(c + (r - 0.05) * math.sin(a))} {f(c - (r - 0.05) * math.cos(a))}"
                     f"L{f(c + (r - 0.65) * math.sin(a))} {f(c - (r - 0.65) * math.cos(a))}")
    defs = ('<radialGradient id="cap" cx="0.42" cy="0.38" r="0.7">'
            '<stop offset="0" stop-color="#ffffff"/><stop offset="0.7" stop-color="#f1f1f1"/>'
            '<stop offset="1" stop-color="#cfcfcf"/></radialGradient>'
            '<radialGradient id="skirt" cx="0.45" cy="0.4" r="0.65">'
            '<stop offset="0" stop-color="#3a3a3a"/><stop offset="0.75" stop-color="#202020"/>'
            '<stop offset="1" stop-color="#0c0c0c"/></radialGradient>')
    body = "\n".join([
        f'<circle cx="{f(c)}" cy="{f(c)}" r="{f(r)}" fill="url(#skirt)"/>',
        f'<path fill="none" stroke="#3c3c3c" stroke-width="0.22" d="{"".join(knurl)}"/>',
        f'<circle cx="{f(c)}" cy="{f(c)}" r="{f(cap + 0.45)}" fill="#111"/>',
        f'<circle cx="{f(c)}" cy="{f(c)}" r="{f(cap)}" fill="url(#cap)"/>',
        f'<rect x="{f(c - 0.3)}" y="{f(c - cap + 0.25)}" width="0.6" height="{f(cap * 0.85)}" rx="0.3" fill="#a9a9a9"/>',
        f'<rect x="{f(c - 0.3)}" y="0.25" width="0.6" height="{f(r - cap - 0.8)}" rx="0.25" fill="#f2f2f2"/>',
    ])
    return comp(s, s, body, defs)


def knob_bg(r):
    s = 2 * r
    return comp(s, s, f'<circle cx="{f(r)}" cy="{f(r + 0.45)}" r="{f(r)}" fill="#000" fill-opacity="0.28"/>')


def trimmer_fg(r):
    s = 2 * r
    defs = ('<radialGradient id="t" cx="0.45" cy="0.4" r="0.65">'
            '<stop offset="0" stop-color="#3e3e3e"/><stop offset="1" stop-color="#111"/></radialGradient>')
    body = "\n".join([
        f'<circle cx="{f(r)}" cy="{f(r)}" r="{f(r)}" fill="url(#t)"/>',
        f'<circle cx="{f(r)}" cy="{f(r)}" r="{f(r * 0.62)}" fill="none" stroke="#000" stroke-width="0.25"/>',
        f'<rect x="{f(r - 0.28)}" y="0.25" width="0.56" height="{f(r * 0.9)}" rx="0.25" fill="#f2f2f2"/>',
    ])
    return comp(s, s, body, defs)


SILVER_DEFS = ('<radialGradient id="nut" cx="0.4" cy="0.35" r="0.7">'
               '<stop offset="0" stop-color="#fafafa"/><stop offset="0.6" stop-color="#cfcfcf"/>'
               '<stop offset="1" stop-color="#8d8d8d"/></radialGradient>')


def toggle_nut(cx, cy, r=2.3):
    return "\n".join([
        f'<circle cx="{f(cx)}" cy="{f(cy + 0.25)}" r="{f(r + 0.1)}" fill="#000" fill-opacity="0.25"/>',
        f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}" fill="url(#nut)" stroke="#7a7a7a" stroke-width="0.2"/>',
        f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r * 0.6)}" fill="#6a6a6a"/>',
    ])


def lever(cx, cy, dx, dy, length, w_base, w_tip, fill, edge):
    """Lever from (cx, cy) in direction (dx, dy). dx,dy unit vector."""
    nx, ny = -dy, dx
    bx0, by0 = cx + nx * w_base / 2, cy + ny * w_base / 2
    bx1, by1 = cx - nx * w_base / 2, cy - ny * w_base / 2
    tx, ty = cx + dx * length, cy + dy * length
    tx0, ty0 = tx + nx * w_tip / 2, ty + ny * w_tip / 2
    tx1, ty1 = tx - nx * w_tip / 2, ty - ny * w_tip / 2
    d = (f"M{f(bx0)} {f(by0)}L{f(tx0)} {f(ty0)}"
         f"A{f(w_tip / 2)} {f(w_tip / 2)} 0 0 0 {f(tx1)} {f(ty1)}L{f(bx1)} {f(by1)}z")
    hi = (f"M{f(cx + nx * w_base * 0.15)} {f(cy + ny * w_base * 0.15)}"
          f"L{f(tx + nx * w_tip * 0.18 - dx * 0.3)} {f(ty + ny * w_tip * 0.18 - dy * 0.3)}")
    return (f'<path d="{d}" fill="{fill}" stroke="{edge}" stroke-width="0.18"/>'
            f'<path d="{hi}" fill="none" stroke="#ffffff" stroke-opacity="0.45" stroke-width="0.35" stroke-linecap="round"/>')


def lever_center(cx, cy, r, fill, edge):
    return (f'<circle cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}" fill="{fill}" stroke="{edge}" stroke-width="0.18"/>'
            f'<circle cx="{f(cx - r * 0.3)}" cy="{f(cy - r * 0.3)}" r="{f(r * 0.35)}" fill="#fff" fill-opacity="0.45"/>')


def toggle_vertical(pos, fill, edge):
    """pos: 'up', 'mid', 'down'. Canvas 6 x 12 mm, pivot at centre."""
    w, h = 6.0, 12.0
    cx, cy = w / 2, h / 2
    parts = [toggle_nut(cx, cy, 2.3)]
    if pos == "mid":
        parts.append(lever_center(cx, cy, 1.35, fill, edge))
    else:
        parts.append(lever(cx, cy, 0, -1 if pos == "up" else 1, 4.9, 1.5, 2.1, fill, edge))
    return comp(w, h, "\n".join(parts), SILVER_DEFS)


def toggle_horizontal(pos):
    """pos: 'left', 'mid', 'right'. Canvas 12 x 6 mm, pivot at centre."""
    w, h = 12.0, 6.0
    cx, cy = w / 2, h / 2
    defs = SILVER_DEFS + ('<linearGradient id="lev" x1="0" y1="0" x2="0" y2="1">'
                          '<stop offset="0" stop-color="#f4f4f4"/><stop offset="1" stop-color="#9a9a9a"/>'
                          '</linearGradient>')
    parts = [toggle_nut(cx, cy, 2.2)]
    if pos == "mid":
        parts.append(lever_center(cx, cy, 1.35, "url(#lev)", "#707070"))
    else:
        parts.append(lever(cx, cy, -1 if pos == "left" else 1, 0, 4.9, 1.5, 2.1, "url(#lev)", "#707070"))
    return comp(w, h, "\n".join(parts), defs)


SLIDER_W, SLIDER_H = STEP_SLIDER_LEN, 3.9
HANDLE_W, HANDLE_H = 6.0, 2.6


def slider_bg():
    w, h = SLIDER_W, SLIDER_H
    body = "\n".join([
        f'<rect x="0" y="0" width="{f(w)}" height="{f(h)}" rx="0.6" fill="#141414"/>',
        f'<rect x="0.35" y="0.35" width="{f(w - 0.7)}" height="{f(h - 0.7)}" rx="0.4" fill="#262626"/>',
        f'<rect x="1.2" y="{f(h / 2 - 0.25)}" width="{f(w - 2.4)}" height="0.5" rx="0.25" fill="#050505"/>',
    ])
    return comp(w, h, body)


def slider_handle():
    w, h = HANDLE_W, HANDLE_H
    defs = ('<linearGradient id="h" x1="0" y1="0" x2="0" y2="1">'
            '<stop offset="0" stop-color="#d6d6d6"/><stop offset="0.5" stop-color="#9a9a9a"/>'
            '<stop offset="1" stop-color="#5e5e5e"/></linearGradient>')
    body = "\n".join([
        f'<rect x="0" y="0" width="{f(w)}" height="{f(h)}" rx="0.45" fill="url(#h)" stroke="#3a3a3a" stroke-width="0.2"/>',
        f'<rect x="{f(w / 2 - 0.15)}" y="0.35" width="0.3" height="{f(h - 0.7)}" fill="#2e2e2e"/>',
    ])
    return comp(w, h, body, defs)


# --------------------------------------------------------------------------
# Layout header
# --------------------------------------------------------------------------
def cf(v):
    """C++ float literal."""
    s = f(v)
    return (s if "." in s else s + ".0") + "f"


def vec(p):
    return f"Vec({f(p[0])}, {f(p[1])})"


def make_layout():
    def per_ch(p):
        return "{" + ", ".join(vec((p[0], p[1] + dy)) for dy in CH_DY) + "}"

    lines = [
        "// Generated by tools/make_panel.py. Do not edit by hand.",
        "#pragma once",
        "#include <rack.hpp>",
        "",
        "namespace layout {",
        "using rack::math::Vec;",
        "",
        f"static const float STEP_ROW_Y[8] = {{{', '.join(cf(y) for y in ROW_Y)}}};",
        f"static const float STEP_SWITCH_X = {cf(STEP_SWITCH_X)};",
        f"static const float STEP_SLIDER_X = {cf(STEP_SLIDER_X)};",
        f"static const float STEP_LED_X = {cf(STEP_LED_X)};",
        "",
        f"static const Vec START_KNOB[3] = {per_ch(START_KNOB)};",
        f"static const Vec LENGTH_KNOB[3] = {per_ch(LENGTH_KNOB)};",
        f"static const Vec CLKDIV_KNOB[3] = {per_ch(CLKDIV_KNOB)};",
        f"static const Vec RND_SWITCH[3] = {per_ch(RND_SWITCH)};",
        f"static const Vec DIR_SWITCH[3] = {per_ch(DIR_SWITCH)};",
        f"static const Vec OUT_TRIM[3] = {per_ch(OUT_TRIM)};",
        f"static const Vec GATE_LED[3] = {per_ch(GATE_LED)};",
        "",
        "// Jack grid: column 0..4, row 0..1, per channel",
        f"static const float JACK_X[5] = {{{', '.join(cf(x) for x in JACK_X)}}};",
        f"static const float JACK_Y[2] = {{{', '.join(cf(y) for y in JACK_Y)}}};",
        f"static const float CH_DY[3] = {{{', '.join(cf(y) for y in CH_DY)}}};",
        "",
        "// Slider handle travel within the slider background (mm)",
        f"static const float SLIDER_HANDLE_MIN_X = {cf(1.0)};",
        f"static const float SLIDER_HANDLE_MAX_X = {cf(SLIDER_W - 1.0 - HANDLE_W)};",
        f"static const float SLIDER_HANDLE_Y = {cf((SLIDER_H - HANDLE_H) / 2)};",
        "} // namespace layout",
        "",
    ]
    return "\n".join(lines)


def write(rel, text):
    path = os.path.join(ROOT, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as fh:
        fh.write(text)
    print("wrote", rel, f"({len(text)} bytes)")


def main():
    write("res/Strata.svg", make_panel())
    write("res/components/Knob.svg", knob_fg(KNOB_R))
    write("res/components/Knob_bg.svg", knob_bg(KNOB_R))
    write("res/components/Trimmer.svg", trimmer_fg(TRIM_R))
    write("res/components/Trimmer_bg.svg", knob_bg(TRIM_R))
    for c, name in enumerate(("Red", "Green", "Blue")):
        for pos in ("up", "mid", "down"):
            write(f"res/components/Toggle{name}_{pos}.svg",
                  toggle_vertical(pos, CH_COLORS[c], CH_COLORS_DARK[c]))
    for pos in ("left", "mid", "right"):
        write(f"res/components/ToggleH_{pos}.svg", toggle_horizontal(pos))
    write("res/components/Slider_bg.svg", slider_bg())
    write("res/components/Slider_handle.svg", slider_handle())
    write("src/layout.hpp", make_layout())


if __name__ == "__main__":
    main()
