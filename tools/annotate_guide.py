"""Turn the raw guide screenshots into the annotated images used by docs/guide.

    python tools/annotate_guide.py <shots-dir> [docs/guide/images]

<shots-dir> is what astguide.exe wrote: raw/*.png and shots.json (window title plus the
rectangles to highlight). Each image gets a window title bar, the rest of the window is
dimmed slightly, and every highlight gets an amber frame with a numbered label.
"""
import json
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONTS = Path("C:/Windows/Fonts")
AMBER = (255, 181, 58)
INK = (20, 22, 28)
BAR_H = 36


def font(name, size):
    for n in name:
        p = FONTS / n
        if p.exists():
            return ImageFont.truetype(str(p), size)
    return ImageFont.load_default()


F_TITLE = font(["segoeui.ttf"], 15)
F_NOTE = font(["segoeuib.ttf", "segoeui.ttf"], 17)
F_NUM = font(["segoeuib.ttf", "segoeui.ttf"], 17)
ICON = Image.open(ROOT / "resources" / "icons" / "app_20.png").convert("RGBA")


def title_bar(img, title):
    w, h = img.size
    out = Image.new("RGBA", (w, h + BAR_H), (32, 32, 36, 255))
    out.paste(img, (0, BAR_H))
    d = ImageDraw.Draw(out)
    out.alpha_composite(ICON, (12, (BAR_H - 20) // 2))
    d.text((42, BAR_H // 2), title, font=F_TITLE, fill=(225, 228, 235), anchor="lm")
    # minimise / maximise / close glyphs
    cx = w - 24
    for glyph in ("x", "box", "min"):
        if glyph == "x":
            d.line((cx - 6, 12, cx + 6, 24), fill=(200, 200, 205), width=1)
            d.line((cx - 6, 24, cx + 6, 12), fill=(200, 200, 205), width=1)
        elif glyph == "box":
            d.rectangle((cx - 6, 12, cx + 6, 24), outline=(200, 200, 205))
        else:
            d.line((cx - 6, 18, cx + 6, 18), fill=(200, 200, 205))
        cx -= 46
    title_w = d.textlength(title, font=F_TITLE)
    return out, (36, 5, int(title_w) + 14, BAR_H - 10)


def dim_outside(img, rects):
    shade = Image.new("RGBA", img.size, (0, 0, 0, 50))
    mask = Image.new("L", img.size, 255)
    md = ImageDraw.Draw(mask)
    for x, y, w, h in rects:
        md.rounded_rectangle((x - 6, y - 6, x + w + 6, y + h + 6), radius=8, fill=0)
    img.paste(Image.alpha_composite(img, shade), (0, 0), mask)


def label(d, img_w, img_h, num, note, rect, taken):
    """Numbered pill next to the highlight; placed above, else below, else inside."""
    x, y, w, h = rect
    where, _, text = note.rpartition("|")  # "CORNER|text": inside, bottom right; "BELOW|text": under the frame
    tw = d.textlength(text, font=F_NOTE)
    pw, ph = int(tw) + 50, 30
    right = (x + w + 14, y + h // 2 - ph // 2)
    candidates = [right, (x - 6, y - 6 - ph - 6), (x - 6, y + h + 12), (x - pw - 14, right[1]), (x + 6, y + 6)]
    candidates = [c for c in candidates if c[0] >= 0 and c[0] + pw <= img_w] or candidates
    if w > img_w * 0.5:  # wide banners: label inside, at the right end
        candidates.insert(0, (x + w - pw - 8, y + h // 2 - ph // 2))
    if where == "CORNER":
        candidates.insert(0, (x + w - pw - 10, y + h - ph - 10))
    elif where == "BELOW":
        candidates.insert(0, (x - 6, y + h + 12))
    box = None
    for px, py in candidates:
        px = max(6, min(px, img_w - pw - 6))
        if py < 4 or py + ph > img_h - 4:
            continue
        b = (px, py, px + pw, py + ph)
        own = (x - 5, y - 5, x + w + 5, y + h + 5)  # a label may sit inside its own frame
        if any(t != own and not (b[2] < t[0] or b[0] > t[2] or b[3] < t[1] or b[1] > t[3]) for t in taken):
            continue
        box = b
        break
    if box is None:  # nothing free: overlap is acceptable, keep it on the image
        px = max(6, min(candidates[0][0], img_w - pw - 6))
        py = max(4, candidates[0][1])
        box = (px, py, px + pw, py + ph)
    px, py = box[0], box[1]
    taken.append(box)
    d.rounded_rectangle(box, radius=ph // 2, fill=AMBER)
    r = ph // 2 - 3
    cx, cy = px + ph // 2, py + ph // 2
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=INK)
    d.text((cx, cy), str(num), font=F_NUM, fill=AMBER, anchor="mm")
    d.text((px + ph + 4, cy), text, font=F_NOTE, fill=INK, anchor="lm")


def annotate(shot, src_dir, out_dir):
    img = Image.open(src_dir / shot["file"]).convert("RGBA")
    img, title_rect = title_bar(img, shot["title"])
    rects = []
    for m in shot["marks"]:
        if m["note"].startswith("TITLE|"):
            rects.append((title_rect, m["note"][6:]))
        else:
            rects.append(((m["x"], m["y"] + BAR_H, m["w"], m["h"]), m["note"]))
    dim_outside(img, [r for r, _ in rects])
    d = ImageDraw.Draw(img)
    for (x, y, w, h), _ in rects:
        d.rounded_rectangle((x - 5, y - 5, x + w + 5, y + h + 5), radius=8, outline=AMBER, width=3)
    taken = [(x - 5, y - 5, x + w + 5, y + h + 5) for (x, y, w, h), _ in rects]
    for i, (r, note) in enumerate(rects, 1):
        label(d, img.width, img.height, i, note, r, taken)
    out = out_dir / (shot["name"] + ".png")
    img.convert("RGB").save(out, optimize=True)
    return out


def main():
    src = Path(sys.argv[1])
    out_dir = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "docs" / "guide" / "images"
    out_dir.mkdir(parents=True, exist_ok=True)
    data = json.loads((src / "shots.json").read_text(encoding="utf-8"))
    for shot in data["shots"]:
        print("wrote", annotate(shot, src, out_dir).name)


if __name__ == "__main__":
    main()
