"""Builds the toolbar / outliner icon atlas: small 3D-looking icons in the same style as the
logo (flat shapes 'inflated' into rounded, glossy plastic).

    python make_icons.py      (needs numpy, scipy, pillow)

Writes icons.png (for looking at) and ../src/IconData.h (the PNG embedded + icon names).
Every icon is a list of layers; each layer is a flat shape drawn with PIL and a colour.
A distance transform turns each layer into a height field, which is lit from the top-left.
"""
import io, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from scipy import ndimage

S = 256          # work size per icon
CELL = 64        # stored size per icon
COLS = 8

def unit(v):
    v = np.array(v, float); return v / np.linalg.norm(v)
L = unit([-0.5, -0.7, 0.6]); V = np.array([0, 0, 1.0]); H = unit(L + V)

def shade(mask, color, round_px=14.0, gloss=0.55):
    """mask: bool array. Returns premultiplied RGBA float array."""
    if not mask.any():
        return np.zeros((S, S, 4))
    d = ndimage.distance_transform_edt(mask)
    t = np.clip(d / round_px, 0, 1)
    h = round_px * np.sqrt(1 - (1 - t) ** 2)
    h = ndimage.gaussian_filter(h, 1.6)
    gy, gx = np.gradient(h)
    n = np.dstack([-gx, -gy, np.ones_like(h)])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    ndl = np.clip(n @ L, 0, 1)
    ndh = np.clip(n @ H, 0, 1)
    c = np.array(color, float) / 255.0
    lin = c ** 2.2
    col = lin * (0.30 + 0.85 * ndl)[..., None]
    col += gloss * (ndh ** 60)[..., None] * 1.2 + 0.08 * (ndh ** 6)[..., None]
    rim = np.clip(1 - n[..., 2], 0, 1) ** 2
    col *= (1 - 0.35 * rim)[..., None]
    col = np.clip(col, 0, 1) ** (1 / 2.2)
    a = ndimage.gaussian_filter(mask.astype(float), 0.8)
    a = np.clip(a * 1.4, 0, 1) * mask.astype(float) + np.clip(a - 0.5, 0, 1) * (~mask)
    return np.dstack([col * a[..., None], a])

def over(dst, src):
    return src + dst * (1 - src[..., 3:4])

class Canvas:
    def __init__(self):
        self.layers = []
    def layer(self, color, draw_fn, round_px=14.0, gloss=0.55):
        im = Image.new("L", (S, S), 0)
        draw_fn(ImageDraw.Draw(im))
        self.layers.append((np.asarray(im) > 127, color, round_px, gloss))
    def render(self):
        out = np.zeros((S, S, 4))
        union = np.zeros((S, S), bool)
        for m, *_ in self.layers: union |= m
        # soft drop shadow
        sh = ndimage.gaussian_filter(union.astype(float), 5.0)
        sh = np.roll(np.roll(sh, 7, axis=0), 4, axis=1) * 0.45
        out[..., 3] = sh
        for m, color, r, g in self.layers:
            out = over(out, shade(m, color, r, g))
        return out

# ---- colours
RED = (226, 72, 64); GREEN = (96, 196, 82); BLUE = (70, 130, 235); YELLOW = (248, 200, 60)
ORANGE = (255, 150, 40); GREY = (190, 192, 198); WHITE = (238, 238, 242); DARK = (80, 82, 90)
PURPLE = (160, 110, 230); TEAL = (60, 190, 190); PINK = (240, 110, 160)

def poly(pts):
    return lambda d: d.polygon([(x * S, y * S) for x, y in pts], fill=255)
def ellipse(x0, y0, x1, y1):
    return lambda d: d.ellipse([x0 * S, y0 * S, x1 * S, y1 * S], fill=255)
def ring(x0, y0, x1, y1, w):
    def f(d):
        d.ellipse([x0 * S, y0 * S, x1 * S, y1 * S], fill=255)
        d.ellipse([(x0 + w) * S, (y0 + w) * S, (x1 - w) * S, (y1 - w) * S], fill=0)
    return f
