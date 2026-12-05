"""tools/make_icon_font.py: the TrueType file it writes reads back the way a
font reader (dwrite's and gdi32's stb_truetype) reads it."""
import importlib.util
from pathlib import Path
import struct
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('make_icon_font', ROOT / 'tools/make_icon_font.py')
mif = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mif)


def tables(font):
    n = struct.unpack_from('>H', font, 4)[0]
    out = {}
    for i in range(n):
        tag, csum, off, length = struct.unpack_from('>4sIII', font, 12 + 16 * i)
        out[tag] = (csum, font[off:off + length])
    return out


def cmap_lookup(cmap, code):
    """the glyph format 4 subtable (3,1) maps @code to"""
    n = struct.unpack_from('>H', cmap, 2)[0]
    for i in range(n):
        pid, eid, off = struct.unpack_from('>HHI', cmap, 4 + 8 * i)
        if (pid, eid) == (3, 1):
            break
    else:
        raise AssertionError('no (3,1) subtable')
    fmt, _, _, segx2 = struct.unpack_from('>HHHH', cmap, off)
    assert fmt == 4
    segs = segx2 // 2
    base = off + 14
    ends = struct.unpack_from('>%dH' % segs, cmap, base)
    starts = struct.unpack_from('>%dH' % segs, cmap, base + segx2 + 2)
    deltas = struct.unpack_from('>%dH' % segs, cmap, base + 2 * segx2 + 2)
    ranges = struct.unpack_from('>%dH' % segs, cmap, base + 3 * segx2 + 2)
    for s, e, d, r in zip(starts, ends, deltas, ranges):
        if s <= code <= e:
            assert r == 0
            return (code + d) & 0xFFFF
    return 0


class IconFontTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.font = mif.build()
        cls.t = tables(cls.font)

    def test_checksums(self):
        for tag, (csum, data) in self.t.items():
            if tag == b'head':
                data = data[:8] + b'\0\0\0\0' + data[12:]
            self.assertEqual(csum, mif.checksum(data), tag)
        self.assertEqual(mif.checksum(self.font), 0xB1B0AFBA)

    def test_required_tables(self):
        for tag in (b'cmap', b'glyf', b'head', b'hhea', b'hmtx', b'loca', b'maxp', b'name', b'OS/2', b'post'):
            self.assertIn(tag, self.t)
        head = self.t[b'head'][1]
        self.assertEqual(struct.unpack_from('>I', head, 12)[0], 0x5F0F3CF5)
        self.assertEqual(struct.unpack_from('>H', head, 18)[0], mif.EM)
        self.assertEqual(len(self.t[b'OS/2'][1]), 96)

    def test_family_name(self):
        name = self.t[b'name'][1]
        count, storage = struct.unpack_from('>HH', name, 2)
        names = {}
        for i in range(count):
            _, _, _, nid, length, off = struct.unpack_from('>HHHHHH', name, 6 + 12 * i)
            names[nid] = name[storage + off:storage + off + length].decode('utf-16-be')
        self.assertEqual(names[1], 'Nova Icons')
        self.assertEqual(names[2], 'Regular')

    def test_window_buttons_map_to_drawn_glyphs(self):
        cmap = self.t[b'cmap'][1]
        loca = self.t[b'loca'][1]
        glyf = self.t[b'glyf'][1]
        nglyphs = struct.unpack_from('>H', self.t[b'maxp'][1], 4)[0]
        self.assertEqual(len(loca), 4 * (nglyphs + 1))
        seen = set()
        for code in [0xE921, 0xE922, 0xE923, 0xE8BB] + sorted(mif.ICONS):
            g = cmap_lookup(cmap, code)
            self.assertTrue(0 < g < nglyphs, hex(code))
            seen.add(g)
            a, b = struct.unpack_from('>II', loca, 4 * g)
            self.assertGreater(b, a, hex(code))
            contours, x0, y0, x1, y1 = struct.unpack_from('>hhhhh', glyf, a)
            self.assertGreater(contours, 0)
            self.assertTrue(0 <= x0 < x1 <= mif.EM and 0 <= y0 < y1 <= mif.EM, hex(code))
        self.assertEqual(len(seen), len(mif.ICONS))
        self.assertEqual(cmap_lookup(cmap, ord('A')), 0)

    def test_caption_buttons_fill_the_em(self):
        for code in (0xE922, 0xE923, 0xE8BB):
            box = mif.glyph_data(mif.ICONS[code][1]())[1]
            self.assertEqual(box, (0, 0, mif.EM, mif.EM), hex(code))

    def test_contours_wind_the_truetype_way(self):
        for code, (name, draw) in mif.ICONS.items():
            outline = draw()
            self.assertLess(mif.area(outline[0]), 0, name)      # the first contour is filled: clockwise
        holes = mif.frame(0, 0, 100, 100, 10)
        self.assertGreater(mif.area(holes[1]), 0)


if __name__ == '__main__':
    unittest.main()
