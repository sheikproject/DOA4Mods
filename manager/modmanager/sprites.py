"""The game's 2D sprites (.xpr packages), read from the user's own extracted files. Nothing
of the game is stored with the manager."""
import struct
from pathlib import Path

import numpy as np
from PIL import Image


def _tiled(w, h, pitch, log_bpp):
    """Xenos 2D tiling: the texel index of every (x, y), as an array"""
    y, x = np.mgrid[0:h, 0:w].astype(np.int64)
    aligned = (pitch + 31) & ~31
    macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7)
    micro = ((x & 7) + ((y & 6) << 2)) << log_bpp
    off = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4)
    return (((off & ~511) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) +
            (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log_bpp


class Package:
    """one XPR2 file; image(n) = its n-th sprite (RGBA)"""

    def __init__(self, path):
        self.b = b = Path(path).read_bytes()

        def be(o):
            return struct.unpack_from('>I', b, o)[0]
        if b[:4] != b'XPR2':
            raise ValueError('%s is not a sprite package' % path)
        start, tex = 0xC + be(4), []
        for i in range(be(0xC)):
            e = 0x10 + 16 * i
            if b[e:e + 4] != b'TX2D':
                continue
            r = 0xC + be(e + 4)
            w0, w1, w2 = be(r + 0x10), be(r + 0x14), be(r + 0x18)
            tex.append(dict(fmt=w1 & 0x3F, tiled=w0 >> 31, pitch=((w0 >> 22) & 0x1FF) * 32,
                            data=start + (w1 & 0xFFFFF000), w=(w2 & 0x1FFF) + 1, h=((w2 >> 13) & 0x1FFF) + 1))
        self.items, i = [], 0
        while i < len(tex):
            t = tex[i]
            n = tex[i + 1] if i + 1 < len(tex) else None
            pal = n if t['fmt'] == 2 and n and n['w'] == 256 and n['h'] == 1 and n['fmt'] == 6 else None
            self.items.append((t, pal))
            i += 2 if pal else 1
        self.cache = {}

    def _texels(self, t, bw, bh, pitch, size):
        log = {1: 0, 2: 1, 4: 2, 8: 3, 16: 4}[size]
        if t['tiled']:
            idx = _tiled(bw, bh, pitch, log)
        else:
            idx = np.arange(bh)[:, None] * pitch + np.arange(bw)
        raw = np.frombuffer(self.b, np.uint8, offset=min(t['data'], len(self.b)))
        need = (int(idx.max()) + 1) * size
        if len(raw) < need:
            raw = np.concatenate([raw, np.zeros(need - len(raw), np.uint8)])
        return raw[:len(raw) // size * size].reshape(-1, size)[idx]

    def image(self, n):
        if n in self.cache:
            return self.cache[n]
        t, pal = self.items[n]
        w, h = t['w'], t['h']
        pitch = max(t['pitch'], (w + 31) & ~31)
        if t['fmt'] == 2:
            px = self._texels(t, w, h, pitch, 1)[..., 0]
            if pal:
                p = self._texels(pal, 256, 1, max(pal['pitch'], 256), 4)[0][:, [1, 2, 3, 0]]
                im = Image.fromarray(p[px].astype(np.uint8), 'RGBA')
            else:
                im = Image.merge('RGBA', [Image.new('L', (w, h), 255)] * 3 + [Image.fromarray(px.copy(), 'L')])
        elif t['fmt'] == 6:
            im = Image.fromarray(self._texels(t, w, h, pitch, 4)[..., [1, 2, 3, 0]].copy(), 'RGBA')
        elif t['fmt'] in (18, 19, 20):
            bs = 8 if t['fmt'] == 18 else 16
            bw, bh = (w + 3) // 4, (h + 3) // 4
            d = self._texels(t, bw, bh, max(t['pitch'] // 4, (bw + 31) & ~31), bs)
            d = d.reshape(-1, 2)[:, ::-1].tobytes()
            im = Image.frombytes('RGBA', (bw * 4, bh * 4), d, 'bcn', {18: 1, 19: 2, 20: 3}[t['fmt']])
            im = im.crop((0, 0, w, h))
        else:
            im = Image.new('RGBA', (w, h))
        self.cache[n] = im
        return im

    def __len__(self):
        return len(self.items)
