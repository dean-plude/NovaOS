"""audiodg.exe's Bluetooth headsets (userland/programs/audiodg/headset.c and
sbc.c) with the test headset of the bluetooth boot (tools/btpeer.py), on the
host without a VM: this is the kernel's side, novasound.h's SOUND_HEADSET."""
from ctypes import (CDLL, CFUNCTYPE, POINTER, Structure, addressof, c_char, c_char_p, c_int16, c_ssize_t, c_ubyte, c_uint,
                    c_ulonglong, c_void_p, cast, memmove, sizeof, string_at)
from pathlib import Path
import math
import queue
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import btpeer                                              # noqa: E402

OPEN, TICK, NAME, PLAY, RECORD, RECORDED, HEADSETS, HEADSET = range(8)
CONNECT, OPEN_LINK, CLOSE_LINK, SEND, RECEIVE = range(5)
RFCOMM, SIGNAL, MEDIA, VOICE, LINKS = range(5)


class Card(Structure):
    _fields_ = [('id', c_uint), ('input', c_uint), ('rate', c_uint), ('channels', c_uint), ('at', c_ulonglong)]


class State(Structure):
    _fields_ = [('count', c_uint), ('louder', c_uint), ('quieter', c_uint), ('mute', c_uint), ('card', Card * 16)]


class Name(Structure):
    _fields_ = [('name', c_char * 96), ('key', c_char * 96)]


class Io(Structure):
    _fields_ = [('id', c_uint), ('frames', c_uint), ('at', c_ulonglong), ('buffer', c_ulonglong)]


class About(Structure):
    _fields_ = [('id', c_uint), ('kicks', c_uint), ('addr', c_ubyte * 6), ('channel', c_ubyte), ('stereo', c_ubyte), ('name', c_char * 64)]


class Headsets(Structure):
    _fields_ = [('count', c_uint), ('changes', c_uint), ('set', About * 7)]


class Ask(Structure):
    _fields_ = [('id', c_uint), ('op', c_uint), ('link', c_uint), ('value', c_uint), ('size', c_uint), ('open', c_uint),
                ('buffer', c_ulonglong)]


