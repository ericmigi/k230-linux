#!/usr/bin/env python3
"""BDF to a 512-glyph PSF2 console font, with drawn block and braille glyphs: mkpsf.py in.bdf out.psf

blinix-5x8.psf (80x30 on the 400x240 display), 6x10 (66x24), 8x13 (50x18) and 10x20 (40x12) come from
the .bdf of that size of https://gitlab.freedesktop.org/xorg/font/misc-misc, in the public domain.
"""
import functools, struct, sys

src, out = sys.argv[1:]
glyphs, w, h, cur = {}, 0, 0, None
for line in open(src, encoding='latin-1'):
    f = line.split()
    if not f:
        continue
    if f[0] == 'FONTBOUNDINGBOX':
        w, h, bx0, by0 = map(int, f[1:])
    elif f[0] == 'ENCODING':
        cur = int(f[1])
    elif f[0] == 'BBX':
        gw, gh, gx, gy = map(int, f[1:])
    elif f[0] == 'BITMAP':
        rows = [0] * h
        y = h - (gy - by0) - gh
    elif f[0] == 'ENDCHAR':
        glyphs[cur], cur = rows, None
    elif cur is not None and len(f) == 1 and f[0] != 'BITMAP':
        bits = int(f[0], 16) >> (len(f[0]) * 4 - gw)
        if 0 <= y < h:
            rows[y] = bits << (w - gw - (gx - bx0)) if w - gw - (gx - bx0) >= 0 else bits
        y += 1

def rect(x0, y0, x1, y1):
    m = sum(1 << (w - 1 - x) for x in range(x0, x1))
    return [m if y0 <= y < y1 else 0 for y in range(h)]

def join(*parts):
    return [functools.reduce(int.__or__, r) for r in zip(*parts)]

full = (1 << w) - 1
for i in range(1, 9):                                   # lower eighths, left eighths
    glyphs[0x2580 + i] = rect(0, h - round(h * i / 8), w, h)
    glyphs[0x2590 - i] = rect(0, 0, max(1, round(w * i / 8)), h)
glyphs[0x2580] = rect(0, 0, w, h - h // 2)
glyphs[0x2590] = rect(w // 2, 0, w, h)
glyphs[0x2594], glyphs[0x2595] = rect(0, 0, w, 1), rect(w - 1, 0, w, h)
for cp, f in ((0x2591, lambda x, y: (x + 2 * y) % 4 == 0), (0x2592, lambda x, y: (x + y) % 2 == 0),
              (0x2593, lambda x, y: (x + 2 * y) % 4 != 0)):
    glyphs[cp] = [sum(1 << (w - 1 - x) for x in range(w) if f(x, y)) for y in range(h)]
q = [rect(0, 0, w // 2, h // 2), rect(w // 2, 0, w, h // 2), rect(0, h // 2, w // 2, h), rect(w // 2, h // 2, w, h)]
for cp, use in {0x2596: [2], 0x2597: [3], 0x2598: [0], 0x2599: [0, 2, 3], 0x259a: [0, 3], 0x259b: [0, 1, 2],
                0x259c: [0, 1, 3], 0x259d: [1], 0x259e: [1, 2], 0x259f: [1, 2, 3]}.items():
    glyphs[cp] = join(*(q[i] for i in use))
xs, ys = [(0, w // 2), (w // 2, w)], [round(h * i / 4) for i in range(5)]
if w >= 5:                                              # a gap between the dots, as they are read as dots
    xs = [(0, w // 2 - (w >= 6)), (w // 2 + (w % 2), w - (w >= 6))]
DOTS = [(0, 0), (0, 1), (0, 2), (1, 0), (1, 1), (1, 2), (0, 3), (1, 3)]
for m in range(256):
    parts = [rect(xs[c][0], ys[r], xs[c][1], max(ys[r] + 1, ys[r + 1] - (h >= 8))) for b, (c, r) in enumerate(DOTS) if m >> b & 1]
    glyphs[0x2800 + m] = join(*parts) if parts else [0] * h

want = [*range(0x20, 0x7f), *range(0xa0, 0x100)]
box = [0x2500, 0x2502, 0x250c, 0x2510, 0x2514, 0x2518, 0x251c, 0x2524, 0x252c, 0x2534, 0x253c, 0x2550, 0x2551, 0x2554,
       0x2557, 0x255a, 0x255d, 0x2560, 0x2563, 0x2566, 0x2569, 0x256c]
extra = [0x2022, 0x2026, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x20ac, 0x2190, 0x2191, 0x2192, 0x2193, 0x25a0,
         0x25a1, 0x25b2, 0x25b6, 0x25bc, 0x25c0, 0x25c6, 0x25cb, 0x25cf, 0x2605, 0x2660, 0x2663, 0x2665, 0x2666, 0x266a,
         0x2713, 0x2717, 0xfffd]
alias = {0x2500: [0x2501, 0x2574, 0x2576, 0x2508, 0x254c], 0x2502: [0x2503, 0x2575, 0x2577], 0x250c: [0x256d, 0x250f],
         0x2510: [0x256e, 0x2513], 0x2514: [0x2570, 0x2517], 0x2518: [0x256f, 0x251b], 0x25a0: [0x25aa],
         0x25cf: [0x26ab], 0x2014: [0x2015], 0x2d: [0x2010, 0x2011, 0x2212], 0x25b6: [0x25b8, 0x25ba, 0x203a],
         0x25c0: [0x25c2, 0x25c4], 0x2713: [0x2714], 0x2717: [0x2715, 0x2716], 0x25bc: [0x25be], 0x25b2: [0x25b4],
         0x2605: [0x2606]}
blocks = [*range(0x2580, 0x25a0)]
order = dict.fromkeys([*want, *box, *blocks, *extra, *range(0x2800, 0x2900)])
chars, seen = [], {}
for cp in order:
    if cp not in glyphs:
        continue
    key = tuple(glyphs[cp])
    if cp > 0x7e and key in seen:                       # same picture: share the glyph
        chars[seen[key]][1].append(cp)
    else:
        seen.setdefault(key, len(chars))
        chars.append((glyphs[cp], [cp]))
    chars[seen[key]][1].extend(a for a in alias.get(cp, []) if a not in order)
drop = [i for i, (_, cps) in enumerate(chars) if 0xa1 <= cps[0] <= 0xff]
while len(chars) > 512:                                 # Latin-1 letters give way first, rarest last in the block
    chars.pop(drop.pop())
used = len(chars)
chars = chars[95:127] + chars[:95] + chars[127:]        # the console clears with glyph 32, so that is the space
chars += [([0] * h, [])] * (512 - used)
stride = (w + 7) // 8
data = b''.join(int(r << (stride * 8 - w)).to_bytes(stride, 'big') for g, _ in chars for r in g)
table = b''.join(''.join(map(chr, dict.fromkeys(c))).encode() + b'\xff' for _, c in chars)
open(out, 'wb').write(struct.pack('<8I', 0x864ab572, 0, 32, 1, 512, stride * h, h, w) + data + table)
assert chars[32][1][0] == 0x20
have = {c for _, cps in chars for c in cps}
assert all(c in have for c in [*range(0x20, 0x7f), *box, *blocks, *range(0x2800, 0x2900)]), 'glyphs missing'
assert all(a in have for cp in alias if cp in have for a in alias[cp]), 'aliases missing'
print(out, f'{w}x{h}', used, 'glyphs', len(have), 'characters', 'fits', 400 // w, 'x', 240 // h)
