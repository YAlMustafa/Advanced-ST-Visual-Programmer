"""Write the guide as web pages: docs/guide/*.md -> index.html, STM8.html and STM32.html next to them.

    python tools/make_guide_html.py

Edit the .md files, never the .html files, and run this again. It needs nothing but Python. The pages work without
internet and use the pictures in docs/guide/images. The script stops if a link or a picture is missing.

It understands the Markdown the guide uses: headings, paragraphs, lists, tables, quotes, code blocks, pictures and links.
"""
import base64
import html
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GUIDE = ROOT / "docs" / "guide"
GITHUB = "https://github.com/YAlMustafa/Advanced-ST-Visual-Programmer"

# source, page, name in the switch
PAGES = [("README.md", "index.html", "Overview"), ("STM8.md", "STM8.html", "STM8"), ("STM32.md", "STM32.html", "STM32")]
HTML_NAME = {src: page for src, page, _ in PAGES}
# pictures for the two large links on the overview
COVERS = {"STM8.md": "images/stm8_11_auto_pass.png", "STM32.md": "images/stm32_05_done.png"}

KEY = re.compile(r"(?:(?:Ctrl|Shift|Alt)\+)*(?:F\d{1,2}|Esc|[A-Z0-9])$")
ITEM = re.compile(r"(\d+\.|-) +(.*)")

problems = []


def slug(title):
    """The anchor GitHub gives a heading."""
    return re.sub(r"[^\w\- ]", "", re.sub(r"[*`]", "", title).lower()).replace(" ", "-")


def target(url):
    if re.match(r"https?:|#", url):
        return url
    path, _, anchor = url.partition("#")
    anchor = "#" + anchor if anchor else ""
    if path in HTML_NAME:
        return HTML_NAME[path] + anchor
    full = (GUIDE / path).resolve()
    if not full.exists():
        problems.append(f"{url}: no such file")
        return url
    # everything outside the guide is only on GitHub
    return f"{GITHUB}/{'tree' if full.is_dir() else 'blob'}/main/{full.relative_to(ROOT).as_posix()}{anchor}"


def inline(text):
    codes = []

    def keep(m):
        code = m.group(1)
        tag = "kbd" if KEY.match(code) else "code"
        codes.append(f"<{tag}>{html.escape(code)}</{tag}>")
        return f"\0{len(codes) - 1}\0"

    text = html.escape(re.sub(r"`([^`]+)`", keep, text), quote=False)
    text = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", lambda m: f'<a href="{html.escape(target(m.group(2)))}">{m.group(1)}</a>', text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    text = re.sub(r"\*(.+?)\*", r"<em>\1</em>", text)
    return re.sub(r"\0(\d+)\0", lambda m: codes[int(m.group(1))], text)


def picture(alt, src):
    file = GUIDE / src
    if not file.exists():
        problems.append(f"{src}: no such picture")
        return ""
    width, height = struct.unpack(">II", file.read_bytes()[16:24])
    return f'<img src="{src}" alt="{html.escape(alt)}" width="{width}" height="{height}">'


def cells(line):
    return [c.strip() for c in line.strip().strip("|").split("|")]


def table(lines):
    head, rows = cells(lines[0]), [cells(r) for r in lines[2:]]
    if head[0] == "Guide":  # the overview's list of guides becomes two large links
        out = ['<div class="guides">']
        for name, what in rows:
            title, src = re.search(r"\[([^\]]+)\]\(([^)]+)\)", name).groups()
            out.append(f'<a href="{target(src)}">{picture("", COVERS[src])}<strong>{title}</strong><span>{inline(what)}</span></a>')
        return "\n".join(out + ["</div>"])
    out = ["<table>", "<thead><tr>" + "".join(f"<th>{inline(c)}</th>" for c in head) + "</tr></thead>", "<tbody>"]
    out += ["<tr>" + "".join(f"<td>{inline(c)}</td>" for c in r) + "</tr>" for r in rows]
    return "\n".join(out + ["</tbody>", "</table>"])


