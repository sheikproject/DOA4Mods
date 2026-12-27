"""Reads the costumes of Dead or Alive 2 Hard*Core (PlayStation 2, SLPS-25026) for doaimport.py. A costume is four files:
.psp (model), .tgs (pictures), .apv (shapes of face and hands), .dat (joints, movement of hair and cloth). Which part of the
model is which part of the body is only in the game's program: doa2hc_tables.py has it (made by tools/make_doa2hc_tables.py)."""
import struct

import numpy as np

import doaimport as D
import doa2hc_tables as TABLES

KINDS = 'psp', 'tgs', 'apv', 'dat'
MAGIC = b'HC2M', b'HC2C'
# where the joints are (SLPS_250.26 34BA00), in the order of doaimport.JOINTS
PLACES = {
    'zac': ((0, 0.2, -0.01), (0, 0.308, -0.025), (0, 0, 0), (0, -0.437, 0), (0.2743, 0, 0), (0.2743, 0, 0), (0.0761, -0.0168, -0.0257), (0, -0.437, 0), (0.154, 0.28, 0), (0.0286, 0.168, 0.1003)),
    'tin': ((0, 0.2, -0.0105), (0, 0.283, -0.0295), (0, 0, 0), (0, -0.443, 0), (0.2707, 0, 0), (0.2261, 0, 0), (0.0732, -0.0155, -0.0247), (0, -0.386, 0), (0.13, 0.225, -0.0288), (0.0297, 0.1134, 0.0683)),
    'jan': ((0, 0.25, 0), (0, 0.2921, -0.024), (0, 0, 0), (0, -0.462, 0), (0.288, 0, 0), (0.2606, 0, 0), (0.0761, -0.0168, -0.0257), (0, -0.412, 0), (0.154, 0.2208, -0.03), (0.031, 0.1167, 0.069)),
    'kte': ((0, 0.25, 0), (0, 0.3, -0.024), (0, 0, 0), (0, -0.447, 0), (0.315, 0, 0), (0.2745, 0, 0), (0.0768, -0.0168, -0.0257), (0, -0.427, 0), (0.154, 0.2331, -0.0217), (0.0329, 0.1399, 0.0773)),
    'ryu': ((0, 0.2074, 0.02), (0, 0.3026, -0.025), (0, 0, 0), (0, -0.437, 0), (0.3, 0, 0), (0.2486, 0, 0), (0.0761, -0.0168, -0.0257), (0, -0.437, 0), (0.154, 0.26, 0), (0.03, 0.1477, 0.08)),
    'kas': ((0, 0.18, 0.0049), (0, 0.2513, -0.03), (0, 0, 0), (0, -0.415, 0), (0.2306, 0, 0), (0.2306, 0, 0), (0.0732, -0.0155, -0.0247), (0, -0.415, 0), (0.1115, 0.24, -0.0228), (0.03, 0.149, 0.0683)),
    'gen': ((0, 0.1918, -0.01), (0, 0.275, -0.0341), (0, 0, 0), (0, -0.415, 0), (0.2156, 0, 0), (0.2156, 0, 0), (0.0712, -0.0098, -0.024), (0, -0.415, 0), (0.175, 0.2084, -0.01), (0.0321, 0.1367, 0.0888)),
    'hik': ((0, 0.2, -0.0105), (0, 0.283, -0.0295), (0, 0, 0), (0, -0.443, 0), (0.2707, 0, 0), (0.2261, 0, 0), (0.0732, -0.0155, -0.0247), (0, -0.386, 0), (0.13, 0.225, -0.0288), (0.029, 0.1124, 0.0684)),
    'sam': ((0, 0.2338, -0.006), (0, 0.269, -0.0339), (0, 0, 0), (0, -0.455, 0), (0.2743, 0, 0), (0.2743, 0, 0), (0.0802, -0.0173, -0.0271), (0, -0.455, 0), (0.2132, 0.25, -0.0185), (0.0317, 0.1734, 0.0926)),
    'bas': ((0, 0.2338, -0.006), (0, 0.269, -0.0339), (0, 0, 0), (0, -0.455, 0), (0.2743, 0, 0), (0.2743, 0, 0), (0.0802, -0.0173, -0.0271), (0, -0.455, 0), (0.2132, 0.25, -0.0185), (0.032, 0.1982, 0.11)),
    'lei': ((0, 0.1959, -0.01), (0, 0.2825, -0.01), (0, 0, 0), (0, -0.415, 0), (0.2156, 0, 0), (0.2156, 0, 0), (0.0712, -0.0098, -0.024), (0, -0.415, 0), (0.1172, 0.225, -0.0249), (0.0335, 0.1216, 0.0552)),
    'aya': ((0, 0.18, 0.0049), (0, 0.2513, -0.03), (0, 0, 0), (0, -0.43, 0), (0.2306, 0, 0), (0.2306, 0, 0), (0.0732, -0.0155, -0.0247), (0, -0.4, 0), (0.1115, 0.24, -0.0228), (0.0308, 0.1479, 0.0719)),
    'tng': ((0, 0.2051, -0.0061), (0, 0.2977, -0.0337), (0, 0, 0), (0, -0.4334, 0), (0.2543, 0, 0), (0.2743, 0, 0), (0.0899, -0.0169, -0.0271), (0, -0.4338, 0), (0.2832, 0.2787, -0.0599), (0.036, 0.1885, 0.0992)),
}
PLACES.update(bay=PLACES['sam'], wba=PLACES['bas'], lor=PLACES['hik'], mam=PLACES['hik'], yti=PLACES['hik'])


