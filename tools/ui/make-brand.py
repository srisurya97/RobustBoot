#!/usr/bin/env python3
"""make-brand.py: the logo, mark, icon, watermark and cover of a Robust project (docs/design/DESIGN.md, "The brand").

  make-brand.py <out dir> <font dir> <name> <letters> [<name without a mark of its own> ...]
     make-brand.py docs/design/brand <fonts> RobustBoot RB
     make-brand.py ../RobustOS-UbuntuTouch/docs/brand <fonts> RobustOS RO RobustOS-UbuntuTouch
     make-brand.py ../RobustBrowserLite/docs/brand <fonts> RobustBrowserLite RBL

font dir: roboto-latin-300-normal.ttf (Roboto Light, from fontsource) for the name, "Arial Bold.ttf" for the mark's letters
(on a Mac: /System/Library/Fonts/Supplemental). The files hold outlines only: nobody needs the fonts to show them.
Writes each as SVG, and as PNG into <out dir>/png. Needs fonttools and Pillow."""
import importlib.util
import os
import re
import sys
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont
from PIL import Image, ImageChops, ImageDraw

_s = importlib.util.spec_from_file_location("assets", os.path.join(os.path.dirname(os.path.abspath(__file__)), "make-assets.py"))
assets = importlib.util.module_from_spec(_s)
_s.loader.exec_module(assets)   # reads and draws outlines, as for RobustBoot's icons

SPACE, TIGHT = 2 / 56, -.0165   # between the letters of a name (RobustUI: 2 at 56) and of a mark, of their size
num = lambda v: f"{v:.2f}".rstrip("0").rstrip(".") if abs(v) > .004 else "0"


def words(font, s, size, space, at=(0, 0)):
    """-> path whose first letter's ink begins at at[0], on the line at[1]; its width; the height of a capital"""
    glyphs, cmap, k = font.getGlyphSet(), font.getBestCmap(), size / font["head"].unitsPerEm
    ink = BoundsPen(glyphs)
    glyphs[cmap[ord(s[0])]].draw(ink)
    x, pen, right = -ink.bounds[0] * k, SVGPathPen(glyphs, ntos=num), 0
    for c in s:
        g = glyphs[cmap[ord(c)]]
        b = BoundsPen(glyphs)
        g.draw(b)
        g.draw(TransformPen(pen, (k, 0, 0, -k, at[0] + x, at[1])))
        right = x + b.bounds[2] * k
        x += (g.width + space * font["head"].unitsPerEm) * k
    cap = BoundsPen(glyphs)
    glyphs[cmap[ord("R")]].draw(cap)
    return pen.getCommands(), right, cap.bounds[3] * k


FRAME = "M28,28 L80,28 L80,80 L28,80 Z"   # the mark's square, 52 wide in a field of 108, its line 3 wide


def fill(im, d, k, dx, dy):
    """as SVG fills (non-zero): Roboto's letters are made of parts that overlap, which the icons' even-odd way would cut out"""
    edges, draw = [], ImageDraw.Draw(im)
    for pl in assets.polylines(d):
        p = [((x + dx) * k, (y + dy) * k) for x, y in pl]
        edges += [(a, b, 1) if a[1] < b[1] else (b, a, -1) for a, b in zip(p, p[1:] + p[:1]) if a[1] != b[1]]
    for y in range(im.height):
        m, way = y + .5, 0
        for x, turn in sorted((a[0] + (b[0] - a[0]) * (m - a[1]) / (b[1] - a[1]), t) for a, b, t in edges if a[1] <= m < b[1]):
            if way == 0:
                start = x
            way += turn
            if way == 0 and round(x) > round(start):
                draw.line((round(start), y, round(x) - 1, y), fill=255)