class Kernel:
    """One headset's links, and the headset"""

    def __init__(self):
        self.there, self.changes, self.lines = True, 1, []
        self.reset()

    def reset(self):
        self.out, self.open = queue.Queue(), set()
        self.hf = self.sink = None
        self.frames, self.voice, self.psm = [], b'', []

    def acl(self, _link, cid, data):                        # (the headset's answers: @cid is the link here)
        self.out.put((cid, data))

    def ctl(self, op, arg, p):
        if op == HEADSETS:
            end = time.time() + 1
            while self.changes == arg and time.time() < end:
                time.sleep(0.01)
            h = cast(p, POINTER(Headsets)).contents
            h.count, h.changes = int(self.there), self.changes
            h.set[0] = About(7, 0, (c_ubyte * 6)(2, 0, 0x41, 0x56, 0x4F, 0x4E), 1, 1, b'NovaOS Test Headset')
            return 0
        q = cast(p, POINTER(Ask)).contents
        if op != HEADSET or not self.there:
            return -1
        r = self.call(q)
        q.open = 0x80000000 | sum(1 << k for k in self.open)
        return r

    def call(self, q):
        if q.op == CONNECT:
            self.reset()
        elif q.op == OPEN_LINK:
            self.open.add(q.link)
            self.psm.append(q.value)
            if q.link == RFCOMM:
                self.hf = btpeer.HandsFree(self, None, RFCOMM)
            elif q.link == SIGNAL:
                self.sink = btpeer.Sink(self, None)
                self.sink.sig = SIGNAL
            q.size = 672
        elif q.op == CLOSE_LINK:
            self.open.discard(q.link)
        elif q.op == SEND:
            if q.link not in self.open:
                return -1
            data = string_at(q.buffer, q.size)
            if q.link == RFCOMM:
                self.hf.frame(data)
            elif q.link == SIGNAL:
                self.sink.signal(data)
            elif q.link == MEDIA:
                self.frames.append(data)
            else:                                           # (voice comes as fast as it goes)
                n = len(self.voice) // 2
                self.voice += data
                tone = [int(9000 * math.sin(2 * math.pi * 600 * (n + i) / 8000)) for i in range(len(data) // 2)]
                self.out.put((VOICE, struct.pack(f'<{len(tone)}h', *tone)))
        elif q.op == RECEIVE:
            try:
                link, data = self.out.get(timeout=q.value / 1000) if q.value else self.out.get_nowait()
                memmove(q.buffer, data, len(data))
                q.link, q.size = link, len(data)
            except queue.Empty:
                q.link, q.size = LINKS, 0
        return 0


def pitch(pcm, rate):
    """Zero crossings upwards, a second"""
    return sum(a < 0 <= b for a, b in zip(pcm, pcm[1:])) * rate / max(len(pcm), 1)


@unittest.skipUnless(shutil.which('gcc'), 'host GCC required')
class HeadsetTests(unittest.TestCase):
    def setUp(self):
        btpeer.log = lambda *_: None
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        so = str(Path(self.dir.name) / 'headset.so')
        audiodg = ROOT / 'userland/programs/audiodg'
        subprocess.run(['gcc', '-shared', '-fPIC', '-O1', '-g', '-std=gnu11', '-Wall', '-Wno-unused-function', f'-I{ROOT}/tests/host/headset',
                        '-idirafter', f'{ROOT}/userland/include', str(ROOT / 'tests/host/headset/mixer.c'), str(audiodg / 'headset.c'),
                        str(audiodg / 'sbc.c'), '-o', so, '-lpthread'], check=True)
        self.lib = CDLL(so)
        self.lib.card.restype, self.lib.card.argtypes = c_ssize_t, (c_uint, c_uint, c_void_p)
        self.lib.cards.argtypes = (c_void_p,)
        self.k = Kernel()
        self.keep = (CFUNCTYPE(c_ssize_t, c_uint, c_ulonglong, c_void_p)(self.k.ctl),
                     CFUNCTYPE(None, c_char_p)(lambda s: self.k.lines.append(s.decode())))
        self.lib.start(*self.keep)

    def cards(self):
        s = State()
        self.lib.cards(addressof(s))
        return {(self.name(c.id), c.input): (c.id, c.rate, c.at) for c in s.card[:s.count]}

    def name(self, card):
        n = Name()
        self.assertEqual(self.lib.card(NAME, card, addressof(n)), 0)
        self.assertTrue(n.key.startswith(b'BTH') and n.key.endswith(b'4e:4f:56:41:00:02'), n.key)
        return n.name.decode()

    def until(self, cond, seconds=8):
        end = time.time() + seconds
        while not cond():
            self.assertLess(time.time(), end, self.k.lines)
            time.sleep(0.01)

    def play(self, who, hz, seconds):
        """As the mixer does: 80 ms ahead of where the device is"""
        card, rate, write = self.cards()[who]
        done, end = 0, seconds * rate
        while done < end:
            at = self.cards()[who][2]
            write = max(write, at)
            n = min(at + rate * 80 // 1000 - write, 4096, end - done)
            if n > 0:
                pcm = (c_int16 * (2 * n))()
                for i in range(n):
                    pcm[2 * i] = pcm[2 * i + 1] = int(12000 * math.sin(2 * math.pi * hz * (done + i) / rate))
                io = Io(card, n, write, addressof(pcm))
                self.assertEqual(self.lib.card(PLAY, card, addressof(io)), 0)
                write, done = write + n, done + n
            time.sleep(0.01)

    def test_headset(self):
        stereo, voice = ('Headphones (NovaOS Test Headset)', 0), ('Headset (NovaOS Test Headset Hands-Free)', 0)
        mic = (voice[0], 1)
        self.until(lambda: len(self.cards()) == 3)
        self.assertEqual(list(self.cards()), [voice, mic, stereo])       # (the last output is the default)
        self.assertEqual(self.k.psm[:3], [0x19, 0x19, 3])
        self.assertTrue(any('A2DP sink SEID 1: SBC 48.0 kHz joint stereo' in x for x in self.k.lines), self.k.lines)
        self.assertTrue(any('service level connection up' in x for x in self.k.lines), self.k.lines)

        self.play(stereo, 440, 1)
        self.until(lambda: any('stream suspended' in x for x in self.k.lines))      # (two seconds of silence later)
        dec, pcm, data = btpeer.SbcDecoder(), [], b''.join(f[13:] for f in self.k.frames)
        while data:
            n, out = dec.frame(data)
            self.assertTrue(n)
            pcm, data = pcm + out, data[n:]
        left = pcm[::2]
        loud = [i for i, v in enumerate(left) if abs(v) > 1000]
        tone = left[loud[0]:loud[-1]]
        self.assertGreater(len(tone), 44000)
        self.assertAlmostEqual(pitch(tone, 48000), 440, delta=8)
        self.assertEqual([f[0] for f in self.k.frames[:1]], [0x80])

        self.play(voice, 330, 1)
        self.assertIn(VOICE, self.k.open)
        pcm = struct.unpack(f'<{len(self.k.voice) // 2}h', self.k.voice)
        loud = [i for i, v in enumerate(pcm) if abs(v) > 1000]
        self.assertAlmostEqual(pitch(pcm[loud[0]:loud[-1]], 8000), 330, delta=8)

        card = self.cards()[mic][0]
        self.assertEqual(self.lib.card(RECORD, card, 1), 0)
        heard, buf, end = [], (c_int16 * 4096)(), time.time() + 1
        while time.time() < end:
            io = Io(card, 4096, 0, addressof(buf))
            n = self.lib.card(RECORDED, card, addressof(io))
            heard += buf[:n]
            time.sleep(0.01)
        self.assertEqual(self.lib.card(RECORD, card, None), 0)
        self.assertGreater(len(heard), 6500)
        self.assertAlmostEqual(pitch(heard, 8000), 600, delta=15)

        self.k.open.discard(RFCOMM)                                     # its link drops: gone, and tried again in 10 s
        self.until(lambda: not self.cards())
        self.k.there, self.k.changes = False, 2                         # its services are switched off
        time.sleep(0.5)
        self.assertEqual(self.cards(), {})


if __name__ == '__main__':
    unittest.main()
