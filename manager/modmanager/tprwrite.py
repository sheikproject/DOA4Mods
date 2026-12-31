"""Writes a DOA4 costume (.tpr and .cat) from plain meshes. Every structure follows the shipped files (docs/xpr2.md, docs/models.md).

An Obj is one object of the model: a piece on a joint of the body. Its vertices are relative to its own joint. A piece between two
joints names both in `bones` and gives every vertex the share of the first one."""
import struct

import numpy as np

import textures as T

HIGH, LOW, SHADOW = 0, 1, 2
MESH = 0xC0


# one block of 4 x 4 pixels: no height, x and y as close to the middle as the colours allow
FLAT = np.frombuffer(bytes(8) + struct.pack('<2HI', 15 << 11 | 31 << 5 | 31, 16 << 11 | 32 << 5 | 31, 0xAAAAAAAA), np.uint8)


class Mesh:
    """triangle strips with one texture"""

    def __init__(self, strips, texture, see=False, both=False, colour=(1, 1, 1), shine=(.2, .2, .2), power=15, mirror=None, ambient=(1, 1, 1), glow=False, film=False, paint=None):
        self.strips, self.texture, self.see, self.both, self.colour = strips, texture, see, both, colour
        self.shine, self.power, self.mirror, self.ambient = shine, power, mirror, ambient       # mirror: the picture it reflects
        self.film = film            # how many pictures its texture animation has: they follow its texture in the file
        self.paint = paint          # of a stage: it is not lit. 'solid', 'cut' (points of its picture are left out) or 'blend' (see-through)
        self.glow = glow or bool(paint)            # it only adds light, like the glow of Zack's alien costume


class Obj:
    def __init__(self, name, parent, at, pos, nrm=None, uv=None, meshes=(), bones=(), share=None, slot=None, tier=HIGH, shapes=False):
        self.name, self.parent, self.at = name, parent, at
        self.pos, self.nrm, self.uv, self.share = pos, nrm, uv, share
        self.meshes, self.bones, self.slot, self.tier, self.shapes = list(meshes), tuple(bones), slot, tier, shapes
        self.made, self.like_hand = None, False       # like_hand: lit as the hands are

    def kind(self, mesh):
        """how the vertices of a mesh are stored: every shader of the game reads one form only"""
        if self.tier == SHADOW:
            return 'dark'
        if mesh.glow:
            return 'glow'
        # hands: the game turns the normals when the fingers bend, but not the tangents, so the light of 'smooth' would be too
        # strong on them. DOA4's own hands are 'plain' too
        hand = self.like_hand or self.shapes and self.name.startswith('hand')
        return 'mirror' if mesh.mirror is not None else 'smooth' if self.tier == HIGH and not hand else 'plain'

    def buffers(self):
        """[(form, bytes of a vertex, the vertices in it)]: one for every form that the meshes need"""
        if self.made is None:
            used = {}
            for m in self.meshes:
                used.setdefault(self.kind(m), []).append([v for v in m.strips if v != 0xFFFF])
            used = {k: set().union(*q) for k, q in used.items()} or {'plain': set()}
            first = next(iter(used))
            used[first] |= set(range(len(self.pos))) - set().union(*used.values())
            self.made = [(k, {'dark': 12, 'glow': 24, 'plain': 32, 'mirror': 40, 'smooth': 60}[k] + 8 * (self.share is not None), np.array(sorted(q), int))
                         for k, q in used.items()]
            self.found = [[] for _ in self.pos]
            for b, (_, size, ids) in enumerate(self.made):
                for i, v in enumerate(ids):
                    self.found[v].append(b << 24 | i * size)
        return self.made

    def places(self, v):
        """where the game finds a vertex: buffer << 24 | offset, once for every buffer that has it"""
        self.buffers()
        return self.found[v]


def pad(b, n=16):
    return b + bytes(-len(b) % n)


def chunk(name, kids, head=b'', table=0x30, extra=(0, 0)):
    """DOA4's chunk: a header, the table of its children, then the children"""
    t = table + len(head)
    at = t + (4 * len(kids) + 15 & ~15)
    offs, body = [], b''
    for k in kids:
        offs.append(at + len(body))
        body += k
    h = struct.pack('>8s6I', name, 0xFF000100, 0x30, at + len(body), len(kids), len(kids), 0)
    h += struct.pack('>4I', t, 0, *extra)
    return h + head + pad(struct.pack('>%dI' % len(offs), *offs)) + body