def convert(source):
    """Returns the title, the page's sections as (anchor, title) and the HTML of the content."""
    lines = source.replace("\r\n", "\n").split("\n")
    title, sections, out, i = "", [], [], 0
    while i < len(lines):
        line = lines[i]
        if not line.strip() or line == "---":
            i += 1
        elif line.startswith("```"):
            end = lines.index("```", i + 1)
            out.append(f'<div class="code"><pre><code>{html.escape(chr(10).join(lines[i + 1:end]), quote=False)}</code></pre></div>')
            i = end + 1
        elif m := re.match(r"(#+) (.*)", line):
            text = m.group(2)
            if len(m.group(1)) == 1:
                title = text
                out.append(f"<h1>{inline(text)}</h1>")
            else:
                sections.append((slug(text), text))
                out.append(f'<h2 id="{slug(text)}">{inline(text)}</h2>')
            i += 1
        elif m := re.match(r"!\[([^\]]*)\]\(([^)]+)\)$", line):
            alt, src = m.groups()
            out.append(f'<figure><a href="{src}">{picture(alt, src)}</a></figure>')
            i += 1
        else:
            block = []
            while i < len(lines) and lines[i].strip():
                block.append(lines[i])
                i += 1
            if line.startswith("|"):
                out.append(table(block))
            elif line.startswith(">"):
                out.append(f'<p class="note">{inline(" ".join(b.lstrip("> ") for b in block))}</p>')
            elif ITEM.match(line):
                items = []
                for b in block:
                    if m := ITEM.match(b):
                        items.append(m.group(2))
                    else:
                        items[-1] += " " + b.strip()
                if all(re.match(r"\[[^\]]+\]\(#", t) for t in items):
                    continue  # the page's own contents: they are in the side bar
                tag = "ol" if line[0].isdigit() else "ul"
                out.append(f"<{tag}>\n" + "\n".join(f"<li>{inline(t)}</li>" for t in items) + f"\n</{tag}>")
            elif line.startswith("[") and " · " in line:
                continue  # links to the other guides: they are in the header
            else:
                out.append(f"<p>{inline(' '.join(block))}</p>")
    return title, sections, "\n".join(out)