def rect(x0, y0, x1, y1, r=0.04):
    return lambda d: d.rounded_rectangle([x0 * S, y0 * S, x1 * S, y1 * S], radius=r * S, fill=255)
def line(pts, w):
    def f(d):
        p = [(x * S, y * S) for x, y in pts]
        d.line(p, fill=255, width=int(w * S), joint="curve")
        for x, y in p:
            r = w * S / 2
            d.ellipse([x - r, y - r, x + r, y + r], fill=255)
    return f
def multi(*fns):
    def f(d):
        for fn in fns: fn(d)
    return f
def arrow(x0, y0, x1, y1, w=0.09, head=0.2):
    ang = math.atan2(y1 - y0, x1 - x0)
    ux, uy = math.cos(ang), math.sin(ang)
    px, py = -uy, ux
    bx, by = x1 - ux * head, y1 - uy * head
    shaft = line([(x0, y0), (bx, by)], w)
    tip = poly([(x1, y1), (bx + px * head * 0.62, by + py * head * 0.62), (bx - px * head * 0.62, by - py * head * 0.62)])
    return multi(shaft, tip)
def arc(cx, cy, r, a0, a1, w, steps=40):
    pts = [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / steps)), cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / steps))) for i in range(steps + 1)]
    return line(pts, w)
def figure(cx, top, scale=1.0):
    s = scale
    return multi(ellipse(cx - 0.085 * s, top, cx + 0.085 * s, top + 0.17 * s),
                 line([(cx - 0.17 * s, top + 0.29 * s), (cx + 0.17 * s, top + 0.29 * s)], 0.11 * s),
                 line([(cx, top + 0.24 * s), (cx, top + 0.5 * s)], 0.15 * s),
                 line([(cx - 0.05 * s, top + 0.5 * s), (cx - 0.08 * s, top + 0.76 * s)], 0.1 * s),
                 line([(cx + 0.05 * s, top + 0.5 * s), (cx + 0.08 * s, top + 0.76 * s)], 0.1 * s))

ICONS = []
def icon(name):
    def deco(fn):
        ICONS.append((name, fn)); return fn
    return deco

@icon("select")
def _(c): c.layer(WHITE, poly([(0.28, 0.14), (0.28, 0.8), (0.44, 0.65), (0.56, 0.9), (0.66, 0.85), (0.54, 0.6), (0.76, 0.6)]))
@icon("move")
def _(c):
    c.layer(RED, multi(arrow(0.5, 0.5, 0.9, 0.5), arrow(0.5, 0.5, 0.1, 0.5)), 10)
    c.layer(GREEN, multi(arrow(0.5, 0.5, 0.5, 0.1), arrow(0.5, 0.5, 0.5, 0.9)), 10)
    c.layer(YELLOW, ellipse(0.4, 0.4, 0.6, 0.6), 10)
@icon("rotate")
def _(c):
    c.layer(BLUE, ring(0.1, 0.1, 0.9, 0.9, 0.08), 9)
    c.layer(RED, ring(0.32, 0.1, 0.68, 0.9, 0.07), 9)
    c.layer(GREEN, ring(0.1, 0.34, 0.9, 0.66, 0.07), 9)
@icon("scale")
def _(c):
    c.layer(RED, multi(line([(0.3, 0.7), (0.78, 0.7)], 0.07), rect(0.72, 0.61, 0.9, 0.79, 0.02)), 9)
    c.layer(GREEN, multi(line([(0.3, 0.7), (0.3, 0.22)], 0.07), rect(0.21, 0.1, 0.39, 0.28, 0.02)), 9)
    c.layer(BLUE, multi(line([(0.3, 0.7), (0.62, 0.38)], 0.07), rect(0.58, 0.24, 0.74, 0.4, 0.02)), 9)
    c.layer(YELLOW, rect(0.2, 0.6, 0.4, 0.8, 0.03), 9)