def tangents(pos, nrm, strips):
    """a direction along the surface for every vertex that changes as little as possible from one to the next"""
    n = nrm / np.maximum(np.linalg.norm(nrm, axis=1), 1e-9)[:, None]
    _, first, same = np.unique(np.concatenate([pos, n], 1).round(3), axis=0, return_index=True, return_inverse=True)
    same, m = same.reshape(-1), n[first]
    e = [np.zeros((0, 2), int)]
    for s in strips:
        s = np.array(s)
        for k in (1, 2):
            a, b = s[:-k], s[k:]
            ok = (a != 0xFFFF) & (b != 0xFFFF)
            if k == 2:
                ok &= s[1:-1] != 0xFFFF
            e.append(np.stack([same[a[ok]], same[b[ok]]], 1))
    e = np.concatenate(e)
    e = e[e[:, 0] != e[:, 1]]
    other, m, count = np.cross(m, np.eye(3)[np.abs(m).argmin(1)]).T, m.T, len(m)     # from here on x, y and z are rows
    a, b = e[:, 0].copy(), e[:, 1].copy()

    def dot(p, q):
        return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]

    def flat(t):
        t = t - m * dot(t, m)
        low = np.sqrt(dot(t, t)) < 1e-4
        t[:, low] = other[:, low]
        return t / np.sqrt(dot(t, t))
    best = None
    for axis in np.eye(3):
        t = flat(np.repeat(axis[:, None], count, 1))
        for _ in range(24):
            near = t * .5
            for k in range(3):
                near[k] += np.bincount(a, t[k][b], count) + np.bincount(b, t[k][a], count)
            t = flat(near)
        bad = float(((1 - dot(t[:, a], t[:, b])) ** 2).sum())
        if best is None or bad < best[0]:
            best = bad, t.T
    return best[1][same]


def bounds(p):
    lo, hi = p.min(0), p.max(0)
    c = (lo + hi) / 2
    r = float(np.sqrt(((p - c) ** 2).sum(1).max()))
    return struct.pack('>12f', *c, r, *c, 1, *((hi - lo) / 2), 0)


HOLD = 2                # frames of the game for each picture of a texture animation


def moving(count, hold=HOLD):
    """The last word of a layer, which the game never uses: doa4mods shows the next pictures of the file one after the other
    (fire.c: PictureStep). Without it the first one stays"""
    return 0xF1 << 24 | count << 16 | hold << 8


