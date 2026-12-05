#!/usr/bin/env python3
"""Write NovaOS's icon font, "Nova Icons" (a TrueType file), from geometry.

Windows programs draw small symbols with text in Microsoft's icon fonts,
"Segoe MDL2 Assets" (Windows 10) and "Segoe Fluent Icons" (Windows 11):
each icon is a character in the Private Use Area, at the code point
Microsoft's icon list gives it.  The window buttons that programs drawing
their own title bar show (Firefox, WinUI and XAML apps, Windows Terminal)
are the commonest, so without a font that has them those buttons come out
as empty boxes.  This font has the caption buttons and a few of the
simplest, most used icons, drawn here as straight-edged outlines at the
same code points, so the file is NovaOS's own (MIT).  dwrite and gdi32
answer for the two Segoe names with it.

Metrics follow the icon fonts': 2048 units to the em, a square box from
the baseline up to 2048, every icon a full em wide.  The caption buttons
fill the box with a stroke a tenth of the em (one pixel at the 10-pixel
size programs draw them at); the other icons sit in the box with a margin
and a 1/16-em stroke (one pixel at 16 pixels).

    make_icon_font.py OUT.ttf
"""
import math, struct, sys

EM = 2048
FAMILY = 'Nova Icons'


# --------------------------------------------------------------------------
# Outlines: lists of contours, each a list of (x, y) on-curve points, y up
# --------------------------------------------------------------------------
def area(c):
    return sum(c[i][0] * c[(i + 1) % len(c)][1] - c[(i + 1) % len(c)][0] * c[i][1] for i in range(len(c))) / 2


def solid(c):
    """a filled contour: clockwise, as TrueType wants outer contours"""
    return c if area(c) < 0 else c[::-1]


def hole(c):
    """a contour cut out of the one around it: counter-clockwise"""
    return c if area(c) > 0 else c[::-1]


def rect(x0, y0, x1, y1):
    return solid([(x0, y0), (x0, y1), (x1, y1), (x1, y0)])


def frame(x0, y0, x1, y1, s):
    """a square outline s thick"""
    return [rect(x0, y0, x1, y1), hole([(x0 + s, y0 + s), (x1 - s, y0 + s), (x1 - s, y1 - s), (x0 + s, y1 - s)])]


def bar(p, q, s):
    """a straight stroke s wide from p to q, with square ends"""
    (x0, y0), (x1, y1) = p, q
    d = math.hypot(x1 - x0, y1 - y0)
    nx, ny = -(y1 - y0) / d * s / 2, (x1 - x0) / d * s / 2
    return solid([(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)])


def polyline(points, s):
    """a bent stroke s wide through points, as one contour with mitred corners"""
    def offset(sign):
        out = []
        for i, (x, y) in enumerate(points):
            dirs = []
            if i > 0:
                px, py = points[i - 1]
                d = math.hypot(x - px, y - py)
                dirs.append(((x - px) / d, (y - py) / d))
            if i < len(points) - 1:
                nx_, ny_ = points[i + 1]
                d = math.hypot(nx_ - x, ny_ - y)
                dirs.append(((nx_ - x) / d, (ny_ - y) / d))
            if len(dirs) == 1:
                dx, dy = dirs[0]
                out.append((x - dy * s / 2 * sign, y + dx * s / 2 * sign))
            else:
                (ax, ay), (bx, by) = dirs
                mx, my = -ay - by, ax + bx                  # the two normals' sum
                m = math.hypot(mx, my)
                cos = (-ay * mx + ax * my) / m              # normal . mitre direction
                k = s / 2 / cos
                out.append((x + mx / m * k * sign, y + my / m * k * sign))
        return out
    return solid(offset(1) + offset(-1)[::-1])


def cross(x0, y0, x1, y1, s):
    """an X filling the box, as one contour (no overlap for the rasterizer to count twice)"""
    w = x1 - x0
    a = s / math.sqrt(2)              # the arms' half-width along an axis
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    return [solid([(x0, y0), (x0 + a, y0), (cx, cy - a), (x1 - a, y0), (x1, y0), (x1, y0 + a), (cx + a, cy),
                   (x1, y1 - a), (x1, y1), (x1 - a, y1), (cx, cy + a), (x0 + a, y1), (x0, y1), (x0, y1 - a),
                   (cx - a, cy), (x0, y0 + a)])] if w > 0 else []


