#!/usr/bin/env python3
"""make-assets.py: RobustBoot's fonts, icons and brand mark for rb-ui, as C files in core/rb-ui/src/.

  make-assets.py <font dir>      the dir holds roboto-latin-300-normal.ttf, roboto-latin-400-normal.ttf,
                                 roboto-mono-latin-400-normal.ttf (Roboto / Roboto Mono, Apache-2.0, from fontsource)

  font_<name>.c   LVGL fonts (lv_font_fmt_txt, 4 bpp, no kerning), only the characters each size needs
  font_icon_*.c   the line icons below at LVGL's own symbol codes: each text font falls back to the one of its size
  font_mark_*.c   the RB mark (docs/design/brand/robustboot-mark-white.svg)
Needs Pillow. The outputs are committed; run this again only to change them.
"""
import math, os, re, sys
from PIL import Image, ImageChops, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "core", "rb-ui", "src")
MARK = os.path.join(HERE, "..", "..", "docs", "design", "brand", "robustboot-mark-white.svg")
ASCII = list(range(0x20, 0x7F))
TEXT = ASCII + list(range(0xA0, 0x100)) + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC]
LIGHT, REG, MONO = "roboto-latin-300-normal.ttf", "roboto-latin-400-normal.ttf", "roboto-mono-latin-400-normal.ttf"
FONTS = [  # name, file, px, characters, icons to fall back to
    ("light_200", LIGHT, 200, [ord(c) for c in "0123456789%"], None),
    ("light_88", LIGHT, 88, [ord(c) for c in " RobustBoAMNPQUW"], None),
    ("light_68", LIGHT, 68, TEXT, "icon_48"),
    ("light_46", LIGHT, 46, TEXT, "icon_48"),
    ("reg_32", REG, 32, TEXT, "icon_38"),
    ("reg_30", REG, 30, TEXT, "icon_36"),
    ("reg_26", REG, 26, TEXT, "icon_30"),
    ("reg_22", REG, 22, TEXT, "icon_26"),
    ("mono_24", MONO, 24, ASCII, "reg_22"),
    ("mono_18", MONO, 18, ASCII + [0xA9], "reg_22"),
]
ICON_SIZES = {48: 46, 38: 32, 36: 30, 30: 26, 26: 22}   # icon box in px: the text size it stands beside
MARKS = [58, 72]
# 24 x 24, lines 1.7 wide with round ends. LVGL's symbol codes, so LV_SYMBOL_* in the screens means these; 0xE0xx: our own
ICONS = {
    0xF00B: "M4 6h.1M9 6h11M4 12h.1M9 12h11M4 18h.1M9 18h11",                                   # LIST
    0xF00C: "M4 12.5l5 5L20 6.5",                                                              # OK
    0xF00D: "M6 6l12 12M18 6L6 18",                                                            # CLOSE
    0xF011: "M12 3v9M7 6.5a8 8 0 1 0 10 0",                                                    # POWER
    0xF013: "M4 7h9M17 7h3M4 17h3M11 17h9M17 7a2 2 0 1 0 -4 0a2 2 0 1 0 4 0M11 17a2 2 0 1 0 -4 0a2 2 0 1 0 4 0",  # SETTINGS
    0xF015: "M3 11.5L12 4l9 7.5M6 9.5V20h12V9.5",                                              # HOME
    0xF019: "M12 3v12M7 10.5l5 5 5-5M4 20h16",                                                 # DOWNLOAD
    0xF01C: "M3 14l3-9h12l3 9v5H3zM3 14h18M16.5 16.6h.1",                                      # DRIVE
    0xF021: "M20 12a8 8 0 1 1 -2.5 -5.8M20 3.5V8h-4.5",                                        # REFRESH
    0xF03E: "M16 12a4 4 0 1 0 -8 0a4 4 0 1 0 8 0M12 3v2M12 19v2M3 12h2M19 12h2M5.6 5.6l1.4 1.4M17 17l1.4 1.4M18.4 5.6L17 7M7 17l-1.4 1.4",  # IMAGE: brightness
    0xF04B: "M7 4.5l12 7.5-12 7.5z",                                                           # PLAY
    0xF052: "M12 5l7 9H5zM5 19h14",                                                            # EJECT
    0xF053: "M15 5l-7 7 7 7",                                                                  # LEFT
    0xF054: "M9 5l7 7-7 7",                                                                    # RIGHT
    0xF067: "M12 5v14M5 12h14",                                                                # PLUS
    0xF068: "M5 12h14",                                                                        # MINUS
    0xF06E: "M2.5 12Q7 5.5 12 5.5Q17 5.5 21.5 12Q17 18.5 12 18.5Q7 18.5 2.5 12zM15 12a3 3 0 1 0 -6 0a3 3 0 1 0 6 0",  # EYE_OPEN
    0xF070: "M6 11h12v9H6zM8.5 11V8a3.5 3.5 0 0 1 7 0v3",                                      # EYE_CLOSE: a lock
    0xF071: "M12 4l9.5 16h-19zM12 10v5M12 17.6v.1",                                            # WARNING
    0xF074: "M3 12h18M7 8l-4 4 4 4M17 8l4 4-4 4",                                              # SHUFFLE: resize, fill
    0xF077: "M5 15l7-7 7 7",                                                                   # UP
    0xF078: "M5 9l7 7 7-7",                                                                    # DOWN
    0xF07B: "M3 6h6l2 2.5h10V19H3z",                                                           # DIRECTORY
    0xF093: "M12 16V4M7 8.5l5-5 5 5M4 20h16",                                                  # UPLOAD
    0xF0C4: "M4 12h15M13 6l6 6-6 6",                                                           # CUT: move
    0xF0C5: "M8 8h12v12H8zM16 8V4H4v12h4",                                                     # COPY
    0xF0C7: "M4 4h13l3 3v13H4zM8 4v5h7V4M8 20v-6h8v6",                                         # SAVE
    0xF0EA: "M8 5H5v16h14V5h-3M8 3h8v4H8zM12 10v7M9 14.5l3 3 3-3",                             # PASTE
    0xF11C: "M3 6h18v12H3zM7 10h.1M10.3 10h.1M13.6 10h.1M17 10h.1M8 14.5h8",                   # KEYBOARD
    0xF124: "M4 8h4.5a2.5 2.5 0 1 1 5 0H18v4.5a2.5 2.5 0 1 1 0 5V21H4z",                       # GPS: modules
    0xF15B: "M6 3h8l4 4v14H6zM9 12h6M9 16h6",                                                  # FILE
    0xF1EB: "M2 9a15 15 0 0 1 20 0M5.5 13a10 10 0 0 1 13 0M9 16.7a5 5 0 0 1 6 0",              # WIFI
    0xF240: "M3 8h16v8H3zM21.5 11v2M6 11v2M9.3 11v2M12.6 11v2M16 11v2",                        # BATTERY_FULL
    0xF241: "M3 8h16v8H3zM21.5 11v2M6 11v2M9.3 11v2M12.6 11v2",                                # BATTERY_3
    0xF242: "M3 8h16v8H3zM21.5 11v2M6 11v2M9.3 11v2",                                          # BATTERY_2
    0xF243: "M3 8h16v8H3zM21.5 11v2M6 11v2",                                                   # BATTERY_1
    0xF244: "M3 8h16v8H3zM21.5 11v2",                                                          # BATTERY_EMPTY
    0xF287: "M12 21V4M9 7l3-3 3 3M12 17l-5-3v-3M12 14l5-3V8",                                  # USB
    0xF2ED: "M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v5M14 11v5",                              # TRASH
    0xF304: "M4 20l1-5L16 4l4 4L9 19zM13.5 6.5l4 4",                                           # EDIT
    0xF55A: "M8 5h12v14H8l-6-7zM11 9l6 6M17 9l-6 6",                                           # BACKSPACE
    0xF7C2: "M6 3h8l4 4v14H6zM9.5 7v3M12.5 7v3",                                               # SD_CARD
    0xF8A2: "M19 6v6H5M9 8l-4 4 4 4",                                                          # NEW_LINE
    0xE000: "M12 3l9 5-9 5-9-5zM3 12.5l9 5 9-5M3 17l9 5 9-5",                                  # RB_SYMBOL_SYSTEMS
    0xE001: "M3 5h18v14H3zM7 9.5l3 2.5-3 2.5M12 15h5",                                         # RB_SYMBOL_TERMINAL
    0xE002: "M12 5.5v.1M12 12v.1M12 18.5v.1",                                                  # RB_SYMBOL_MORE
    0xE003: "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM16.5 13v7M13 16.5h7",                         # RB_SYMBOL_ADDON
}