@icon("pivot")
def _(c):
    c.layer(ORANGE, ring(0.18, 0.18, 0.82, 0.82, 0.08), 9)
    c.layer(WHITE, multi(line([(0.5, 0.06), (0.5, 0.94)], 0.06), line([(0.06, 0.5), (0.94, 0.5)], 0.06)), 7)
    c.layer(ORANGE, ellipse(0.4, 0.4, 0.6, 0.6), 9)
@icon("snap_grid")
def _(c):
    c.layer(GREY, multi(*[line([(0.1, v), (0.9, v)], 0.05) for v in (0.2, 0.5, 0.8)],
                        *[line([(v, 0.1), (v, 0.9)], 0.05) for v in (0.2, 0.5, 0.8)]), 6)
    c.layer(ORANGE, ellipse(0.38, 0.38, 0.62, 0.62), 10)
@icon("snap_vertex")
def _(c):
    c.layer(GREY, multi(line([(0.15, 0.85), (0.5, 0.15), (0.85, 0.8), (0.15, 0.85)], 0.06), line([(0.5, 0.15), (0.48, 0.84)], 0.05)), 6)
    c.layer(ORANGE, ellipse(0.36, 0.02, 0.64, 0.3), 10)
@icon("import_character")
def _(c):
    c.layer(ORANGE, figure(0.42, 0.08, 1.05), 12)
    c.layer(BLUE, arrow(0.8, 0.3, 0.8, 0.9, 0.1, 0.22), 9)
@icon("import_animation")
def _(c):
    c.layer(DARK, rect(0.08, 0.2, 0.92, 0.8, 0.06), 8)
    c.layer(GREY, multi(*[rect(x, 0.24, x + 0.08, 0.32, 0.01) for x in (0.14, 0.32, 0.5, 0.68)],
                        *[rect(x, 0.68, x + 0.08, 0.76, 0.01) for x in (0.14, 0.32, 0.5, 0.68)]), 4)
    c.layer(GREEN, poly([(0.4, 0.36), (0.66, 0.5), (0.4, 0.64)]), 9)
@icon("light")
def _(c):
    c.layer(GREY, rect(0.4, 0.66, 0.6, 0.86, 0.03), 7)
    c.layer(YELLOW, ellipse(0.26, 0.12, 0.74, 0.7), 14)
@icon("spot")
def _(c):
    c.layer(DARK, poly([(0.2, 0.12), (0.42, 0.12), (0.5, 0.36), (0.12, 0.36)]), 8)
    c.layer(YELLOW, poly([(0.18, 0.4), (0.44, 0.4), (0.86, 0.9), (0.3, 0.92)]), 10, 0.3)
@icon("omni")
def _(c):   # point light: a light bulb
    c.layer(WHITE, multi(rect(0.39, 0.64, 0.61, 0.70, 0.02), rect(0.39, 0.73, 0.61, 0.79, 0.02), rect(0.42, 0.82, 0.58, 0.88, 0.03)), 6)
    c.layer(YELLOW, multi(ellipse(0.24, 0.1, 0.76, 0.6), poly([(0.36, 0.5), (0.64, 0.5), (0.6, 0.62), (0.4, 0.62)])), 12)
@icon("sun")
def _(c):
    c.layer(ORANGE, multi(*[line([(0.5 + 0.3 * math.cos(a), 0.5 + 0.3 * math.sin(a)), (0.5 + 0.44 * math.cos(a), 0.5 + 0.44 * math.sin(a))], 0.07)
                            for a in [i * math.pi / 6 for i in range(12)]]), 6)
    c.layer(YELLOW, ellipse(0.28, 0.28, 0.72, 0.72), 14)
@icon("area")
def _(c):   # area light: a glowing panel with its light going one way
    c.layer(YELLOW, multi(*[line([(x, 0.56), (x, 0.88)], 0.05) for x in (0.26, 0.42, 0.58, 0.74)]), 5, 0.5)
    c.layer(WHITE, poly([(0.14, 0.18), (0.86, 0.18), (0.86, 0.46), (0.14, 0.46)]), 10)