CSS = """
:root { color-scheme: light dark;
  --bg: light-dark(#fff, #0e1015); --side: light-dark(#f4f6f8, #13161c); --raised: light-dark(#f4f6f8, #191d25);
  --line: light-dark(#dce0e6, #2b313c); --ink: light-dark(#1a1e26, #dde2ea); --muted: light-dark(#525b6a, #a0a8b7);
  --accent: light-dark(#087585, #22c3d6); --on-accent: light-dark(#fff, #04161a);
  --mark: #ffb53a; --on-mark: #14161c; --note: light-dark(#fff5e0, #2a2214); }
* { box-sizing: border-box; min-width: 0; }
html { scroll-padding-top: 84px; }
body { margin: 0; background: var(--bg); color: var(--ink); font: 16px/1.6 "Segoe UI", system-ui, sans-serif; }
a { color: var(--accent); text-underline-offset: 3px; }
:focus-visible { outline: 3px solid var(--mark); outline-offset: 2px; border-radius: 4px; }
header { position: sticky; top: 0; z-index: 1; display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;
  gap: 8px 24px; padding: 10px 24px; background: var(--side); border-bottom: 1px solid var(--line); }
.brand { display: flex; align-items: center; gap: 10px; font-weight: 600; color: inherit; text-decoration: none; }
.brand img { width: 28px; height: 28px; }
.switch { display: flex; gap: 2px; padding: 3px; background: var(--bg); border: 1px solid var(--line); border-radius: 9px; }
.switch a { padding: 7px 16px; border-radius: 6px; font-weight: 600; font-size: 15px; color: var(--muted); text-decoration: none; }
.switch a:hover { color: var(--ink); }
.switch [aria-current] { background: var(--accent); color: var(--on-accent); }
.switch a[aria-current]:hover { color: var(--on-accent); }
.page { display: grid; grid-template-columns: 270px minmax(0, 960px); gap: 56px; max-width: 1340px; margin: 0 auto; padding: 0 24px; }
.toc { position: sticky; top: 62px; align-self: start; max-height: calc(100vh - 62px); overflow-y: auto; padding: 36px 0 24px; }
.toc a { display: block; padding: 6px 12px; border-radius: 6px; font-size: 15px; line-height: 1.4; color: var(--muted); text-decoration: none; }
.toc a:hover { color: var(--ink); background: var(--raised); }
.toc a.here { color: var(--ink); background: var(--raised); font-weight: 600; }
main { padding: 36px 0 72px; }
h1 { margin: 0 0 16px; font-size: clamp(30px, 4vw, 40px); line-height: 1.15; font-weight: 650; letter-spacing: -.01em; }
h2 { margin: 64px 0 14px; font-size: 25px; line-height: 1.25; font-weight: 650; }
p, ul, ol { max-width: 72ch; margin: 0 0 16px; }
ul { padding-left: 22px; }
li { margin-bottom: 8px; }
ol { padding: 0; list-style: none; counter-reset: n; }
ol li { position: relative; padding-left: 40px; min-height: 28px; margin-bottom: 10px; counter-increment: n; }
ol li::before { content: counter(n); position: absolute; left: 0; top: 0; width: 26px; height: 26px; border-radius: 50%;
  background: var(--mark); color: var(--on-mark); font: 700 14px/26px "Segoe UI", system-ui, sans-serif; text-align: center; }
figure { margin: 24px 0 28px; }
figure a { display: block; cursor: zoom-in; }
img { display: block; max-width: 100%; height: auto; }
figure img { border-radius: 8px; border: 1px solid var(--line); }
kbd, code { font: .875em/1.4 Consolas, "Cascadia Mono", monospace; border-radius: 4px; background: var(--raised); overflow-wrap: anywhere; }
code { padding: 2px 5px; }
kbd { padding: 2px 6px; border: 1px solid var(--line); border-bottom-width: 2px; white-space: nowrap; }
.code { position: relative; margin: 0 0 16px; }
pre { margin: 0; padding: 16px 18px; overflow-x: auto; background: var(--raised); border: 1px solid var(--line); border-radius: 8px; }
pre code { padding: 0; background: none; font-size: 14px; line-height: 1.7; overflow-wrap: normal; }
.code button { position: absolute; top: 8px; right: 8px; padding: 5px 12px; font: 600 13px "Segoe UI", system-ui, sans-serif; cursor: pointer;
  color: var(--ink); background: var(--bg); border: 1px solid var(--line); border-radius: 6px; }
.note { max-width: none; margin: 20px 0; padding: 14px 18px; background: var(--note); border-radius: 8px; }
table { width: 100%; margin: 0 0 24px; border-collapse: collapse; }
th, td { padding: 10px 16px 10px 0; text-align: left; vertical-align: top; border-bottom: 1px solid var(--line); }
th { font-size: 14px; font-weight: 600; color: var(--muted); }
td:first-child { width: 34%; }
.guides { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 300px), 1fr)); gap: 28px; margin: 28px 0 0; }
.guides a { display: block; color: inherit; text-decoration: none; }
.guides img { border-radius: 8px; border: 1px solid var(--line); }
.guides strong { display: block; margin: 14px 0 2px; font-size: 22px; color: var(--accent); }
.guides a:hover strong { text-decoration: underline; }
.guides span { color: var(--muted); }
.next { display: flex; flex-wrap: wrap; gap: 12px 28px; margin-top: 64px; padding-top: 20px; border-top: 1px solid var(--line); font-weight: 600; }
dialog { max-width: none; max-height: none; width: 100vw; height: 100vh; margin: 0; padding: 0; border: 0; background: #0b0c10f2; overflow: auto; }
dialog a { display: grid; place-items: center; min-height: 100%; padding: 16px; cursor: zoom-out; }
@media (max-width: 900px) {
  .page { display: block; }
  .toc { position: static; max-height: none; padding: 24px 0 0; }
  .toc a { padding-left: 0; }
  .toc a.here { background: none; font-weight: 400; color: var(--muted); }
}
@media (max-width: 600px) {
  html { scroll-padding-top: 124px; }
  header { padding: 10px 16px; }
  .switch { flex: 1 0 100%; }
  .switch a { flex: 1 0 auto; text-align: center; }
  .page { padding: 0 16px; }
  thead { display: none; }
  tr { display: block; padding: 10px 0; border-bottom: 1px solid var(--line); }
  td, td:first-child { display: block; width: auto; padding: 2px 0; border: 0; }
  td:first-child { font-weight: 600; }
}
@media print {
  :root { color-scheme: light; }
  header, .toc, .next, .code button { display: none; }
  .page { display: block; max-width: none; padding: 0; }
  main { padding: 0; }
  body { font-size: 11pt; }
  h2 { margin-top: 28px; break-after: avoid; }
  figure, tr, li, .note { break-inside: avoid; }
  figure img { max-height: 11cm; width: auto; }
  ol li::before, .note { print-color-adjust: exact; -webkit-print-color-adjust: exact; }
}
"""

