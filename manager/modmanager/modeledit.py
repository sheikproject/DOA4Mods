"""Changes a DOA4 model: the look of its parts (colour, shine, pictures, transparency, texture animations) and its taunt effects.

A part is one mesh of an object. Its look is in the .tpr. The game replaces the colours and the shine of a part when it finds the
part's shine colour in a list, and the .cat has such a list: a changed part gets a shine colour of its own and an entry there."""
import math
import struct

import numpy as np

import dirt
import shine
import textures as T
import tprwrite as W

# what a part can wear, and which shader of the game draws it. A shader only reads one form of vertices (sets of UVs, tangents)
SLOTS = ('colour', 'light', 'shine', 'normal', 'reflection')
NONE = 0xFFFFFFFF
FORMS = {0x20: 1, 0x02: 1, 0x01: 1, 0x28: 2, 0x0C: 2, 0x22: 2, 0x17: 2, 0x34: 3, 0x3C: 3}
WORN = {0x20: ('colour', 'shine'), 0x02: ('colour',), 0x01: ('colour',), 0x28: ('colour', 'shine'), 0x0C: ('colour', 'reflection'),
        0x22: ('colour', 'light', 'shine'), 0x17: ('colour', 'light'), 0x34: ('colour', 'light', 'normal'), 0x3C: ('colour', 'light', 'normal', 'shine'),
        0x04: ('colour',), 0x38: ('colour', 'reflection', 'normal'), 0x40: ('colour', 'reflection', 'normal', 'shine')}
# (kind, address mode, sharpness) of each layer, as in the shipped files
LAYERS = {0x20: ((0, 0, -1), (1, 0, 0)), 0x28: ((0, 0, -1), (1, 0, -1)), 0x0C: ((1, 0, -1), (5, 0, -1)), 0x22: ((0, 0, -1), (0, 6, -1), (1, 0, 0)),
          0x34: ((1, 0, -1), (1, 6, -1), (6, 0, -1)), 0x3C: ((1, 0, -1), (1, 6, -1), (6, 0, -1), (1, 0, -1))}
SIZE = {0x2A23B9: 12, 0x2C23A5: 8, 0x1A23A6: 16, 0x1A2360: 8}


def u32(b, o):
    return struct.unpack_from('>I', b, o)[0]


def kids(b):
    t, n = u32(b, 0x20), u32(b, 0x14)
    o = [u32(b, t + 4 * k) for k in range(n)]
    q = sorted(set(o)) + [u32(b, 0x10)]
    return [bytes(b[x:q[q.index(x) + 1]]) for x in o]