def joints(prefix):
    """{joint: place seen from the one before}; the left side mirrors the right one"""
    p = PLACES[prefix]
    r = dict(enumerate(p[:9]))
    r.update({j: (-p[i][0], *p[i][1:]) for j, i in ((9, 3), (10, 4), (11, 5), (12, 6), (13, 7), (14, 8))})
    r[17], r[21] = p[9], (-p[9][0], *p[9][1:])
    return r


def pack(name, psp, tgs, apv, dat):
    """the four files as the two that the converter takes"""
    def join(magic, *f):
        head = magic + name.encode().ljust(8, b'\0') + b''.join(struct.pack('<I', len(x)) for x in f)
        return head + b''.join(f)
    return join(MAGIC[0], psp, tgs), join(MAGIC[1], dat, apv)


def unpack(d):
    a, b = struct.unpack_from('<2I', d, 12)
    return d[4:12].rstrip(b'\0').decode(), d[20:20 + a], d[20 + a:20 + a + b]


def u32(d, o, n=None):
    v = struct.unpack_from('<%dI' % (n or 1), d, o)
    return v if n else v[0]


# ------------------------------------------------------------------ the pictures (the PlayStation 2 stores them scrambled)

BLOCK = np.array([[0, 1, 4, 5, 16, 17, 20, 21], [2, 3, 6, 7, 18, 19, 22, 23], [8, 9, 12, 13, 24, 25, 28, 29], [10, 11, 14, 15, 26, 27, 30, 31]])
C32 = np.array([[0, 1, 4, 5, 8, 9, 12, 13], [2, 3, 6, 7, 10, 11, 14, 15]])
C32 = np.concatenate([C32 + 16 * k for k in range(4)])
C8 = np.array([
    [0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54], [8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62],
    [33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23], [41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31],
    [96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86], [104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94],
    [65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119], [73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127]])
C8 = np.concatenate([C8, C8 + 128])