@icon("sky")
def _(c):
    c.layer(YELLOW, ellipse(0.12, 0.1, 0.56, 0.54), 12)
    c.layer(WHITE, multi(ellipse(0.3, 0.42, 0.66, 0.78), ellipse(0.52, 0.32, 0.9, 0.7), rect(0.2, 0.58, 0.9, 0.82, 0.12)), 12)
@icon("camera")
def _(c):
    c.layer(DARK, multi(rect(0.08, 0.3, 0.72, 0.8, 0.06), poly([(0.72, 0.46), (0.94, 0.32), (0.94, 0.78), (0.72, 0.64)])), 9)
    c.layer(BLUE, ellipse(0.22, 0.4, 0.52, 0.7), 10)
@icon("collider")
def _(c): c.layer(GREEN, ellipse(0.14, 0.14, 0.86, 0.86), 30, 0.8)
@icon("wireframe")
def _(c):
    p = [(0.2, 0.32), (0.56, 0.18), (0.86, 0.3), (0.5, 0.45), (0.2, 0.72), (0.5, 0.88), (0.86, 0.7)]
    c.layer(TEAL, multi(line([p[0], p[1], p[2], p[3], p[0]], 0.05), line([p[0], p[4], p[5], p[6], p[2]], 0.05), line([p[3], p[5]], 0.05)), 6)
@icon("subdivide")
def _(c):
    c.layer(WHITE, ellipse(0.12, 0.12, 0.88, 0.88), 34, 0.7)
    c.layer(BLUE, multi(arc(0.5, 0.5, 0.38, 200, 340, 0.035), arc(0.5, 0.5, 0.2, 180, 360, 0.035), line([(0.5, 0.12), (0.5, 0.88)], 0.035)), 4)
@icon("raytrace")
def _(c):
    c.layer(PURPLE, ellipse(0.2, 0.3, 0.8, 0.9), 30, 0.9)
    c.layer(YELLOW, multi(line([(0.08, 0.08), (0.45, 0.45)], 0.05), line([(0.45, 0.45), (0.9, 0.12)], 0.05)), 6)
    c.layer(WHITE, poly([(0.86, 0.02), (0.9, 0.1), (0.98, 0.12), (0.9, 0.15), (0.86, 0.24), (0.83, 0.15), (0.74, 0.12), (0.83, 0.1)]), 6)
@icon("snapshot")
def _(c):
    c.layer(GREY, figure(0.34, 0.12, 0.92), 11)
    c.layer(ORANGE, figure(0.64, 0.12, 0.92), 11)
@icon("render_video")
def _(c):
    c.layer(DARK, rect(0.1, 0.36, 0.9, 0.9, 0.05), 9)
    c.layer(WHITE, poly([(0.1, 0.18), (0.86, 0.06), (0.9, 0.22), (0.14, 0.34)]), 7)
    c.layer(RED, poly([(0.42, 0.5), (0.66, 0.63), (0.42, 0.76)]), 9)
@icon("screenshot")
def _(c):
    c.layer(WHITE, rect(0.08, 0.16, 0.92, 0.84, 0.06), 9)
    c.layer(BLUE, rect(0.16, 0.24, 0.84, 0.76, 0.03), 6, 0.2)
    c.layer(GREEN, poly([(0.16, 0.76), (0.4, 0.44), (0.56, 0.62), (0.66, 0.5), (0.84, 0.76)]), 6)
    c.layer(YELLOW, ellipse(0.62, 0.28, 0.74, 0.4), 6)
@icon("undo")
def _(c):
    c.layer(BLUE, multi(arc(0.52, 0.56, 0.3, 200, 400, 0.1), poly([(0.06, 0.42), (0.36, 0.3), (0.32, 0.62)])), 10)
@icon("redo")
def _(c):
    c.layer(BLUE, multi(arc(0.52, 0.56, 0.3, 200, 400, 0.1), poly([(0.06, 0.42), (0.36, 0.3), (0.32, 0.62)])), 10)
    c.mirror = True
