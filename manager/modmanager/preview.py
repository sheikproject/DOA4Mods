"""The live model preview: doa4pc.exe --serve draws the costume off screen with the game's own
(translated) shaders and leaves every frame in shared memory; commands go to its stdin."""
import hashlib
import mmap
import os
import shutil
import struct
import subprocess
import tempfile
import time
from pathlib import Path

from PIL import Image

MAX = 1024
SIZE = 0x200 + 2 * MAX * MAX * 3


def ansi(p):
    s = str(p)
    return s.encode('mbcs', 'replace').decode('mbcs') == s


def plain_xex(p):
    """neither encrypted nor compressed with LZX (file format header 0x3FF)"""
    try:
        with open(p, 'rb') as f:
            b = f.read(0x3000)
        if b[:4] != b'XEX2':
            return False
        for i in range(struct.unpack_from('>I', b, 0x14)[0]):
            k, v = struct.unpack_from('>II', b, 0x18 + i * 8)
            if k == 0x3FF:
                enc, comp = struct.unpack_from('>HH', b, v + 4)
                return enc == 0 and comp <= 1
    except (OSError, struct.error):
        pass
    return False


class Preview:
    def __init__(self, exe, xex=None, data=None):
        self.exe, self.xex, self.data = exe, xex, data
        self.proc = self.mem = None
        self.seen, self.last = -1, None
        self.loads = 0
        self.asked = 0   # when the last model was asked for
        self.texs, self.px = 0, None   # textures sent, the memory they go through

    def set_xex(self, files):
        """the game's program, for cloth and hair (doa4pc looks whether it can read it)"""
        self.xex = next((p for p in files if p.is_file() and plain_xex(p) and ansi(p)), None)

    def available(self):
        return bool(self.exe and Path(self.exe).is_file())

    def start(self):
        if self.proc and self.proc.poll() is None:
            return True
        if not self.available():
            return False
        self.stop()
        name = 'doa4mm_%d_%d' % (os.getpid(), id(self) & 0xFFFF)
        self.mem = mmap.mmap(-1, SIZE, tagname=name)
        args = [str(self.exe)] + (['--xex', str(self.xex)] if self.xex else []) + \
            (['--data', str(self.data)] if self.data else []) + ['--serve', name]
        self.proc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                     creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        self.seen, self.loads, self.texs, self.last = -1, 0, 0, None
        return True

    def send(self, text):
        if not self.proc or self.proc.poll() is not None:
            return
        try:
            self.proc.stdin.write((text + '\n').encode('mbcs', 'replace'))
            self.proc.stdin.flush()
        except OSError:
            pass

    def load(self, tpr, cat='', tpr2='', cat2='', keep=False):
        """keep: the same model after a change, so the view stays where it is"""
        if self.start():
            tpr, cat, tpr2, cat2 = (self.near(p) for p in (tpr, cat, tpr2, cat2))
            self.loads += 1
            self.asked = time.time()
            self.send('load ' + '|'.join(str(x or '') for x in (tpr, cat, tpr2, cat2)) + '|keep' * keep)

    def stage(self, tpr, dat='', number=-1, keep=False):
        """a whole stage; number: what the game's own stage of this number draws, -1: everything in the file"""
        if self.start():
            self.loads += 1
            self.asked = time.time()
            self.send('stage %d|%s|%s' % (number, self.near(tpr), self.near(dat) or '') + '|keep' * keep)

    def tex_ready(self):
        """the last texture was taken: the next one can go"""
        return bool(self.proc and self.mem and struct.unpack_from('<i', self.mem, 24)[0] >= self.texs)

    def texture(self, part, index, rgba, box=None):
        """a changed picture (h, w, 4) for a texture of the model on show; box (x0, y0, x1, y1): only that part"""
        h, w = rgba.shape[:2]
        x0, y0, x1, y1 = box or (0, 0, w, h)
        d = rgba[y0:y1, x0:x1].tobytes()
        if not self.px or len(self.px[1]) < len(d):
            name = 'doa4mm_px_%d_%d_%d' % (os.getpid(), id(self) & 0xFFFF, self.texs)
            self.px = name, mmap.mmap(-1, max(len(d), 1 << 22), tagname=name)
        self.px[1][:len(d)] = d
        self.texs += 1
        self.send('tex %d %d %d %d %d %d %d %d %s' % (part, index, w, h, x0, y0, x1 - x0, y1 - y0, self.px[0]))

    @staticmethod
    def near(p):
        """doa4pc cannot open a path with letters this Windows has no code for: a copy then"""
        if not p or ansi(p):
            return p
        d = Path(tempfile.gettempdir()) / 'doa4mm_preview'
        d.mkdir(exist_ok=True)
        to = d / (hashlib.sha1(str(p).encode('utf-8', 'replace')).hexdigest()[:16] + Path(p).suffix)
        shutil.copyfile(p, to)
        return to

    def state(self):
        """'off' | 'loading' | 'shown' | the reason it failed"""
        if not self.proc or self.proc.poll() is not None:
            return 'off'
        st, done = struct.unpack_from('<2i', self.mem, 16)
        if done < self.loads or st == 1:
            if time.time() - self.asked > 20:   # stuck: the next start() is a fresh one
                self.proc.kill()
                self.proc.wait()
                self.loads = 0
            return 'loading'
        if st == 3:
            return self.mem[0x40:0x200].split(b'\0')[0].decode('mbcs', 'replace') or 'not a model'
        return 'shown' if st == 2 else 'off'

    def has(self):
        """(texture animations, taunt effects): what the costume on show has"""
        v = struct.unpack_from('<i', self.mem, 28)[0] if self.mem else 0
        return bool(v & 1), bool(v & 2)

    def frame(self):
        """the newest frame as an image, None when there is no new one"""
        if not self.proc or self.mem[:4] != b'D4PV':
            return None
        n, w, h = struct.unpack_from('<3i', self.mem, 4)
        if n == self.seen or n == 0:
            return None
        self.seen = n
        at = 0x200 + (n & 1) * MAX * MAX * 3
        d = self.mem[at:at + w * h * 3]
        if self.last == (w, d):         # nothing moved
            return None
        self.last = w, d
        return Image.frombuffer('RGB', (w, h), d, 'raw', 'RGB', 0, 1)

    def stop(self):
        if self.proc:
            try:
                self.proc.stdin.close()
                self.proc.wait(2)
            except (OSError, subprocess.TimeoutExpired):
                self.proc.kill()
        self.proc = None
        if self.mem:
            self.mem.close()
        self.mem = None