def octagon(cx, cy, r):
    return solid([(cx + r * math.cos(math.pi / 8 + i * math.pi / 4), cy + r * math.sin(math.pi / 8 + i * math.pi / 4))
                   for i in range(8)])


# --------------------------------------------------------------------------
# The icons, at their Segoe MDL2 Assets / Segoe Fluent Icons code points
# --------------------------------------------------------------------------
C = EM // 10                          # the caption buttons' stroke
S = EM // 16                          # the other icons' stroke
M = EM // 8                           # their margin
LO, HI, MID = M, EM - M, EM // 2


def turned(points, dx, dy):
    """points drawn pointing right, turned to point along (dx, dy) about the middle of the box"""
    out = []
    for x, y in points:
        x, y = x - MID, y - MID
        if (dx, dy) == (-1, 0): x, y = -x, y
        elif (dx, dy) == (0, 1): x, y = -y, x
        elif (dx, dy) == (0, -1): x, y = y, -x
        out.append((x + MID, y + MID))
    return out


def small_chevron(dx, dy):
    """a chevron half the box's size, pointing along (dx, dy)"""
    q = EM // 8
    return polyline(turned([(MID - q, MID + 2 * q), (MID + q, MID), (MID - q, MID - 2 * q)], dx, dy), S)


def caret(dx, dy):
    """a solid triangle half the box's size, pointing along (dx, dy)"""
    q = EM // 8
    return solid(turned([(MID - q, MID + 2 * q), (MID + q + q // 2, MID), (MID - q, MID - 2 * q)], dx, dy))


def caption_restore():
    f = EM * 8 // 10                  # the front window's size; the back one peeks out above and right
    b = EM - f
    back = solid([(b, f), (b, EM), (EM, EM), (EM, b), (f, b), (f, b + C), (EM - C, b + C), (EM - C, EM - C),
                  (b + C, EM - C), (b + C, f)])
    return frame(0, 0, f, f, C) + [back]


ICONS = {
    0xE921: ('ChromeMinimize', lambda: [rect(0, EM * 4 // 10, EM, EM * 4 // 10 + C)]),
    0xE922: ('ChromeMaximize', lambda: frame(0, 0, EM, EM, C)),
    0xE923: ('ChromeRestore', caption_restore),
    0xE8BB: ('ChromeClose', lambda: cross(0, 0, EM, EM, C)),
    0xE711: ('Cancel', lambda: cross(LO, LO, HI, HI, S)),
    0xE710: ('Add', lambda: [rect(LO, MID - S // 2, MID - S // 2, MID + S // 2), rect(MID - S // 2, LO, MID + S // 2, HI),
                             rect(MID + S // 2, MID - S // 2, HI, MID + S // 2)]),
    0xE738: ('Remove', lambda: [rect(LO, MID - S // 2, HI, MID + S // 2)]),
    0xE700: ('GlobalNavButton', lambda: [rect(LO, y - S // 2, HI, y + S // 2) for y in (EM * 5 // 16, MID, EM * 11 // 16)]),
    0xE712: ('More', lambda: [octagon(x, MID, S) for x in (EM * 5 // 16, MID, EM * 11 // 16)]),
    0xE70D: ('ChevronDown', lambda: [polyline([(LO, EM * 11 // 16), (MID, EM * 5 // 16), (HI, EM * 11 // 16)], S)]),
    0xE70E: ('ChevronUp', lambda: [polyline([(LO, EM * 5 // 16), (MID, EM * 11 // 16), (HI, EM * 5 // 16)], S)]),
    0xE76B: ('ChevronLeft', lambda: [polyline([(EM * 11 // 16, HI), (EM * 5 // 16, MID), (EM * 11 // 16, LO)], S)]),
    0xE76C: ('ChevronRight', lambda: [polyline([(EM * 5 // 16, HI), (EM * 11 // 16, MID), (EM * 5 // 16, LO)], S)]),
    0xE72B: ('Back', lambda: [rect(LO + S, MID - S // 2, HI, MID + S // 2),
                              polyline([(MID, HI - S), (LO + S // 2, MID), (MID, LO + S)], S)]),
    0xE72A: ('Forward', lambda: [rect(LO, MID - S // 2, HI - S, MID + S // 2),
                                 polyline([(MID, HI - S), (HI - S // 2, MID), (MID, LO + S)], S)]),
    0xE73E: ('CheckMark', lambda: [polyline([(LO, MID), (EM * 13 // 32, EM * 9 // 32), (HI, EM * 3 // 4)], S)]),
    0xE8FB: ('Accept', lambda: [polyline([(LO, MID), (EM * 13 // 32, EM * 9 // 32), (HI, EM * 3 // 4)], S)]),
    0xE10C: ('MoreLegacy', lambda: [octagon(x, MID, S) for x in (EM * 5 // 16, MID, EM * 11 // 16)]),
    # the XAML scroll bar's arrows: left, right, up, down
    0xE0E2: ('ChevronLeftSmall', lambda: [small_chevron(-1, 0)]),
    0xE0E3: ('ChevronRightSmall', lambda: [small_chevron(1, 0)]),
    0xE0E4: ('ChevronUpSmall', lambda: [small_chevron(0, 1)]),
    0xE0E5: ('ChevronDownSmall', lambda: [small_chevron(0, -1)]),
    # the scroll bar's and the flip view's solid arrows: left, right, up, down
    0xEDD9: ('CaretLeftSolid8', lambda: [caret(-1, 0)]),
    0xEDDA: ('CaretRightSolid8', lambda: [caret(1, 0)]),
    0xEDDB: ('CaretUpSolid8', lambda: [caret(0, 1)]),
    0xEDDC: ('CaretDownSolid8', lambda: [caret(0, -1)]),
}


# --------------------------------------------------------------------------
# The TrueType file
# --------------------------------------------------------------------------
def glyph_data(contours):
    """(glyf bytes, bounding box, point count) for simple-glyph contours"""
    if not contours:
        return b'', (0, 0, 0, 0), 0
    contours = [[(int(round(x)), int(round(y))) for x, y in c] for c in contours]
    pts = [p for c in contours for p in c]
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    box = (min(xs), min(ys), max(xs), max(ys))
    out = struct.pack('>hhhhh', len(contours), *box)
    end = -1
    for c in contours:
        end += len(c)
        out += struct.pack('>H', end)
    out += struct.pack('>H', 0)                       # no instructions
    out += bytes([0x01] * len(pts))                   # on-curve, 16-bit deltas
    px = py = 0
    dx, dy = b'', b''
    for x, y in pts:
        dx += struct.pack('>h', x - px)
        dy += struct.pack('>h', y - py)
        px, py = x, y
    out += dx + dy
    return out, box, len(pts)


def name_table():
    records = [(0, 'Generated for NovaOS (MIT License)'), (1, FAMILY), (2, 'Regular'), (3, FAMILY + ' 1.0'),
               (4, FAMILY), (5, 'Version 1.0'), (6, FAMILY.replace(' ', ''))]
    strings = b''
    recs = b''
    for nid, text in records:
        s = text.encode('utf-16-be')
        recs += struct.pack('>HHHHHH', 3, 1, 0x409, nid, len(s), len(strings))
        strings += s
    return struct.pack('>HHH', 0, len(records), 6 + 12 * len(records)) + recs + strings


def cmap_table(mapping):
    """format 4 for (3,1) and (0,3): one segment per code point, then 0xFFFF"""
    codes = sorted(mapping)
    segs = [(c, c, (mapping[c] - c) & 0xFFFF) for c in codes] + [(0xFFFF, 0xFFFF, 1)]
    n = len(segs)
    sr = 2 * 2 ** int(math.log2(n))
    body = struct.pack('>HHHH', n * 2, sr, int(math.log2(n)), n * 2 - sr)
    body += b''.join(struct.pack('>H', e) for _, e, _ in segs) + b'\0\0'
    body += b''.join(struct.pack('>H', s) for s, _, _ in segs)
    body += b''.join(struct.pack('>H', d) for _, _, d in segs)
    body += b'\0\0' * n                                # idRangeOffset
    sub = struct.pack('>HHH', 4, 6 + len(body), 0) + body
    return struct.pack('>HH', 0, 2) + struct.pack('>HHI', 0, 3, 20) + struct.pack('>HHI', 3, 1, 20) + sub


def checksum(data):
    data += b'\0' * (-len(data) % 4)
    return sum(struct.unpack('>%dI' % (len(data) // 4), data)) & 0xFFFFFFFF


def build():
    glyphs = [frame(EM // 8, 0, EM * 7 // 8, EM * 7 // 8, S)[0:2], []]   # .notdef (a box), space
    advances = [EM, EM // 2]
    mapping = {0x20: 1}
    for code in sorted(ICONS):
        mapping[code] = len(glyphs)
        glyphs.append(ICONS[code][1]())
        advances.append(EM)

    glyf, loca, boxes = b'', [], []
    max_pts = max_contours = 0
    for g in glyphs:
        data, box, npts = glyph_data(g)
        loca.append(len(glyf))
        glyf += data + b'\0' * (-len(data) % 4)
        boxes.append(box if g else None)
        max_pts, max_contours = max(max_pts, npts), max(max_contours, len(g))
    loca.append(len(glyf))
    drawn = [b for b in boxes if b]
    bbox = (min(b[0] for b in drawn), min(b[1] for b in drawn), max(b[2] for b in drawn), max(b[3] for b in drawn))
    n = len(glyphs)

    head = struct.pack('>IIIIHHqqhhhhHHhhh', 0x00010000, 0x00010000, 0, 0x5F0F3CF5, 0x000B, EM, 0, 0,
                       *bbox, 0, 8, 2, 1, 0)
    lsbs = [b[0] if b else 0 for b in boxes]
    rsbs = [advances[i] - boxes[i][2] for i in range(n) if boxes[i]]
    hhea = struct.pack('>IhhhHhhhhhhhhhhhH', 0x00010000, EM, 0, 0, max(advances), min(lsbs), min(rsbs),
                       max(b[2] for b in drawn), 1, 0, 0, 0, 0, 0, 0, 0, n)
    hmtx = b''.join(struct.pack('>Hh', advances[i], lsbs[i]) for i in range(n))
    maxp = struct.pack('>IHHHHHHHHHHHHHH', 0x00010000, n, max_pts, max_contours, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    codes = sorted(mapping)
    os2 = struct.pack('>HhHHH' + 'h' * 11, 4, EM, 400, 5, 0, EM // 2, EM // 2, 0, 0, EM // 2, EM // 2, 0, EM // 2,
                      S, EM // 2, 0)
    os2 += bytes(10)                                                  # PANOSE
    os2 += struct.pack('>IIII', 1, 0x10000000, 0, 0)                  # Basic Latin; Private Use Area (bit 60)
    os2 += b'NOVA' + struct.pack('>HHHhhhHHII', 0x40, codes[0], min(codes[-1], 0xFFFF), EM, 0, 0, EM, 0, 1, 0)
    os2 += struct.pack('>hhHHH', 0, 0, 0, 0x20, 0)
    post = struct.pack('>IIhhIIIII', 0x00030000, 0, -EM // 10, EM // 20, 0, 0, 0, 0, 0)
    tables = {
        b'OS/2': os2, b'cmap': cmap_table(mapping), b'glyf': glyf, b'head': head, b'hhea': hhea, b'hmtx': hmtx,
        b'loca': b''.join(struct.pack('>I', o) for o in loca), b'maxp': maxp, b'name': name_table(), b'post': post,
    }

    tags = sorted(tables)
    nt = len(tags)
    sr = 16 * 2 ** int(math.log2(nt))
    out = struct.pack('>IHHHH', 0x00010000, nt, sr, int(math.log2(nt)), nt * 16 - sr)
    offset = 12 + 16 * nt
    body = b''
    for t in tags:
        data = tables[t]
        out += t + struct.pack('>III', checksum(data), offset + len(body), len(data))
        body += data + b'\0' * (-len(data) % 4)
    font = bytearray(out + body)
    head_at = 12 + 16 * nt + sum(len(tables[t]) + (-len(tables[t]) % 4) for t in tags[:tags.index(b'head')])
    struct.pack_into('>I', font, head_at + 8, (0xB1B0AFBA - checksum(bytes(font))) & 0xFFFFFFFF)
    return bytes(font)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with open(sys.argv[1], 'wb') as f:
        f.write(build())
