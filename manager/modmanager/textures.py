"""The textures of a .tpr: read, decoded to pixels, and written back.

The block encoders (from _to565 on) are the Blender plugin's, so both write the same textures: opaque ones DXT1,
with alpha DXT5, normal maps DXT5 with X in the alpha block (the game's shader does not normalise them)."""
import os
import struct
from concurrent.futures import ThreadPoolExecutor

import numpy as np

DXT1, DXT3, DXT5, ARGB = 18, 19, 20, 6
NAMES = {DXT1: 'DXT1', DXT3: 'DXT3', DXT5: 'DXT5', ARGB: '8888', 2: 'L8', 10: '88'}
NORMAL_SWIZZLE = 0x1116     # descriptor word +0x1C: r from alpha, g, b, a = 0
# what the layers of a material are, by its shader (xenos_shaders.h)
ROLES = {0x0C: ('Colour', 'Reflection'), 0x34: ('Colour', 'Lightmap', 'Normal'), 0x38: ('Colour', 'Reflection', 'Normal'),
         0x3C: ('Colour', 'Lightmap', 'Normal', 'Shine mask'), 0x40: ('Colour', 'Reflection', 'Normal', 'Shine mask'),
         0x20: ('Colour', 'Shine mask'), 0x28: ('Colour', 'Shine mask'), 0x22: ('Colour', 'Detail')}
SIZES = [1 << k for k in range(2, 12)]


def _tiled(x, y, width, log):
    """XGAddress2DTiledOffset, in texels or blocks (xpr2.c)"""
    a = (width + 31) & ~31
    macro = ((x >> 5) + (y >> 5) * (a >> 5)) << (log + 7)
    micro = ((x & 7) + ((y & 6) << 2)) << log
    off = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << (3 + log)) + ((y & 1) << 4)
    return (((off & ~511) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) + ((((y & 8) >> 2) + (x >> 3)) & 3) * 64) >> log


