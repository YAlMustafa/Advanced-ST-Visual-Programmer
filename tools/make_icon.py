"""Generate the AST Programmer application icon.

Design: a dark squircle tile holding a cyan STM8-style chip whose face carries
a white single-wire (SWIM) pulse train; an amber pin-1 dot gives it a spark of
colour. Small sizes use fewer pins and a simpler waveform so they stay crisp.

    python tools/make_icon.py

Writes resources/icons/app_<size>.png and resources/app.ico.
"""
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT_PNG = ROOT / "resources" / "icons"
OUT_ICO = ROOT / "resources" / "app.ico"
SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256, 512]
SS = 8  # supersampling factor


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def gradient(size, c0, c1):
    """Diagonal (top-left -> bottom-right) gradient image."""
    n = 128  # build small, then scale up smoothly
    g = Image.new("RGBA", (n, n))
    px = g.load()
    for y in range(n):
        for x in range(n):
            px[x, y] = lerp(c0, c1, (x + y) / (2 * (n - 1))) + (255,)
    return g.resize((size, size), Image.BILINEAR)


def rounded_mask(size, box, radius):
    m = Image.new("L", (size, size), 0)
    ImageDraw.Draw(m).rounded_rectangle(box, radius=radius, fill=255)
    return m


def render(size):
    S = size * SS
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    small = size <= 24

    # --- background tile -------------------------------------------------
    inset = S * (0.02 if small else 0.04)
    tile = (inset, inset, S - inset, S - inset)
    tile_r = S * 0.24
    bg = gradient(S, (0x16, 0x2A, 0x44), (0x07, 0x0E, 0x1A))
    img.paste(bg, (0, 0), rounded_mask(S, tile, tile_r))
    d = ImageDraw.Draw(img)
    if not small:  # subtle rim light
        d.rounded_rectangle(tile, radius=tile_r, outline=(0x3A, 0x5F, 0x80, 140), width=max(SS, int(S * 0.008)))

    # --- chip pins -------------------------------------------------------
    bm = S * (0.23 if small else 0.25)       # chip body margin from canvas edge
    body = (bm, bm, S - bm, S - bm)
    bw = S - 2 * bm
    pins = 2 if small else 3
    pin_len = S * (0.10 if small else 0.09)
    pin_w = bw * (0.17 if small else 0.12)
    pin_col = (0x9A, 0xEE, 0xF7, 255)
    for i in range(pins):
        c = bm + bw * (i + 1) / (pins + 1)
        a, b = c - pin_w / 2, c + pin_w / 2
        pr = pin_w * 0.35
        d.rounded_rectangle((bm - pin_len, a, bm + pr, b), radius=pr, fill=pin_col)          # left
        d.rounded_rectangle((S - bm - pr, a, S - bm + pin_len, b), radius=pr, fill=pin_col)  # right
        d.rounded_rectangle((a, bm - pin_len, b, bm + pr), radius=pr, fill=pin_col)          # top
        d.rounded_rectangle((a, S - bm - pr, b, S - bm + pin_len), radius=pr, fill=pin_col)  # bottom

    # --- chip body -------------------------------------------------------
    body_r = bw * 0.16
    chip = gradient(S, (0x2E, 0xD8, 0xE8), (0x10, 0x5E, 0xC0))
    img.paste(chip, (0, 0), rounded_mask(S, body, body_r))
    d = ImageDraw.Draw(img)

    # --- SWIM pulse train on the chip face ---------------------------------
    def P(x, y):
        return (bm + bw * x, bm + bw * y)

    lo, hi = 0.66, 0.34
    if small:
        pts = [P(0.16, lo), P(0.38, lo), P(0.38, hi), P(0.62, hi), P(0.62, lo), P(0.84, lo)]
        sw = bw * 0.15
    else:
        pts = [P(0.14, lo), P(0.30, lo), P(0.30, hi), P(0.50, hi), P(0.50, lo),
               P(0.64, lo), P(0.64, hi), P(0.86, hi)]
        sw = bw * 0.10
    # soft shadow for depth
    if not small:
        off = bw * 0.025
        d.line([(x + off, y + off) for x, y in pts], fill=(0x06, 0x24, 0x48, 110), width=int(sw), joint="curve")
    d.line(pts, fill=(255, 255, 255, 255), width=int(sw), joint="curve")
    for x, y in (pts[0], pts[-1]):
        d.ellipse((x - sw / 2, y - sw / 2, x + sw / 2, y + sw / 2), fill=(255, 255, 255, 255))

    # --- amber pin-1 marker ----------------------------------------------
    if size >= 20:
        r = bw * (0.075 if not small else 0.09)
        cx, cy = P(0.17, 0.17)
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(0xFF, 0xB5, 0x3A, 255))

    return img.resize((size, size), Image.LANCZOS)


def main():
    OUT_PNG.mkdir(parents=True, exist_ok=True)
    images = {}
    for s in SIZES:
        im = render(s)
        im.save(OUT_PNG / f"app_{s}.png")
        images[s] = im
    ico_sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    images[256].save(OUT_ICO, format="ICO", sizes=[(s, s) for s in ico_sizes],
                     append_images=[images[s] for s in ico_sizes if s != 256])
    print(f"Wrote {len(SIZES)} PNGs and {OUT_ICO}")


if __name__ == "__main__":
    main()