SCRIPT = """
{
  // show pictures in full size without leaving the page
  const box = document.createElement('dialog');
  box.innerHTML = '<a href="#"><img alt=""></a>';
  document.body.append(box);
  box.addEventListener('click', e => { e.preventDefault(); box.close(); });
  for (const a of document.querySelectorAll('figure a'))
    a.addEventListener('click', e => {
      if (e.ctrlKey || e.shiftKey || e.metaKey) return;
      e.preventDefault();
      const small = a.querySelector('img'), big = box.querySelector('img');
      big.src = small.src; big.alt = small.alt;
      box.showModal();
    });

  // mark the section you are reading
  const links = [...document.querySelectorAll('.toc a')];
  const heads = links.map(a => document.getElementById(decodeURIComponent(a.hash.slice(1))));
  const mark = () => {
    let n = heads.findLastIndex(h => h.getBoundingClientRect().top < 140);
    if (innerHeight + scrollY >= document.documentElement.scrollHeight - 2) n = heads.length - 1;
    links.forEach((a, i) => a.classList.toggle('here', i === n));
  };
  addEventListener('scroll', mark, { passive: true });
  mark();

  if (navigator.clipboard)
    for (const block of document.querySelectorAll('.code')) {
      const b = document.createElement('button');
      b.type = 'button';
      b.textContent = 'Copy';
      b.addEventListener('click', async () => {
        try { await navigator.clipboard.writeText(block.querySelector('code').textContent); b.textContent = 'Copied'; }
        catch { b.textContent = 'Not copied'; }
        setTimeout(() => b.textContent = 'Copy', 1500);
      });
      block.append(b);
    }
}
"""


def build(src, page, name):
    source = (GUIDE / src).read_text(encoding="utf-8")
    if src == "README.md":  # what follows the line is for people who change the guide
        source = source.replace("\r\n", "\n").split("\n---\n")[0]
    title, sections, content = convert(source)
    icon = "data:image/png;base64," + base64.b64encode((ROOT / "resources/icons/app_64.png").read_bytes()).decode()
    switch = "".join(f'<a href="{p}"{" aria-current=page" if p == page else ""}>{n}</a>' for _, p, n in PAGES)
    toc = "\n".join(f'<a href="#{a}">{inline(t)}</a>' for a, t in sections)
    names = {"Overview": "Guide overview", "STM8": "STM8 guide", "STM32": "STM32 guide"}
    others = "\n".join(f'<a href="{p}">{names[n]}</a>' for _, p, n in PAGES if p != page)
    full = title if name == "Overview" else f"{title} - AST Programmer guide"
    return f"""<!DOCTYPE html>
<!-- Made from {src} by tools/make_guide_html.py. Change the .md file and run the script again. -->
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(full)}</title>
<link rel="icon" href="{icon}">
<style>{CSS}</style>
</head>
<body>
<header>
<a class="brand" href="index.html"><img src="{icon}" alt="">AST Programmer guide</a>
<nav class="switch" aria-label="Guides">{switch}</nav>
</header>
<div class="page">
<nav class="toc" aria-label="On this page">
{toc}
</nav>
<main>
{content}
<nav class="next" aria-label="Other guides">
{others}
</nav>
</main>
</div>
<script>{SCRIPT}</script>
</body>
</html>
"""


def main():
    pages = {page: build(src, page, name) for src, page, name in PAGES}
    ids = {page: set(re.findall(r' id="([^"]+)"', text)) for page, text in pages.items()}
    for page, text in pages.items():
        for link in re.findall(r'<a [^>]*href="([^":]*#[^"]+)"', text):
            file, _, anchor = link.partition("#")
            if anchor not in ids.get(file or page, ()):
                problems.append(f"{page}: {link} leads nowhere")
    if problems:
        sys.exit("\n".join(problems))
    for page, text in pages.items():
        (GUIDE / page).write_text(text, encoding="utf-8", newline="\n")
        print(f"{page}: {len(ids[page])} sections, {text.count('<figure>')} pictures")


if __name__ == "__main__":
    main()
