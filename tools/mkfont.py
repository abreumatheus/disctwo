"""Turn the player's font into the web font of docs/make: python3 tools/mkfont.py (needs fonttools). Only to be run again if the font changes."""
import base64, re
from pathlib import Path
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'docs/make'

def table(name):
    rows = re.findall(r'\{((?:\s*0x[0-9A-Fa-f]{2}\s*,?){8})\s*\}', (ROOT / 'vendor' / name).read_text())
    return [bytes(int(x, 16) for x in re.findall('0x..', r)) for r in rows]

basic, latin = table('font8x8_basic.h'), table('font8x8_ext_latin.h')
assert len(basic) == 128 and len(latin) == 96
chars = {c: basic[c] for c in range(32, 127)} | {160 + i: g for i, g in enumerate(latin)}

# For the picture of the TV: 224 characters from 0x20 on, 8 bytes each, as the player has them. 0x82 is the square button.
SQUARE = bytes([0xff, 0xc3, 0xc3, 0xc3, 0xc3, 0xc3, 0xff, 0])
data = b''.join(SQUARE if c == 0x82 else chars.get(c, bytes(8)) for c in range(32, 256))
(OUT / 'glyphs.js').write_text('// Made by tools/mkfont.py from font8x8 by Daniel Hepper, public domain. 224 characters from 0x20 on, a byte per row, bit 0 is on the left.\n'
                               f"export const GLYPHS = Uint8Array.from(atob('{base64.b64encode(data).decode()}'), c => c.charCodeAt(0));\n")

# Pixels are twice as high as wide, like the player's long titles: at 16px, a character is 8 x 16.
W, H, TOP = 64, 128, 7

def outline(rows):
    """Outlines around connected pixels. Separate squares would leave hairlines between them."""
    on = {(x, y) for y in range(8) for x in range(8) if rows[y] >> x & 1}
    edges = {}
    for x, y in on:
        for a, b, other in (((x, y), (x + 1, y), (x, y - 1)), ((x + 1, y), (x + 1, y + 1), (x + 1, y)), ((x + 1, y + 1), (x, y + 1), (x, y + 1)), ((x, y + 1), (x, y), (x - 1, y))):
            if other not in on: edges.setdefault(a, []).append(b)
    pen = TTGlyphPen(None)
    while edges:
        start = at = next(iter(edges)); path = [start]; way = None
        while True:
            nexts = edges[at]
            # where two pixels touch at a corner, turn right, to stay on the same one
            i = 0 if way is None or len(nexts) == 1 else next(i for i, n in enumerate(nexts) if (n[0] - at[0], n[1] - at[1]) == (-way[1], way[0]))
            to = nexts.pop(i)
            if not nexts: del edges[at]
            way, at = (to[0] - at[0], to[1] - at[1]), to
            if at == start: break
            path.append(at)
        path = [p for i, p in enumerate(path) if (p[0] - path[i - 1][0]) * (path[(i + 1) % len(path)][1] - p[1]) != (p[1] - path[i - 1][1]) * (path[(i + 1) % len(path)][0] - p[0])]
        pen.moveTo((path[0][0] * W, (TOP - path[0][1]) * H))
        for x, y in path[1:]: pen.lineTo((x * W, (TOP - y) * H))
        pen.closePath()
    return pen.glyph()

names = {c: f'uni{c:04X}' for c in chars}
glyphs = {'.notdef': outline(basic[ord('?')])} | {names[c]: outline(g) for c, g in chars.items()}
same = {0x2018: "'", 0x2019: "'", 0x201c: '"', 0x201d: '"', 0x2013: '-', 0x2014: '-', 0x2026: '.'}      # as in src/player/text.hh
f = FontBuilder(1024, isTTF=True)
f.setupGlyphOrder(list(glyphs))
f.setupCharacterMap(names | {k: names[ord(v)] for k, v in same.items()})
f.setupGlyf(glyphs)
f.setupHorizontalMetrics({n: (512, g.xMin if g.numberOfContours else 0) for n, g in f.font['glyf'].glyphs.items()})
f.setupHorizontalHeader(ascent=TOP * H, descent=TOP * H - 1024)
f.setupNameTable({'familyName': 'disctwo', 'styleName': 'Regular'})
f.setupOS2(sTypoAscender=TOP * H, sTypoDescender=TOP * H - 1024, sTypoLineGap=0, usWinAscent=TOP * H, usWinDescent=1024 - TOP * H)
f.setupPost(isFixedPitch=1)
f.font.flavor = 'woff'
f.save(OUT / 'font.woff')