class Texture:
    """one TX2D record"""

    def __init__(self, b, at):
        w = struct.unpack_from('>10I', b, at)
        self.at = at
        self.tiled, self.pitch = w[4] >> 31, ((w[4] >> 22) & 0x1FF) * 32
        self.format, self.addr = w[5] & 0x3F, w[5] & 0xFFFFF000
        self.w, self.h = (w[6] & 0x1FFF) + 1, ((w[6] >> 13) & 0x1FFF) + 1
        self.swizzle = w[7] >> 1 & 0xFFF
        self.uses = []      # [(object, mesh, role)]
        self.extra = None   # what else needs it: 'Dirt', 'Bruises', 'Wet specular', 'Animation'
        self.drawn = set()  # how its meshes draw its alpha: 'solid', 'see', 'cut'

    @property
    def role(self):
        rs = list(dict.fromkeys(u[2] for u in self.uses))
        return 'Normal' if 'Normal' in rs or self.swizzle == NORMAL_SWIZZLE >> 1 & 0xFFF else rs[0] if rs else self.extra or 'Not used'

    @property
    def unused(self):
        """nothing needs it (a normal map stays a 'Normal' without a part that wears it)"""
        return not self.uses and not self.extra

    @property
    def removed(self):
        """it was removed: its number stays, so that the others keep theirs, and only a tiny empty picture is left"""
        return self.w == self.h == 4 and not self.uses and not self.extra

    @property
    def see_through(self):
        """its alpha is transparency on the model (elsewhere it is the strength of a shine, or not looked at)"""
        return self.role in ('Colour', 'Not used', 'Dirt', 'Bruises', 'Animation') and self.drawn != {'solid'}

    @property
    def can_edit(self):
        return self.format in (DXT1, DXT3, DXT5, ARGB) and not (self.format == ARGB and self.swizzle == 0x1690 >> 1)

    def cells(self):
        """(bytes per cell, the file offset of every cell in reading order)"""
        dxt = self.format in (DXT1, DXT3, DXT5)
        n = {DXT1: 8, DXT3: 16, DXT5: 16, ARGB: 4, 2: 1, 10: 2}[self.format]
        w, h = ((self.w + 3) // 4, (self.h + 3) // 4) if dxt else (self.w, self.h)
        pitch = max(self.pitch // 4 if dxt else self.pitch, (w + 31) & ~31)
        y, x = np.mgrid[0:h, 0:w]
        i = _tiled(x, y, pitch, n.bit_length() - 1) if self.tiled else y * pitch + x
        return n, (i.ravel() * n + self.addr)


class Tpr:
    def __init__(self, data):
        self.b = bytearray(data)
        b = self.b
        if b[:4] != b'XPR2':
            raise ValueError('this is not a DOA4 model file')
        self.data = 0xC + self.be(4)
        self.textures, geo, self.buffers, self.layouts = [], None, {b'VBUF': [], b'IBUF': []}, {}
        for i in range(self.be(0xC)):
            e = 0x10 + 16 * i
            o = 0xC + self.be(e + 4)
            if b[e:e + 4] == b'TX2D':
                self.textures.append(Texture(b, o))
            elif bytes(b[e:e + 4]) in self.buffers:
                self.buffers[bytes(b[e:e + 4])].append(o)
            elif b[e:e + 4] == b'USER' and b[o:o + 7] == b'MdlGeo\0' and b[o + 8] == 0xFF:
                geo = o
        self.geo = geo
        if geo is not None:
            for o, obj in enumerate(self.kids(geo)):
                for m, ms in enumerate(self.kids(obj)):
                    sh, at = self.be(ms + 0x30), ms + self.be(ms + 0x1C)
                    for k in range(min(self.be(ms + 0x18), 8)):
                        t = self.be(at + 0x40 * k + 8)
                        if t < len(self.textures):
                            names = ROLES.get(sh, ('Colour',))
                            if k == 0:
                                self.textures[t].drawn.add('solid' if not self.be(ms + 0x50) else 'cut' if self.be(ms + 0x60) else 'see')
                            self.textures[t].uses.append((o, m, names[k] if k < len(names) else 'Layer %d' % (k + 1)))
                            if k == 0 and self.be(at + 0x3C) >> 24 == 0xF1:
                                for x in self.textures[t + 1:t + (self.be(at + 0x3C) >> 16 & 0xFF)]:
                                    x.extra = 'Animation'
            import dirt
            for r in dirt.own_list(b).values():
                for t, name in zip(r, ('Dirt', 'Bruises', 'Wet specular')):
                    if t is not None and t < len(self.textures):
                        self.textures[t].extra = name

    def be(self, o):
        return struct.unpack_from('>I', self.b, o)[0]

    def kids(self, c):
        t = c + self.be(c + 0x20)
        return [c + self.be(t + 4 * k) for k in range(self.be(c + 0x14))]

    def mesh(self, o, m):
        """mesh m of part o: (its record, its vertices' declaration, the triangles: (n, 3) numbers of vertices)"""
        obj = self.kids(self.geo)[o]
        ms = self.kids(obj)[m]
        g = self.kids(obj + self.be(obj + 0x28))[self.be(ms + 8)]
        at = self.data + (self.be(self.buffers[b'IBUF'][self.be(g + 8)] + 0xC) & ~3)
        ix = np.frombuffer(self.b, '>u2', self.be(ms + 0x14), at + 2 * self.be(ms + 0x10)).astype(int)
        n = np.arange(max(0, len(ix) - 2))
        tri = np.stack([ix[n], ix[n + 1], ix[n + 2]], 1)        # strips, 0xFFFF starts a new one
        return ms, g, tri[(tri < self.be(g + 0x14)).all(1) & (tri[:, 0] != tri[:, 1]) & (tri[:, 1] != tri[:, 2]) & (tri[:, 0] != tri[:, 2])]

    def column(self, g, usage, index=0):
        """one element of all vertices: 0 the place (x, y, z), 5 the UVs of a set (u, v); None when they have no such element"""
        stride, at = 0, None
        for e in range(g + 0x30, g + 0x30 + 12 * 16, 12):
            if struct.unpack_from('>H', self.b, e)[0] == 0xFF:
                break
            off, kind = struct.unpack_from('>HI', self.b, e + 2)
            stride = max(stride, off + {0x2A23B9: 12, 0x2C23A5: 8, 0x1A23A6: 16, 0x1A2360: 8}.get(kind, 4))
            if self.b[e + 9] == usage and self.b[e + 10] == index:
                at = off, kind
        if at is None or at[1] not in (0x2A23B9, 0x2C23A5, 0x2C235F):
            return None
        n, dtype = {0x2A23B9: (3, '>f4'), 0x2C23A5: (2, '>f4'), 0x2C235F: (2, '>f2')}[at[1]]
        start = self.data + (self.be(self.buffers[b'VBUF'][self.be(g + self.be(g))] + 0xC) & ~3) + at[0]
        return np.ndarray((self.be(g + 0x14), n), dtype, self.b, start, (stride, np.dtype(dtype).itemsize)).astype(np.float32)

    def layout(self, i, skip=()):
        """the UV layout of texture i: the edges of all triangles that wear it, (n, 4) u, v, u, v from 0 to 1 over the picture.
        skip: parts of the model that are left out when other parts wear it too"""
        key = i, tuple(sorted(skip))
        if key in self.layouts:
            return self.layouts[key]
        out, uses = [], sorted({u[:2] for u in self.textures[i].uses})
        for o, m in [u for u in uses if u[0] not in skip] or uses:
            try:
                ms, g, tri = self.mesh(o, m)
                at, sets = ms + self.be(ms + 0x1C), self.be(g + 0x18)
                for k in range(min(self.be(ms + 0x18), 8)):
                    if self.be(at + 0x40 * k + 8) != i or (self.be(at + 0x40 * k + 4) == 5 and k >= sets):
                        continue            # a reflection moves with the view: it has no layout, unless it has UVs of its own
                    uv = self.column(g, 5, min(k, sets - 1)) if sets else None
                    if uv is not None and len(tri):
                        t = uv[tri]
                        t = t[np.isfinite(t).all((1, 2))]
                        out.append(t - np.floor(t.mean(1, keepdims=True) + 1e-4))       # pictures repeat: all of it onto the first one
            except (IndexError, ValueError, struct.error):
                continue
        e = np.zeros((0, 4), np.float32)
        if out:
            t = np.concatenate(out)
            e = np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]).reshape(-1, 4)
            back = (e[:, 0] > e[:, 2]) | ((e[:, 0] == e[:, 2]) & (e[:, 1] > e[:, 3]))
            e[back] = e[back][:, [2, 3, 0, 1]]
            e = np.unique(np.round(e, 5), axis=0)
        self.layouts[key] = e
        return e

    def raw(self, t):
        n, at = t.cells()
        d = np.frombuffer(self.b, np.uint8)
        at = at + self.data
        if len(at) and at.max() + n > len(d):
            raise ValueError('the file is damaged: a texture is cut off')
        return d[at[:, None] + np.arange(n)]

    def decode(self, i):
        """the picture (h, w, 4) uint8 as the game's shader sees it"""
        t = self.textures[i]
        c = self.raw(t)
        if t.format == ARGB:
            return c[:, [1, 2, 3, 0]].reshape(t.h, t.w, 4)
        if t.format == 2:
            return np.concatenate([c.repeat(3, 1), np.full_like(c, 255)], 1).reshape(t.h, t.w, 4)
        if t.format == 10:
            return c[:, [0, 0, 0, 1]].reshape(t.h, t.w, 4)
        c = c.reshape(-1, 2)[:, ::-1].reshape(len(c), -1)       # big-endian halves
        px = np.empty((len(c), 16, 4), np.uint8)
        px[:, :, :3], holes = decode_color(c[:, -8:], t.format == DXT1)
        px[:, :, 3] = np.where(holes, 0, 255)
        if t.format == DXT5:
            px[:, :, 3] = decode_alpha(c[:, :8])
        elif t.format == DXT3:
            px[:, :, 3] = np.stack([c[:, :8] & 15, c[:, :8] >> 4], -1).reshape(-1, 16) * 17
        if t.swizzle != 0x688:
            six = np.concatenate([px, np.zeros_like(px[:, :, :1]), np.full_like(px[:, :, :1], 255)], -1)
            px = six[:, :, [min(5, t.swizzle >> 3 * k & 7) for k in range(4)]]
        bw, bh = (t.w + 3) // 4, (t.h + 3) // 4
        return px.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:t.h, :t.w].copy()

    def saved_as(self, i, rgba):
        """the format that keeps all of the picture rgba as texture i. DXT1 only holds solid texels and black holes"""
        t = self.textures[i]
        if t.role == 'Normal' or t.format not in (DXT1, ARGB):
            return DXT5
        a = rgba[..., 3]
        if (a == 255).all() or t.format == DXT1 and ((a == 0) | (a == 255)).all() and not rgba[a == 0].any():
            return DXT1
        return DXT5

    def replace(self, i, rgba):
        """a new picture for texture i. The same size: only the blocks that changed are written again, the rest
        stays as it is bit for bit. Another size or format: into new space at the end of the file"""
        t = self.textures[i]
        if not t.can_edit:
            raise ValueError('this kind of texture (%s) cannot be saved' % NAMES.get(t.format, t.format))
        h, w = rgba.shape[:2]
        same = (h, w) == (t.h, t.w)
        old = self.decode(i) if same else None
        if same and np.array_equal(old, rgba):
            return False
        normal = t.role == 'Normal'
        fmt, swz = self.saved_as(i, rgba), NORMAL_SWIZZLE if normal else 0xD10
        keep = same and fmt == t.format and (swz >> 1 & 0xFFF) == t.swizzle and t.tiled
        new = blocks(rgba)
        only = np.nonzero((new != blocks(old)).any((1, 2)))[0] if keep else np.arange(len(new))
        if normal:
            fixed = np.clip(np.rint(_repair_normals(rgba / 255.0) * 255), 0, 255).astype(np.uint8)
            new = blocks(fixed)
        got = encode(new[only], fmt, normal)
        shared = any(o is not t and o.addr == t.addr for o in self.textures)
        if not keep or shared:
            if keep:            # the blocks that stay, for the copy
                full = self.raw(t).reshape(-1, 2)[:, ::-1].reshape(len(new), -1).copy()
                full[only] = got
                only, got = np.arange(len(new)), full
            self.describe(t, w, h, fmt, swz)
        # the mipmaps still have the old picture, in the old format: the game shall not use them.
        # The same words as in the Blender plugin's textures
        struct.pack_into('>2I', self.b, t.at + 0x20, 0, 0x200)
        n, at = t.cells()
        at = at[only] + self.data
        np.frombuffer(self.b, np.uint8)[at[:, None] + np.arange(n)] = got.reshape(-1, 2)[:, ::-1].reshape(len(got), n)
        return True

    def fit_own(self):
        """the model's own dirt and bruises have to be as big as the color texture they lie on, or doa4mods does not use them"""
        import dirt
        from PIL import Image
        for c, (*over, _) in dirt.own_list(self.b).items():
            for i in over:
                if i is not None and max(c, i) < len(self.textures) and (self.textures[i].w, self.textures[i].h) != (self.textures[c].w, self.textures[c].h):
                    self.replace(i, np.asarray(Image.fromarray(self.decode(i)).resize((self.textures[c].w, self.textures[c].h), Image.LANCZOS)).copy())

    def describe(self, t, w, h, fmt, swz):
        """space at the end of the data and the record for it (as the Blender plugin writes them)"""
        size = self.be(8)
        n = 8 if fmt == DXT1 else 16
        t.w, t.h, t.format, t.swizzle, t.tiled = w, h, fmt, swz >> 1 & 0xFFF, 1
        t.pitch, t.addr = (w + 127) & ~127, (size + 0xFFF) & ~0xFFF
        room = max(int(t.cells()[1].max()) + n - t.addr, t.pitch // 4 * (((h + 3) // 4 + 31) & ~31) * n)
        end = (t.addr + room + 0xFFF) & ~0xFFF
        del self.b[self.data + size:]
        self.b += bytes(end - size)
        struct.pack_into('>I', self.b, 8, end)
        self.b += bytes(-len(self.b) & 0x7FF)
        struct.pack_into('>4I', self.b, t.at + 0x10, 0x80000002 | t.pitch // 32 << 22, t.addr | 0x40 | fmt,
                         (h - 1) << 13 | (w - 1), swz)


def decode_color(c, dxt1):
    """(N, 8) -> (N, 16, 3) colours, (N, 16) which texels are holes"""
    c0, c1 = c[:, 0].astype(np.int32) | c[:, 1].astype(np.int32) << 8, c[:, 2].astype(np.int32) | c[:, 3].astype(np.int32) << 8

    def rgb(v):
        return np.stack([(v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
    e0, e1 = rgb(c0), rgb(c1)
    three = (c0 <= c1) & dxt1
    pal = np.stack([e0, e1, np.where(three[:, None], (e0 + e1) // 2, (2 * e0 + e1) // 3),
                    np.where(three[:, None], 0, (e0 + 2 * e1) // 3)], 1).astype(np.uint8)
    idx = (c[:, 4:8, None] >> np.array([0, 2, 4, 6], np.uint8) & 3).reshape(-1, 16)
    return pal[np.arange(len(c))[:, None], idx], three[:, None] & (idx == 3)


def picture(fmt, w, h, c):
    """DXT blocks in reading order -> (h, w, 4)"""
    px = np.empty((len(c), 16, 4), np.uint8)
    px[:, :, :3], holes = decode_color(c[:, -8:], fmt == DXT1)
    px[:, :, 3] = np.where(holes, 0, 255)
    if fmt == DXT5:
        px[:, :, 3] = decode_alpha(c[:, :8])
    elif fmt == DXT3:
        px[:, :, 3] = np.stack([c[:, :8] & 15, c[:, :8] >> 4], -1).reshape(-1, 16) * 17
    bw, bh = (w + 3) // 4, (h + 3) // 4
    return px.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:h, :w].copy()


def decode_alpha(c):
    a0, a1 = c[:, 0:1].astype(np.int32), c[:, 1:2].astype(np.int32)
    k = np.arange(8)
    eight = ((8 - k) * a0 + (k - 1) * a1) // 7
    six = np.where(k == 6, 0, np.where(k == 7, 255, ((6 - k) * a0 + (k - 1) * a1) // 5))
    pal = np.where(k == 0, a0, np.where(k == 1, a1, np.where(a0 > a1, eight, six))).astype(np.uint8)
    bits = sum(c[:, 2 + j].astype(np.int64) << 8 * j for j in range(6))
    return np.take_along_axis(pal, bits[:, None] >> 3 * np.arange(16) & 7, 1)


def blocks(rgba):
    """(h, w, 4) -> (N, 16, 4), the edge repeated up to whole blocks"""
    h, w = rgba.shape[:2]
    rgba = np.pad(rgba, ((0, -h & 3), (0, -w & 3), (0, 0)), mode='edge')
    h, w = rgba.shape[:2]
    return rgba.reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)


def encode(b, fmt, normal=False):
    """(N, 16, 4) uint8 -> the blocks' bytes; equal blocks once, on a few threads, little by little"""
    if not len(b):
        return np.zeros((0, 8 if fmt == DXT1 else 16), np.uint8)
    b = np.ascontiguousarray(b)
    one, back = np.unique(b.reshape(len(b), 64).view('V64').ravel(), return_index=True, return_inverse=True)[1:]
    b = b[one]
    with ThreadPoolExecutor(max(1, min(4, (os.cpu_count() or 2) // 2))) as ex:
        return np.concatenate(list(ex.map(lambda k: _encode(b[k:k + 4096] / 255.0, fmt, normal), range(0, len(b), 4096))))[np.ravel(back)]


def _encode(b, fmt, normal):
    if normal:
        return _dxt5_normal_part(b[:, :, :3])
    out = _dxt_color_blocks(b[:, :, :3])
    if fmt != DXT1:
        return np.concatenate([_dxt5_alpha_blocks(b[:, :, 3]), out], 1)
    holes = b[:, :, 3] < 0.5
    has = holes.any(1)
    if has.any():
        out[has] = _dxt_color_blocks(b[has, :, :3], holes[has])
    return out


def _to565(c):
    q = np.clip(np.rint(c * [31, 63, 31]), 0, [31, 63, 31]).astype(np.uint32)
    return (q[..., 0] << 11) | (q[..., 1] << 5) | q[..., 2]


def _from565(v):
    v = v.astype(np.uint32)
    return np.stack([((v >> 11) & 31) / 31.0, ((v >> 5) & 63) / 63.0, (v & 31) / 31.0], -1)


def _dxt_color_blocks(rgb, holes=None):
    """rgb (N, 16, 3) -> (N, 8) uint8 DXT colour blocks, endpoints along each
    block's principal axis. holes (N, 16) selects DXT1's 3-colour mode with
    those texels transparent."""
    N = rgb.shape[0]
    mean = rgb.mean(1, keepdims=True)
    d = rgb - mean
    cov = np.einsum('nki,nkj->nij', d, d)
    # v3.90.19: the exact main axis (power iteration from grey is slow to find it when
    # red and green run opposite ways, as in normal maps)
    axis = np.linalg.eigh(cov)[1][:, :, 2] if N else np.zeros((0, 3))
    axis = np.where(axis.sum(1, keepdims=True) < 0, -axis, axis)
    t = np.einsum('nki,ni->nk', d, axis)
    c0 = _to565(np.clip(mean[:, 0] + axis * t.max(1, keepdims=True), 0, 1))
    c1 = _to565(np.clip(mean[:, 0] + axis * t.min(1, keepdims=True), 0, 1))
    four = holes is None
    if four:  # 4-colour mode needs c0 > c1
        c0, c1 = np.maximum(c0, c1), np.minimum(c0, c1)
        e0, e1 = _from565(c0), _from565(c1)
        pal = np.stack([e0, e1, (2 * e0 + e1) / 3, (e0 + 2 * e1) / 3], 1)
    else:  # 3-colour + transparent mode needs c0 <= c1
        c0, c1 = np.minimum(c0, c1), np.maximum(c0, c1)
        e0, e1 = _from565(c0), _from565(c1)
        pal = np.stack([e0, e1, (e0 + e1) / 2, np.zeros_like(e0)], 1)
    dist = ((rgb[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1)
    if four:
        idx = dist.argmin(-1).astype(np.uint32)
        # v3.90.19: two rounds of least-squares end colours, kept where better
        for _ in range(2 if N else 0):
            w = np.array([1.0, 0.0, 2 / 3, 1 / 3])[idx]
            aa, bb, ab = (w * w).sum(1), ((1 - w) ** 2).sum(1), (w * (1 - w)).sum(1)
            det = aa * bb - ab * ab
            ax = np.einsum('nk,nki->ni', w, rgb)
            bx = np.einsum('nk,nki->ni', 1 - w, rgb)
            dd = np.where(np.abs(det) < 1e-9, 1.0, det)[:, None]
            n0 = _to565(np.clip((bb[:, None] * ax - ab[:, None] * bx) / dd, 0, 1))
            n1 = _to565(np.clip((aa[:, None] * bx - ab[:, None] * ax) / dd, 0, 1))
            n0, n1 = np.maximum(n0, n1), np.minimum(n0, n1)
            f0, f1 = _from565(n0), _from565(n1)
            p2 = np.stack([f0, f1, (2 * f0 + f1) / 3, (f0 + 2 * f1) / 3], 1)
            d2 = ((rgb[:, :, None, :] - p2[:, None, :, :]) ** 2).sum(-1)
            better = (np.abs(det) >= 1e-9) & (d2.min(-1).sum(1) < dist.min(-1).sum(1))
            if not better.any():
                break
            c0, c1 = np.where(better, n0, c0), np.where(better, n1, c1)
            dist = np.where(better[:, None, None], d2, dist)
            idx = dist.argmin(-1).astype(np.uint32)
        idx[c0 == c1] = 0
    else:
        dist[:, :, 3] = np.inf
        idx = dist.argmin(-1).astype(np.uint32)
        idx[holes] = 3
    bits = (idx << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32)
    out = np.zeros((N, 8), np.uint8)
    out[:, 0] = c0 & 0xFF
    out[:, 1] = c0 >> 8
    out[:, 2] = c1 & 0xFF
    out[:, 3] = c1 >> 8
    for k in range(4):
        out[:, 4 + k] = (bits >> (8 * k)) & 0xFF
    return out


def _dxt5_alpha_blocks(a):
    """a (N, 16) -> (N, 8) DXT5 alpha blocks (8-value mode, a0 > a1)."""
    N = a.shape[0]
    a0 = np.clip(np.rint(a.max(1) * 255), 0, 255).astype(np.int64)
    a1 = np.clip(np.rint(a.min(1) * 255), 0, 255).astype(np.int64)
    flat = a0 == a1
    a1 = np.where(flat & (a0 == 255), 254, a1)
    a0 = np.where(flat & (a0 < 255), a0 + 1, a0)
    w = np.arange(8)
    pal = np.where(w == 0, a0[:, None], np.where(
        w == 1, a1[:, None], ((8 - w) * a0[:, None] + (w - 1) * a1[:, None]) / 7.0))
    idx = np.abs(a[:, :, None] * 255 - pal[:, None, :]).argmin(-1).astype(np.uint64)
    bits = (idx << (3 * np.arange(16, dtype=np.uint64))).sum(1)
    out = np.zeros((N, 8), np.uint8)
    out[:, 0] = a0
    out[:, 1] = a1
    for k in range(6):
        out[:, 2 + k] = ((bits >> np.uint64(8 * k)) & np.uint64(0xFF)).astype(np.uint8)
    return out


def _repair_normals(rgba, notes=None):
    """v3.90.22: a normal map as the game needs it. Shader 0x34 uses the texel
    as it is (no normalise), so its length goes into the shine: black texels
    (RGB lost under alpha 0) flash white, uneven lengths show as squares.
    Texels that point backwards are filled from around them, the steps a DXT
    source has at its 4 x 4 block edges are smoothed, every normal gets length
    1. rgba (H, W, 4) 0..1 -> the same shape."""
    v = np.asarray(rgba[..., :3], dtype=np.float32) * 2.0 - 1.0
    ln = np.linalg.norm(v, axis=-1)
    bad = v[..., 2] < 0.05
    holes = int(bad.sum())
    if holes == bad.size:
        return rgba
    if holes:
        grow = bad
        for _ in range(3):      # the darkened rim of a hole
            g = np.pad(grow, 1, mode='wrap')
            near = g[2:, 1:-1] | g[:-2, 1:-1] | g[1:-1, 2:] | g[1:-1, :-2]
            grow = grow | (near & (np.abs(ln - 1.0) > 0.08))
        bad = grow
    v /= np.maximum(ln, 1e-6)[..., None]
    if holes:
        w = (~bad).astype(np.float32)
        levels = [(v * w[..., None], w)]
        while max(levels[-1][1].shape) > 1:
            a, b = levels[-1]
            a = np.pad(a, ((0, a.shape[0] & 1), (0, a.shape[1] & 1), (0, 0)))
            b = np.pad(b, ((0, b.shape[0] & 1), (0, b.shape[1] & 1)))
            levels.append((a[::2, ::2] + a[1::2, ::2] + a[::2, 1::2] + a[1::2, 1::2],
                           b[::2, ::2] + b[1::2, ::2] + b[::2, 1::2] + b[1::2, 1::2]))
        f = levels[-1][0] / np.maximum(levels[-1][1], 1e-6)[..., None]
        for a, b in levels[-2::-1]:
            up = f.repeat(2, 0).repeat(2, 1)[:b.shape[0], :b.shape[1]]
            f = np.where(b[..., None] > 0, a / np.maximum(b, 1e-6)[..., None], up)
        v = f
    blocky = 0.0
    if min(v.shape[:2]) >= 16:
        st = [float(np.abs(np.diff(v[..., :2], axis=1))[:, k::4].mean()) for k in range(4)]
        blocky = st[3] / max(1e-6, sum(st[:3]) / 3.0)
    if blocky > 1.25:           # a DXT source: every 4th step stands out
        for ax in (1, 0):
            q = np.moveaxis(v, ax, 0).copy()
            n = q.shape[0] // 4
            e = np.arange(1, n) * 4
            p2, p1, p0, q0, q1, q2 = (q[e + k] for k in (-3, -2, -1, 0, 1, 2))
            d = q0 - p0 - ((p0 - p1) + (q1 - q0)) * 0.5      # the step minus the slope around it
            m = np.linalg.norm(d, axis=-1, keepdims=True)
            d = d * np.clip((0.40 - m) / 0.20, 0.0, 1.0)     # real edges stay
            for k, s in ((-2, 0.17), (-1, 0.33), (0, -0.33), (1, -0.17)):
                q[e + k] += d * s
            v = np.moveaxis(q, 0, ax)
    v = v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-6)
    if notes is not None:
        notes.append((holes, blocky))
    out = np.array(rgba, dtype=np.float64)
    out[..., :3] = v * 0.5 + 0.5
    return out


def _dxt5_normal_part(rgb):
    """v3.90.22: (N, 16, 3) normals -> (N, 16) DXT5 bytes with X in the alpha
    block (8 steps of 8 bits), Y in green and Z in red + blue; the texture
    descriptor puts them back in place (_NORMAL_SWIZZLE). The end colours are
    searched for the direction and the length (counts 16 times): the shader
    does not normalise, so a length error shows as a bright or dark square."""
    first_a = _dxt5_alpha_blocks(rgb[:, :, 0])
    out = np.empty((len(rgb), 16), np.uint8)
    out[:, :8] = first_a
    w4 = np.array([1.0, 0.0, 2 / 3, 1 / 3], dtype=np.float32)
    top = (63, 31)
    moves = [(0, a, 0, b) for a in range(-1, 2) for b in range(-1, 2) if a or b]
    moves += [(a, 0, b, 0) for a in range(-1, 2) for b in range(-1, 2) if a or b]
    for at in range(0, len(rgb), 16384):
        r = (rgb[at:at + 16384] * 2.0 - 1.0).astype(np.float32)
        ab = first_a[at:at + 16384].astype(np.int64)
        a0, a1 = ab[:, 0:1], ab[:, 1:2]
        k8 = np.arange(8)
        pal_x = np.where(k8 == 0, a0, np.where(k8 == 1, a1, ((8 - k8) * a0 + (k8 - 1) * a1) / 7.0))
        bits = sum(ab[:, 2 + k] << (8 * k) for k in range(6))
        xi = (bits[:, None] >> (3 * np.arange(16))) & 7
        x = (np.take_along_axis(pal_x, xi, 1) / 127.5 - 1.0).astype(np.float32)
        y, z = r[:, :, 1], r[:, :, 2]
        x2 = x * x
        xs = r[:, :, 0] * x - 1.0           # the part of (n . n' - 1) that X already gives
        # the line through the block's (y, z)
        lo, hi = y.min(1), y.max(1)
        zl = np.take_along_axis(z, y.argmin(1)[:, None], 1)[:, 0]
        zh = np.take_along_axis(z, y.argmax(1)[:, None], 1)[:, 0]
        q = lambda v, t: np.clip(np.rint((v * 0.5 + 0.5) * t), 0, t).astype(np.int16)
        e = np.stack([q(hi, 63), q(zh, 31), q(lo, 63), q(zl, 31)], 1)
        lim = np.array([63, 31, 63, 31], dtype=np.int16)

        def cost(t, rows, want_idx=False):
            f = t.astype(np.float32) / lim * 2 - 1
            py = f[:, 0:1] * w4 + f[:, 2:3] * (1 - w4)
            pz = f[:, 1:2] * w4 + f[:, 3:4] * (1 - w4)
            yy, zz, ss = y[rows], z[rows], xs[rows]
            d = (yy[:, :, None] - py[:, None]) ** 2 + (zz[:, :, None] - pz[:, None]) ** 2
            d += 16.0 * (ss[:, :, None] + yy[:, :, None] * py[:, None] + zz[:, :, None] * pz[:, None]) ** 2
            # v3.90.24: never longer than 1: the shine is a power of it (1.14 ** 15 = 7
            # times too bright) - cri01's skull had white dots on every sharp edge
            d += 400.0 * np.maximum(x2[rows][:, :, None] + (py * py + pz * pz)[:, None] - 1.01, 0.0) ** 2
            return d.argmin(-1) if want_idx else d.min(-1).sum(-1)

        act = np.arange(len(r))
        best = cost(e, act)
        for _round in range(8):
            hit = np.zeros(len(act), bool)
            for mv in moves:
                t = np.clip(e[act] + np.array(mv, dtype=np.int16), 0, lim)
                er = cost(t, act)
                ok = er < best[act] - 1e-6
                if ok.any():
                    e[act[ok]], best[act[ok]] = t[ok], er[ok]
                    hit |= ok
            act = act[hit]
            if not len(act):
                break
        c0 = e[:, 1].astype(np.int64) << 11 | e[:, 0].astype(np.int64) << 5 | e[:, 1]
        c1 = e[:, 3].astype(np.int64) << 11 | e[:, 2].astype(np.int64) << 5 | e[:, 3]
        swap = c0 < c1
        c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
        e = np.where(swap[:, None], e[:, [2, 3, 0, 1]], e)
        idx = cost(e, np.arange(len(r)), True).astype(np.uint32)
        idx[c0 == c1] = 0
        bits = (idx << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32)
        o = out[at:at + 16384]
        # v3.90.24: where it is still too long, the X step nearest to the right one that is not
        f = e.astype(np.float32) / lim * 2 - 1
        w_ = w4[idx]
        yz = (f[:, 0:1] * w_ + f[:, 2:3] * (1 - w_)) ** 2 + (f[:, 1:2] * w_ + f[:, 3:4] * (1 - w_)) ** 2
        bad = np.nonzero((x2 + yz > 1.02).any(1))[0]
        if len(bad):
            px = (pal_x[bad] / 127.5 - 1.0)[:, None, :]
            er = np.abs(px - r[bad, :, 0][:, :, None])
            er = er + 10.0 * np.maximum(px * px + yz[bad][:, :, None] - 1.02, 0.0)
            keep = x2[bad] + yz[bad] <= 1.02
            nx = np.where(keep, xi[bad], er.argmin(-1)).astype(np.int64)
            xb = (nx << (3 * np.arange(16))).sum(1)
            for k in range(6):
                o[bad, 2 + k] = (xb >> (8 * k)) & 0xFF
        for k, v in enumerate((c0 & 255, c0 >> 8, c1 & 255, c1 >> 8)):
            o[:, 8 + k] = v
        for k in range(4):
            o[:, 12 + k] = (bits >> (8 * k)) & 0xFF
    return out