@icon("eye")
def _(c):
    c.layer(WHITE, poly([(0.04, 0.5)] + [(0.5 + 0.46 * math.cos(math.radians(a)), 0.5 - 0.34 * math.sin(math.radians(a))) for a in range(0, 181, 10)] +
                        [(0.5 + 0.46 * math.cos(math.radians(a)), 0.5 + 0.34 * math.sin(math.radians(a))) for a in range(180, -1, -10)]), 10)
    c.layer(BLUE, ellipse(0.32, 0.32, 0.68, 0.68), 9)
    c.layer(DARK, ellipse(0.42, 0.42, 0.58, 0.58), 5)
@icon("eye_off")
def _(c):
    c.layer(GREY, arc(0.5, 0.3, 0.42, 30, 150, 0.08), 7)
    c.layer(GREY, multi(*[line([(x, 0.62), (x + dx, 0.78)], 0.06) for x, dx in ((0.24, -0.06), (0.5, 0), (0.76, 0.06))]), 6)
@icon("lock")
def _(c):
    c.layer(GREY, ring(0.28, 0.08, 0.72, 0.6, 0.08), 8)
    c.layer(ORANGE, rect(0.18, 0.4, 0.82, 0.92, 0.07), 11)
@icon("unlock")
def _(c):
    c.layer(GREY, arc(0.62, 0.32, 0.2, 180, 360, 0.08), 7)
    c.layer(GREY, rect(0.18, 0.46, 0.82, 0.92, 0.07), 11, 0.3)
@icon("mesh")
def _(c):
    c.layer(GREY, poly([(0.2, 0.3), (0.55, 0.14), (0.88, 0.28), (0.88, 0.72), (0.52, 0.9), (0.2, 0.72)]), 10)
    c.layer(WHITE, poly([(0.2, 0.3), (0.55, 0.14), (0.88, 0.28), (0.52, 0.44)]), 7)
@icon("skeleton")
def _(c):
    c.layer(YELLOW, multi(line([(0.25, 0.25), (0.75, 0.75)], 0.1), ellipse(0.1, 0.1, 0.36, 0.36), ellipse(0.64, 0.64, 0.9, 0.9)), 10)
@icon("animation")
def _(c):
    c.layer(GREEN, ellipse(0.1, 0.1, 0.9, 0.9), 16)
    c.layer(WHITE, poly([(0.4, 0.3), (0.7, 0.5), (0.4, 0.7)]), 8)
@icon("cloth")
def _(c):
    c.layer(PURPLE, poly([(0.12, 0.16), (0.88, 0.16), (0.84, 0.5), (0.9, 0.86), (0.7, 0.78), (0.52, 0.9), (0.34, 0.78), (0.1, 0.86), (0.16, 0.5)]), 12)
@icon("material")
def _(c): c.layer(PINK, ellipse(0.12, 0.12, 0.88, 0.88), 32, 0.9)
@icon("character")
def _(c): c.layer(ORANGE, figure(0.5, 0.08, 1.05), 12)
@icon("frame")
def _(c):
    c.layer(WHITE, multi(line([(0.1, 0.32), (0.1, 0.1), (0.32, 0.1)], 0.08), line([(0.68, 0.1), (0.9, 0.1), (0.9, 0.32)], 0.08),
                         line([(0.9, 0.68), (0.9, 0.9), (0.68, 0.9)], 0.08), line([(0.32, 0.9), (0.1, 0.9), (0.1, 0.68)], 0.08)), 7)
    c.layer(ORANGE, figure(0.5, 0.24, 0.62), 8)
@icon("joints")
def _(c):
    c.layer(BLUE, multi(line([(0.5, 0.16), (0.5, 0.5)], 0.07), line([(0.5, 0.5), (0.24, 0.86)], 0.07), line([(0.5, 0.5), (0.76, 0.86)], 0.07)), 7)
    c.layer(YELLOW, multi(ellipse(0.4, 0.06, 0.6, 0.26), ellipse(0.4, 0.4, 0.6, 0.6), ellipse(0.14, 0.76, 0.34, 0.96), ellipse(0.66, 0.76, 0.86, 0.96)), 8)