# ---- drawing: SVG paths (M L H V Q T A Z) as polylines, then stroked or filled, eight times too large ----
def arc(x0, y0, rx, ry, rot, large, sweep, x, y):
    if rx == 0 or (x0, y0) == (x, y):
        return [(x, y)]
    dx, dy = (x0 - x) / 2, (y0 - y) / 2
    k = dx * dx / (rx * rx) + dy * dy / (ry * ry)
    if k > 1:
        rx, ry = rx * math.sqrt(k), ry * math.sqrt(k)
    den = rx * rx * dy * dy + ry * ry * dx * dx
    f = math.sqrt(max(0, (rx * rx * ry * ry - den) / den)) * (-1 if large == sweep else 1)
    cx, cy = f * rx * dy / ry, -f * ry * dx / rx
    a0 = math.atan2((dy - cy) / ry, (dx - cx) / rx)
    a1 = math.atan2((-dy - cy) / ry, (-dx - cx) / rx) - a0
    if sweep and a1 < 0:
        a1 += 2 * math.pi
    if not sweep and a1 > 0:
        a1 -= 2 * math.pi
    mx, my = (x0 + x) / 2 + cx, (y0 + y) / 2 + cy
    return [(mx + rx * math.cos(a0 + a1 * i / 32), my + ry * math.sin(a0 + a1 * i / 32)) for i in range(1, 33)]