class Pictures:
    def __init__(self, d):
        at = u32(d, 0x30, u32(d, 8)) + (len(d),)
        self.d, self.palettes, self.all = d, {}, []
        for o, end in zip(at, at[1:]):
            tex0, regs = struct.unpack_from('<Q', d, o + 8)[0], {}
            for k in range(16, 0x80, 16):
                v, r = struct.unpack_from('<2Q', d, o + k)
                regs[r & 0xFF] = v
            to, size = regs.get(0x50, 0), regs.get(0x52, 0)
            if u32(d, o) == 0x00040002:
                p = np.frombuffer(d, np.uint8, 1024, o + 0x80).reshape(8, 4, 8, 4)[:, (0, 2, 1, 3)].reshape(256, 4)
                self.palettes[to >> 32 & 0x3FFF] = p
            elif tex0 >> 20 & 0x3F in (0x20, 0x28) and not tex0 >> 40:
                pass            # a smaller copy of the picture before it (kas10): it has no number of its own
            elif tex0 >> 26 & 15 or tex0 >> 30 & 15:        # (some files have extra ones of 1 x 1)
                self.all.append((o + 0x80, end, tex0, max(1, to >> 48 & 0x3F), to >> 56 & 0x3F, size & 0xFFF, size >> 32 & 0xFFF))

    def picture(self, i):
        o, end, tex0, wide, form, w, h = self.all[i]
        kind, tw, th = tex0 >> 20 & 0x3F, 1 << (tex0 >> 26 & 15), 1 << (tex0 >> 30 & 15)
        if kind == 0:
            w, h = w or tw, h or th
            p = np.frombuffer(self.d, np.uint8, w * h * 4, o).reshape(h, w, 4)
        elif kind == 0x13:
            if form == 0:
                y, x = np.mgrid[0:h, 0:w]
                at = ((y >> 5) * wide + (x >> 6)) * 2048 + BLOCK[y >> 3 & 3, x >> 3 & 7] * 64 + C32[y & 7, x & 7]
                v = np.zeros((int(at.max()) + 1, 4), np.uint8)
                v[at] = np.frombuffer(self.d, np.uint8, w * h * 4, o).reshape(h, w, 4)
                v = v.reshape(-1)
                y, x = np.mgrid[0:2 * h, 0:2 * w]
                at = ((y >> 6) * wide + (x >> 7)) * 8192 + BLOCK[y >> 4 & 3, x >> 4 & 7] * 256 + C8[y & 15, x & 15]
                n = v[np.minimum(at, len(v) - 1)]
            else:
                n = np.frombuffer(self.d, np.uint8, tw * th, o).reshape(th, tw)
            p = self.palettes[tex0 >> 37 & 0x3FFF][n]
        else:
            raise ValueError('a picture has an unknown format')
        p = p[:th, :tw].copy()
        p[..., 3] = np.minimum(255, p[..., 3].astype(int) * 255 // 128)
        return p


# ------------------------------------------------------------------ the model

class Part:
    pos = nrm = uv = own = None
    meshes = ()


def light(stored, rec, lit, picture):
    """17 numbers of a material as DOA2 Ultimate has them: colour, light around it, shine, glow, its size"""
    colour, around, shine, power = (1, 1, 1), (1, 1, 1), [v / 255 for v in stored] if lit else (0, 0, 0), 12
    if rec:                     # (light around, colour, 3 x tint, strength of the shine), its size, its colour; 128 of 255 is full light
        a, b, *tint, strong, power = rec[:7]
        colour = [min(2, 2 * b)] * 3
        around = [min(2, 2 * v) for v in tint]
        shine, power = [v * min(strong, 2) for v in rec[7:10]], power * 2.5
    # the PlayStation 2 multiplies the shine with the picture too, DOA4 adds it on top: picture = its middle colour
    shine = [v * p for v, p in zip(shine, picture)]
    return (*colour, 1, *around, 1, *shine, 1, 0, 0, 0, 0, power)


STILL = {('hik03', 1): 30}     # {part: picture} of a still copy of a moving piece (Helena's bow): only for the low detail body
# {(costume, part, material): the material whose light it has}. The skin of Leifang's face is stored with the shine of her dress
SAME_LIGHT = {('lei02', 1, 0): (4, 0), ('lei02', 1, 1): (4, 0)}
GLOW = {'zac02': {4}}         # the light of Zack's alien costume: only drawn while he taunts


class Model:
    def __init__(self, name, psp, tgs):
        self.name, d, self.tone = name, psp, {}
        _, table, _, n = u32(d, 0, 4)
        self.pictures = Pictures(tgs)
        self.textures = self.pictures.all
        at = [o + 0x10 for o in u32(d, table, n)]
        t = TABLES.COSTUMES[name]
        self.skip = set(t['skip']) - GLOW.get(name, set())
        self.shine = {(k, i): v for k, i, *v in t['shine']}
        self.parts, self.places = [], []        # places: {where a point is in the file: [its numbers]} of every part
        for k, (o, end) in enumerate(zip(at, at[1:] + [table])):
            self.part(d, k, o, end)
        # the materials the game changes; every other one of the model with the same shine follows, as in DOA3
        self.shine.update({(k, i): self.shine[v] for (who, k, i), v in SAME_LIGHT.items() if who == name})
        self.like, self.clear = {}, {t for p in self.parts for _, t, thin, *_ in p.raw if thin}
        for k, p in enumerate(self.parts):
            for *_, h, shine, _ in p.raw:
                if (k, h) in self.shine and (name, k, h) not in SAME_LIGHT:
                    self.like.setdefault(shine, self.shine[k, h])
        for k, p in enumerate(self.parts):
            p.meshes = [] if k in self.skip else self.meshes(k, p, p.raw)
            if (name, k) in STILL:
                p.still = STILL[name, k]

    def texture(self, i):
        p = self.pictures.picture(i)
        if i not in self.clear and p[..., 3].min() > 100:       # nothing draws it see-through, whatever it says (gen03's back)
            p[..., 3] = 255
        return p

    def middle(self, i):
        if i not in self.tone:
            p = self.texture(i).reshape(-1, 4).astype(float) if i is not None and i < len(self.textures) else np.full((1, 4), 255.)
            self.tone[i] = (p[:, :3] * p[:, 3:]).sum(0) / max(1, p[:, 3].sum()) / 255
        return self.tone[i]

    def part(self, d, k, o, end):
        p, rows, spots, raw, head, tex = Part(), [], {}, [], -1, None
        q = o + 0x10
        while q < end - 16 and any(d[q:q + 16]):
            if d[q + 3] & 0x80:
                head, tex, q = head + 1, struct.unpack_from('<i', d, q + 0x20)[0], q + 0x4C
            else:
                q += 0x1C
            buf, spot = [], []
            while True:
                v = u32(d, q)
                c = v >> 24 & 0x7F
                q += 4
                if c == 0x6C:
                    m = v >> 16 & 0xFF or 256
                    buf.append(d[q:q + 16 * m])
                    spot += range(q - o + 0x10, q - o + 0x10 + 16 * m, 16)
                    q += 16 * m
                elif c == 0x17:
                    break
                elif v and c not in (0x10, 0x11, 0x13):
                    raise ValueError('an unknown block in the model')
            q = q + 15 & ~15
            buf = b''.join(buf)
            f = np.frombuffer(buf, '<f4').reshape(-1, 4)
            w = np.frombuffer(buf, '<u4').reshape(-1, 4)
            lit, i, size = int(w[3, 3]) == 6, 4, int(w[0, 1])
            while i < size:
                n, kind = int(w[i, 0] & 0x7FFF), int(w[i, 1]) >> 15 & 0x7FF
                i += 1
                g, strip, first = f[i:i + 3 * n].reshape(n, 3, 4), [], len(rows)
                for j in range(n):
                    spots.setdefault(spot[i + 3 * j], []).append(first + j)
                    strip.append(first + j)
                    if w[i + 3 * j + 1 - 1, 1] & 1 and len(strip) > 1:       # the strip turns back to the point before
                        strip.append(strip[-2])
                rows += [(*x[0, :3], *x[1, :3], *x[2, :2]) for x in g]
                raw.append((strip, tex if tex is not None and tex >= 0 and kind & 0x10 else None, bool(kind & 0x40), head, tuple(f[3, :3]), lit))
                i += 3 * n
        v = np.array(rows, float).reshape(-1, 8)
        p.pos, p.nrm, p.uv = v[:, :3].copy(), v[:, 3:6].copy(), v[:, 6:8]
        p.raw = raw
        self.parts.append(p)
        self.places.append(spots)

    def meshes(self, k, p, raw):
        if self.name == 'kas08':        # a speed test of the developers (the pictures say so): black tubes around the arms
            raw = [x for x in raw if x[1] not in (7, 38)]
        out, last, twin, seen, p.turned = [], None, set(), {}, set()
        # some strips are in the model twice, the second time for their other side, but with the light of the first
        for i, (strip, tex, thin, *_) in enumerate(raw):
            v = sorted(set(strip) - {0xFFFF})
            key = tex, p.pos[v].round(4).tobytes()
            j = seen.setdefault(key, i)
            if j != i and j not in twin:
                w = sorted(set(raw[j][0]) - {0xFFFF})
                if (p.nrm[v] * p.nrm[w]).sum(1).min() > .9:
                    p.nrm[v] *= -1
                    p.turned |= set(v)
                    twin |= {i, j}
        for i, (strip, tex, thin, head, shine, lit) in enumerate(raw):
            key = tex, thin, head, i in twin
            if key == last:
                out[-1][0].extend([0xFFFF] + strip)
            else:
                out.append((list(strip), tex, thin, (head, 0, light(shine, self.shine.get((k, head)) or self.like.get(shine), lit, self.middle(tex)), (self.name, tex) in SURROUNDINGS)))
            last = key
        # hair and cloth that have their other side as triangles of its own are only seen from the front, the rest from both sides
        points, used = {}, [sorted(set(s) - {0xFFFF}) for s, *_ in out]
        name = [tuple(x) for x in np.round(p.pos, 4)]
        for v in {v for q in used for v in q}:
            points.setdefault(name[v], []).append(p.nrm[v])
        two = [np.mean([min(p.nrm[v] @ n for n in points[name[v]]) < -.5 for v in q]) > .5 if q else False for q in used]
        faces = [facing(s, p.pos, p.nrm) for s, *_ in out]
        for i, f in enumerate(faces):
            if two[i]:
                settle(*f, name)
        done = [(outward(s, *faces[i]), t, thin, not two[i], style) for i, (s, t, thin, style) in enumerate(out)]
        # see-through cloth: its inside is drawn before its outside, or the outside would hide it in patches
        for i in range(len(done) - 1):
            a, b = used[i], used[i + 1]
            if done[i][2] and done[i + 1][2] and two[i] and two[i + 1] and done[i][1] == done[i + 1][1] and {name[v] for v in a} == {name[v] for v in b}:
                if ((p.pos[a] - p.pos[a].mean(0)) * p.nrm[a]).sum() > 0 > ((p.pos[b] - p.pos[b].mean(0)) * p.nrm[b]).sum():
                    done[i], done[i + 1] = done[i + 1], done[i]
        return done


SURROUNDINGS = {('zac02', 4)}         # pictures of the surroundings, which the costume reflects (Zack's alien costume)


def mirrored(p, groups):
    """The second side of a scarf can be in the model the wrong way round, and the movement turns it: it takes the places of
    the first side. Its triangles are turned to face the right way there"""
    first = {v: w for g in groups for w in [x for x in g if x not in p.turned][:1] for v in g}
    for i, (strip, *more) in enumerate(p.meshes):
        t = np.array([x for x in D.triangles(strip) if p.turned.issuperset(x) and all(v in first for v in x)])
        if not len(t):
            continue
        to = np.vectorize(first.get)(t)
        rest, then = [np.cross(p.pos[x[:, 1]] - p.pos[x[:, 0]], p.pos[x[:, 2]] - p.pos[x[:, 0]]) for x in (t, to)]
        if (rest * then).sum() < 0:
            p.meshes[i] = (joined([x[::-1] for x in D.triangles(strip)]), *more)
            p.turned -= set(strip)          # once is enough


def joined(t):
    return [v for x in t for v in (*x, 0xFFFF)][:-1]


def facing(strip, pos, nrm):
    """(the triangles of a strip, which ones are real, does each one's front look the way its normals point, do they all agree)"""
    s = np.array(strip)
    t = np.stack([s[:-2], s[1:-1], s[2:]], 1) if len(s) > 2 else np.zeros((0, 3), int)
    good = (t != 0xFFFF).all(1) & (t[:, 0] != t[:, 1]) & (t[:, 1] != t[:, 2]) & (t[:, 0] != t[:, 2])
    p = np.where(good[:, None], t, 0)
    n = np.cross(pos[p[:, 1]] - pos[p[:, 0]], pos[p[:, 2]] - pos[p[:, 0]])
    each = (n[:, None] * nrm[p]).sum(2)
    return t, good, each.sum(1) >= 0, (each > 0).all(1) | (each < 0).all(1)


def settle(t, good, front, sure, name):
    """The lining of a skirt has the normals of the outside at its top. A triangle whose normals do not agree faces the same way
    as the one beside it"""
    edges, todo = {}, []
    for j in np.flatnonzero(good):
        a = [name[v] for v in t[j]]
        for k in range(3):
            edges.setdefault(frozenset((a[k], a[k - 2])), []).append((j, (a[k], a[k - 2])))
        if sure[j]:
            todo.append(j)
    for j in todo:                      # it grows
        a = [name[v] for v in t[j]]
        for k in range(3):
            for other, way in edges[frozenset((a[k], a[k - 2]))]:
                if not sure[other]:
                    front[other] = front[j] ^ (way == (a[k], a[k - 2]))
                    sure[other] = True
                    todo.append(other)


def outward(strip, t, good, front, _):
    """the same triangles, each with its front where its normals point (the PlayStation 2 does not care about that)"""
    out, last = [], None                # last: which way the next triangle of the run would face
    for i in np.flatnonzero(good):
        x = t[i].tolist()
        if last and last[0] == i - 1 and last[1] == front[i]:
            out.append(x[2])
        else:
            out += [0xFFFF] * bool(out) + ([] if front[i] else x[:1]) + x
        last = i, not front[i]
    return out or strip


# ------------------------------------------------------------------ joints, shapes, movement

class Body(D.Cat3):
    """what doaimport.Cat3 has for a costume of DOA3; the movement is rewritten in DOA2 Ultimate's way for doaimport.Swing3"""
    shine = 0

    def __init__(self, name, dat, apv, model):
        self.lying = True
        self.name, self.dat, self.apv, self.m = name, dat, apv, model
        t = TABLES.COSTUMES[name]
        self.main = {s: k for s, k in enumerate(t['body']) if k is not None}
        self.main.update(zip((17, 21), t['eyes']))
        self.twist, self.low, self.same, self.extra, self.copies, self.twists, self.commands, self.bone = [], {}, [], [], [], {}, {}, {}
        self.left, self.sleeves, self.pairs = 0, [], {}
        self.d, self.b = self.records()
        self.links = self.joint_records()
        self.turn()
        self.place()

    def joint_records(self):
        """[(part, a, b, places in a, places in b, points, {vertex: (point, share of b)})]"""
        d, out = self.dat, []
        for i in range(16):
            e = u32(d, 0x10 + 4 * i)
            if not e:
                break
            e += 0x10
            lists, turns, names = u32(d, e, 3)
            q, turns = lists + 0x10, turns + 0x10
            part, a, b = names & 0xFF, names >> 8 & 0xFF, names >> 16 & 0xFF
            f = np.frombuffer(d, '<f4', (q - turns) // 16 * 4, turns).reshape(-1, 4)
            turn, pivots, points = f[(1, 3, 5), :3].T.astype(float), f[6:10, :3].astype(float), f[10:]
            points = points[:len(points) // 2 * 2].reshape(-1, 2, 4)[..., :3].astype(float)
            at, use = 0, {}
            while u32(d, q):
                share, q = u32(d, q) / 16, q + 4
                while u32(d, q):
                    while u32(d, q):
                        for v in self.m.places[part].get(u32(d, q), ()):
                            use[v] = at, share
                        q += 4
                    q, at = q + 4, at + 1
                q += 4
            out.append((part, a, b, turn, pivots, points, use))
        return out

    def ends(self):
        return [(k, a, b, {}) for k, a, b, *_ in self.links + self.sleeves + [(q[-1][1], *q[1:3]) for q in self.sleeves]]

    def place(self):
        """the pieces between two joints: the game works their points out, the model only has room for them"""
        at, one = D.places(joints(self.name[:3])), np.eye(3)
        self.shares = []
        wing = {}                           # 17 - 22 are Tengu's wings here: how far each piece hangs from the one before
        for _, kind, o in D.Swing.read(self) if self.b else ():
            if kind == 7:
                f = np.frombuffer(self.d, '<f4', 12, self.b + u32(self.d, self.b + o + 24)).reshape(3, 4)[:, :3]
                wing = {18: f[1], 19: f[2], 21: f[1], 22: f[2]}
        for k, a, b, turn, pivots, points, use in self.links:
            p, share = self.m.parts[k], {}
            for v, (i, s) in use.items():
                if i >= len(points):
                    continue
                (x, n), share[v] = points[i], s
                if a in at and b in at:
                    ta, tb = D.TURN.get(a, one), D.TURN.get(b, one)
                    if s == 1:
                        p.pos[v], p.nrm[v] = tb @ x + at[b] - at[a], tb @ n
                    else:
                        p.pos[v] = (1 - s) * (ta @ (x + pivots[0])) + s * (tb @ (turn @ x + pivots[1]) + at[b] - at[a])
                        p.nrm[v] = ta @ n
                elif a in wing:
                    p.pos[v] = (1 - s) * (x + pivots[0]) + s * (x + (0 if s == 1 else pivots[1]) - wing[a])
                    p.nrm[v] = n
                else:
                    p.pos[v], p.nrm[v] = x + pivots[0], n
            if a in wing:                   # DOA4's numbers for them
                a, b = a + 9, b + 9
            self.shares.append((k, a, b, share))

    def joints(self):
        return self.shares + [q[:4] for q in self.sleeves]

    def records(self):
        """the movement as DOA2 Ultimate stores it: its records have the same numbers in other places. -> (bytes, where they start)"""
        d = self.dat
        b = u32(d, 4)
        entries, o = [], b
        while b and o + 8 <= len(d) and u32(d, o) != 0xFF:
            entries.append(u32(d, o, 2))
            o += 8
        out, done = bytearray(16), {}

        def put(data):
            if data not in done:
                out.extend(bytes(-len(out) & 15))
                done[data] = len(out)
                out.extend(data)
            return done[data]

        def capsules(p, back=False):        # what hair and cloth must not go through
            o = b + p
            while p and d[o + 1] != 0xFF:
                o += 28
            r = bytearray(d[b + p:o] if p else b'')
            if back and 0 in self.main:     # the box of the body is no bigger than the body: braids and pigtails sank into the clothes
                x = self.m.parts[self.main[0]].pos
                x = x[(abs(x[:, 0]) < .05) & (x[:, 1] > .08) & (x[:, 1] < .28), 2]
                for q in range(0, len(r), 28):
                    if tuple(r[q:q + 2]) == (0, 1) and len(x):
                        top, z, front = struct.unpack_from('<3f', r, q + 16)
                        z = min(z, x.min() - .018)
                        struct.pack_into('<2f', r, q + 16, max(top, .28 + (front - z) / 2), z)
            return put(bytes(r) + b'\0\xff\0\0') if r else 0

        def vertices(p, part, groups, pick=None, number=None):
            """the points of a part that move: where they are in the file -> their numbers"""
            all, o = [], b + p
            for k in range(groups):
                g, more = [], True
                while more:
                    v = u32(d, o)
                    o += 4
                    more = v & 1
                    g += self.m.places[part][v & ~1]
                all.append(g)
            mirrored(self.m.parts[part], all)
            r = []
            for k in range(groups) if pick is None else pick:
                g = all[k] if number is None else [number[v] for v in all[k] if v in number]
                r += [32 * v | 1 for v in g[:-1]] + [32 * g[-1]]
            return put(struct.pack('<%dI' % (len(r) + 1), *r, 0xFFFFFFFF))

        def lists(p, n):
            o, r = b + p, 0
            for _ in range(n):
                while struct.unpack_from('<f', d, o)[0] != 999:
                    o, r = o + 16, r + 1
                o += 16
            return put(d[b + p:o]), r

        def chain(o):
            n, bone, part, flag = d[o:o + 4]
            hung, caps, ids, points, words, _ = u32(d, o + 0x50, 6)
            first, k = struct.unpack_from('<2H', d, b + ids)
            if flag in (0, 4):              # a piece that does not swing, like a sword
                k = (k if first >= 0xFFFD else first) & 0x7FFF
                self.m.parts[k]
                return 3, struct.pack('<HBB', k, 1, bone) + d[o + 0x20:o + 0x2C] + bytes(12)
            r = d[o:o + 0x14] + d[o + 0x20:o + 0x2C] + bytes(4) + d[o + 0x30:o + 0x3C] + bytes(4) + d[o + 0x40:o + 0x50]
            anchor = 32 * self.m.places[part][hung & ~1][0] if hung else 0
            count = 2 if first >= 0xFFFD else n
            v = struct.unpack_from('<%dH' % count, d, b + ids)
            w = [capsules(caps, bone == 1 and struct.unpack_from('<f', d, o + 0x28)[0] < 0), put(struct.pack('<%dH' % max(count, 2), *v, *[0] * (count == 1))), 0, 0, 0, 0]
            if points and words and first >= 0xFFFD:
                w[2], m = lists(points, n)
                w[3] = vertices(words, k & 0x7FF, m)
            return 1, r + struct.pack('<7I', anchor, *w)

        def sleeve(o):
            """a sleeve that hangs on two parts of the arm (flag 1). A cloth of DOA4 has one joint, so the strips of each half are a
            cloth of their own. Both write into one piece between the two joints: nothing can open at the elbow. The low detail body
            has no pieces between joints: there each half is a piece that goes on to the elbow"""
            fore, part, rows = d[o + 1], d[o + 3], d[o + 4]
            c = np.frombuffer(d, '<f4', 4 * (rows + 1), b + u32(d, o + 0xE0)).reshape(-1, 4)
            gap = int(np.flatnonzero(c[:, 0] == 99)[0])
            c = c[c[:, 0] != 99].copy()
            m, p, at, up = self.m, self.m.parts[part], D.places(joints(self.name[:3])), fore + 4
            end, sign, turn = at[fore] - at[up], D.TURN[fore], D.TURN[up].T
            strips = [set(w) for w in self.rows(o, range(rows))]
            swings, upper, meets = set().union(*strips), set().union(*strips[gap:]), strips[0] | strips[gap - 1]
            # what does not swing, like its upper edge, stays with the half of the arm it lies on
            upper |= set(np.flatnonzero(p.pos @ sign.T @ end < -1e-3).tolist()) - swings
            centre, whole, halves = p.pos[sorted(swings)].mean(0), [], ([], [])
            for i, (strip, tex, thin, both, style) in enumerate(p.meshes):
                if not set(strip) & swings:
                    continue
                # only the outer side is drawn: the walls of a hanging sleeve touch, and the inside of one would show through the other
                faces = [t for t in D.triangles(strip) if not thin or p.nrm[t].mean(0) @ (p.pos[t].mean(0) - centre) >= 0]
                look = tex, thin, both and not thin, style
                p.meshes[i] = ([], *look)
                whole.append((faces, look))
                halves[0].append(([t for t in faces if not set(t) <= upper], look))
                halves[1].append(([t for t in faces if set(t) & upper and set(t) <= upper | meets], look))
            p.meshes = [x for x in p.meshes if x[0]]
            # the points of the whole sleeve, and once more those of the forearm's strips at the elbow: there they hang from the elbow
            used = sorted({v for faces, _ in whole for t in faces for v in t} | swings)
            upper &= set(used)
            number = {v: i for i, v in enumerate(used)}
            spare = {v: len(used) + i for i, v in enumerate(sorted(meets))}

            def piece(v, meshes, to, back=True):
                q = Part()
                q.pos, q.nrm = p.pos[v], p.nrm[v]
                if back:                    # it counts from the upper arm
                    q.pos, q.nrm = (q.pos @ sign.T + end) @ turn.T, q.nrm @ sign.T @ turn.T
                q.uv, q.raw = p.uv[v], []
                q.meshes = [(joined([[to[x] for x in t] for t in faces]), *look) for faces, look in meshes if faces]
                m.parts.append(q)
                m.places.append({})
                return len(m.parts) - 1
            every = used + sorted(meets)
            hung = {**{v: number[v] for v in upper}, **spare}
            both = piece(every, whole, number)
            ids = sorted(hung.values())
            low = [piece(used, halves[0], number, False), piece([every[i] for i in ids], halves[1], {v: ids.index(i) for v, i in hung.items()})]
            self.sleeves.append((both, up, fore, {number[v]: 1. for v in used if v not in upper}, low))
            self.same.append((both, low[1]))
            self.pairs[low[1]] = ids
            middle, top = c[[rows - 1, *range(gap + 1)]] * 1, c[[gap - 1, *range(gap, rows), 0]] * 1
            middle[[0, -1], 2] = 0                                      # the elbow, seen from both sides
            top[[0, -1], 2] = np.linalg.norm(end) * np.sign(top[1, 2])
            side = [(c[k, 1], 0.) for k in (rows - 1, gap)]              # both halves lean the same way there
            hand = [rows - 1, *range(gap + 1)]
            return [cloth(o, fore, hand, middle, both, number, side, True),
                    cloth(o, up, [gap - 1, *range(gap, rows), 0], top, both, hung, side[::-1]),
                    cloth(o, fore, hand, middle, low[0], number, side)]

        def cloth(o, bone=None, pick=None, middles=None, own_part=None, number=None, side=None, trim=False):
            """pick, middles: only these rows, with these middles; own_part, number: in this part, with these numbers; trim: without the
            first and the last strip, in a piece that counts from the joint before"""
            first, own, _, part, rows, cols, _, flags = d[o:o + 8]
            down, across, lean = struct.unpack_from('<12f', d, o + 0x30), struct.unpack_from('<16f', d, o + 0xA0), struct.unpack_from('<16i', d, o + 0x60)
            centres, words, caps = u32(d, o + 0xE0, 3)
            if own == 15 and self.name[:3] == 'tng':     # the leaf of the fan hangs on the handle
                own = 128
                lean = [-v for v in lean]       # its strips are counted the other way round
                n = self.m.parts[part].nrm
                n[:, 2] = -np.abs(n[:, 2])        # the light falls on its upper side, as on DOA4's fan
            bone, axis, w = own if bone is None else bone, 2 if flags & 2 else 0 if flags & 8 else 1, [0] * 10
            c = np.frombuffer(d, '<f4', 4 * rows, b + centres).reshape(rows, 4)
            numbers = d[o + 8:o + 0x30]
            if pick:
                first, axis, across, lean, c = 1, 0, [99] * 16, [-1] * 16, middles
                # no strip pulls at its neighbours, the two at the elbow swing alike: further than a sleeve ever opens. Not much further:
                # the other fighter's cloth can make the game push the strips apart as far as this (doa4mods stops that)
                down = (1.6 * np.linalg.norm(np.diff(middles[:, :3], axis=0), axis=1).max(),) * 12
                across = [99.] * len(c)                 # the strips at the elbow start higher than those of the lower wall: a bit longer
                for k in (0, -1):
                    across[k] = struct.unpack_from('<f', numbers)[0] + .6 * abs(side[k][0]) / cols
                if own == 10:
                    numbers = numbers[:20] + struct.pack('<f', -struct.unpack_from('<f', numbers, 20)[0]) + numbers[24:]
            here = slice(1, -1) if trim else slice(None)
            w[4] = vertices(words, part, rows * cols, [r * cols + k for r in pick[here] for k in range(cols)] if pick else None, number)
            across, rows = across[here], len(c[here])
            w[0] = put(struct.pack('<%df' % cols, *(down + (0,) * 16)[:cols]))
            if any(v != 99 for v in across):
                w[1] = put(struct.pack('<%df' % rows, *[struct.unpack_from('<f', numbers)[0] if v == 99 else v for v in across[:rows]]))
            if any(v != -1 for v in lean[:rows]):
                w[2] = put(struct.pack('<%di' % rows, *lean[:rows]))        # counted the same way in both games
            else:                           # every row leans away from the bone, those of a sleeve away from its middle
                q = np.stack([(-c[:, 0], c[:, 2]), (-c[:, 0], c[:, 1]), (c[:, 1], c[:, 2])][axis - 1], 1).astype(float)
                if pick:
                    way = np.roll(q, -1, 0) - np.roll(q, 1, 0)
                    way[0], way[-1] = q[1] - q[0], q[-1] - q[-2]
                    away = np.stack([way[:, 1], -way[:, 0]], 1)
                    q = -away if (away * (q - (q.mean(0) if np.ptp(q, 0).min() > .05 else 0))).sum() < 0 else away
                    q[0], q[-1] = side
                    c = c.copy()
                    c[[0, -1], :2] = 0           # they hang from the joint itself, which stays where it is for both however the arm bends
                w[2] = put(np.round(np.arctan2(q[here, 0], q[here, 1]) * 0x8000 / np.pi).astype('<i4').tobytes())
            # the same switches with other numbers: strips keep apart, both ends touch the body, first strip without its neighbours,
            # the middles are points of the model
            new = sum(b for a, b in ((0x40, 0x10), (0x10, 4), (4, 2), (0x20, 8)) if flags & a)
            if new & 8:
                at = [self.m.places[part][v & ~1][0] for v in u32(d, b + u32(d, o + 0xF8), rows)]
                w[7] = put(struct.pack('<%dI' % (rows + 1), *[32 * v for v in at], 0xFFFFFFFF))
            w[3], w[5] = put(c[here].astype('<f4').tobytes()), capsules(caps)
            if trim:                        # how far each point is from its place in the cloth: doaimport.py puts the numbers in
                new |= 0x80
                w[9] = put(struct.pack('<8f', 0, 0, 0, 0, 999, 0, 0, 0) * (rows * cols))
            # the game only draws the leaf of the fan when its record says so: it belongs to no joint
            return 2, bytes((first, axis, bone, int(bone == 128), part if own_part is None else own_part, rows, cols, 0xFF)) + struct.pack('<I', new) + numbers + struct.pack('<10I', *w)

        def fixed(o):
            """a piece that is fixed to a joint, like a hat or glasses"""
            return 0, d[o:o + 0x1C] + d[o + 0x20:o + 0x38]

        def handle(o):
            """the handle of Tengu's fan, the leaf hangs on it"""
            return 0, bytes((0, d[o], 1, 0)) + bytes(24) + d[o + 0x10:o + 0x1C] + bytes(4) + d[o + 0x20:o + 0x26] + struct.pack('<H', d[o + 2])

        def wings(o):
            """Tengu's wings"""
            n, *p = u32(d, o, 7)
            sizes = 18, 6 * n, 6 * n, 6 * n, 12, 48
            return 7, struct.pack('<7I', n, *[put(d[b + q:b + q + z]) for q, z in zip(p, sizes)])

        def glow(o):
            """the light of Zack's alien costume when he taunts"""
            part = u32(d, o)
            return 9, struct.pack('<4I', part, part, 0, 0)

        def flames(o):
            """the blue fire of Zack's fourth costume when he taunts"""
            r = bytearray(d[o:o + 0x5C])
            struct.pack_into('<I', r, 0x40, put(d[b + u32(d, o + 0x40):][:2 * r[2]]))
            return 12, bytes(r)

        make, table, ready, kind = {0: fixed, 1: chain, 2: cloth, 4: handle, 5: wings, 7: glow, 0xA: flames}, [], {}, None
        for t, p in entries:
            if t == 0xFE and p == 0xFFFFFFFF:
                table.append((-2, 0, None))
                continue
            kind = kind if t == 0xFE else t
            if kind in make:
                try:
                    if t == 2 and d[b + p + 7] & 1:
                        table += [(kind, kind, r) for kind, r in sleeve(b + p)]
                        continue
                    new, r = ready[kind, p] = ready.get((kind, p)) or make[kind](b + p)
                    table.append((new if t != 0xFE else -2, new, r))
                except (KeyError, IndexError, StopIteration, struct.error):
                    self.left += t != 0xFE
                    table.append((-2, 0, None) if t == 0xFE else (None, 0, None))
        for i, (t, _, r) in enumerate(table):
            if self.name[:3] == 'tng' and t == 0 and r and r[2] == 1:     # DOA4 changes how he holds the fan: it wants it first, and three ways
                tilted = bytearray(r)
                struct.pack_into('<H', tilted, 0x2C, (struct.unpack_from('<H', r, 0x2C)[0] - 3641) & 0xFFFF)
                table = [table[i], (-2, 0, r), (-2, 0, bytes(tilted))] + table[:i] + table[i + 1:]
                break
        good, drop = [], True
        for t, kind, r in table:            # a record that is left out takes its alternatives with it
            if t != -2:
                drop = t is None
            if not drop:
                good.append((t, kind, r))
        if not good:
            return bytes(32), 0
        shift = 8 * len(good) + 8 + 15 & ~15
        head, recs = b'', b''
        start = shift + (len(out) + 15 & ~15)
        for t, kind, r in good:
            if r is None:
                head += struct.pack('<b3xI', t, 0xFFFFFFFF)
                continue
            head += struct.pack('<b3xI', t, start + len(recs))
            r = bytearray(r)
            for q in {1: range(0x48, 0x60, 4), 2: range(0x34, 0x5C, 4), 7: range(4, 0x1C, 4), 12: (0x40,)}.get(kind, ()):
                v = u32(r, q)
                if v:
                    struct.pack_into('<I', r, q, v + shift)
            recs += bytes(r) + bytes(-len(r) & 15)
        return bytes(16) + (head + b'\xff' + bytes(7)).ljust(shift, b'\0') + bytes(out).ljust(start - shift, b'\0') + recs, 16

    def rows(self, o, rows):
        """the points of these rows of the cloth at o"""
        d, b, part, cols, all, more = self.dat, u32(self.dat, 4), self.dat[o + 3], self.dat[o + 5], [], False
        q = b + u32(d, o + 0xE4)
        while len(all) < self.dat[o + 4] * cols or more:
            v = u32(d, q)
            if not more:
                all.append([])
            all[-1] += self.m.places[part][v & ~1]
            q, more = q + 4, v & 1
        return [sum(all[r * cols:(r + 1) * cols], []) for r in rows]

    def shapes(self):
        d, out, slots = self.apv, [], {}
        for i in range(u32(d, 0)):
            o = u32(d, 4 + 4 * i)
            if o == 0xFFFFFFFF:
                continue
            n, points = u32(d, o, 2)
            at = u32(d, o + 8, n + 2)
            q = o + at[0]
            groups = []
            for sub in struct.unpack_from('<%dH' % (struct.unpack_from('<H', d, q)[0] // 2), d, q):
                if groups and not sub:
                    break
                p = q + sub
                for _ in range(min(128, points - len(groups))):
                    k = struct.unpack_from('<H', d, p)[0]
                    groups.append(struct.unpack_from('<%dH' % k, d, p + 2))
                    p += 2 + 2 * k
            f = [np.frombuffer(d, '<i2', 3 * points, o + x).reshape(-1, 3) / 32768 for x in at[1:n + 1]]
            slots[i] = groups, [f[0]] + [f[0] + x for x in f[1:]]
        for bone, slot, normals in ((11, 6, 8), (5, 5, 7), (1, 0, None), (1, 2, None), (0, 3, None)):
            if slot not in slots or bone not in self.main or normals and normals not in slots:
                continue
            places = self.m.places[self.main[bone]]

            def spread(slot, more):
                rows = [(v, j) for j, g in enumerate(slots[slot][0]) for q in g for v in places.get(16 * (q - more), ())]
                j = [r[1] for r in rows]
                return np.array([r[0] for r in rows], int), [x[j] for x in slots[slot][1]]
            vs, x = spread(slot, 0)
            ns, y = spread(normals, 1) if normals else (None, [None] * len(x))
            if not len(vs) or normals and not len(ns):
                continue
            y += y[:1] * (len(x) - len(y))
            frames = list(zip(x, y))
            if bone == 0:
                frames = (frames + frames[:1] * 3)[:3]
            elif bone == 5 and out and len(out[0][4]) == len(frames) + 1:       # the right hand has no number 10 of its own: the nearest one
                other = [f for f, _ in out[0][4]]
                frames.insert(10, frames[min((i for i in range(len(other)) if i != 10), key=lambda i: np.abs(other[i] - other[10]).sum())])
            out.append((self.main[bone], False, vs, ns, frames))
        return out

    def poses(self):
        return TABLES.POSES.get(self.name) or TABLES.POSES[self.name[:3] + '00']


def load(model, body):
    """like doaimport.load, for two files made by pack()"""
    (name, psp, tgs), (_, dat, apv) = unpack(model), unpack(body)
    if name not in TABLES.COSTUMES:
        raise D.ImportFailed('This costume of Dead or Alive 2 Hard*Core is not known.')
    m = Model(name, psp, tgs)
    return m, Body(name, dat, apv, m), D.places(joints(name[:3]))
