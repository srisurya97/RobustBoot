#!/usr/bin/env python3
"""make-assets.py: RobustBoot's brand assets for rb-ui, as C files in core/rb-ui/src/.

  make-assets.py <font dir>      the dir holds roboto-latin-300-normal.ttf, roboto-latin-400-normal.ttf,
                                 roboto-mono-latin-400-normal.ttf (Roboto / Roboto Mono, Apache-2.0, from fontsource)

  font_<name>.c   LVGL fonts (lv_font_fmt_txt, 4 bpp, no kerning), only the characters each size needs
Needs Pillow. The outputs are committed; run this again only to change them.
"""
import os, sys
from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "core", "rb-ui", "src")
ASCII = [c for c in range(0x20, 0x7F)]
LOWER = [0x20] + list(range(0x61, 0x7B))
FONTS = [  # name, file, px, characters
    ("light_88", "roboto-latin-300-normal.ttf", 88, [ord(c) for c in " RobustBoAMNPQUW"]),
    ("light_56", "roboto-latin-300-normal.ttf", 56, ASCII),
    ("reg_80", "roboto-latin-400-normal.ttf", 80, LOWER),
    ("reg_28", "roboto-latin-400-normal.ttf", 28, ASCII),
    ("mono_24", "roboto-mono-latin-400-normal.ttf", 24, ASCII),
    ("mono_18", "roboto-mono-latin-400-normal.ttf", 18, ASCII + [0xA9]),
]


def carray(data, per=16):
    return ",\n".join("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + per]) for i in range(0, len(data), per))


def font_c(name, path, px, chars):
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
        px4 = [min(15, (v + 8) // 17) for v in im.getdata()]
        if len(px4) % 2:
            px4.append(0)
        start = len(bitmap)
        bitmap += bytes((px4[i] << 4) | px4[i + 1] for i in range(0, len(px4), 2))
        dscs.append((start, adv, w, h, x0, -y1))
    def height_of(ch):
        if ord(ch) not in chars:
            return 0
        b = f.getbbox(ch, anchor="ls")
        return -b[1]
    ofs = [c - chars[0] for c in chars]
    fid = f"rb_font_{name}"
    glyphs = ",\n".join(f"    {{.bitmap_index = {b}, .adv_w = {a}, .box_w = {w}, .box_h = {h}, .ofs_x = {x}, .ofs_y = {y}}}"
                        for b, a, w, h, x, y in dscs)
    return f"""/* {fid}: {os.path.basename(path)} at {px} px, 4 bpp, {len(chars)} characters. Made by tools/ui/make-assets.py */
#include "lvgl.h"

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
    .line_height = {ascent + descent},
    .base_line = {descent},
    .cap_height = {height_of("H") or height_of("R")},
    .x_height = {height_of("x") or height_of("o")},
    .subpx = LV_FONT_SUBPX_NONE,
    .underline_position = {-max(1, px // 12)},
    .underline_thickness = {max(1, px // 16)},
    .static_bitmap = 1,
    .dsc = &font_dsc,
    .fallback = NULL,
    .user_data = NULL,
}};
"""


def main():
    fdir = sys.argv[1]
    for name, file, px, chars in FONTS:
        with open(os.path.join(OUT, f"font_{name}.c"), "w") as o:
            o.write(font_c(name, os.path.join(fdir, file), px, chars))
    with open(os.path.join(OUT, "brand.h"), "w") as o:
        o.write("/* RobustBoot's brand assets (tools/ui/make-assets.py) */\n#pragma once\n#include \"lvgl.h\"\n" +
                "".join(f"extern const lv_font_t rb_font_{n};\n" for n, *_ in FONTS))
    print("ok:", ", ".join(f"font_{n}.c" for n, *_ in FONTS), "brand.h")


if __name__ == "__main__":
    main()