def polylines(d):
    tok = re.findall(r"[A-Za-z]|-?(?:\d+\.\d*|\.\d+|\d+)", d)
    out, cur, i, x, y, cmd, q = [], [], 0, 0.0, 0.0, "", None
    need = {"M": 2, "L": 2, "H": 1, "V": 1, "Q": 4, "T": 2, "A": 7, "Z": 0}
    while i < len(tok):
        if tok[i].isalpha():
            cmd = tok[i]
            i += 1
        c, rel = cmd.upper(), cmd.islower()
        v = [float(t) for t in tok[i:i + need[c]]]
        i += need[c]
        ox, oy = (x, y) if rel else (0, 0)
        if c == "Z":
            cur.append(cur[0])
            x, y = cur[0]
            continue
        if c == "M":
            cur = [(ox + v[0], oy + v[1])]
            out.append(cur)
            cmd = "l" if rel else "L"
        elif c == "L":
            cur.append((ox + v[0], oy + v[1]))
        elif c == "H":
            cur.append((ox + v[0], y))
        elif c == "V":
            cur.append((x, oy + v[0]))
        elif c in "QT":
            if c == "T":
                v = [2 * x - q[0] - ox, 2 * y - q[1] - oy] + v if q else [x - ox, y - oy] + v
            q = (ox + v[0], oy + v[1])
            e = (ox + v[2], oy + v[3])
            cur += [((1 - t) ** 2 * x + 2 * t * (1 - t) * q[0] + t * t * e[0], (1 - t) ** 2 * y + 2 * t * (1 - t) * q[1] + t * t * e[1])
                    for t in (n / 12 for n in range(1, 13))]
        elif c == "A":
            cur += arc(x, y, v[0], v[1], v[2], v[3], v[4], ox + v[5], oy + v[6])
        if c not in "QT":
            q = None
        x, y = cur[-1]
    return out


def draw_path(im, d, scale, dx, dy, width=None):
    """stroked with width (in the path's units, round ends), or filled (even-odd) without"""
    dr = ImageDraw.Draw(im)
    for pl in polylines(d):
        p = [((x + dx) * scale, (y + dy) * scale) for x, y in pl]
        if width is None:
            m = Image.new("1", im.size)
            ImageDraw.Draw(m).polygon(p, fill=1)
            im.paste(ImageChops.logical_xor(im.convert("1"), m).convert("L"))
            continue
        r = width * scale / 2
        dr.line(p, fill=255, width=round(2 * r))
        for x, y in p:
            dr.ellipse((x - r, y - r, x + r, y + r), fill=255)


def icon_image(d, px):
    im = Image.new("L", (px * 8, px * 8))
    draw_path(im, d, px * 8 / 24, 0, 0, max(1.7, 48 / px))   # never thinner than two pixels
    return im.resize((px, px), Image.LANCZOS)


def mark_image(px):
    svg = open(MARK).read()
    ds = re.findall(r'd="([^"]+)"', svg)
    im, t = Image.new("L", (px * 8, px * 8)), Image.new("L", (px * 8, px * 8))
    k = px * 8 / 55   # the frame with half its line outside: 26.5 to 81.5
    draw_path(im, ds[0], k, -26.5, -26.5, 3)
    draw_path(t, ds[1], k, -26.5, -26.5)
    return ImageChops.lighter(im, t).resize((px, px), Image.LANCZOS)


