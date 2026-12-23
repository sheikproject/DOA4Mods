"""Reads .7z archives with Python's own lzma (Windows' tar has no LZMA). LZMA, LZMA2, BCJ, Delta,
BZip2, Deflate and stored files; what it cannot read raises Unsupported."""
import bz2
import lzma
import struct
import zlib


class Unsupported(Exception):
    pass


class _R:
    def __init__(self, b):
        self.b, self.p = b, 0

    def byte(self):
        self.p += 1
        return self.b[self.p - 1]

    def take(self, n):
        if n < 0 or self.p + n > len(self.b):
            raise Unsupported('damaged archive')
        self.p += n
        return self.b[self.p - n:self.p]

    def num(self):
        first, mask, v = self.byte(), 0x80, 0
        for i in range(8):
            if not first & mask:
                return v | (first & (mask - 1)) << (8 * i)
            v |= self.byte() << (8 * i)
            mask >>= 1
        return v

    def bits(self, n):
        out, c = [], 0
        for i in range(n):
            if i % 8 == 0:
                c = self.byte()
            out.append(bool(c & (0x80 >> (i % 8))))
        return out

    def defined(self, n):
        return [True] * n if self.byte() else self.bits(n)


def _digests(r, n):
    d = r.defined(n)
    return [struct.unpack('<I', r.take(4))[0] if x else None for x in d]


def _streams(r):
    pack_pos, packs, folders, subs = 0, [], [], None
    while True:
        t = r.num()
        if t == 0:
            break
        if t == 6:
            pack_pos, n = r.num(), r.num()
            while True:
                t = r.num()
                if t == 0:
                    break
                if t == 9:
                    packs = [r.num() for _ in range(n)]
                elif t == 10:
                    _digests(r, n)
        elif t == 7:
            if r.num() != 11:
                raise Unsupported('folders')
            n = r.num()
            if r.byte():
                raise Unsupported('external folders')
            for _ in range(n):
                coders = []
                for _ in range(r.num()):
                    f = r.byte()
                    cid, nin, nout = r.take(f & 15), 1, 1
                    if f & 16:
                        nin, nout = r.num(), r.num()
                    coders.append((cid, nin, nout, r.take(r.num()) if f & 32 else b''))
                if any(c[1] != 1 or c[2] != 1 for c in coders):
                    raise Unsupported('a compression mix (BCJ2)')
                binds = {}
                for _ in range(len(coders) - 1):
                    i, o = r.num(), r.num()
                    binds[i] = o
                folders.append(dict(coders=coders, binds=binds, crc=None))
            if r.num() != 12:
                raise Unsupported('sizes')
            for f in folders:
                f['sizes'] = [r.num() for _ in f['coders']]
            while True:
                t = r.num()
                if t == 0:
                    break
                if t == 10:
                    for f, d in zip(folders, _digests(r, n)):
                        f['crc'] = d
        elif t == 8:
            counts = [1] * len(folders)
            t = r.num()
            if t == 13:
                counts = [r.num() for _ in folders]
                t = r.num()
            sizes = []
            for f, c in zip(folders, counts):
                total = _size(f)
                for k in range(c):
                    s = total if k == c - 1 else (r.num() if t == 9 else 0)
                    sizes.append(s)
                    total -= s
            if t == 9:
                t = r.num()
            while t != 0:
                if t == 10:
                    _digests(r, sum(0 if c == 1 and f['crc'] is not None else c for f, c in zip(folders, counts)))
                t = r.num()
            subs = (counts, sizes)
    if subs is None:
        subs = ([1] * len(folders), [_size(f) for f in folders])
    return pack_pos, packs, folders, subs


def _size(f):
    used = set(f['binds'].values())
    return next(s for i, s in enumerate(f['sizes']) if i not in used)