def specular(p):
    """a specular picture as the game reads it: a part with a normal map only looks at its transparency (3C, 40), one without only at its colors
    (28). So a pattern that is in one of them goes into the other too. p itself when there is nothing to do"""
    a, c = p[..., 3].astype(int), p[..., :3]
    if a.min() == a.max():
        a = c.max(-1).astype(int)
        if a.min() == a.max():
            return p
        out = p.copy()
    elif c.min() >= 200:                # white: the ones of DOA5, drops on nothing. The brightest shine fully, and a third of the shine stays between them
        a = 85 + np.minimum(a * 170 // max(int(np.percentile(a, 99.5)), a.max() // 4, 1), 170)
        out = p.copy()
        out[..., :3] = c * a[..., None] // 255
    else:
        return p
    out[..., 3] = a
    return out


class Object:
    """an object of the model: how its vertices are stored (decls) and its meshes"""

    def __init__(self, geo, info):
        n = u32(geo, 0x28)
        self.head = bytes(geo[0x30:0x40])
        t = u32(geo, 0x20)
        o = [u32(geo, t + 4 * k) for k in range(u32(geo, 0x14))]
        ends = sorted(set(o) | {n}) + [u32(geo, 0x10)]
        end = lambda x: ends[ends.index(x) + 1]
        self.decls = [bytearray(d) for d in kids(geo[n:end(n)])]
        self.meshes = [bytearray(geo[x:end(x)]) for x in o]
        self.info, self.recs = bytearray(info[0x20:u32(info, 0x20)]), [bytearray(k) for k in kids(info)]

    def geo(self):
        d, t = W.chunk(b'GeoDecl\0', [bytes(x) for x in self.decls]), 4 * len(self.meshes) + 15 & ~15
        at, offs = 0x40 + t + len(d), []
        for m in self.meshes:
            offs.append(at)
            at += len(m)
        return (struct.pack('>8s6I', b'ObjGeo\0\0', 0xFF000100, 0x30, at, len(offs), len(offs), 0) + struct.pack('>4I', 0x40, 0, 0x40 + t, 0) +
                self.head + W.pad(struct.pack('>%dI' % len(offs), *offs)) + d + b''.join(map(bytes, self.meshes)))

    def infos(self):
        head, t = 0x20 + len(self.info), 4 * len(self.recs) + 15 & ~15
        at, offs = head + t, []
        for r in self.recs:
            offs.append(at)
            at += len(r)
        i = bytearray(self.info)
        struct.pack_into('>I', i, 0, head if offs else u32(i, 0))
        return (struct.pack('>8s6I', b'ObjInfo\0', 0xFF000100, 0x30, at, len(offs), len(offs), 0) + bytes(i) +
                W.pad(struct.pack('>%dI' % len(offs), *offs)) + b''.join(map(bytes, self.recs)))


class Model:
    def __init__(self, tpr):
        if tpr[:4] != b'XPR2':
            raise ValueError('this is not a DOA4 model file')
        self.first = tpr
        every = [struct.unpack_from('>4s3I', tpr, 16 + 16 * i) for i in range(u32(tpr, 12))]
        blocks = [(k, bytes(tpr[12 + a:12 + a + n])) for k, a, n, _ in every]
        user = [b for k, b in blocks if k == b'USER']
        if len(user) != 4 or [b[:3] for b in user[1:]] != [b'Mdl', b'Mdl', b'Hie']:
            raise ValueError('this model is built in a way that cannot be changed here')
        self.head, self.pool = user[0], bytearray(tpr[12 + u32(tpr, 4):])
        self.tx, self.vb, self.ib = [[bytearray(b) for k, b in blocks if k == q] for q in (b'TX2D', b'VBUF', b'IBUF')]
        self.objs = [Object(g, i) for g, i in zip(kids(user[1]), kids(user[2]))]
        self.hie = [bytearray(h) for h in kids(user[3])]
        self.own = dirt.own_list(tpr)       # {color texture: [dirt, bruises, wet specular]}, what doa4mods puts on it
        self.right, self.blanks, self.pics = {}, {}, None      # as_specular, white_only
        self.white = self.flat = self.cat = None       # cat: its .cat file, which says which vertices the game moves

    # ------------------------------------------------------------ writing

    def write(self):
        user = [struct.pack('>8I', 7, 4, len(self.tx), 4, len(self.vb), 4 + len(self.tx), len(self.ib), 4 + len(self.tx) + len(self.vb)) + self.head[32:],
                W.chunk(b'MdlGeo\0\0', [o.geo() for o in self.objs]), W.chunk(b'MdlInfo\0', [o.infos() for o in self.objs]),
                W.chunk(b'Hie\0\0\0\0\0', [bytes(h) for h in self.hie])]
        every = [(b'USER', d) for d in user] + [(k, bytes(d)) for k, q in ((b'TX2D', self.tx), (b'VBUF', self.vb), (b'IBUF', self.ib)) for d in q]
        names = at = 16 + 16 * len(every)
        table, body = b'', bytearray()
        for kind, d in every:
            table += struct.pack('>4s3I', kind, at + len(body) - 12, len(d), names - 12)
            body += W.pad(d, 4)
        own = dirt.own_bytes(self.own)
        end = at + len(body) + 0x200 + len(own) + 0xFFF & ~0xFFF
        pool = W.pad(bytes(self.pool), 0x1000)
        return struct.pack('>4s3I', b'XPR2', end - 12, len(pool), len(every)) + table + body + bytes(end - at - len(body) - len(own)) + own + pool

    def put(self, data):
        self.pool += bytes(-len(self.pool) % 0x1000)
        at = len(self.pool)
        self.pool += W.pad(data, 0x1000)
        return at

    # ------------------------------------------------------------ pictures

    def absorb(self, other):
        """the textures and objects of another model at the end of this one -> (number of its first texture, of its first object)"""
        at = self.put(bytes(other.pool))
        t0, o0, v0, i0 = len(self.tx), len(self.objs), len(self.vb), len(self.ib)
        for q, w in ((other.tx, 0x14), (other.vb, 0xC), (other.ib, 0xC)):
            for d in q:
                struct.pack_into('>I', d, w, u32(d, w) + at)
        self.tx += other.tx
        self.vb += other.vb
        self.ib += other.ib
        for k, o in enumerate(other.objs):
            o.head = o.head[:4] + struct.pack('>I', o0 + k) + o.head[8:]
            struct.pack_into('>I', o.info, 0x14, o0 + k)
            for d in o.decls:
                struct.pack_into('>I', d, 8, u32(d, 8) + i0)
                struct.pack_into('>I', d, u32(d, 0), u32(d, u32(d, 0)) + v0)
            for m in o.meshes:
                for p in self.layers(m):
                    if u32(m, p + 8) != NONE:
                        struct.pack_into('>I', m, p + 8, u32(m, p + 8) + t0)
        self.objs += other.objs
        # roots stay in front
        r = sum(1 for h in self.hie if struct.unpack_from('>h', h, 66)[0] < 0)
        n = len(other.hie)
        new = [bytearray(h) for h in other.hie]
        for h in new:
            struct.pack_into('>H', h, 64, struct.unpack_from('>H', h, 64)[0] + o0)
        for h in self.hie:
            p, k = struct.unpack_from('>hH', h, 66)
            c = struct.unpack_from('>%dH' % k, h, 70)
            struct.pack_into('>hH%dH' % k, h, 66, p + n if p >= r else p, k, *[x + n if x >= r else x for x in c])
        self.hie[r:r] = new
        return t0, o0

    def add_pictures(self, pictures, see=None):
        """pictures: [RGBA], they follow each other in the file -> number of the first one"""
        if not pictures:
            raise ValueError('there is no picture')
        small = W.Obj('x', None, (0, 0, 0), np.zeros((3, 3)), np.eye(3), np.zeros((3, 2)), [])
        box = Model(W.model([small], [(p, bool(see if see is not None else (p[..., 3] < 255).any())) if isinstance(p, np.ndarray) else p for p in pictures]))
        box.objs, box.hie, box.vb, box.ib = [], [], [], []
        return self.absorb(box)[0]

    def drop(self, which):
        """without these textures. The others keep their numbers (the game and other files know them by number), so a tiny empty picture stays"""
        t = T.Tpr(self.write()).textures
        if any(not t[i].unused for i in which):
            raise ValueError('this texture is still used')
        at = lambda d, w: u32(d, w) & 0xFFFFF000
        for i in which:
            d, a = self.tx[i], at(self.tx[i], 0x14)
            starts = {at(x, w) for k, x in enumerate(self.tx) if k != i for w in (0x14, 0x24) if w == 0x14 or at(x, w)} | {at(x, 0xC) for x in self.vb + self.ib}
            if a in starts:             # another number for the same picture needs it
                a = self.put(bytes(0x1000))
            else:
                end = min([s for s in starts if s > a], default=len(self.pool) + 0xFFF & ~0xFFF)
                cut = end - a - 0x1000
                self.pool += bytes(-len(self.pool) % 0x1000)
                self.pool[a:end] = bytes(0x1000)
                for q, ws in ((self.tx, (0x14, 0x24)), (self.vb, (0xC,)), (self.ib, (0xC,))):
                    for x in q:
                        for w in ws:
                            if x is not d and at(x, w) >= end:
                                struct.pack_into('>I', x, w, u32(x, w) - cut)
            struct.pack_into('>3I', d, 0x10, 0x80400002, a | 0x40 | T.DXT1, 3 << 13 | 3)
            struct.pack_into('>2I', d, 0x20, u32(d, 0x20) & ~0x3C0, u32(d, 0x24) & 0xFFF)
        self.white, self.flat = (None if h in which else h for h in (self.white, self.flat))
        self.right = {k: v for k, v in self.right.items() if k not in which and v not in which}
        self.blanks = {k: v for k, v in self.blanks.items() if k not in which}
        self.pics = None
        self.first = self.write()       # the pictures are in other places now

    def helper(self, what):
        """white, or a normal map without bumps"""
        if getattr(self, what) is None:         # one that is there already, but not one that gets dirt or is changed while it is wet
            taken = {u32(b, p + 8) for ob in self.objs for b in ob.meshes for p in self.layers(b)[:1]} | {x for r in self.own.values() for x in r}
            taken |= {q['worn']['shine'] for q in (self.look(o, m) for o, ob in enumerate(self.objs) for m in range(len(ob.meshes))) if (self.own.get(q['worn']['colour']) or [None] * 3)[2] is not None}
            setattr(self, what, next((t for t in range(len(self.tx)) if self.blank(t) == what and t not in taken), None))
        if getattr(self, what) is None:
            p = np.full((4, 4, 4), 255, np.uint8) if what == 'white' else ((T.DXT5, 4, 4, W.FLAT), True)
            setattr(self, what, self.add_pictures([p], False))
        return getattr(self, what)

    def blank(self, t):
        """'white' or 'flat' (a normal map without bumps): a picture of 4 x 4 that does nothing, for a shader that wants one. None: a real picture"""
        d = self.tx[t]
        f, a = u32(d, 0x14) & 63, u32(d, 0x14) & 0xFFFFF000
        n = {T.DXT1: 8, T.DXT5: 16}.get(f)
        if u32(d, 0x18) != (3 << 13 | 3) or not n or a + n > len(self.pool):
            return None
        c = np.frombuffer(bytes(self.pool[a:a + n]), np.uint8).reshape(-1, 2)[:, ::-1].reshape(1, n)
        v = [int(x) for x in T.picture(f, 4, 4, c)[0, 0]] + [0, 255]
        v = [v[min(5, u32(d, 0x1C) >> 1 + 3 * k & 7)] for k in range(4)]
        return 'white' if min(v) >= 250 else 'flat' if abs(v[0] - 128) < 5 and abs(v[1] - 128) < 5 and v[2] >= 250 else None

    def empty(self, worn):
        """the slots where the part has nothing, or only a blank picture for the shader"""
        return {s for s, t in worn.items() if t is None or t < len(self.tx) and self.blank(t) == {'light': 'white', 'shine': 'white', 'normal': 'flat'}.get(s, '')}

    def real(self, q):
        """what a part wears, without the blank pictures. A blank specular one stays where the wet one takes its place"""
        keep = {'shine'} if (self.own.get(q['worn']['colour']) or [None] * 3)[2] is not None else set()
        return {s: None if s in q['empty'] - keep else t for s, t in q['worn'].items()}

    @staticmethod
    def needs(worn):
        """the form of vertices that the shader for these pictures reads"""
        if worn['normal'] is not None or worn['light'] is not None and worn['shine'] is not None:
            return 3
        return 2 if any(worn[s] is not None for s in ('reflection', 'light', 'shine')) else 1

    # ------------------------------------------------------------ the look of a part

    @staticmethod
    def layers(m):
        return [u32(m, 0x1C) + 0x40 * k for k in range(u32(m, 0x18))]

    def look(self, o, m, table=None):
        """everything that can be changed about a part. table: the lists the game takes colours from (shine.table)"""
        b = self.objs[o].meshes[m]
        v = struct.unpack_from('>13f', b, 0x80)
        e = (table or {}).get(shine.shine_key(v[8:12]))
        if e:
            v = (*e[4:8], *e[8:12], *e[:3], 0, e[3])
        sh, at = u32(b, 0x30), self.layers(b)
        worn = {s: None for s in SLOTS}
        for s, p in zip(WORN.get(sh, ('colour',)), at):
            worn[s] = None if u32(b, p + 8) == NONE else u32(b, p + 8)
        blend, src, dst = struct.unpack_from('>3I', b, 0x50)
        test, ref = struct.unpack_from('>2I', b, 0x60)
        q = at[0] if at else None
        move, mark = ((0.0, 0.0), 0) if q is None else (struct.unpack_from('>2f', b, q + 0x30) if u32(b, q + 0x38) else (0.0, 0.0), u32(b, q + 0x3C))
        return dict(empty=self.empty(worn), colour=list(v[:3]), shade=list(v[4:7]), shine=list(v[8:11]), power=v[12], worn=worn, shader=sh,
                    wet=dirt.amounts(mark)[0], dirt=dirt.amounts(mark)[1],
                    see='solid' if not blend and not test else 'cut' if not blend or test and ref >= 64 else 'add' if (src, dst) == (1, 1) or dst == 1 else 'soft',
                    both=u32(b, 0x70) == 0, scroll=list(move), pictures=mark >> 16 & 0xFF if mark >> 24 == 0xF1 else 0, hold=mark >> 8 & 0xFF if mark >> 24 == 0xF1 else W.HOLD)

    def set_colours(self, o, m, colour=None, shade=None, light=None, power=None):
        b = self.objs[o].meshes[m]
        for at, v in ((0x80, colour), (0x90, shade), (0xA0, light)):
            if v is not None:
                struct.pack_into('>3f', b, at, *v)
        if power is not None:
            struct.pack_into('>f', b, 0xB0, power)

    def set_see(self, o, m, how):
        """solid, cut (holes), soft (see-through) or add (light)"""
        b, ob = self.objs[o].meshes[m], self.objs[o]
        blend = how in ('soft', 'add')
        struct.pack_into('>3I', b, 0x50, blend, *((1, 1) if how == 'add' else (6, 7)))
        struct.pack_into('>3I', b, 0x60, *{'solid': (0, 0, 1), 'cut': (1, 128, 1), 'soft': (1, 16, 1), 'add': (0, 0, 0)}[how])
        self.passes(ob)

    def set_both(self, o, m, both):
        b = self.objs[o].meshes[m]
        struct.pack_into('>I', b, 0x70, 0 if both else 2)
        self.passes(self.objs[o])

    @staticmethod
    def passes(ob):
        """the game draws the see-through parts after the others: the second table says which ones they are"""
        flags = twice = 0
        for b, r in zip(ob.meshes, ob.recs):
            see, both = u32(b, 0x50), u32(b, 0x70) == 0
            struct.pack_into('>I', r, 8, 8 if see else 2)
            struct.pack_into('>I', r, 0x10, int(bool(see and both)))
            flags |= 8 if see else 2
            twice |= bool(see and both)
        if ob.recs:
            struct.pack_into('>2I', ob.info, 0x2C, flags, twice)

    def set_scroll(self, o, m, u, v):
        """the picture slides: how many times it passes in 256 frames (4.3 seconds), whole numbers only, or it would jump"""
        b = self.objs[o].meshes[m]
        for p in self.layers(b)[:1]:
            struct.pack_into('>2fI', b, p + 0x30, u / 256, v / 256, 255 if u or v else 0)

    def set_pictures(self, o, m, count, hold=W.HOLD):
        """count pictures of the file, from the part's colour picture on, are shown one after the other (doa4mods does it)"""
        b = self.objs[o].meshes[m]
        for p in self.layers(b)[:1]:
            first = u32(b, p + 8)
            if count > 1 and (first == NONE or first + count > len(self.tx)):
                raise ValueError('the pictures of the animation are not in the model')
            struct.pack_into('>I', b, p + 0x3C, dirt.with_amounts(W.moving(count, max(1, min(255, hold))) if count > 1 else 0, *dirt.amounts(u32(b, p + 0x3C))))

    def set_feel(self, o, m, wet, dust):
        """how wet and how dirty a part can get, 0 - 10 (doa4mods: wet.c, dirt.c)"""
        b = self.objs[o].meshes[m]
        for p in self.layers(b)[:1]:
            struct.pack_into('>I', b, p + 0x3C, dirt.with_amounts(u32(b, p + 0x3C), wet, dust))

    def wear(self, o, m, along=0, **put):
        """another picture (its number, None: none) in the slots of a part. The shader follows from what it wears.
        along: the part only comes along with another one, its vertices have this form already"""
        ob = self.objs[o]
        b, now = ob.meshes[m], self.look(o, m)
        worn = {**now['worn'], **{k: self.real(now)[k] for k in ('light', 'normal', 'shine')}, **put}      # without what only the shader wants
        if worn['colour'] is None:
            worn['colour'] = self.helper('white')
        if put.get('colour') is not None and now['worn']['colour'] in self.own:       # its dirt and bruises come along
            self.own.setdefault(put['colour'], list(self.own[now['worn']['colour']]))
        old = now['shader']
        if old not in FORMS:
            if along or any(k != 'colour' for k in put):
                raise ValueError('this part only has a color picture')
            struct.pack_into('>I', b, self.layers(b)[0] + 8, worn['colour'])
            return
        if worn['reflection'] is not None and worn['normal'] is not None:
            raise ValueError('a part can have a reflection or a normal map, not both. Take one of them away first')
        if worn['reflection'] is not None and (worn['light'] is not None or worn['shine'] is not None):
            raise ValueError('a part with a reflection cannot have a UV light or a specular picture. Take them away first')
        form = FORMS[old]
        # the game's plain shader (20) never looks at a specular texture, and the one with a UV light (22) neither
        want = max(0 if along else form, self.needs(worn))
        if worn['reflection'] is not None:
            want = 2
        if along:
            if want > along or want < along == 3 and worn['reflection'] is not None:
                raise ValueError('this part shares its points with a part that has a reflection or a normal map, and a part can only have one of them')
            want = along
        mates = None
        if not along and want == form > self.needs(worn) and any(t is None for t in put.values()):
            # a picture was taken away: back to the simpler shader, or the part would keep the shine of the one with a normal map.
            # The parts that share points with it have to come along, so not while one of them still needs its pictures
            less = max([self.needs(self.real(q)) if q['shader'] in FORMS else 9
                        for q in (self.look(o, k) for k in self.group(o, m)[1:])] + [self.needs(worn)])
            if less < form:
                try:
                    mates = self.reform(o, m, less)
                    want = less
                except ValueError:      # its points cannot be moved: blank pictures then
                    pass
        if want == 3:
            sh = 0x3C if worn['shine'] is not None else 0x34
            worn['light'] = self.helper('white') if worn['light'] is None else worn['light']
            worn['normal'] = self.helper('flat') if worn['normal'] is None else worn['normal']
        elif worn['reflection'] is not None:
            sh = 0x0C
        elif worn['light'] is not None:
            sh = 0x22
        elif want == 2:
            sh = 0x28
            worn['shine'] = self.helper('white') if worn['shine'] is None else worn['shine']
        else:
            sh = old if old in (0x01, 0x02) else 0x20
        if 'shine' in WORN[sh] and (sh != old or put.get('shine') is not None):
            worn['shine'] = self.as_specular(worn['shine'])
        if sh != old:
            if want != form and not along:
                for k in self.reform(o, m, want) if mates is None else mates:
                    self.wear(o, k, want)
            anim = bytes(b[self.layers(b)[0] + 0x30:self.layers(b)[0] + 0x40])
            bump = struct.pack('>4f', 0, 1, 0, 0) if want == 3 else b''
            rows = b''.join(struct.pack('>3I4xI16xf8x16s', i, k, NONE, a, s, anim if not i else b'') for i, (k, a, s) in enumerate(LAYERS[sh]))
            struct.pack_into('>2I', b, 0x18, len(LAYERS[sh]), W.MESH + len(bump))
            struct.pack_into('>I', b, 0x24, W.MESH if bump else 0)
            struct.pack_into('>I', b, 0x30, sh)
            struct.pack_into('>I', b, 0x3C, 1 if sh == 0x0C else NONE)
            b = ob.meshes[m] = bytearray(bytes(b[:W.MESH]) + bump + rows)
        for s, p in zip(WORN[sh], self.layers(b)):
            struct.pack_into('>I', b, p + 8, NONE if worn[s] is None else worn[s])

    def repair(self):
        """parts with a specular texture that the game never shows (saved by doa4mods Mod Manager 1.31 and older) -> how many are right now"""
        n = 0
        for o, ob in enumerate(self.objs):
            for m, b in enumerate(ob.meshes):
                q = self.look(o, m)
                if q['shader'] in (0x20, 0x22) and q['worn'].get('shine') is not None:
                    try:
                        self.wear(o, m, shine=q['worn']['shine'])
                        n += 1
                    except ValueError:
                        pass
        return n

    def as_specular(self, t):
        """the number of a texture of the model -> of one that works as a specular texture"""
        if t is None or t == self.white:
            return t
        if t not in self.right:
            self.pics = self.pics or T.Tpr(self.first)
            p = self.pics.decode(t) if t < len(self.pics.textures) else None
            new = p if p is None else specular(p)
            self.right[t] = t if new is p else self.add_pictures([new], True)
            self.right.setdefault(self.right[t], self.right[t])
        return self.right[t]

    def repair_pattern(self):
        """white specular textures with their pattern in the transparency, on parts where the game only looks at the colors, and wet ones
        -> how many are right now"""
        n = set()
        for o, ob in enumerate(self.objs):
            for m, b in enumerate(ob.meshes):
                q = self.look(o, m)
                t = q['worn'].get('shine')
                if q['shader'] == 0x28 and t is not None and self.white_only(t):
                    struct.pack_into('>I', b, self.layers(b)[1] + 8, self.as_specular(t))
                    n.add(t)
        for r in self.own.values():
            if r[2] is not None and self.as_specular(r[2]) != r[2]:
                n.add(r[2])
                r[2] = self.as_specular(r[2])
        return len(n)

    def white_only(self, t):
        if t not in self.blanks:
            self.pics = self.pics or T.Tpr(self.first)
            p = self.pics.decode(t) if t < len(self.pics.textures) and u32(self.tx[t], 0x14) & 63 == T.DXT5 else None
            self.blanks[t] = p is not None and p[..., :3].min() >= 200 and p[..., 3].min() < p[..., 3].max()
        return self.blanks[t]

    def twin(self, t):
        """another number for the same picture"""
        self.tx.append(bytearray(self.tx[t]))
        return len(self.tx) - 1

    def set_own(self, o, m, what, t):
        """a picture of the model's own (its number, None: none) for the color texture of a part: 0 the dirt, 1 the bruises, 2 the specular
        when it is wet. Every part with this color texture gets it"""
        c = self.look(o, m)['worn']['colour']
        if c is None:
            raise ValueError('this part has no color texture')
        if what == 2 and t is not None:
            t = self.as_specular(t)
            done, why = 0, None
            others = {q['worn'].get('shine') for i, ob in enumerate(self.objs) for k in range(len(ob.meshes)) for q in (self.look(i, k),) if q['worn']['colour'] != c}
            twins = {}                  # a specular texture of its own, so that the preview can change it for these parts only
            for i, ob in enumerate(self.objs):
                for k in range(len(ob.meshes)):
                    q = self.look(i, k)
                    if q['worn']['colour'] != c or not q['power'] > 0:
                        continue
                    try:                # the game can only change a specular texture where there is one
                        s = self.helper('white') if q['worn'].get('shine') is None else q['worn']['shine']
                        if s in others or q['worn'].get('shine') is None:
                            twins.setdefault(s, None)
                            twins[s] = self.twin(s) if twins[s] is None else twins[s]
                            self.wear(i, k, shine=twins[s])
                        done += 1
                    except ValueError as e:
                        why = e
            if not done:
                raise why or ValueError('this part has no specular, so it never looks wet')
        self.own.setdefault(c, [None] * 3)[what] = t

    def can_wear(self, o, m):
        """the slots of a part that can get a picture"""
        return SLOTS if self.look(o, m)['shader'] in FORMS else SLOTS[:1]

    def lists(self, ob, decl):
        """the lists of vertices of every mesh with this decl"""
        ib = self.ib[u32(ob.decls[decl], 8)]
        return {k: np.frombuffer(self.pool, '>u2', u32(x, 0x14), (u32(ib, 12) & ~3) + 2 * u32(x, 0x10)).astype(int)
                for k, x in enumerate(ob.meshes) if u32(x, 8) == decl}

    def group(self, o, m):
        """this mesh and the ones that share vertices with it, or with each other"""
        ob = self.objs[o]
        lists = self.lists(ob, u32(ob.meshes[m], 8))
        group, more = [m], True
        while more:
            have = np.unique(np.concatenate([lists[k] for k in group]))
            more = [k for k, x in lists.items() if k not in group and np.isin(x[x != 0xFFFF], have).any()]
            group += more
        return group

    def reform(self, o, m, want):
        """the vertices of one mesh again with the UV sets and tangents that another shader reads, as a decl of its own. The .cat's
        words for them follow. -> the other meshes that use some of the same vertices: they come along"""
        ob = self.objs[o]
        b = ob.meshes[m]
        was = u32(b, 8)
        d = ob.decls[was]
        words = {}
        if self.cat and len(self.cat) >= 0x20:
            self.cat, words = own_lists(self.cat)
        # the place of a decl that no mesh and nothing in the .cat uses any more, or a new one
        busy = {u32(x, 8) for x in ob.meshes} | {u32(self.cat, a) >> 24 & 0x7F for a, (q, _) in words.items() if q == o}
        to = next((k for k in range(len(ob.decls)) if self.cat and k not in busy), len(ob.decls))
        if to >= 32:                        # with more of them the game moves nothing in this object
            raise ValueError('this part is made of too many pieces for another kind of texture')
        if u32(d, 0x20) and self.cat is None:
            raise ValueError('its .cat file is missing, and the game moves this part with it')
        el, p = [], 0x30
        while struct.unpack_from('>H', d, p)[0] != 0xFF:
            el.append((*struct.unpack_from('>HI', d, p + 2), u32(d, p + 8)))
            p += 12
        lists = self.lists(ob, was)
        group = self.group(o, m)
        ix = np.concatenate([lists[k] for k in group])
        n = len(ix)
        t = u32(d, 0)
        vb, size = u32(d, t), u32(d, t + 4)
        used = np.unique(ix[ix != 0xFFFF])
        v = np.ndarray((u32(d, 0x14), size), np.uint8, bytes(self.pool), u32(self.vb[vb], 12) & ~3)[used]
        cols = {(w >> 16 & 0xFF, w >> 8 & 0xFF): (k, v[:, a:a + SIZE.get(k, 4)]) for a, k, w in el}
        if (3, 0) not in cols or (5, 0) not in cols or cols[5, 0][0] != 0x2C23A5:
            raise ValueError('this part has no UVs or normals, so it can only have a color picture')
        cols = {q: c for q, c in cols.items() if want == 3 or q[0] != 6 and (q[0] != 5 or q[1] < want)}
        for k in range(1, want):
            cols.setdefault((5, k), cols[5, 0])
        new = np.full(0x10000, 0xFFFF)
        new[used] = np.arange(len(used))
        ix = new[ix]
        if want == 3:
            f = lambda q: cols[q][1].copy().view('>f4').astype(float)
            cols[6, 0] = 0x2A23B9, W.tangents(f((0, 0)), f((3, 0)), [new[lists[k]].tolist() for k in group]).astype('>f4').view(np.uint8).reshape(len(used), 12)
        order = sorted(cols, key=lambda q: ((0, 3, 5, 6, 10, 1, 2).index(q[0]) if q[0] in (0, 3, 5, 6, 10, 1, 2) else 9, q[1]))
        e, at, rows = b'', 0, []
        for q in order:
            k, c = cols[q]
            e += struct.pack('>3I', at, k, q[0] << 16 | q[1] << 8)
            at += c.shape[1]
            rows.append(c)
        e += struct.pack('>3I', 0xFF0000, NONE, 0)
        data = np.concatenate(rows, 1).tobytes()
        ob.decls[to:to + 1] = [bytearray(W.pad(struct.pack('>12I', 0x30 + len(e) + 15 & ~15, 1, len(self.ib), n, len(order) + 1, len(used), want, *struct.unpack_from('>5I', d, 0x1C)) + e) +
                                  struct.pack('>4I', len(self.vb), at, 0, 0))]
        for _ in range(3 if u32(d, 0x20) else 1):           # what the game moves is there three times
            self.vb.append(bytearray(struct.pack('>5I', 0x10001, 0, 0xFFFF0000, self.put(data) | 3, (len(data) + 15 & ~15) | 2)))
        data = ix.astype('>u2').tobytes()
        self.ib.append(bytearray(struct.pack('>5I', 0x20001, 0, 0xFFFF0000, self.put(data), len(data) + 15 & ~15)))
        first = 0
        for k in group:
            struct.pack_into('>I', ob.meshes[k], 8, to)
            struct.pack_into('>I', ob.meshes[k], 0x10, first)
            first += len(lists[k])
        if words:
            cat = bytearray(self.cat)
            for a, (q, _) in words.items():
                w = u32(cat, a)
                v, rest = divmod(w & 0xFFFFFE, size)
                if q == o and w >> 24 & 0x7F == was and v < u32(d, 0x14) and new[v] != 0xFFFF:
                    struct.pack_into('>I', cat, a, w & 0x80000001 | to << 24 | int(new[v]) * at + rest)
            self.cat = bytes(cat)
        return group[1:]


# ------------------------------------------------------------------ the .cat

# where a physics record of each type points to others (from the Blender plugin: _swing_pointer_slots)
PTR = {1: tuple(range(0x48, 0x64, 4)), 2: tuple(range(0x38, 0x60, 4)), 4: tuple(range(0x38, 0x64, 4)), 5: tuple(range(0x1C, 0x34, 4)),
       7: tuple(range(4, 0x1C, 4)), 12: (0x40,), 15: (0x68, 0x6C, 0x70, 0x74), 16: tuple(range(0x38, 0x60, 4)) + (0x64,), -5: (4,), -6: (8,)}
SUB = {1: 0x5C, 2: 0x50, 4: 0x50, 5: 0x28, 16: 0x50, -5: 4}


def pointers(d):
    """(where the physics list starts, {the places of all words that count from there})"""
    base, out = u32(d, 8), set()
    if not base or base >= len(d):
        return 0, out

    def sub(o):
        if o and o != NONE:
            out.update(base + o + k for k in (4, 8, 0xC, 0x10, 0x14))
    p, last = base, None
    while p + 8 <= len(d) and d[p] != 0xFF:
        t, o = d[p] - 256 if d[p] >= 0x80 else d[p], u32(d, p + 4)
        if t == -2 and o != NONE:
            t = last
        elif t != -2:
            last = t
        if o and o != NONE:
            out.add(p + 4)
            r = base + o
            out.update(r + f for f in PTR.get(t, ()))
            if t in SUB:
                sub(u32(d, r + SUB[t]))
            if t == 1 and u32(d, r + 0x60):
                a = base + u32(d, r + 0x60)
                out.update(range(a, a + 0x14, 4))
                sub(u32(d, a + 0x10))
            if t == 16 and u32(d, r + 0x60):
                q = base + u32(d, r + 0x60)
                while q < len(d) and d[q] != 0xFF:
                    if d[q] in (0, 2):
                        out.add(q + 0xC)
                    q += 0x10
        p += 8
    return base, out


def insert(d, at, n):
    """n (a multiple of 0x100) empty bytes at a place inside or behind the physics"""
    d = bytearray(d)
    base, words = pointers(d)
    for a in words:
        v = u32(d, a)
        if v and v != NONE and base + v >= at:
            struct.pack_into('>I', d, a, v + n)
    for h in (8, 0xC, 0x14):
        if u32(d, h) and u32(d, h) >= at:
            struct.pack_into('>I', d, h, u32(d, h) + n)
    return bytearray(bytes(d[:at]) + bytes(n) + bytes(d[at:]))


class Shared(ValueError):
    """two objects use the same list of vertices: (where its place is written, where it is)"""


def targets(d):
    """every word of a .cat that says which vertex the game moves: {its place: (object, what it belongs to)}. A word is the number of
    the vertex block << 24 | the place in that block; the highest and the lowest bit are marks of the list"""
    out, now = {}, [0, 0]
    h16 = lambda o: struct.unpack_from('>H', d, o)[0]

    def add(a, ob, what):
        if out.setdefault(a, (ob, what))[0] != ob:
            raise Shared(*now)

    def run(word, n, ob, what):                 # n points, each one for a vertex or more (the lowest bit: another one follows)
        first = a = base + u32(d, word)
        now[:] = word, first
        while n and a + 4 <= len(d) and u32(d, a) != NONE:
            add(a, ob, what)
            n -= not u32(d, a) & 1
            a += 4

    def points(o, lists=1):                     # how many places a list of points has, or so many lists. Its end is a 999
        a, n = base + o, 0
        while lists and a + 16 <= len(d):
            if abs(struct.unpack_from('>f', d, a)[0] - 999) < .001:
                lists -= 1
            else:
                n += 1
            a += 16
        return n

    def normals(a, ob, what):                   # the light on moved vertices is counted anew
        n = h16(a)
        for k in range(n):
            if u32(d, a + 4) and u32(d, base + u32(d, a + 4) + 4 * k):
                add(base + u32(d, a + 4) + 4 * k, ob, what)
        for f in (0x10, 0x14):
            q = base + u32(d, a + f)
            for _ in range(n if q != base else 0):
                for k in range(u32(d, q)):
                    add(q + 4 + 4 * k, ob, what)
                q += 4 + 4 * u32(d, q)

    def chain(target, offs, words, more, count, what):          # words: where the list's place is written
        if target and u32(d, words) and h16(base + target) >= 0xFFFE:
            ob = h16(base + target + 2) & 0x7FF
            run(words, points(offs, count), ob, what)
            if more and more != NONE:
                normals(base + more, ob, what + ' normals')
    base, last = u32(d, 8), None
    p = base
    while base and p + 8 <= len(d) and d[p] != 0xFF:
        t, o = d[p] - 256 if d[p] >= 0x80 else d[p], u32(d, p + 4)
        p += 8
        if t == -2 and o != NONE:
            t = last
        elif t != -2:
            last = t
        if o in (0, NONE) or t == -2:
            continue
        r = base + o
        f = lambda k: u32(d, r + k)
        if t == 1:
            chain(f(0x4C), f(0x50), r + 0x54, f(0x5C), d[r], 'chain')
            if f(0x44):
                add(r + 0x44, d[r + 2], 'chain root')
            if f(0x60):
                a = base + f(0x60)
                chain(u32(d, a), u32(d, a + 4), a + 8, u32(d, a + 16), d[r], 'second chain')
        elif t == 15:
            chain(f(0x6C), f(0x70), r + 0x74, 0, d[r] + 1, 'strap')
        elif t == 2:
            ob = h16(r + 4) & 0x7FF
            if f(0x48):
                n = (d[r + 6] if d[r + 6] <= 30 else 29) * (d[r + 7] if d[r + 7] <= 24 else 23)
                run(r + 0x48, points(f(0x5C), n) if f(0xC) & 0x180 and f(0x5C) else n, ob, 'sheet')
            for k in range(d[r + 6] if f(0x54) else 0):
                if u32(d, base + f(0x54) + 4 * k) != NONE:
                    add(base + f(0x54) + 4 * k, ob, 'sheet row')
            if f(0x50) not in (0, NONE):
                normals(base + f(0x50), ob, 'sheet normals')
        elif t == 5:
            ob = h16(r + 2) & 0x7FF
            if f(0x24):
                n = points(f(0x1C))
                run(r + 0x24, points(f(0x20), n) if f(0x20) else n, ob, 'ring')
            if f(0x28) not in (0, NONE):
                normals(base + f(0x28), ob, 'ring normals')
        elif t == -5:
            normals(base + f(4), h16(r) & 0x7FF, 'normals')
        elif t == -6:
            a, first = base + f(8), True
            while a + 4 <= len(d) and u32(d, a) != NONE:
                add(a, h16(r + 2 if first else r + 4) & 0x7FF, 'seam')
                first = not first and not u32(d, a) & 1
                a += 4
        elif t in (4, 16):
            raise ValueError('its .cat file has a kind of cloth that cannot be moved to other vertices here')
    v = u32(d, 0xC)
    for k in range(9, 14) if v and d[v:v + 3] == b'MPV' else ():
        q = v + u32(d, v + 4 * k)
        if q != v and d[q:q + 3] == b'MPP':
            a = q + u32(d, q + 24)
            while u32(d, a) != NONE:
                add(a, u32(d, q + 12), 'shapes')
                a += 4
    c = u32(d, 0x14)
    for k in range(u32(d, c + 0x18)) if c and d[c:c + 11] == b'MULTI_CLOTH' else ():
        q = c + u32(d, c + u32(d, c + 0x1C) + 4 * k)
        q, o = q + u32(d, q + 0x30), u32(d, q + 0x30)
        while o and d[q:q + 10] == b'GRID_WRITE':
            a, n, ob = q + u32(d, q + 0x14), u32(d, q + 0x24), u32(d, q + 0x18)
            while n and u32(d, a) != NONE:
                if not u32(d, a) >> 31:
                    add(a, ob, 'cloth')
                    n -= 1
                a += 4
            o = u32(d, q + 0x28)
            q += o
    return out


def own_lists(cat):
    """the .cat with a list of its own for every object, so that one of them can change"""
    for _ in range(64):
        try:
            return cat, targets(cat)
        except Shared as e:
            word, first = e.args
            if not word:
                break
            d, end = bytearray(cat), first
            while u32(d, end) != NONE:
                end += 4
            text = W.pad(bytes(d[first:end + 4]), 256)
            after = [u32(d, h) for h in (0xC, 0x14) if u32(d, h) > first]
            at = min(after) if after else len(d) + 255 & ~255
            d = insert(d, at, len(text)) if after else d + bytes(at + len(text) - len(d))
            d[at:at + len(text)] = text
            struct.pack_into('>I', d, word, at - u32(d, 8))
            cat = bytes(d)
    raise ValueError('its .cat file is built in a way that cannot be changed here')


def look_records(cat):
    """[(shine colour key, the 64 bytes)] of the .cat's own list"""
    out, p = [], u32(cat, 4)
    while u32(cat, p):
        if u32(cat, p) & 0xFFFF == 0x400:
            a = u32(cat, p + 4)
            while a and struct.unpack_from('>H', cat, a)[0] != 0xFFFF:
                out.append((u32(cat, a + 4), bytes(cat[a:a + 0x40])))
                a += 0x40
            return out
        p += 4 * (1 + (u32(cat, p) >> 24 & 3))
    return out


def put_looks(cat, rows):
    """the .cat with this list instead. The commands and what they point to lie before the physics, everything there counts from
    the start of the file: the list goes behind them, and the rest of the file moves on as a whole"""
    cmds, p = [], u32(cat, 4)
    while u32(cat, p):
        n = 1 + (u32(cat, p) >> 24 & 3)
        cmds.append((p, cat[p:p + 4 * n]))
        p += 4 * n
    ends = [u32(cat, h) for h in (8, 0xC, 0x14) if u32(cat, h)]
    at = min(ends) if ends else len(cat)
    if p > at:
        raise ValueError('its .cat file is built in a way that cannot be changed here')
    if not rows and not look_records(cat):
        return bytes(cat)
    have = next((q for q, c in cmds if u32(c, 0) & 0xFFFF == 0x400), None)
    old = u32(cat, have + 4) if have is not None else 0
    head = bytearray(cat[:at])
    size = 0x40 * len(look_records(cat)) + 0x40
    if old and (old > max(q for q, _ in cmds) and not any(head[old + size:]) or cmds[0][0] == old + size):     # put there before: again
        head, moved = head[:old], cmds[0][0] > old
        if moved:
            cmds = [(0, c) for _, c in cmds if u32(c, 0) & 0xFFFF != 0x400]
            have = None
    head += bytes(-len(head) % 16)
    new = len(head)
    head += b''.join(rows) + b'\xff\xff' + bytes(0x3E)
    if have is not None:
        struct.pack_into('>I', head, have + 4, new)
    else:                       # a costume without a list: the commands again, with this one behind the first
        t = len(head)
        c = [c for _, c in cmds]
        head += b''.join(c[:1] + [struct.pack('>2I', 0x1000400, new)] + c[1:]) + bytes(8)
        struct.pack_into('>I', head, 4, t)
    head += bytes((at - len(head)) % 0x100)
    for h in (8, 0xC, 0x14):
        if u32(cat, h):
            struct.pack_into('>I', head, h, u32(cat, h) + len(head) - at)
    return bytes(head) + bytes(cat[at:])


def save_looks(model, cat, looks, char, others=()):
    """looks {(object, mesh): {colour, shade, shine, power}} into the model and its .cat. others: the shine keys that other files of
    the costume use. -> .cat"""
    fixed = {**shine.GAME_SHINE_ALL, **shine.GAME_SHINE_CHAR.get(char, {})}
    rows = dict(look_records(cat))
    key = lambda b: shine.shine_key(struct.unpack_from('>4f', b, 0xA0))
    used = {}
    for o, ob in enumerate(model.objs):
        for m, b in enumerate(ob.meshes):
            if (o, m) not in looks:
                used.setdefault(key(b), []).append((o, m))
    taken, done = set(fixed) | set(used) | set(others), {}
    for (o, m), v in looks.items():
        same = tuple(round(x, 4) for x in (*v['colour'], *v['shade'], *v['shine'], v['power']))
        if same not in done:
            s, n = list(v['shine']), 0
            while shine.shine_key((*s, 0)) in taken:       # the nearest colour that nothing else has
                n += 1
                s = [x + (n >> 4 * i & 15) / 255 for i, x in enumerate(v['shine'])]
            k = shine.shine_key((*s, 0))
            taken.add(k)
            rows[k] = struct.pack('>2H2I13f', 3, 0x300, k, NONE, *v['shade'], 0, *v['colour'], 0, *s, 0, v['power'])
            done[same] = s
        model.set_colours(o, m, v['colour'], v['shade'], done[same], v['power'])
        struct.pack_into('>f', model.objs[o].meshes[m], 0xAC, 0)
    now = {key(b) for ob in model.objs for b in ob.meshes}
    first = {k for k, _ in look_records(cat)}
    rows = {k: r for k, r in rows.items() if k in now or k in first and k in others or k in first and not ours(k, r)}
    return put_looks(cat, [r for _, r in sorted(rows.items())])


def ours(key, row):
    """a record in the form that is written here: it can go when no part has its colour any more"""
    return row[:4] == b'\0\3\3\0' and u32(row, 8) == NONE and shine.shine_key((*struct.unpack_from('>3f', row, 0x2C), 0)) == key


# ------------------------------------------------------------------ taunt effects

ROOM = 5            # a fighter has room for five records of the types 6 to 14, a sixth one would write over other values of the game
BONES = {'Head': 1, 'Chest': 0, 'Hips': 2, 'Left hand': 5, 'Right hand': 11, 'Left foot': 3, 'Right foot': 9, 'Left forearm': 4, 'Right forearm': 10,
         'Left shin': 7, 'Right shin': 13, 'Left upper arm': 8, 'Right upper arm': 14, 'Left thigh': 6, 'Right thigh': 12}
# the numbers of an effect, where they are in its record, and what they can be
NUMBERS = {'speed': 4, 'every': 8, 'rise': 0xC, 'size': 0x10, 'growth': 0x14, 'strength': 0x18, 'fade': 0x1C, 'push': 0x20, 'drag': 0x24}
FIRE = dict(kind='particles', speed=.3, every=1.0, rise=.005, size=1.2, growth=-.05, strength=.999, fade=-.1, push=.015, drag=.001, up=90.0, side=0.0, spread=45.0,
            place=[0.0, 0.0, 0.0], bone=1, loop=True, when=0)      # when: 0 a taunt turns it on or off, 1 during attacks
LIGHT = dict(FIRE, kind='light', size=1.0, spread=0.0)
PETALS = dict(FIRE, size=1.0, growth=0.0, fade=-.03, every=2.0, rise=-.0006, push=.02, drag=.0004, spread=180.0, speed=.12, bone=0, place=[0.0, .1, 0.0])
KINDS = {'particles': 0, 'fixed': 2, 'light': 3}        # turned to the camera, turned with the body, a light with a trail


def effect_list(cat):
    """the taunt effects of a costume: [settings]"""
    base, out = u32(cat, 8), []
    p = base
    while base and cat[p] != 0xFF:
        o = u32(cat, p + 4)
        if cat[p] == 12 and o not in (0, NONE):
            r = base + o
            a, b, spread, when = struct.unpack_from('>2h2H', cat, r + 0x28)
            out.append(dict(at=p, kind={2: 'fixed', 3: 'light'}.get(cat[r + 1], 'particles'), bone=cat[r], loop=bool(cat[r + 3]), when=int(when == 1),
                            pictures=list(struct.unpack_from('>%dH' % cat[r + 2], cat, base + u32(cat, r + 0x40))),
                            up=a * 180 / 32768, side=b * 180 / 32768, spread=spread * 180 / 32768, place=list(struct.unpack_from('>3f', cat, r + 0x30)),
                            **{k: struct.unpack_from('>f', cat, r + v)[0] for k, v in NUMBERS.items()}))
        p += 8
    return out


def free_room(cat):
    base, n = u32(cat, 8), ROOM
    p = base
    while base and cat[p] != 0xFF:
        n -= 6 <= cat[p] <= 14
        p += 8
    return n


def _angle(v):
    return (round(v * 32768 / 180) + 32768 & 0xFFFF) - 32768


def _write_effect(d, r, e):
    struct.pack_into('>4B', d, r, e['bone'], KINDS[e['kind']], len(e['pictures']), int(e['loop']))
    for k, at in NUMBERS.items():
        struct.pack_into('>f', d, r + at, e[k])
    struct.pack_into('>2hHh', d, r + 0x28, _angle(e['up']), _angle(e['side']), min(0xFFFF, round(e['spread'] * 32768 / 180)), e.get('when', 0))
    struct.pack_into('>4f', d, r + 0x30, *e['place'], 0)


def change_effect(cat, e):
    """other numbers for an effect that is there (e['at'])"""
    d = bytearray(cat)
    _write_effect(d, u32(d, 8) + u32(d, e['at'] + 4), e)
    return bytes(d)


def effect_bytes(cat, at):
    """(where its record is in the physics part, its first 64 bytes): for the preview"""
    o = u32(cat, at + 4)
    return o, cat[u32(cat, 8) + o:][:64]


def remove_effect(cat, at):
    d, p = bytearray(cat), at
    while d[p] != 0xFF:
        d[p:p + 8] = d[p + 8:p + 16]
        p += 8
    return bytes(d)


def add_effect(cat, e):
    if free_room(cat) < 1:
        raise ValueError('a fighter has room for %d effects, and this costume already has that many' % ROOM)
    d = bytearray(cat)
    if not u32(d, 8):           # no physics yet
        at = u32(d, 0xC) or u32(d, 0x14) or len(d) + 255 & ~255
        d += bytes(max(0, at - len(d)))
        d[at:at] = b'\xff' + bytes(255)
        for h in (0xC, 0x14):
            if u32(d, h) >= at:
                struct.pack_into('>I', d, h, u32(d, h) + 256)
        struct.pack_into('>I', d, 8, at)
    base = p = u32(d, 8)
    while d[p] != 0xFF:
        p += 8
    if p == base:               # the list starts where the room goes: the place itself stays
        d = bytearray(bytes(d[:base]) + bytes(256) + bytes(d[base:]))
        for h in (0xC, 0x14):
            if u32(d, h) > base:
                struct.pack_into('>I', d, h, u32(d, h) + 256)
    else:
        d = insert(d, p, 256)
    d[p + 8] = 0xFF
    after = [u32(d, h) for h in (0xC, 0x14) if u32(d, h) > base]
    a = min(after) if after else len(d) + 255 & ~255
    blob = bytearray(W.pad(bytes(0x60) + struct.pack('>%dH' % len(e['pictures']), *e['pictures']), 256))
    if after:
        d = insert(d, a, len(blob))
    else:
        d += bytes(a + len(blob) - len(d))
    _write_effect(blob, 0, e)
    struct.pack_into('>I', blob, 0x40, a + 0x60 - base)
    d[a:a + len(blob)] = blob
    struct.pack_into('>4BI', d, p, 12, 0, 0, 0, a - base)
    return bytes(d)


def effect_objects(model, pictures, size):
    """a square with each picture, drawn as light -> their object numbers. size: how high it is, in metres"""
    objs = []
    for k, p in enumerate(pictures):
        h, w = p.shape[:2]
        y, x = size / 2, size / 2 * w / h
        pos = np.array([(-x, -y, 0), (x, -y, 0), (-x, y, 0), (x, y, 0)])
        objs.append(W.Obj('p%d' % k, None, (0, 0, 0), pos, np.tile((0., 0, 1), (4, 1)), np.array([(0, 1), (1, 1), (0, 0), (1, 0)], float),
                          [W.Mesh([0, 1, 2, 3], k, True, True, glow=True)]))
    art = []
    for p in pictures:                  # it is added to what is behind: black where the picture is empty
        p = p.copy()
        p[..., :3] = p[..., :3].astype(int) * p[..., 3:] // 255
        p[..., 3] = 255
        art.append(p)
    at = model.absorb(Model(W.model(objs, art)))[1]
    return list(range(at, at + len(objs)))
