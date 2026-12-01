#!/usr/bin/env python3
"""Generate anti-aliased UI fonts and menu icons as C arrays (main/ui_assets.c/.h).

Fonts: Inter (SIL Open Font License 1.1, https://rsms.me/inter/).
Each glyph / icon is a 4-bit alpha mask (16 levels, 2 pixels per byte,
high nibble first, rows packed back to back).

Usage:  python3 tools/gen_ui_assets.py [INTER_FONT_DIR]
Requires Pillow. Re-run after changing sizes or icons; the generated files are
committed so the firmware build does not need Python packages.
"""
import math
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
FONT_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('/usr/share/fonts/opentype/inter')

FONTS = [  # C name, file, pixel size
    ('ui_font_small', 'Inter-Medium.otf', 13),
    ('ui_font_label', 'Inter-SemiBold.otf', 14),
    ('ui_font_body', 'Inter-Medium.otf', 16),
    ('ui_font_title', 'Inter-Bold.otf', 21),
]
ICON = 36          # icon mask size in pixels
SS = 8             # supersampling for icons


def pack(alpha):
    """alpha: list of 0..255 -> bytes of 4-bit values, 2 per byte."""
    q = [min(15, (a * 15 + 127) // 255) for a in alpha]
    if len(q) % 2:
        q.append(0)
    return [(q[i] << 4) | q[i + 1] for i in range(0, len(q), 2)]


# ASCII 32..126 (fixed order, index = code - 32), then extra characters sorted by code point:
# Vietnamese letters and a few typographic marks, so UI text and the letter can be Vietnamese.
VI_LOWER = 'àáảãạăằắẳẵặâầấẩẫậèéẻẽẹêềếểễệìíỉĩịòóỏõọôồốổỗộơờớởỡợùúủũụưừứửữựỳýỷỹỵđ'
EXTRA = sorted(set(VI_LOWER + VI_LOWER.upper() + '“”‘’…–—•'))
CODES = list(range(32, 127)) + [ord(c) for c in EXTRA]


def gen_font(name, file, size):
    font = ImageFont.truetype(str(FONT_DIR / file), size)
    ascent, descent = font.getmetrics()
    data, glyphs = [], []
    for code in CODES:
        ch = chr(code)
        adv = int(round(font.getlength(ch)))
        box = font.getbbox(ch)          # relative to the top of the line (anchor 'la')
        w, h = max(0, box[2] - box[0]), max(0, box[3] - box[1])
        offset = len(data)
        if w and h:
            img = Image.new('L', (w, h), 0)
            ImageDraw.Draw(img).text((-box[0], -box[1]), ch, font=font, fill=255)
            data += pack(list(img.tobytes()))
        glyphs.append((offset, w, h, box[0], box[1], adv))
    # Accents on Vietnamese capitals rise above the font ascent: add that room on top.
    pad = max(0, -min(g[4] for g in glyphs))
    glyphs = [(o, w, h, x, y + pad, adv) for (o, w, h, x, y, adv) in glyphs]
    ascent += pad
    return dict(name=name, data=data, glyphs=glyphs, height=ascent + descent, ascent=ascent,
                desc=f'{file} {size}px')


# ---------------------------------------------------------------- icons
def S(v):
    return v * SS


def SW(v):
    return int(round(v * SS))


def icon_canvas():
    img = Image.new('L', (S(ICON), S(ICON)), 0)
    return img, ImageDraw.Draw(img)


def thick_line(d, pts, width):
    d.line([(S(x), S(y)) for x, y in pts], fill=255, width=SW(width), joint='curve')
    for x, y in (pts[0], pts[-1]):
        r = S(width) / 2
        d.ellipse([S(x) - r, S(y) - r, S(x) + r, S(y) + r], fill=255)


def icon_clock():
    img, d = icon_canvas()
    c, r = 18, 11
    d.ellipse([S(c - r), S(c - r), S(c + r), S(c + r)], outline=255, width=SW(2.4))
    thick_line(d, [(c, c), (c, c - 7)], 2.4)
    thick_line(d, [(c, c), (c + 5.5, c + 2.5)], 2.4)
    return img


def icon_weather():
    img, d = icon_canvas()
    sx, sy, sr = 14, 14, 5.5
    d.ellipse([S(sx - sr), S(sy - sr), S(sx + sr), S(sy + sr)], fill=255)
    for k in range(8):
        a = k * math.pi / 4
        thick_line(d, [(sx + math.cos(a) * 8, sy + math.sin(a) * 8),
                       (sx + math.cos(a) * 10, sy + math.sin(a) * 10)], 1.8)
    # cloud with a dark gap so it reads in front of the sun
    cloud = [(17, 23, 6.5), (23.5, 20, 7.5), (29, 24.5, 5)]
    for x, y, r in cloud:
        d.ellipse([S(x - r - 1.6), S(y - r - 1.6), S(x + r + 1.6), S(y + r + 1.6)], fill=0)
    d.rectangle([S(17 - 1.6), S(23), S(29 + 1.6), S(29.5 + 1.6)], fill=0)
    for x, y, r in cloud:
        d.ellipse([S(x - r), S(y - r), S(x + r), S(y + r)], fill=255)
    d.rectangle([S(17), S(23), S(29), S(29.5)], fill=255)
    return img


def icon_images():
    img, d = icon_canvas()
    d.rounded_rectangle([S(7), S(9), S(29), S(27)], radius=SW(3), outline=255, width=SW(2.2))
    d.polygon([(S(10), S(24.5)), (S(16), S(16)), (S(20), S(21)), (S(22.5), S(18.5)), (S(26.5), S(24.5))], fill=255)
    d.ellipse([S(21), S(12), S(25), S(16)], fill=255)
    return img


def icon_letter():
    img, d = icon_canvas()
    d.rounded_rectangle([S(6), S(10), S(30), S(27)], radius=SW(2.5), outline=255, width=SW(2.2))
    thick_line(d, [(7.5, 11.5), (18, 17.5), (28.5, 11.5)], 2.0)          # envelope flap
    cx, cy, r = 18, 23.2, 1.9                                           # small heart
    d.ellipse([S(cx - 2 * r), S(cy - r - 1.6), S(cx), S(cy + r - 1.6)], fill=255)
    d.ellipse([S(cx), S(cy - r - 1.6), S(cx + 2 * r), S(cy + r - 1.6)], fill=255)
    d.polygon([(S(cx - 2 * r + 0.25), S(cy - 0.8)), (S(cx + 2 * r - 0.25), S(cy - 0.8)), (S(cx), S(cy + 2.6))], fill=255)
    return img


def icon_tetris():
    img, d = icon_canvas()
    cell, gap = 7, 1.6
    for gx, gy in [(0, 0), (1, 0), (2, 0), (1, 1)]:
        x, y = 7.5 + gx * (cell + gap), 11 + gy * (cell + gap)
        d.rounded_rectangle([S(x), S(y), S(x + cell), S(y + cell)], radius=SW(1.5), fill=255)
    return img


def icon_wifi():
    img, d = icon_canvas()
    cx, cy = 18, 27
    for r in (17, 11.5, 6):
        w = 2.6
        d.arc([S(cx - r), S(cy - r), S(cx + r), S(cy + r)], 225, 315, fill=255, width=SW(w))
        for ang in (225, 315):
            a = math.radians(ang)
            x, y = cx + math.cos(a) * (r - w / 2), cy + math.sin(a) * (r - w / 2)
            d.ellipse([S(x - w / 2), S(y - w / 2), S(x + w / 2), S(y + w / 2)], fill=255)
    d.ellipse([S(cx - 2.2), S(cy - 2.2), S(cx + 2.2), S(cy + 2.2)], fill=255)
    return img


def icon_brightness():
    img, d = icon_canvas()
    c = 18
    d.ellipse([S(c - 6), S(c - 6), S(c + 6), S(c + 6)], fill=255)
    for k in range(8):
        a = k * math.pi / 4
        thick_line(d, [(c + math.cos(a) * 9.5, c + math.sin(a) * 9.5),
                       (c + math.cos(a) * 13, c + math.sin(a) * 13)], 2.4)
    return img


def icon_sleep():
    img, d = icon_canvas()
    c, r = 17, 11
    d.ellipse([S(c - r), S(c - r), S(c + r), S(c + r)], fill=255)        # crescent moon
    d.ellipse([S(c - r + 7), S(c - r - 4), S(c + r + 7), S(c + r - 4)], fill=0)
    for x, y, z in ((22, 9, 3.2), (27.5, 5, 2.4)):                       # "z z"
        thick_line(d, [(x - z, y - z), (x + z, y - z), (x - z, y + z), (x + z, y + z)], 1.4)
    return img


ICONS = [('images', icon_images), ('letter', icon_letter), ('clock', icon_clock), ('weather', icon_weather),
         ('tetris', icon_tetris), ('wifi', icon_wifi), ('brightness', icon_brightness), ('sleep', icon_sleep)]


def gen_icon(name, fn):
    big = fn()
    small = big.resize((ICON, ICON), Image.LANCZOS)
    return dict(name=f'ui_icon_{name}', data=pack(list(small.tobytes())), img=small)


def c_bytes(data, indent='    '):
    lines = []
    for i in range(0, len(data), 16):
        lines.append(indent + ', '.join(f'0x{b:02x}' for b in data[i:i + 16]) + ',')
    return '\n'.join(lines)


def main():
    fonts = [gen_font(*f) for f in FONTS]
    icons = [gen_icon(*i) for i in ICONS]

    h = ['// Generated by tools/gen_ui_assets.py - do not edit.',
         '#ifndef UI_ASSETS_H', '#define UI_ASSETS_H', '', '#include "ui_font.h"', '']
    for f in fonts:
        h.append(f'extern const ui_font_t {f["name"]};   // {f["desc"]}')
    h.append('')
    h.append(f'#define UI_ICON_SIZE {ICON}')
    for i in icons:
        h.append(f'extern const uint8_t {i["name"]}[];')
    h += ['', '#endif // UI_ASSETS_H', '']
    (ROOT / 'main' / 'ui_assets.h').write_text('\n'.join(h), newline='\n')

    c = ['// Generated by tools/gen_ui_assets.py - do not edit.',
         '// Glyphs rendered from Inter (c) The Inter Project Authors, SIL Open Font License 1.1.',
         '#include "ui_assets.h"', '',
         '// Code point of each glyph (same for all fonts): ASCII 32..126, then sorted extras.',
         f'static const uint16_t ui_font_codes[{len(CODES)}] = {{']
    for i in range(0, len(CODES), 12):
        c.append('    ' + ', '.join(f'0x{x:04x}' for x in CODES[i:i + 12]) + ',')
    c += ['};', '']
    for f in fonts:
        c.append(f'static const uint8_t {f["name"]}_data[] = {{')
        c.append(c_bytes(f['data']))
        c.append('};')
        c.append(f'static const ui_glyph_t {f["name"]}_glyphs[{len(CODES)}] = {{')
        for g in f['glyphs']:
            c.append('    {%d, %d, %d, %d, %d, %d},' % g)
        c.append('};')
        c.append(f'const ui_font_t {f["name"]} = {{{f["name"]}_data, {f["name"]}_glyphs, ui_font_codes, '
                 f'{len(CODES)}, {f["height"]}, {f["ascent"]}}};')
        c.append('')
    for i in icons:
        c.append(f'const uint8_t {i["name"]}[] = {{')
        c.append(c_bytes(i['data']))
        c.append('};')
    c.append('')
    (ROOT / 'main' / 'ui_assets.c').write_text('\n'.join(c), newline='\n')

    total = 2 * len(CODES) + sum(len(f['data']) + 8 * len(CODES) for f in fonts) + sum(len(i['data']) for i in icons)
    print(f'wrote main/ui_assets.c/.h, about {total} bytes of flash')

    if '--preview' in sys.argv:
        sheet = Image.new('L', (ICON * len(icons) + 4 * len(icons), ICON), 0)
        for k, i in enumerate(icons):
            sheet.paste(i['img'], (k * (ICON + 4), 0))
        sheet.resize((sheet.width * 4, sheet.height * 4), Image.NEAREST).save('/tmp/icons.png')


if __name__ == '__main__':
    main()
