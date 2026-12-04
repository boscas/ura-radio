#!/usr/bin/env python3
"""Ustvari LVGL 9 bitmapne pisave (4 bpp) s slovenskimi znaki. Potrebuje Pillow.
Uporaba: python3 tools/genfont.py /pot/do/Inter-Medium.otf main/ui/fonts
Ikone (LV_SYMBOL_*) prihajajo iz rezervne pisave Montserrat, ki je del LVGL."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

LATIN = list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) + [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC]
SETS = {16: (LATIN, 16), 20: (LATIN, 20), 28: (LATIN, 28), 96: ([0x2D] + list(range(0x30, 0x3B)), None)}
FALLBACK = {16: "lv_font_montserrat_16", 20: "lv_font_montserrat_20", 28: "lv_font_montserrat_28", 96: None}


def generate(ttf, size, chars, fallback, out):
    font = ImageFont.truetype(ttf, 108 if size == 96 else size)
    ascent, descent = font.getmetrics()
    bitmap, glyphs, codes = bytearray(), [(0, 0, 0, 0, 0, 0)], []
    top_max, bottom_min = 0, 0
    for cp in sorted(chars):
        ch = chr(cp)
        adv = font.getlength(ch)
        x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")  # relativno na osnovno črto
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        pixels = []
        if w and h:
            img = Image.new("L", (w, h), 0)
            ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
            pixels = [(p + 8) // 17 for p in img.tobytes()]
            top_max, bottom_min = max(top_max, -y0), min(bottom_min, -y1)
        start = len(bitmap)
        for i in range(0, len(pixels), 2):
            lo = pixels[i + 1] if i + 1 < len(pixels) else 0
            bitmap.append((pixels[i] << 4) | lo)
        glyphs.append((start, round(adv * 16), w, h, x0, -y1))
        codes.append(cp)
    line_height = top_max - bottom_min
    name = f"font_sl_{size}"
    L = ['// Samodejno ustvarjeno s tools/genfont.py (pisava Inter, licenca SIL OFL 1.1)',
         '#include "lvgl.h"', '#include "fonts.h"', '',
         'static const uint8_t bitmap[] = {']
    for i in range(0, len(bitmap), 20):
        L.append("  " + ",".join(f"0x{b:02x}" for b in bitmap[i:i + 20]) + ",")
    L += ['};', '', 'static const lv_font_fmt_txt_glyph_dsc_t glyphs[] = {']
    for b, a, w, h, ox, oy in glyphs:
        L.append(f"  {{.bitmap_index = {b}, .adv_w = {a}, .box_w = {w}, .box_h = {h}, .ofs_x = {ox}, .ofs_y = {oy}}},")
    first = codes[0]
    L += ['};', '', 'static const uint16_t unicode_list[] = {',
          "  " + ",".join(str(c - first) for c in codes), '};', '',
          'static const lv_font_fmt_txt_cmap_t cmaps[] = {',
          f'  {{.range_start = {first}, .range_length = {codes[-1] - first + 1}, .glyph_id_start = 1,',
          f'   .unicode_list = unicode_list, .glyph_id_ofs_list = NULL, .list_length = {len(codes)},',
          '   .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}', '};', '',
          'static const lv_font_fmt_txt_dsc_t dsc = {',
          '  .glyph_bitmap = bitmap, .glyph_dsc = glyphs, .cmaps = cmaps, .kern_dsc = NULL,',
          '  .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,', '};', '',
          f'const lv_font_t {name} = {{',
          '  .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,',
          '  .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,',
          f'  .line_height = {line_height}, .base_line = {-bottom_min},',
          '  .dsc = &dsc,',
          f'  .fallback = {"&" + fallback if fallback else "NULL"},', '};', '']
    Path(out, name + ".c").write_text("\n".join(L))
    print(name, len(codes), "znakov,", len(bitmap), "bajtov")


if __name__ == "__main__":
    ttf, out = sys.argv[1], sys.argv[2]
    Path(out).mkdir(parents=True, exist_ok=True)
    for size, (chars, _) in SETS.items():
        generate(ttf, size, chars, FALLBACK[size], out)
    Path(out, "fonts.h").write_text(
        '#pragma once\n#include "lvgl.h"\n#ifdef __cplusplus\nextern "C" {\n#endif\n'
        + "".join(f"extern const lv_font_t font_sl_{s};\n" for s in SETS)
        + "#ifdef __cplusplus\n}\n#endif\n")