@icon("grid")
def _(c):
    c.layer(GREY, multi(*[line([(0.08, v), (0.92, v)], 0.04) for v in (0.25, 0.5, 0.75)],
                        *[line([(v, 0.08), (v, 0.92)], 0.04) for v in (0.25, 0.5, 0.75)]), 5)
@icon("folder")
def _(c):
    c.layer(ORANGE, multi(rect(0.08, 0.22, 0.46, 0.4, 0.04), rect(0.08, 0.3, 0.92, 0.84, 0.05)), 11)
@icon("add")
def _(c): c.layer(GREEN, multi(line([(0.5, 0.16), (0.5, 0.84)], 0.18), line([(0.16, 0.5), (0.84, 0.5)], 0.18)), 12)
@icon("delete")
def _(c): c.layer(RED, multi(line([(0.22, 0.22), (0.78, 0.78)], 0.15), line([(0.78, 0.22), (0.22, 0.78)], 0.15)), 10)

# ---- playback (timeline)
@icon("to_start")
def _(c): c.layer(WHITE, multi(rect(0.14, 0.2, 0.27, 0.8, 0.03), poly([(0.86, 0.2), (0.86, 0.8), (0.33, 0.5)])), 10)
@icon("step_back")
def _(c): c.layer(WHITE, multi(poly([(0.66, 0.22), (0.66, 0.78), (0.2, 0.5)]), rect(0.72, 0.22, 0.84, 0.78, 0.03)), 10)
@icon("play")
def _(c): c.layer(GREEN, poly([(0.24, 0.14), (0.24, 0.86), (0.88, 0.5)]), 14, 0.7)
@icon("pause")
def _(c): c.layer(ORANGE, multi(rect(0.22, 0.16, 0.42, 0.84, 0.05), rect(0.58, 0.16, 0.78, 0.84, 0.05)), 12, 0.7)
@icon("step_forward")
def _(c): c.layer(WHITE, multi(rect(0.16, 0.22, 0.28, 0.78, 0.03), poly([(0.34, 0.22), (0.34, 0.78), (0.8, 0.5)])), 10)
@icon("to_end")
def _(c): c.layer(WHITE, multi(poly([(0.14, 0.2), (0.14, 0.8), (0.67, 0.5)]), rect(0.73, 0.2, 0.86, 0.8, 0.03)), 10)

rows = (len(ICONS) + COLS - 1) // COLS
atlas = Image.new("RGBA", (COLS * CELL, rows * CELL), (0, 0, 0, 0))
for i, (name, fn) in enumerate(ICONS):
    c = Canvas(); fn(c)
    px = c.render()
    if getattr(c, "mirror", False): px = px[:, ::-1]
    a = px[..., 3:4]
    rgb = np.where(a > 1e-4, px[..., :3] / np.maximum(a, 1e-4), 0)
    img = Image.fromarray((np.dstack([rgb, a]) * 255).clip(0, 255).astype(np.uint8), "RGBA")
    img = img.resize((CELL, CELL), Image.LANCZOS)
    atlas.paste(img, ((i % COLS) * CELL, (i // COLS) * CELL))
atlas.save("icons.png")

buf = io.BytesIO(); atlas.save(buf, "PNG"); data = buf.getvalue()
with open("../src/IconData.h", "w") as f:
    f.write("// IconData.h - toolbar / outliner icons (atlas PNG), generated by assets/make_icons.py.\n#pragma once\n")
    f.write(f"static const int kIconCell = {CELL}, kIconCols = {COLS}, kIconRows = {rows};\n")
    f.write("enum IconId {\n" + "".join(f"    Icon_{n},\n" for n, _ in ICONS) + "    Icon_Count\n};\n")
    f.write("static const unsigned char kIconsPng[] = {\n")
    for i in range(0, len(data), 20):
        f.write("    " + ",".join(f"0x{b:02x}" for b in data[i:i + 20]) + ",\n")
    f.write("};\n")
print(len(ICONS), "icons,", len(data), "bytes")
