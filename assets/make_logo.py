"""Builds the Stager logo: a glossy, 'inflated' orange figure on a round stage.

    python make_logo.py      (needs rsvg-convert, numpy, scipy, pillow)

The figure is one flat silhouette (logo_shape.svg). A distance transform turns it into
a smooth rounded height field, which is lit like a glossy plastic toy. That way the
head, arms, body and legs all melt into one surface with even thickness.
"""
import io, subprocess
import numpy as np
from PIL import Image
from scipy import ndimage

S = 2048                      # work resolution (downsampled at the end)

def render(svg):
    png = subprocess.run(["rsvg-convert", "-w", str(S), "-h", str(S), svg], capture_output=True, check=True).stdout
    return np.asarray(Image.open(io.BytesIO(png)).convert("RGBA")).astype(np.float64) / 255.0

shape = render("logo_shape.svg")[..., 3]
inside = shape > 0.5
d = ndimage.distance_transform_edt(inside)            # px to the outline

R = 0.030 * S                                          # rounding radius: limbs are almost full tubes
t = np.clip(d / R, 0, 1)
h = R * np.sqrt(1 - (1 - t) ** 2)                      # quarter-circle bevel -> rounded edges
h += 0.6 * R * ndimage.gaussian_filter(inside.astype(np.float64), 0.03 * S)  # soft dome, no creases
h = ndimage.gaussian_filter(h, 4.0)

gy, gx = np.gradient(h)
n = np.dstack([-gx, -gy, np.ones_like(h)])
n /= np.linalg.norm(n, axis=2, keepdims=True)

def unit(v):
    v = np.array(v, float); return v / np.linalg.norm(v)
L = unit([-0.45, -0.65, 0.62])                         # key light: top-left, in front (y is down)
V = np.array([0, 0, 1.0])
H = unit(L + V)
ndl = np.clip(n @ L, 0, 1)
ndh = np.clip(n @ H, 0, 1)
fill = np.clip(n @ unit([0.6, 0.2, 0.75]), 0, 1)       # soft fill from the right

def lin(c): c = np.array(c) / 255.0; return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
def srgb(c): return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(np.clip(c, 0, None), 1 / 2.4) - 0.055)

base = lin([255, 150, 30])                             # the orange
shade = 0.22 + 0.95 * ndl[..., None] + 0.18 * fill[..., None]
col = base * shade
col *= (0.80 + 0.20 * n[..., 2:3])                     # edges a touch deeper, like the reference toy
col += 0.75 * (ndh ** 70)[..., None]                   # tight glossy highlight
col += 0.10 * (ndh ** 8)[..., None]                    # broad sheen
rgb = np.clip(srgb(col), 0, 1)

figure = np.dstack([rgb, shape])
stage = render("logo_stage.svg")
out = stage.copy()
a = figure[..., 3:4]
out[..., :3] = figure[..., :3] * a + stage[..., :3] * (1 - a)
out[..., 3:4] = a + stage[..., 3:4] * (1 - a)
img = Image.fromarray((out * 255 + 0.5).astype(np.uint8), "RGBA").resize((512, 512), Image.LANCZOS)
img.save("logo_512.png")

# Icon sizes: a tighter crop for the small ones so the figure stays readable.
x0, y0, x1, y1 = img.getbbox()
side = max(x1 - x0, y1 - y0) + 8; cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
tight = img.crop((cx - side // 2, cy - side // 2, cx + side // 2, cy + side // 2)).resize((512, 512), Image.LANCZOS)
tight.save("logo_tight_512.png")
for s in (256, 128, 64, 32, 16):
    img.resize((s, s), Image.LANCZOS).save(f"logo_{s}.png")
sizes = [16, 24, 32, 48, 64, 128, 256]
imgs = {s: (tight if s <= 64 else img).resize((s, s), Image.LANCZOS) for s in sizes}
imgs[256].save("stage.ico", sizes=[(s, s) for s in sizes], append_images=[imgs[s] for s in sizes[:-1]])

# The 128 px logo shown inside the app (embedded as a resource by src/app.rc).
tight.resize((128, 128), Image.LANCZOS).save("logo_ui.png", optimize=True)
print("logo written")