def _unpack(f, data):
    n = len(f['coders'])
    i = next(k for k in range(n) if k not in f['binds'])  # the coder that reads the packed stream
    order = [i]
    while len(order) < n:
        order.append(next(a for a, b in f['binds'].items() if b == order[-1]))
    filters, out = [], data
    for i in order:
        cid, _, _, prop = f['coders'][i]
        size = f['sizes'][i]
        if cid == b'\x00':
            pass
        elif cid == b'\x03\x01\x01':
            d = prop[0]
            fl = dict(id=lzma.FILTER_LZMA1, dict_size=max(4096, struct.unpack('<I', prop[1:5])[0]), lc=d % 9,
                      lp=d // 9 % 5, pb=d // 45)
            out = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[fl]).decompress(out, size)
        elif cid == b'\x21':
            p = prop[0]
            dic = 0xFFFFFFFF if p == 40 else (2 | p & 1) << (p // 2 + 11)
            out = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[dict(id=lzma.FILTER_LZMA2, dict_size=dic)]).decompress(out, size)
        elif cid == b'\x04\x02\x02':
            out = bz2.decompress(out)
        elif cid == b'\x04\x01\x08':
            out = zlib.decompress(out, -15)
        elif cid in (b'\x03', b'\x03\x03\x01\x03'):
            fl = [dict(id=lzma.FILTER_DELTA, dist=prop[0] + 1) if cid == b'\x03' else dict(id=lzma.FILTER_X86),
                  dict(id=lzma.FILTER_LZMA2, preset=0)]
            enc = lzma.compress(out, lzma.FORMAT_RAW, filters=[fl[1]])
            out = lzma.decompress(enc, lzma.FORMAT_RAW, filters=fl)
        elif cid == b'\x06\xf1\x07\x01':
            raise Unsupported('a password')
        else:
            raise Unsupported('compression %s' % cid.hex())
        if len(out) != size:
            raise Unsupported('damaged archive')
    if f['crc'] is not None and zlib.crc32(out) != f['crc']:
        raise Unsupported('damaged archive (checksum)')
    return out


def read(path, limit=1 << 30):
    """{name: bytes} of the files"""
    with open(path, 'rb') as fh:
        b = fh.read()
    if b[:6] != b"7z\xbc\xaf'\x1c":
        raise Unsupported('not a 7z archive')
    off, size, crc = struct.unpack_from('<QQI', b, 12)
    head = b[32 + off:32 + off + size]
    if len(head) != size or zlib.crc32(head) != crc:
        raise Unsupported('damaged archive')
    r = _R(head)
    while True:
        t = r.num()
        if t == 1:
            break
        if t != 23:
            raise Unsupported('header')
        pos, packs, folders, _ = _streams(r)
        r = _R(_unpack(folders[0], b[32 + pos:32 + pos + packs[0]]))
    pos, packs, folders, (counts, sizes) = 0, [], [], ([], [])
    names, empty = [], []
    while True:
        t = r.num()
        if t == 0:
            break
        if t == 4:
            pos, packs, folders, (counts, sizes) = _streams(r)
        elif t == 5:
            n = r.num()
            empty = [False] * n
            while True:
                t = r.num()
                if t == 0:
                    break
                d = _R(r.take(r.num()))
                if t == 14:
                    empty = d.bits(n)
                elif t == 17:
                    if d.byte():
                        raise Unsupported('external names')
                    names = d.b[d.p:].decode('utf-16-le').split('\0')[:n]
        else:
            raise Unsupported('header')
    if sum(sizes) > limit:
        raise Unsupported('archive too big')
    blobs, at, k = [], 32 + pos, 0
    for f, c, p in zip(folders, counts, packs):
        data, o = _unpack(f, b[at:at + p]), 0
        at += p
        for _ in range(c):
            blobs.append(data[o:o + sizes[k]])
            o += sizes[k]
            k += 1
    it = iter(blobs)
    return {nm: next(it) for nm, e in zip(names, empty) if not e}
