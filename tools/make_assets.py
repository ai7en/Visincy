#!/usr/bin/env python3
"""Generate Visincy artwork (liquid-retro-glass style) with Pillow.

  assets/logo.png                                   256x256 RGBA  (in-app splash)
  sce_sys/icon0.png                                 128x128 indexed
  sce_sys/livearea/contents/bg0.png                 840x500 indexed
  sce_sys/livearea/contents/startup.png             280x158 indexed

Everything under sce_sys must be 8-bit INDEXED PNG: the Vita refuses
truecolor images there. Run:  python3 tools/make_assets.py
"""
import math
import os
import random
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")

TOP, MID, BOT = (9, 7, 30), (31, 14, 68), (12, 16, 50)
CYAN, MAGENTA, VIOLET, AMBER = (50, 200, 255), (255, 70, 190), (130, 90, 255), (255, 150, 70)


# ---------------------------------------------------------------- helpers
def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


def vgrad(w, h, stops):
    """stops: [(pos, rgb), ...] vertical gradient, RGB image."""
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = stops[0][1] if t < stops[0][0] else stops[-1][1]  # clamp outside the stops
        for i in range(len(stops) - 1):
            if stops[i][0] <= t <= stops[i + 1][0]:
                u = (t - stops[i][0]) / (stops[i + 1][0] - stops[i][0])
                c = lerp(stops[i][1], stops[i + 1][1], u)
                break
        for x in range(w):
            px[x, y] = c
    return img


def glow(img, cx, cy, rx, ry, color, alpha):
    """soft elliptical glow composited onto RGB img"""
    layer = Image.new("L", img.size, 0)
    ImageDraw.Draw(layer).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=alpha)
    layer = layer.filter(ImageFilter.GaussianBlur(max(rx, ry) * 0.45))
    img.paste(Image.new("RGB", img.size, color), (0, 0), layer)


def rr_mask(size, box, r):
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).rounded_rectangle(box, r, fill=255)
    return m


def font(size, bold=True):
    for p in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold else
              "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
              "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default(size)