def carray(data, per=16):
    return ",\n".join("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + per]) for i in range(0, len(data), per))


def pack(im):
    px4 = [min(15, (v + 8) // 17) for v in im.tobytes()]
    if len(px4) % 2:
        px4.append(0)
    return bytes((px4[i] << 4) | px4[i + 1] for i in range(0, len(px4), 2))


def text_font(name, path, px, chars, icons):
    f = ImageFont.truetype(path, px)
    ascent, descent = f.getmetrics()
    chars = sorted(set(chars))
    bitmap, dscs = bytearray(), []
    for c in chars:
        ch = chr(c)
        adv = round(f.getlength(ch) * 16)
        x0, y0, x1, y1 = f.getbbox(ch, anchor="ls")   # baseline at y = 0, y grows down
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        if w == 0 or h == 0:
            dscs.append((len(bitmap), adv, 0, 0, 0, 0))
            continue
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255, anchor="ls")
        dscs.append((len(bitmap), adv, w, h, x0, -y1))
        bitmap += pack(im)

    def height_of(ch):
        return -f.getbbox(ch, anchor="ls")[1] if ord(ch) in chars else 0
    return font_c(name, f"{os.path.basename(path)} at {px} px", px, chars, bitmap, dscs, ascent + descent, descent,
                  height_of("H") or height_of("R"), height_of("x") or height_of("o"), icons)


def image_font(name, what, px, images, beside=0):
    """pictures as characters; beside: the text size they stand next to (centred on its capitals)"""
    bitmap, dscs = bytearray(), []
    y = round(beside * 0.71 / 2 - px / 2)
    for c in sorted(images):
        box = images[c].getbbox() or (0, 0, 1, 1)
        im = images[c].crop(box)
        dscs.append((len(bitmap), px * 16, im.width, im.height, box[0], y + px - box[3]))
        bitmap += pack(im)
    return font_c(name, what, px, sorted(images), bitmap, dscs, px, -y, px, px, None)


def font_c(name, what, px, chars, bitmap, dscs, line, base, cap, xh, icons):
    ofs = [c - chars[0] for c in chars]
    fid = f"rb_font_{name}"
    glyphs = ",\n".join(f"    {{.bitmap_index = {b}, .adv_w = {a}, .box_w = {w}, .box_h = {h}, .ofs_x = {x}, .ofs_y = {y}}}"
                        for b, a, w, h, x, y in dscs)
    return f"""/* {fid}: {what}, 4 bpp, {len(chars)} characters. Made by tools/ui/make-assets.py */
#include "lvgl.h"
{f"extern const lv_font_t rb_font_{icons};" if icons else ""}
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {{
{carray(bitmap) if bitmap else "    0x00"}
}};

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {{
    {{.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}} /* id 0 reserved */,
{glyphs}
}};

static const uint16_t unicode_list[] = {{ {", ".join(f"0x{o:04x}" for o in ofs)} }};

static const lv_font_fmt_txt_cmap_t cmaps[] = {{
    {{.range_start = {chars[0]}, .range_length = {chars[-1] - chars[0] + 1}, .glyph_id_start = 1,
     .unicode_list = unicode_list, .glyph_id_ofs_list = NULL, .list_length = {len(chars)},
     .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}}
}};

static const lv_font_fmt_txt_dsc_t font_dsc = {{
    .glyph_bitmap = glyph_bitmap, .glyph_dsc = glyph_dsc, .cmaps = cmaps, .kern_dsc = NULL, .kern_scale = 0,
    .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,
}};

const lv_font_t {fid} = {{
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
    .line_height = {line},
    .base_line = {base},
    .cap_height = {cap},
    .x_height = {xh},
    .subpx = LV_FONT_SUBPX_NONE,
    .underline_position = {-max(1, px // 12)},
    .underline_thickness = {max(1, px // 16)},
    .static_bitmap = 1,
    .dsc = &font_dsc,
    .fallback = {"&rb_font_" + icons if icons else "NULL"},
    .user_data = NULL,
}};
"""


def main():
    fdir = sys.argv[1]
    out = {n: text_font(n, os.path.join(fdir, file), px, chars, icons) for n, file, px, chars, icons in FONTS}
    for px, beside in ICON_SIZES.items():
        out[f"icon_{px}"] = image_font(f"icon_{px}", f"line icons at {px} px", px, {c: icon_image(d, px) for c, d in ICONS.items()}, beside)
    for px in MARKS:
        out[f"mark_{px}"] = image_font(f"mark_{px}", f"the RB mark at {px} px", px, {0xE010: mark_image(px)})
    for f in os.listdir(OUT):
        if re.match(r"font_.*\.c$", f):
            os.remove(os.path.join(OUT, f))
    for n, c in out.items():
        with open(os.path.join(OUT, f"font_{n}.c"), "w") as o:
            o.write(c)
    with open(os.path.join(OUT, "brand.h"), "w") as o:
        o.write("/* RobustBoot's fonts, icons and mark (tools/ui/make-assets.py) */\n#pragma once\n#include \"lvgl.h\"\n" +
                "".join(f"extern const lv_font_t rb_font_{n};\n" for n in out) +
                '#define RB_SYMBOL_SYSTEMS  "\\xEE\\x80\\x80"\n#define RB_SYMBOL_TERMINAL "\\xEE\\x80\\x81"\n'
                '#define RB_SYMBOL_MORE     "\\xEE\\x80\\x82"\n#define RB_SYMBOL_ADDON    "\\xEE\\x80\\x83"\n#define RB_SYMBOL_MARK     "\\xEE\\x80\\x90"\n')
    print("ok:", ", ".join(out))


if __name__ == "__main__":
    main()