def model(objs, images):
    """objs: [Obj], images: [(picture or (format, width, height, DXT blocks), see-through)] -> .tpr bytes"""
    number = {o.name: i for i, o in enumerate(objs)}
    pool, tx, vb, ib, geo, info = bytearray(), [], [], [], [], []

    def put(data):
        at = len(pool)
        pool.extend(pad(data, 0x1000))
        return at

    images, white = list(images), len(images)
    if any(o.kind(m) == 'smooth' for o in objs for m in o.meshes):
        # white, and a bump map without bumps: the shader that lights every pixel wants both
        images += [np.full((4, 4, 4), 255, np.uint8), ((T.DXT5, 4, 4, FLAT), True)]
    for image in images:
        small, more = isinstance(image, tuple) and len(image) == 3, []
        image, see = image[:2] if isinstance(image, tuple) else (image, False)
        swizzle = 0xD10
        if isinstance(image, tuple):
            fmt, w, h, blocks = image[:4]
            swizzle = image[4] if len(image) > 4 else swizzle       # how the channels lie: normal maps have their red in the alpha
        else:
            (h, w), fmt = image.shape[:2], T.DXT5 if see else T.DXT1
            blocks = T.encode(T.blocks(image), fmt)
            while small and min(w >> len(more), h >> len(more)) >= 128:       # for what is seen from far away: half as big, a quarter ...
                q = (more[-1] if more else image).astype(float)
                more.append((q[::2, ::2] + q[1::2, ::2] + q[::2, 1::2] + q[1::2, 1::2]) / 4)

        def tiled(w, h, blocks):
            t = T.Texture.__new__(T.Texture)
            t.w, t.h, t.format, t.tiled, t.pitch, t.addr = w, h, fmt, 1, (w + 127) & ~127, 0
            n, cells = t.cells()
            d = np.zeros(max(int(cells.max()) + n, t.pitch // 4 * (((h + 3) // 4 + 31) & ~31) * n), np.uint8)
            d[cells[:, None] + np.arange(n)] = blocks.reshape(-1, 2)[:, ::-1].reshape(-1, n)
            return d.tobytes()
        at = put(tiled(w, h, blocks))
        less = put(b''.join(pad(tiled(q.shape[1], q.shape[0], T.encode(T.blocks(np.rint(q).astype(np.uint8)), fmt)), 0x1000) for q in more)) if more else 0
        tx.append(struct.pack('>10I', 0x30001, 0, 0xFFFF0000, 0xFFFF0000, 0x80000002 | (w + 127 & ~127) // 32 << 22,
                              at | 0x40 | fmt, (h - 1) << 13 | (w - 1), swizzle, len(more) << 6, less | (0xA00 if more else 0x200)))
    for i, o in enumerate(objs):
        parts, recs, decls = [None] * len(o.meshes), [], []
        for b, (kind, size, ids) in enumerate(o.buffers()):
            joint, dark = o.share is not None, kind == 'dark'
            sets = {'dark': 0, 'glow': 1, 'plain': 1, 'mirror': 2, 'smooth': 3}[kind]
            kinds = [(0x2A23B9, 0)] + ([] if dark else [(0x2A23B9, 3)]) + [(0x2C23A5, 5 | k << 8) for k in range(sets)] + \
                [(0x2A23B9, 6)] * (kind == 'smooth') + [(0x2C23A5, 1)] * joint
            if kind == 'glow':
                kinds = [(0x2A23B9, 0), (0x182886, 0xA), (0x2C23A5, 5)]
            strips = [m.strips for m in o.meshes if o.kind(m) == kind]
            v = [o.pos] if dark else [o.pos, o.nrm] + [o.uv] * sets + ([tangents(o.pos, o.nrm, strips)] if kind == 'smooth' else []) + ([o.share] if joint else [])
            if kind == 'glow':
                v = [o.pos, np.full((len(o.pos), 1), np.nan), o.uv]
            v = np.concatenate(v, 1)[ids].astype('>f4')
            if kind == 'glow':                  # white
                v.view('>u4')[:, 3] = 0xFFFFFFFF
            assert v.shape[1] * 4 == size and len(v) < 0xFFFF
            el, at = b'', 0
            for k, use in kinds:
                el += struct.pack('>3I', at, k, (use & 0xFF) << 16 | use & 0xFF00)
                at += {0x2A23B9: 12, 0x182886: 4}.get(k, 8)
            el += struct.pack('>3I', 0xFF0000, 0xFFFFFFFF, 0)
            new = np.full(0x10000, 0xFFFF)
            new[ids] = np.arange(len(ids))
            idx = []
            for m, ms in enumerate(o.meshes):
                if o.kind(ms) != kind:
                    continue
                env, smooth, glow = kind == 'mirror', kind == 'smooth', kind == 'glow'
                # see-through: empty points are skipped, or they would hide what is drawn behind them later (Tengu's hair behind his fan)
                sh = {'dark': 7, 'glow': 4, 'mirror': 0xC, 'smooth': 0x34, 'plain': 0x20}[kind]
                layers = [(0, 3, 0xFFFFFFFF, 0)] if dark else [(0, 2, ms.texture, 0 if ms.paint and ms.paint.endswith('+') else 1)] if glow else [(0, 1, ms.texture, 0), (1, 5, ms.mirror, 0)] if env else \
                    [(0, 1, ms.texture, 0), (1, 1, white, 6), (2, 6, white + 1, 0)] if smooth else [(0, 0, ms.texture, 0), (1, 1, 0xFFFFFFFF, 0)]
                first = len(idx)
                idx += new[ms.strips].tolist()
                bump = struct.pack('>4f', 0, 1, 0, 0) if smooth else b''
                look = ms.paint and ms.paint.rstrip('+')         # + at its end: the picture repeats
                parts[m] = (struct.pack('>12I', m, 0, b, 0, first, len(ms.strips), len(layers), MESH + len(bump), 0x80, MESH if smooth else 0, 0, 0) +
                            struct.pack('>4I16x', sh, 1, 0, 1 if env else 0xFFFFFFFF) + struct.pack('>4I', look != 'solid' if look else ms.see, *((1, 1) if glow and not look else (6, 7)), 0) +
                            struct.pack('>8I', *((1, 128) if look == 'cut' else (1, 16) if ms.see and not glow else (0, 0)), look != 'blend' if look else not glow, 0, 0 if ms.both else 2, 0, 0, 0) +
                            struct.pack('>16f', *([1] * 3 if dark else ms.ambient), int(bool(look)), *([0] * 3 if look else [1] * 3 if dark or glow else [.5 * c for c in ms.colour]), 0,
                                        *([0] * 3 if look else [1] * 3 if dark or glow else ms.shine), 0, 0 if dark or glow else ms.power, 0, 0, 0) + bump +
                            b''.join(struct.pack('>3I4xI16xf20xI', a, c, t, z, -1.5 if glow else -1.0 if env or smooth or not a and not dark else 0, moving(ms.film) if ms.film and not a and t != 0xFFFFFFFF else 0) for a, c, t, z in layers))
            at_vb = len(vb)
            for _ in range(3 if o.shapes else 1):       # the game writes the moving points of hands and faces into the copies
                d = v.tobytes()
                vb.append(struct.pack('>5I', 0x10001, 0, 0xFFFF0000, put(d) | 3, (len(d) + 15 & ~15) | 2))
            d = np.array(idx, '>u2').tobytes()
            ib.append(struct.pack('>5I', 0x20001, 0, 0xFFFF0000, put(d), len(d) + 15 & ~15))
            n = 0x30 + len(el) + 15 & ~15
            decls.append(pad(struct.pack('>12I', n, 1, len(ib) - 1, len(idx), len(kinds) + 1, len(v), sets, 0, int(o.shapes), 0, 0, 0) + el) +
                         struct.pack('>4I', at_vb, size, 0, 0))
        for m, ms in enumerate(o.meshes):
            used = np.unique([q for q in ms.strips if q != 0xFFFF])
            recs.append(struct.pack('>8I', m, 1, 8 if ms.see else 2, 0, int(ms.see and ms.both and not ms.paint), 0, 0, 0) + bounds(o.pos[used]))
        decls = chunk(b'GeoDecl\0', decls)
        # an object: its table of meshes, the vertex layout, the meshes
        t = 4 * len(parts) + 15 & ~15
        at = 0x40 + t + len(decls)
        offs = []
        for p in parts:
            offs.append(at)
            at += len(p)
        geo.append(struct.pack('>8s6I', b'ObjGeo\0\0', 0xFF000100, 0x30, at, len(parts), len(parts), 0) +
                   struct.pack('>8I', 0x40, 0, 0x40 + t, 0, 0x20000, i, 0, 0) + pad(struct.pack('>%dI' % len(offs), *offs)) + decls + b''.join(parts))
        bones = [number[q] for q in o.bones]
        head = 0x90 + (2 * len(bones) + 15 & ~15)
        at = head + t
        offs = [at + 0x50 * k for k in range(len(recs))]
        info.append(struct.pack('>8s6I', b'ObjInfo\0', 0xFF000100, 0x30, at + 0x50 * len(recs), len(recs), len(recs), 0) +
                    struct.pack('>8I', head, 0, 0, 0, 0x10001, i, 0, len(bones)) +
                    struct.pack('>8I', 1, 0, 0, (8 if any(m.see for m in o.meshes) else 0) | (2 if any(not m.see for m in o.meshes) else 0),
                                int(any(m.see and m.both and not m.paint for m in o.meshes)), 0, 0, 0) +
                    bounds(o.pos) + pad(struct.pack('>%dH' % len(bones), *bones)) + pad(struct.pack('>%dI' % len(offs), *offs)) + b''.join(recs))
    order = sorted(range(len(objs)), key=lambda i: (objs[i].parent is not None, i))
    node = {i: n for n, i in enumerate(order)}
    hie = []
    for i in order:
        o = objs[i]
        kids = [node[k] for k in range(len(objs)) if objs[k].parent == o.name]
        hie.append(pad(struct.pack('>16f', 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, *o.at, 1) +
                       struct.pack('>HhH%dH' % len(kids), i, node[number[o.parent]] if o.parent else -1, len(kids), *kids)))
    user = [struct.pack('>12I', 7, 4, len(tx), 4, len(vb), 4 + len(tx), len(ib), 4 + len(tx) + len(vb), 1, 2, 3, 0x10),
            chunk(b'MdlGeo\0\0', geo), chunk(b'MdlInfo\0', info), chunk(b'Hie\0\0\0\0\0', hie)]
    every = [(b'USER', d) for d in user] + [(b'TX2D', d) for d in tx] + [(b'VBUF', d) for d in vb] + [(b'IBUF', d) for d in ib]
    names = at = 0x10 + 16 * len(every)
    table, body = b'', b''
    for kind, d in every:
        table += struct.pack('>4s3I', kind, at + len(body) - 12, len(d), names - 12)
        body += pad(d, 4)
    head = at + len(body)
    end = head + 0x200 + 0xFFF & ~0xFFF
    pool = pad(bytes(pool), 0x1000)
    return struct.pack('>4s3I', b'XPR2', end - 12, len(pool), len(every)) + table + body + bytes(end - head) + pool


def slot_table(objs):
    r = b''
    for tier, mark in ((HIGH, b''), (SHADOW, b'\x04'), (LOW, b'\x02')):
        e = [(o.slot[0], o.slot[1], i) for i, o in enumerate(objs) if o.tier == tier and o.slot]
        if e:
            r += mark + b''.join(bytes(q) for q in sorted(e, key=lambda q: q[0]))
    return r + b'\0'


class Shapes:
    """the shapes of one hand, the eyes, the mouth or the bust. groups: [[vertex, ...]] that move together,
    frames: [(positions, normals or None)], the first is the shape at rest"""

    def __init__(self, slot, obj, groups, frames):
        self.slot, self.obj, self.groups, self.frames = slot, obj, groups, frames


SLOTS = {'hand.R': 9, 'hand.L': 10, 'eyes': 11, 'mouth': 12, 'bust': 13}


def shape_block(objs, shapes, char):
    """MPV / MPP: where the moving points are and where every shape puts them"""
    head = [0] * 16
    head[0:4] = 0x4D505600, 1, 0, char
    head[8] = max(SLOTS[s.slot] for s in shapes) - 8       # the last place in use, not how many: the game skips every place after it
    body = b''
    for s in sorted(shapes, key=lambda s: SLOTS[s.slot]):
        head[SLOTS[s.slot]] = 0x40 + len(body)
        obj = next(o for o in objs if o.name == s.obj)
        words = [(0x80000000 if k and not j else 0) | w for k, g in enumerate(s.groups) for j, w in enumerate(w for v in g for w in obj.places(v))]
        # the first of every group is marked, except the very first of the list
        blocks = [pad(struct.pack('>%dI' % (len(words) + 1), *words, 0xFFFFFFFF))]
        for p, n in s.frames:
            blocks.append(pad((p if n is None else np.stack([p, n], 1).reshape(-1, 3)).astype('>f4').tobytes()))
        at = 24 + 4 * len(blocks) + 15 & ~15
        offs = []
        for b in blocks:
            offs.append(at)
            at += len(b)
        i = next(i for i, o in enumerate(objs) if o.name == s.obj)
        body += pad(struct.pack('>6I', 0x4D505000, 1, 0, i, 0 if s.frames[0][1] is None else 2, len(s.frames)) +
                    struct.pack('>%dI' % len(offs), *offs)) + b''.join(blocks)
    return struct.pack('>16I', *head) + body


def pose_tables(at, poses):
    """command 0x500: which shape each pose of the game's scripts uses. poses: {'hand': (pairs, [(from, steps)], shapes), 'eyes': (pairs, [], shapes), ...}
    -> (bytes, offset of the record)"""
    b, where = bytearray(), []

    def put(d):
        while (at + len(b)) & 3:
            b.append(0)
        o = at + len(b)
        b.extend(d)
        return o
    for k in ('hand', 'eyes', 'mouth'):
        if k not in poses:
            where.append(0)
            continue
        pairs, steps, n = poses[k]
        p = put(bytes(x & 0xFF for q in pairs for x in q))
        done = {}
        for _, s in steps:
            if s not in done:
                done[s] = put(s)
        t = put(b''.join(struct.pack('>2I', f, done[s]) for f, s in steps)) if steps else 0
        where.append(put(struct.pack('>5I', len(pairs), p, len(steps), t, n)))
    return bytes(b), at + len(b), struct.pack('>5I', 0x617061, 3, *where)


def catalogue(objs, shapes=(), poses=None, char=0, swing=b'', materials=None, steady=False):
    """the .cat: which object is which part of the body, the shapes of the hands and the face, and the materials by their shine colour"""
    r = pad(bytes(0x18) + slot_table(objs), 4)
    cmds = [(0x1000200, 0x18)]
    if steady:                      # the arms do not take part in the twist of the hands and the chest, which the cloth on them does not follow
        cmds.append((0x1000300, 0))
    if poses:
        b, at, rec = pose_tables(len(r), poses)
        r += b
        cmds.append((0x1000500, at))
        r += rec
    if materials:
        cmds.insert(1, (0x1000400, len(r)))
        for key, (ambient, colour, shine, power) in sorted(materials.items()):
            r += struct.pack('>2H2I13f', 3, 0x300, key, 0xFFFFFFFF, *[.5 * v for v in colour], 0, *ambient, 0, *shine, 0, power)
        r += b'\xff\xff' + bytes(0x3E)
    at = len(r)
    r += b''.join(struct.pack('>2I', *c) for c in cmds) + bytes(8)
    r = pad(r)
    at_swing = len(r) if swing else 0
    r = pad(r + swing, 0x10)
    mpv = len(r) if shapes else 0
    if shapes:
        r += shape_block(objs, shapes, char)
    return b'CAT\0' + struct.pack('>5I', at, at_swing, mpv, 0, 0) + r[0x18:]