# ------------------------------------------------------------ retro scene
def scene(w, h, seed=7, sun=True):
    img = vgrad(w, h, [(0, TOP), (0.55, MID), (1, BOT)])
    glow(img, w * 0.12, h * 0.15, w * 0.34, h * 0.45, CYAN, 90)
    glow(img, w * 0.88, h * 0.22, w * 0.36, h * 0.5, MAGENTA, 85)
    glow(img, w * 0.50, h * 0.60, w * 0.42, h * 0.35, VIOLET, 90)
    glow(img, w * 0.50, h * 0.97, w * 0.70, h * 0.18, AMBER, 95)

    vy = int(h * 0.62)  # horizon
    rnd = random.Random(seed)
    d = ImageDraw.Draw(img)
    for _ in range(int(w * h / 4500)):  # stars
        x, y = rnd.randrange(w), rnd.randrange(int(vy * 0.8))
        c = rnd.randrange(120, 230)
        d.point((x, y), fill=(c, c, 255))

    if sun:  # retro sun, striped lower half
        r = int(h * 0.24)
        cx, cy = w // 2, vy - int(r * 0.15)
        sunl = vgrad(2 * r, 2 * r, [(0, (255, 200, 90)), (0.55, (255, 90, 160)), (1, (200, 60, 230))])
        m = Image.new("L", (2 * r, 2 * r), 0)
        md = ImageDraw.Draw(m)
        md.ellipse((0, 0, 2 * r - 1, 2 * r - 1), fill=255)
        for i in range(6):  # horizontal cut stripes in the visible lower half, thicker downwards
            y0 = int(r * (0.62 + i * 0.095))
            md.rectangle((0, y0, 2 * r, y0 + 1 + i * max(1, r // 48)), fill=0)
        md.rectangle((0, int(r * 1.15), 2 * r, 2 * r), fill=0)  # below the horizon
        img.paste(sunl, (cx - r, cy - r), m)
        glow(img, cx, cy, r * 1.5, r * 1.1, (255, 110, 170), 60)

    # perspective grid below the horizon
    grid = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(grid)
    gd.rectangle((0, vy, w, h), fill=(10, 8, 40, 150))
    for i in range(1, 12):
        k = i / 11
        y = vy + (h - vy) * k * k
        gd.line((0, y, w, y), fill=(150, 200, 255, int(40 + 110 * k)), width=max(1, h // 250))
    for i in range(-14, 15):
        gd.line((w / 2, vy, w / 2 + i * w * 0.16, h), fill=(150, 200, 255, 70), width=max(1, h // 300))
    gd.line((0, vy, w, vy), fill=(255, 160, 220, 200), width=max(1, h // 200))
    img = Image.alpha_composite(img.convert("RGBA"), grid).convert("RGB")
    return img


# --------------------------------------------------------------- glass bits
def glass_card(img, box, r, tint=(10, 8, 34, 95)):
    """real frosted glass: blur what is behind, tint, sheen, border, shadow"""
    base = img.convert("RGBA")
    w, h = base.size
    x0, y0, x1, y1 = box
    mask = rr_mask((w, h), box, r)
    # shadow
    sh = Image.new("RGBA", (w, h), (0, 0, 12, 0))
    sh.putalpha(mask.filter(ImageFilter.GaussianBlur(r * 0.5)).point(lambda v: int(v * 0.45)))
    sh = ImageChops.offset(sh, 0, max(2, r // 4))
    base = Image.alpha_composite(base, sh)
    # frosted backdrop
    blurred = base.filter(ImageFilter.GaussianBlur(max(3, r * 0.45)))
    base.paste(blurred, (0, 0), mask)
    tl = Image.new("RGBA", (w, h), tint)
    base.paste(Image.alpha_composite(base, tl), (0, 0), mask)
    # white gradient (brighter at the top)
    gradl = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gp = gradl.load()
    for y in range(max(0, y0), min(h, y1)):
        t = (y - y0) / max(1, y1 - y0)
        a = int(46 - 28 * t)
        for x in range(max(0, x0), min(w, x1)):
            gp[x, y] = (255, 255, 255, a)
    gradl.putalpha(ImageChops.multiply(gradl.getchannel("A"), mask))
    base = Image.alpha_composite(base, gradl)
    # sheen
    sheen = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sm = rr_mask((w, h), (x0 + 3, y0 + 2, x1 - 3, y0 + (y1 - y0) * 0.45), max(2, r - 3))
    sp = sheen.load()
    sh_h = (y1 - y0) * 0.45
    for y in range(max(0, y0), int(min(h, y0 + sh_h))):
        a = int(62 * (1 - (y - y0) / sh_h))
        for x in range(max(0, x0), min(w, x1)):
            sp[x, y] = (255, 255, 255, a)
    sheen.putalpha(ImageChops.multiply(sheen.getchannel("A"), sm))
    base = Image.alpha_composite(base, sheen)
    # border
    ring = ImageChops.subtract(mask, mask.filter(ImageFilter.MinFilter(3)))
    border = Image.new("RGBA", (w, h), (255, 255, 255, 0))
    border.putalpha(ring.point(lambda v: int(v * 0.35)))
    return Image.alpha_composite(base, border).convert("RGB")


def round_mask(m, rad=2):
    """round off corners of a hard mask: blur then threshold"""
    return m.filter(ImageFilter.GaussianBlur(rad)).point(lambda v: 255 if v > 127 else 0)


def glyph(S):
    """cloud with up/down sync arrows, as RGBA of size SxS"""
    ss = 2
    N = S * ss
    cm = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(cm)

    def c(cx, cy, r):
        d.ellipse((cx * N - r * N, cy * N - r * N, cx * N + r * N, cy * N + r * N), fill=255)

    c(0.34, 0.575, 0.145)
    c(0.51, 0.47, 0.20)
    c(0.69, 0.585, 0.135)
    d.rounded_rectangle((0.205 * N, 0.56 * N, 0.825 * N, 0.745 * N), int(0.09 * N), fill=255)
    cm = round_mask(cm, N * 0.004)

    fill = vgrad(N, N, [(0.25, (255, 255, 255)), (1, (150, 225, 255))]).convert("RGBA")
    out = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    # soft shadow under the glyph
    shadow = Image.new("RGBA", (N, N), (20, 0, 60, 0))
    shadow.putalpha(cm.filter(ImageFilter.GaussianBlur(N * 0.02)).point(lambda v: int(v * 0.55)))
    out = Image.alpha_composite(out, ImageChops.offset(shadow, 0, int(N * 0.02)))
    fill.putalpha(cm)
    out = Image.alpha_composite(out, fill)

    am = Image.new("L", (N, N), 0)
    ad = ImageDraw.Draw(am)
    hw, sw = 0.082, 0.032
    ux, dx = 0.445, 0.585
    ad.rectangle(((ux - sw) * N, 0.50 * N, (ux + sw) * N, 0.69 * N), fill=255)
    ad.polygon([((ux - hw) * N, 0.50 * N), ((ux + hw) * N, 0.50 * N), (ux * N, 0.385 * N)], fill=255)
    ad.rectangle(((dx - sw) * N, 0.435 * N, (dx + sw) * N, 0.62 * N), fill=255)
    ad.polygon([((dx - hw) * N, 0.62 * N), ((dx + hw) * N, 0.62 * N), (dx * N, 0.735 * N)], fill=255)
    am = round_mask(am, N * 0.006)
    acol = vgrad(N, N, [(0.35, (90, 60, 220)), (0.8, (220, 70, 190))]).convert("RGBA")
    acol.putalpha(am)
    out = Image.alpha_composite(out, acol)
    return out.resize((S, S), Image.LANCZOS)


def squircle_logo(S, full_bleed=False):
    """glass app tile: S x S RGBA (full_bleed=True -> no transparent corners)"""
    ss = 2
    N = S * ss
    r = 0 if full_bleed else int(N * 0.225)
    # diagonal gradient violet -> magenta, cyan glow bottom-left
    tile = Image.new("RGB", (N, N))
    px = tile.load()
    for y in range(N):
        for x in range(N):
            t = (x * 0.35 + y * 0.65) / N
            px[x, y] = lerp((84, 64, 235), (244, 80, 178), t)
    glow(tile, N * 0.12, N * 0.95, N * 0.55, N * 0.45, (40, 210, 255), 150)
    glow(tile, N * 0.95, N * 0.05, N * 0.45, N * 0.35, (255, 190, 110), 90)
    mask = rr_mask((N, N), (0, 0, N - 1, N - 1), r) if r else Image.new("L", (N, N), 255)
    tl = tile.convert("RGBA")
    # glass: top sheen + inner border
    sheen = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    sp = sheen.load()
    for y in range(int(N * 0.5)):
        a = int(78 * (1 - y / (N * 0.5)))
        for x in range(N):
            sp[x, y] = (255, 255, 255, a)
    sm = rr_mask((N, N), (int(N * 0.02), int(N * 0.015), int(N * 0.98), int(N * 0.52)), max(2, int(N * 0.2)))
    sheen.putalpha(ImageChops.multiply(sheen.getchannel("A"), sm))
    tl = Image.alpha_composite(tl, sheen)
    g = glyph(N)
    tl = Image.alpha_composite(tl, g)
    if r:
        ring = ImageChops.subtract(mask, mask.filter(ImageFilter.MinFilter(5)))
        border = Image.new("RGBA", (N, N), (255, 255, 255, 0))
        border.putalpha(ring.point(lambda v: int(v * 0.55)))
        tl = Image.alpha_composite(tl, border)
    tl.putalpha(mask)
    return tl.resize((S, S), Image.LANCZOS)


# --------------------------------------------------------------- outputs
def save_indexed(img, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    q = img.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT,
                                    dither=Image.Dither.FLOYDSTEINBERG)
    q.save(path, optimize=False)


def main():
    out = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.abspath(ROOT)
    sce = os.path.join(out, "sce_sys")
    os.makedirs(os.path.join(out, "assets"), exist_ok=True)

    # in-app splash logo (transparent corners, truecolor allowed outside sce_sys)
    squircle_logo(512).resize((256, 256), Image.LANCZOS).save(os.path.join(out, "assets", "logo.png"))

    # app icon: full-bleed (the system applies its own rounded mask)
    save_indexed(squircle_logo(512, full_bleed=True).resize((128, 128), Image.LANCZOS),
                 os.path.join(sce, "icon0.png"))

    # LiveArea background
    k = 2
    bg = scene(840 * k // 2, 500 * k // 2, seed=11)
    save_indexed(bg.resize((840, 500), Image.LANCZOS), os.path.join(sce, "livearea", "contents", "bg0.png"))

    # LiveArea startup (gate) image: glass card with logo + wordmark over the retro scene
    k = 3
    W, H = 280 * k, 158 * k
    st = scene(W, H, seed=5)
    st = glass_card(st, (int(W * 0.06), int(H * 0.12), int(W * 0.94), int(H * 0.88)), int(H * 0.16))
    logo = squircle_logo(int(H * 0.62))
    stp = st.convert("RGBA")
    stp.alpha_composite(logo, (int(W * 0.11), int(H * 0.19)))
    d = ImageDraw.Draw(stp)
    d.text((int(W * 0.11) + logo.width + int(W * 0.04), int(H * 0.30)), "Visincy",
           font=font(int(H * 0.20)), fill=(240, 244, 255, 255))
    d.text((int(W * 0.11) + logo.width + int(W * 0.045), int(H * 0.56)), "ROM sync",
           font=font(int(H * 0.095), bold=False), fill=(180, 190, 225, 255))
    save_indexed(stp.resize((280, 158), Image.LANCZOS), os.path.join(sce, "livearea", "contents", "startup.png"))
    print("assets written to", out)


if __name__ == "__main__":
    main()