def save(out, what, title, w, h, px, ink, parts, ground=None, chip=False, opacity=1.0):
    """parts: (path, scale, dx, dy, width of the line or None to fill it). px: how wide the PNG is"""
    body = f'<rect width="{num(w)}" height="{num(h)}" fill="{ground}"/>' if ground else ""
    if chip:
        body += (f'<rect x=".75" y=".75" width="{num(w - 1.5)}" height="{num(h - 1.5)}" rx="{num(.28 * w)}" fill="#000000" '
                 'stroke="#FFFFFF" stroke-opacity=".35" stroke-width="1.5"/>')
    for d, k, dx, dy, line in parts:
        t = (f"scale({num(k)}) " if k != 1 else "") + (f"translate({num(dx)} {num(dy)})" if dx or dy else "")
        t = f' transform="{t.strip()}"' if t else ""
        body += f'<path{t} d="{d}" ' + (f'fill="none" stroke="{ink}" stroke-width="{line}" stroke-linejoin="round"/>' if line else
                                        f'fill="{ink}"' + (f' fill-opacity="{opacity}"' if opacity < 1 else "") + "/>")
    with open(os.path.join(out, what + ".svg"), "w") as f:
        f.write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {num(w)} {num(h)}" width="{px}" height="{round(px * h / w)}">\n'
                f"  <title>{title}</title>\n  {body}\n</svg>\n")
    z = 4 * px / w   # drawn four times as large, then made smaller
    full, small = (round(w * z), round(h * z)), (px, round(px * h / w))
    mask = Image.new("L", full)
    for d, k, dx, dy, line in parts:
        m = Image.new("L", full)
        assets.draw_path(m, d, k * z, dx, dy, line) if line else fill(m, d, k * z, dx, dy)
        mask = ImageChops.lighter(mask, m)
    mask = mask.resize(small, Image.LANCZOS)
    im = Image.new("RGBA", small, ground or ink + "00")
    if chip:
        c = Image.new("RGBA", full, "#00000000")
        ImageDraw.Draw(c).rounded_rectangle((0, 0, full[0] - 1, full[1] - 1), .28 * full[0], "#000000", "#595959", round(1.5 * z))
        im = c.resize(small, Image.LANCZOS)
    im.alpha_composite(Image.merge("RGBA", [*Image.new("RGB", small, ink).split(), mask.point(lambda v: round(v * opacity))]))
    im.save(os.path.join(out, "png", what + ".png"), optimize=True)


def main(out, fonts, name, letters, *more):
    light = TTFont(os.path.join(fonts, "roboto-latin-300-normal.ttf"))
    bold = TTFont(os.path.join(fonts, "Arial Bold.ttf"))
    os.makedirs(os.path.join(out, "png"), exist_ok=True)
    have = os.path.join(out, name.lower() + "-mark-white.svg")   # a mark that exists is kept as it is; only a missing one is drawn
    if os.path.exists(have):
        d = re.findall(r' d="([^"]+)"', open(have).read())[1]
    else:   # the letters in the square's middle, 19.5 high; smaller when there are three
        size = 27.24 * min(1, 38.6 / words(bold, letters, 27.24, TIGHT)[1])
        _, w, cap = words(bold, letters, size, TIGHT)
        d = words(bold, letters, size, TIGHT, (54 - w / 2, 54 + cap / 2))[0]   # absolute: make-assets.py reads the numbers only
    mark = lambda k=1, dx=0, dy=0: [(FRAME, k, dx, dy, 3), (d, k, dx, dy, None)]
    white, black = "#FFFFFF", "#000000"
    for ink, c in (("white", white), ("black", black)):
        save(out, f"{name.lower()}-mark-{ink}", f"{name} mark ({ink}, transparent)", 108, 108, 1024, c, mark())
    save(out, f"{name.lower()}-icon", f"{name} icon", 108, 108, 512, white, mark(1.3, 54 / 1.3 - 54, 54 / 1.3 - 54), chip=True)
    for n in (name, *more):
        nd, nw, cap = words(light, n, 49.91, SPACE)
        size = min(217.1, 217.1 * 1207 / words(light, n, 217.1, SPACE)[1])
        cd, cw, ccap = words(light, n, size, SPACE)
        for ink, c, other in (("white", white, "black"), ("black", black, "white")):
            save(out, f"{n.lower()}-logo-{ink}", f"{n} mark and name ({ink}, transparent)", 116.29 + nw, 95, 1600, c,
                 mark(1, -6.5, -6.5) + [(nd, 1, 96.29, 47.5 + cap / 2, None)])
            save(out, f"{n.lower()}-watermark-{ink}", f"{n} watermark ({ink}, 40 %, transparent)", nw + 4, 54, 1200, c,
                 [(nd, 1, 2, 27 + cap / 2, None)], opacity=.4)
            save(out, f"{n.lower()}-cover-{other}", f"{n}, on {other}", 1600, 900, 1600, c,
                 [(cd, 1, 800 - cw / 2, 450 + ccap / 2, None)], ground=black if c == white else white)


if __name__ == "__main__":
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
