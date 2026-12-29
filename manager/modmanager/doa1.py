"""Costumes of Dead or Alive 1 Ultimate for doaimport.py. The .xpr has the pieces of the body and the pictures. The program (.xbe)
has the rest: where the joints are, which piece is what, and what swings. A hand is another piece for every pose, and a face
is another picture for every expression: here both become shapes, which is how DOA4 moves them."""
import ast
import re
import struct

import numpy as np

import doaimport as D
import textures as T
from doaimport import u32

# the numbers of the fighters in the program
WHO = dict(zac=0, tin=1, jan=2, ryu=4, kas=5, gen=6, sam=8, tra=10, rai=11, lei=12)
LINK, PLACES, COSTUMES = 48, 25, 9
HANDS = 20, 15              # where the poses of the left and the right hand start; slots 5 and 11 have the hand at rest
FIST, OTHER, FLAT = 0, 2, 3
# DOA4's hand poses, by what they look like: fists, and the open hand with straight fingers
POSES = {1: FIST, 3: FIST, 4: FLAT, 5: FLAT, 6: FLAT, 10: FLAT, 13: FLAT, 16: FLAT}
AWAY, BEHIND = .0032, .0008     # how far a part of the face goes in when another picture takes its place, and where that one waits
LINING, EDGE = .0004, 1 / 32       # how far the skin behind the cuts lies in, and how much of the picture it reaches into them


class Program:
    """the skeletons in the program"""
    def __init__(self, d):
        self.d, self.sections = d, []
        base, count, table = u32(d, 0x104), u32(d, 0x11C), u32(d, 0x120)
        for i in range(count):
            _, va, _, raw, size = u32(d, table - base + 0x38 * i, 5)
            self.sections.append((va, raw, size))
        self.table, self.chests = self.find(), self.find_chests()
        self.groups = self.find_groups()

    def at(self, va):
        return next((va - a + raw for a, raw, size in self.sections if a <= va < a + size), None)

    def node(self, va):
        """(piece, place, what hangs on it, the next one)"""
        o = self.at(va)
        if o is None or o & 3 or o + LINK > len(self.d) or u32(self.d, o) > 63 or struct.unpack_from('<3f', self.d, o + 28) != (1, 1, 1):
            return None
        return u32(self.d, o), struct.unpack_from('<3f', self.d, o + 4), u32(self.d, o + 40), u32(self.d, o + 44)

    def skeleton(self, va):
        o = self.at(va)
        s = [self.node(v) for v in u32(self.d, o, PLACES)] if o is not None and o + 4 * PLACES <= len(self.d) else []
        return s if s and all(s[:15]) else None

    def find(self):
        """the list of skeletons: nine places for every fighter"""
        want = [i * COSTUMES for i in WHO.values()]
        for _, raw, size in self.sections:
            words = np.frombuffer(self.d, '<u4', min(size, len(self.d) - raw) // 4, raw)
            good = np.zeros(len(words), bool)
            for a, _, n in self.sections:
                good |= (words >= a) & (words < a + n)
            last = max(want)
            if len(words) <= last:
                continue
            hits = np.logical_and.reduce([good[w:len(words) - last + w] for w in want])
            for i in np.flatnonzero(hits):
                if all(self.skeleton(int(words[i + w])) for w in want):
                    return raw + 4 * int(i)
        raise ValueError('The program of Dead or Alive 1 Ultimate does not have the skeletons of its costumes')

    def find_chests(self):
        """{fighter: where the list of the moving points of the chest is}. The program picks the list by the fighter's number"""
        m = re.search(rb'\xb9(....)\xeb.\x83\xf8\x05\x75.\xb9(....)\xeb.\x83\xf8\x0c\x75.\xb9(....)\xeb.\x83\xf8\x0a\x0f\x85....\xb9(....)', self.d, re.S)
        return dict(zip((1, 5, 12, 10), (u32(x, 0) for x in m.groups()))) if m else {}

    def chest(self, name):
        """[(point, how it moves to one end of the swing, and to the other)] of a costume"""
        at = self.at(self.chests.get(WHO[name[:3]], 0))
        lists = [self.at(u32(self.d, at + 4 * (int(name[3:]) + COSTUMES * k))) for k in range(10)] if at is not None else [None]
        if None in lists[4:9] or lists[0] is None:
            return []
        n = self.d[lists[4]]
        ids = np.frombuffer(self.d, '<u2', n, lists[5]) & 0x7FFF
        rest, a, b = (np.frombuffer(self.d, '<f4', 3 * n, o).reshape(n, 3).astype(float) * (1, -1, -1) for o in lists[6:9])
        return [(int(i), tuple((p - r).tolist()), tuple((q - r).tolist())) for i, r, p, q in zip(ids, rest, a, b)]

    def swings(self, name):
        """[(joint, the pull on it, [how far every piece turns, in degrees])] of what swings, in the order of the skeleton. The pull
        is None for what stays still, and the columns of points for a skirt"""
        def number(va, f='<I'):
            o = self.at(va)
            return 0 if o is None else struct.unpack_from(f, self.d, o)[0]
        if self.groups is None:
            return []
        who, costume = WHO[name[:3]], int(name[3:])
        row = 4 * (16 * costume + who)
        o, limits, out = self.at(number(self.groups[0] + row)), number(self.groups[1] + row), []
        while o is not None and self.d[o]:
            count, joint, kind = self.d[o:o + 3]
            o += 3 + count
            if kind == 5:
                out.append((joint, self.skirt(who, costume), []))
                limits += 16
                continue
            turns = [[number(limits + 16 * i + 4 * k, '<i') for k in range(4)] for i in range(count)]
            pull = struct.unpack_from('<4f', self.d, self.at(self.groups[2] + 24 * kind) + 4) if kind else None
            out.append((joint, pull, [[None if v == -1 else v * 360 / 65536 for v in t] for t in turns]))
            limits += 16 * count
        return out

    def skirt(self, who, costume):
        """[(the points of every row from the top, where it hangs, how long every piece is, how far from straight down it rests)] of
        the columns of a skirt. Every column only goes up and down, and the program never lets it hang lower than that"""
        o = self.at(self.groups[3])
        while o is not None and self.d[o] != 0xFF:
            if (self.d[o], self.d[o + 1]) == (who, costume):
                r = self.at(u32(self.d, o + 8))
                points, long, _, roots, _, turns = (self.at(v) for v in u32(self.d, r + 0x34, 6))
                out = []
                for c in range(self.d[r + 5]):
                    n = self.d[r + 6 + c]
                    rows = [[v & 0xFF] + [v >> 8] * (v > 0xFF) for v in struct.unpack_from('<%dH' % n, self.d, points + 8 * c + 2)]
                    x, y, z = struct.unpack_from('<3f', self.d, roots + 12 * c)
                    out.append((rows, (x, y, -z), struct.unpack_from('<%df' % n, self.d, long + 16 * c),
                                [180 - struct.unpack_from('<i', self.d, turns + 16 * (3 * c + i) + 4)[0] * 360 / 65536 for i in range(n)]))
                return out
            o += 12
        return None

    def find_groups(self):
        """where the lists of what swings are: (the pieces, how far they turn, the pulls, the skirts)"""
        a = re.search(rb'\xc0\xe2\x04\x02\xd3\x0f\xb6\xc2\xc1\xe0\x02\x8b\x98(....)\x8b\xa8(....)', self.d, re.S)
        b = re.search(rb'\x8d\x3c\xfd(....)', self.d[a.end():a.end() + 0x80], re.S) if a else None
        c = re.search(rb'\x33\xdb\x57\xbf(....)', self.d, re.S)
        return (*(u32(x, 0) for x in a.groups()), u32(b[1], 0), u32(c[1], 0)) if a and b and c else None

    def pack(self, name):
        """one costume's skeleton as text, for the converter"""
        s = self.skeleton(u32(self.d, self.table + 4 * (COSTUMES * WHO[name[:3]] + int(name[3:]))))
        if s is None:
            return None

        def tree(va, deep=0):
            n = self.node(va) if va and deep < 40 else None
            return [] if n is None else [(n[0], n[1], tree(n[2], deep + 1))] + tree(n[3], deep + 1)
        return b'DOA1' + repr((name, [n and (n[0], n[1], tree(n[2])) for n in s], self.chest(name), self.swings(name))).encode()


def is_program(span):
    """is this the program of Dead or Alive 1 Ultimate?"""
    return span.read(0, 4) == b'XBEH' and re.search(rb'(?i)\\doa1\\data\\', span.read()) is not None


class Model(D.Xpr):
    def part(self, o):
        d, p = self.d, D.Part()
        nv, vb, ni, ib = u32(d, o + 0x10, 4)
        nv &= 0xFFFF
        v = np.frombuffer(d, '<f4', nv * 8, vb).reshape(nv, 8).astype(float)
        p.pos, p.nrm, p.uv = v[:, :3], v[:, 3:6], v[:, 6:8]
        idx, b, p.meshes, found = np.frombuffer(d, '<u2', ni, ib), o + 0x60, [], []
        while u32(d, b) & 0xFFFFFFF0 == 0x80000000:
            runs = [u32(d, b + 0x84 + 16 * k, 4) for k in range(u32(d, b + 0x7C))]
            # strips joined by two repeated points
            s = idx[runs[0][1]:runs[-1][1] + runs[-1][2] + 2 + 2 * (len(runs) > 1)].tolist() if runs else []
            if len(s) > 2 and max(s) < nv:
                # the strips face either way: this game draws both sides of everything
                found.append((s, u32(d, b + 0x6C) if u32(d, b + 0x68) else None, bool(u32(d, b + 0x70)), True,
                                 (len(p.meshes), None, struct.unpack_from('<17f', d, b + 0x24), 0)))
            b += 4 * u32(d, b + 4)
        smooth(p, [s for s, *_ in found])
        p.meshes = [(D.outward(s, p.pos, p.nrm), *rest) for s, *rest in found]
        return p

    def picture(self, i):
        t = self.texture(i)
        return (T.picture(*t) if isinstance(t, tuple) else t).astype(int)


def smooth(p, strips):
    """Many pieces were made for flat light: a triangle has the right direction at one of its corners at best, and the other corners
    have the ones of its neighbours. These get smooth directions the way this game makes them for its smooth pieces: at every
    point all the faces around it, by the angle they have there"""
    t = np.array([s[i:i + 3] for s in strips for i in range(len(s) - 2)], int).reshape(-1, 3)
    f = np.cross(p.pos[t[:, 1]] - p.pos[t[:, 0]], p.pos[t[:, 2]] - p.pos[t[:, 0]])
    big = np.linalg.norm(f, axis=1) > 1e-10
    t, f = t[big], f[big]
    if not len(t):
        return
    f /= np.linalg.norm(f, axis=1)[:, None]
    _, spot = np.unique(np.round(p.pos, 4), axis=0, return_inverse=True)
    spot = spot.reshape(-1)
    seen = {}
    for s, n in zip(spot, np.round(p.nrm, 1)):
        seen.setdefault(int(s), set()).add(tuple(n))
    if np.mean([len(x) > 1 for x in seen.values()]) < .4:
        return                          # this one is smooth, its few hard edges are meant
    # faces that share an edge look to the same side of the piece
    edges = {}
    for i, tri in enumerate(spot[t].tolist()):
        for a, b in zip(tri, tri[1:] + tri[:1]):
            edges.setdefault((min(a, b), max(a, b)), []).append((i, a < b))
    near = [[] for _ in t]
    for e in edges.values():
        if len(e) == 2:
            (i, a), (j, b) = e
            near[i].append((j, a == b))
            near[j].append((i, a == b))
    side = np.zeros(len(t))
    for first in range(len(t)):
        if side[first]:
            continue
        side[first], group = 1, [first]
        for i in group:
            for j, other in near[i]:
                if not side[j]:
                    side[j] = -side[i] if other else side[i]
                    group.append(j)
        best = f[group] * side[group][:, None]
        fit = np.einsum('ij,ikj->ik', best, p.nrm[t[group]])
        if fit.sum() < 0:
            side[group] *= -1
    f *= side[:, None]
    q = p.pos[t]
    lines = [q[:, (k + 1) % 3] - q[:, k] for k in range(3)]
    lines = [x / np.linalg.norm(x, axis=1)[:, None] for x in lines]
    wide = np.stack([np.arccos(np.clip(-(lines[k] * lines[k - 1]).sum(1), -1, 1)) for k in range(3)], 1)
    at, own = {}, {}
    for i, k in np.ndindex(t.shape):
        at.setdefault(int(spot[t[i, k]]), []).append(f[i] * wide[i, k])
        own[int(t[i, k])] = own.get(int(t[i, k]), 0) + f[i] * wide[i, k]
    p.nrm = p.nrm.copy()
    for v, me in own.items():
        all_ = np.array(at[int(spot[v])])
        n = all_[all_ @ me > -.17 * np.linalg.norm(all_, axis=1) * np.linalg.norm(me)].sum(0)     # not the back of a thin piece
        if np.linalg.norm(n) > 1e-6:
            p.nrm[v] = n / np.linalg.norm(n)


def add(p, q, move=(0, 0, 0)):
    """puts the piece q into the piece p. -> the first of its points"""
    n = len(p.pos)
    p.pos, p.nrm, p.uv = np.concatenate([p.pos, q.pos + np.array(move)]), np.concatenate([p.nrm, q.nrm]), np.concatenate([p.uv, q.uv])
    p.meshes = p.meshes + [([v if v == 0xFFFF else v + n for v in s], *rest) for s, *rest in q.meshes]
    return n


class Body(D.Cat):
    """what doaimport.Cat has for a costume of DOA2 Ultimate"""
    def __init__(self, name, skeleton, model, chest=(), swings=()):
        self.name, self.m, self.s = name, model, skeleton
        self.main = {j: skeleton[j][0] for j in range(15)}
        self.extra, self.twist, self.low, self.same, self.added, self.commands, self.moves = [], [], {}, [], [], {}, []
        self.b, self.d = 0x40, bytes(0x40) + b'\xff' + bytes(0x3F)
        self.face = {'eyes': [], 'mouth': []}
        rules = {j: [s[1:] for s in swings if s[0] == j] for j in range(15)}
        chains = [c for j in range(15) for c in self.wear(j, rules[j])]
        for j in 5, 11:
            self.hand(j)
        self.expressions()
        for j, k in self.main.items():
            if j in D.TURN:
                p = model.parts[k]
                p.pos, p.nrm = p.pos @ D.TURN[j].T, p.nrm @ D.TURN[j].T
        for c in chains:
            self.swing(*c)
        self.bust, p = [], model.parts[self.main[0]]
        chest = {i: (a, b) for i, a, b in chest if i < len(p.pos)}
        if chest:
            ids = np.array(sorted(chest))
            self.bust = [(self.main[0], False, ids, None, [(p.pos[ids] + d, None) for d in [np.zeros(3)] + [np.array([chest[i][k] for i in ids]) for k in (0, 1)]])]

    def places(self):
        """the joints like in doaimport.JOINTS. The eyes do not move in this game. They are as high as in DOA2 Ultimate, but the
        joint of the neck is lower: from there it is further to the eyes"""
        like = D.JOINTS.get({'sam': 'bay', 'tra': 'kas', 'rai': 'bay'}.get(self.name[:3], self.name[:3]))
        out = {j: self.s[j][1] for j in range(15)}
        out.update({j: tuple(np.array(like[1]) + like[j] - self.s[1][1]) for j in (17, 21)})
        out[2] = (0, 0, 0)
        return out

    def wear(self, j, rules):
        """what hangs on a joint. The program says what of it swings, and which way it points when it is still"""
        p, out = self.m.parts[self.main[j]], []

        def fix(nodes, at):
            for k, move, more in nodes:
                spot = at + np.array(move)
                if k < len(self.m.parts) and len(self.m.parts[k].pos):
                    first = add(p, self.m.parts[k], spot)
                    if at is start:
                        tops.append((first, len(self.m.parts[k].pos)))
                fix(more, spot)
        for node, (pull, turns) in zip(self.s[j][2], rules + [(None, [])] * len(self.s[j][2])):
            start, tops = np.zeros(3), []
            if not turns or pull is None:
                fix([node], start)
                if pull and tops:
                    out += [(j, 'skirt', c) for c in self.columns(j, p, *tops[0], pull)]
                continue
            line, at, turn, way = [], start, np.eye(3), None
            for limit in turns:
                k, move, more = node
                at = at + turn @ np.array(move)
                turn, way = rest(pull, limit)
                q, t = self.m.parts[k], D.Part()
                t.pos, t.nrm, t.uv, t.meshes = q.pos @ turn.T, q.nrm @ turn.T, q.uv, q.meshes
                if line and np.linalg.norm(at - line[-1][0]) < .005:        # two pieces in one place are one link
                    line[-1][2] += len(q.pos)
                    add(p, t, at)
                elif len(q.pos):
                    line.append([at, add(p, t, at), len(q.pos), way])
                if not more:
                    break
                node = more[0]
            if line:
                free = min([t[1] - t[0] for t in turns if None not in t[:2]] or [360])
                out.append((j, line, pull[0], free))
        return out

    def columns(self, j, p, first, n, columns):
        """the columns of a skirt: (where it hangs, the points of every row). The model has it spread out like an umbrella, the
        program lets it hang down: so it does here"""
        own, out = p.pos[first:first + n].copy(), []
        for rows, root, long, down in columns:
            rows = [sorted({first + int(i) for v in row for i in np.flatnonzero(np.abs(own - own[v]).max(1) < 1e-4)}) for row in rows]
            made = [np.array(root), *(p.pos[row].mean(0) for row in rows)]
            away = (made[-1] - made[0]) * (1, 0, 1)
            away, at = away / np.linalg.norm(away), made[0]
            for i, row in enumerate(rows):
                link = made[i + 1] - made[i]
                lean = np.arctan2(link @ away, -link[1])
                a = np.radians(min(down[i], (90, 15, 5)[i])) - lean        # lower than in the program, so that it covers the body
                if a > -.17:        # hangs well enough
                    at, a = at + link, 0
                else:
                    at = at + long[i] * (np.sin(a + lean) * away - (0, np.cos(a + lean), 0))
                p.pos[row] += at - made[i + 1]                  # the light goes with it
                lean = p.nrm[row] @ away
                up = p.nrm[row][:, 1]
                p.nrm[row] += np.outer(lean * (np.cos(a) - 1) - up * np.sin(a), away) + np.outer(up * (np.cos(a) - 1) + lean * np.sin(a), (0, 1, 0))
            out.append((made[0], rows))
        return out if j == 0 else self.finer(p, out)        # a coat hangs beside the legs, a few points do for it

    def finer(self, p, columns):
        """cuts every face of a skirt in four, so that it bends around the legs. A few points alone left the cloth between them inside
        the legs. The new points follow the round of the skirt, and all of them hang outside of what they bump into"""
        place, hangs = {}, {(c, c): np.array(root) for c, (root, _) in enumerate(columns)}      # (column, column next to it), row
        for c, (_, rows) in enumerate(columns):
            place.update({v: ((c, c), 2 * i + 2) for i, row in enumerate(rows) for v in row})
        middle, new, pos, nrm, uv = np.mean(list(hangs.values()), 0), {}, [*p.pos], [*p.nrm], [*p.uv]

        def between(a, b):
            key = min(a, b), max(a, b)
            if key not in new:
                at, x, y = (pos[a] + pos[b]) / 2, place.get(a), place.get(b)
                if x or y:
                    x, y = x or (y[0], 0), y or (x[0], 0)
                    side = tuple(sorted((x[0][0], y[0][0])))
                    hangs.setdefault(side, (hangs[side[0], side[0]] + hangs[side[1], side[1]]) / 2)
                    if a in place and b in place:
                        wide = [np.hypot(*(pos[v] - middle)[[0, 2]]) for v in (a, b)]
                        flat = (at - middle) * (1, 0, 1)
                        at = at + flat * (np.mean(wide) / max(np.linalg.norm(flat), 1e-6) - 1) * (side[0] != side[1])
                    place[len(pos)] = side, (x[1] + y[1]) // 2
                n = nrm[a] + nrm[b]
                new[key] = len(pos)
                pos.append(at), nrm.append(n / max(np.linalg.norm(n), 1e-6)), uv.append((uv[a] + uv[b]) / 2)
            return new[key]
        # the faces next to the skirt get the same new points on the edge they share, so that no gaps open there
        old, meshes, cut, split = set(place), [], [], set()
        edge = lambda a, b: frozenset((tuple(np.round(p.pos[a], 4)), tuple(np.round(p.pos[b], 4))))
        for strip, *_ in p.meshes:
            faces = []
            for run in ''.join(chr(v) for v in strip).split('\uffff'):
                run = [ord(v) for v in run]
                faces += [t if i % 2 == 0 else (t[1], t[0], t[2]) for i, t in enumerate(zip(run, run[1:], run[2:])) if len(set(t)) == 3]
            cut.append(faces)
            split |= {edge(t[k - 1], t[k]) for t in faces if old & set(t) for k in range(3)}
        for (strip, *more), faces in zip(p.meshes, cut):
            out = []
            for t in faces:
                k = [i for i in range(3) if edge(t[i], t[(i + 1) % 3]) in split]
                if len(k) == 3:
                    x, y, z = (between(t[i], t[(i + 1) % 3]) for i in range(3))
                    out += [(t[0], x, z), (x, t[1], y), (z, y, t[2]), (x, y, z)]
                elif k:
                    first = k[0] if len(k) == 1 or (k[0] + 1) % 3 == k[1] else k[1]
                    a, b, c = t[first], t[(first + 1) % 3], t[(first + 2) % 3]
                    x = between(a, b)
                    y = between(b, c) if len(k) == 2 else None
                    out += [(a, x, c), (x, b, c)] if y is None else [(a, x, c), (x, b, y), (x, y, c)]
                else:
                    out.append(t)
            meshes.append((strips(out) if len(out) > len(faces) else strip, *more))
        p.pos, p.nrm, p.uv, p.meshes = np.array(pos), np.array(nrm), np.array(uv), meshes
        self.around = self.legs()           # the legs still have the axes of the old game here
        out, what = [], self.around
        for side, root in hangs.items():
            rows = {}
            for v, (c, row) in place.items():
                if c == side:
                    rows.setdefault(row, []).append(v)
            rows = [g for row, g in sorted(rows.items()) if row]
            way = (p.pos[rows[-1]].mean(0) - root) * (1, 0, 1)
            for g in rows:
                at = p.pos[g].mean(0)
                p.pos[g] += outside(at, what, way / np.linalg.norm(way)) - at
            out.append((root, rows))
        return out

    def legs(self):
        """the hips and thighs as a skirt bumps into them: (bone, kind, numbers, where the bone is), with some room"""
        at = {b: np.array(self.s[b][1]) for b in (6, 12)}
        out = [(2, 4, (0, .02, -.03, .15, .19, .115), np.zeros(3))]
        for b in 6, 12:
            leg = self.m.parts[self.main[b]].pos @ D.TURN[b].T
            leg = leg[(leg[:, 1] < -.05) & (leg[:, 1] > -.3)]
            middle = (leg.max(0) + leg.min(0)) / 2
            thick = np.quantile(np.linalg.norm((leg - middle)[:, [0, 2]], axis=1), .7) + ROOM
            # as round as the leg on the outside, and past the middle on the inside: the front must not slip between the legs
            x = sorted((middle[0] + (thick if b == 6 else -thick), (-GAP if b == 6 else GAP) - at[b][0]))
            out.append((b, 1, (*x, -.45, HIGH, middle[2] - thick, middle[2] + thick), at[b]))
        return out

    def swing(self, j, line, weight, free=360):
        """a chain: the top of every piece moves with the one above it, so that no gaps open between them"""
        p, turn = self.m.parts[self.main[j]], D.TURN.get(j, np.eye(3))
        if line == 'skirt':
            root, groups = weight
            ends = np.array([p.pos[g].mean(0) for g in groups])
            links = np.diff([root, *ends], axis=0)
            step, ways = float(np.linalg.norm(links, axis=1).mean()), links / np.linalg.norm(links, axis=1)[:, None]
            hits, weight = [2, 6, 12], 1
        else:
            spots, ways = [turn @ s for s, *_ in line], np.array([turn @ w for *_, w in line])
            last = p.pos[line[-1][1]:line[-1][1] + line[-1][2]]
            size = [np.linalg.norm(b - a) for a, b in zip(spots, spots[1:])] + [max(((last - spots[-1]) @ ways[-1]).max(), .01)]
            step, groups, root, hits = float(np.mean(size)), [[] for _ in line], spots[0], {1: [0], 2: [2]}.get(j, [])
            for i, (_, first, n, _) in enumerate(line):
                deep = (p.pos[first:first + n] - spots[i]) @ ways[i] / size[i]
                for v, x in enumerate(deep):
                    if x >= .5 or len(line) == 1 and x > .15:
                        groups[i].append(first + v)
                    elif i:
                        groups[i - 1].append(first + v)
        if all(groups):
            moves = SKIRT if line == 'skirt' and j == 2 else (.3, .6, .5, .012)
            still = hold(ways, step, weight, free, *moves[2:])
            nodes = root + step * np.cumsum(still[0], 0)
            hits = [shape(b, kind, *v) for b, kind, v, _ in self.around] if line == 'skirt' and j == 2 else [self.hit(j, b, nodes) for b in hits]
            D.hang(self, self.main[j], j, groups, step, tuple(map(float, root)), b''.join(hits), still, moves)

    def hit(self, j, bone, nodes):
        """what a chain of a joint bumps into on a bone. What it touches when it is still would push it away for ever"""
        at = {2: np.zeros(3), 0: np.array(self.s[0][1]), 6: np.array(self.s[6][1]), 12: np.array(self.s[12][1])}
        at[1] = at[0] + self.s[1][1]
        nodes = nodes + at[j] - at[bone]
        if bone in HITS:
            s = np.array(HITS[bone])
            return shape(bone, 4, *s) if (np.linalg.norm((nodes - s[:3]) / s[3:], axis=1) > 1).all() else b''
        leg = self.m.parts[self.main[bone]].pos         # a thigh: it has the axes of DOA4 by now
        n = nodes
        low, high = np.quantile(leg[:, 1], (.05, .95))
        middle = (leg.max(0) + leg.min(0)) / 2
        thick = np.quantile(np.linalg.norm((leg - middle)[:, [0, 2]], axis=1), .8)
        far = n - np.stack([np.full(len(n), middle[0]), np.clip(n[:, 1], low + thick, high - thick), np.full(len(n), middle[2])], 1)
        thick = min(thick, np.linalg.norm(far, axis=1).min() - .003)
        return shape(bone, 2, 1, middle[0], middle[2], thick, low + thick, high - thick) if thick > .03 else b''

    def hand(self, j):
        """all poses in one piece: the ones that are not on show are a point in the middle of the hand"""
        p, first = self.m.parts[self.main[j]], HANDS[j == 11]
        have, runs = [None] + [i for i in range(5) if self.s[first + i] and len(self.m.parts[self.s[first + i][0]].pos)], [(0, len(p.pos))]
        side = np.abs(p.pos[:, 0]).argmax()
        reach = p.pos[side, 0]
        inside = p.pos[np.abs(p.pos[:, 0] / reach - .4) < .25]
        middle = (inside if len(inside) else p.pos).mean(0)
        for i in have[1:]:
            q = self.m.parts[self.s[first + i][0]]
            runs.append((add(p, q), len(q.pos)))
        full, frames = p.pos.copy(), []
        for a, n in runs:
            f = np.tile(middle, (len(full), 1))
            f[a:a + n] = full[a:a + n]
            frames.append((f, p.nrm))
        p.pos = frames[0][0].copy()
        self.moves.append((self.main[j], False, np.arange(len(full)), np.arange(len(full)), frames))
        self.fingers = have

    def expressions(self):
        """The last seven pictures are the face again: 1 is hurt, 2, 4 and 6 have the mouth open, 3 and 5 blink or smile. The eyes
        and the mouth are cut out of the face, and get a copy with every picture that waits just behind them"""
        m, k = self.m, self.main[1]
        p, first = m.parts[k], len(m.textures) - 7
        used = {t for q in m.parts for _, t, *_ in q.meshes}
        if first < 0 or first in used:
            return
        rest, faces = m.picture(first)[..., :3], {}
        for i in range(1, 7):
            if m.textures[first + i][:3] != m.textures[first][:3]:
                continue
            f = m.picture(first + i)[..., :3]
            if (np.abs(f - rest).sum(2) > 60).mean() < .3:      # some files have other pictures there
                faces[i] = f
        worn = [i for i, q in enumerate(p.meshes) if q[1] is not None and m.textures[q[1]][:3] == m.textures[first][:3]]
        spots = np.logical_or.reduce([np.abs(f - rest).sum(2) > 60 for f in faces.values()]) if faces else np.zeros(rest.shape[:2], bool)
        worn = [i for i in worn if spots.any() and min(np.median(np.abs(m.picture(p.meshes[i][1])[..., :3] - f).sum(2)[spots]) for f in [rest, *faces.values()]) < 45]
        if not worn or not faces:
            return
        h, w = rest.shape[:2]
        change = {i: np.abs(f - rest).sum(2) > 30 for i, f in faces.items()}
        rows = np.flatnonzero(np.logical_or.reduce(list(change.values())).sum(1) > 1)
        if not len(rows):
            return
        cut = np.flatnonzero(np.diff(rows) > h // 40)
        bands = np.split(rows, cut + 1)
        boxes = {}
        for band in bands:
            if len(band) < h // 40:
                continue
            mask = np.zeros((h, w), bool)
            mask[band[0]:band[-1] + 1] = True
            y = self.height(p, worn, (band[0] + band[-1] + 1) / 2 / h)
            if y is None:
                continue            # nothing of the face shows it
            what = 'eyes' if y > .119 else 'mouth'
            x = np.flatnonzero(np.logical_or.reduce([c & mask for c in change.values()]).any(0))
            a = max(x[0] - 2, 0) / w, max(band[0] - 2, 0) / h, min(x[-1] + 3, w) / w, min(band[-1] + 3, h) / h
            b = boxes.get(what, a)
            boxes[what] = min(a[0], b[0]), min(a[1], b[1]), max(a[2], b[2]), max(a[3], b[3])
        self.line(p, worn, boxes.values())
        boxes = {what: (max(a - EDGE, 0), max(b - EDGE, 0), min(c + EDGE, 1), min(d + EDGE, 1)) for what, (a, b, c, d) in boxes.items()}
        for what, box in boxes.items():
            y, x = slice(round(box[1] * h), round(box[3] * h)), slice(round(box[0] * w), round(box[2] * w))
            part = {0: rest[y, x], **{i: f[y, x] for i, f in faces.items()}}
            far = lambda a, b: np.abs(part[a] - part[b]).sum(2).mean() if a in part and b in part else 1e9
            still = [i for i in part if i and far(0, i) < .5]
            if what == 'eyes':
                shut = [i for i in (3, 5) if i in part and i not in still and far(i, 1) < far(i, 0)] or [1] * (1 in part and 1 not in still)
                blink = min(shut, key=lambda i: far(0, i)) if shut else 0
                show = {1: blink, 2: blink, 101: 1 if 1 in part and 1 not in still else blink}
            else:
                small, mid, wide, hurt = [i if i in part and i not in still else 0 for i in (6, 2, 4, 1)]
                smile = next((i for i in (5, 3) if i in part and i not in still and min(far(i, 4), far(i, 2), far(i, 1)) > 1), 0)
                show = {2: mid, 3: wide, 4: small, 5: mid, 6: small, 7: wide, 101: hurt, 102: smile, 103: wide or mid}
            self.cut(k, worn, what, box, first, show)

    def line(self, p, worn, boxes):
        """puts the skin around the boxes a second time just behind the face. The parts that are cut out move, and never come back to
        the very same place: without it the background shines through along the cuts"""
        data, spot = np.concatenate([p.pos, p.nrm, p.uv], 1), [tuple(np.round(x, 5)) for x in p.pos]
        out = {}
        tris = {i: D.triangles(p.meshes[i][0]) for i in worn}
        face = {spot[v] for i in worn for t in tris[i] for v in t}
        for i, q in enumerate(p.meshes):        # and what comes next to the picture of the face, like the sides of the head
            if i not in tris and not q[2]:
                tris[i] = [t for t in D.triangles(q[0]) if sum(spot[v] in face for v in t) > 1]
        for i in tris:
            for v in {v for t in tris[i] for v in t}:
                out[spot[v]] = out.get(spot[v], 0) + p.nrm[v]
        boxes = [np.clip(box, EDGE, 1 - EDGE) for box in boxes]
        for i in tris:
            s, t, *look = p.meshes[i]
            left = []
            for tri in tris[i]:
                poly = data[tri]
                poly[:, :3] -= [LINING * out[spot[v]] / max(np.linalg.norm(out[spot[v]]), 1e-6) for v in tri]
                parts, base = [poly], np.floor(poly[:, 6:8].mean(0))
                for box in boxes if i in worn else ():
                    around = []
                    for q in parts:
                        for axis, limit, sign in (6, box[0], 1), (6, box[2], -1), (7, box[1], 1), (7, box[3], -1):
                            q, rest = split(q, axis, limit + base[axis - 6], sign)
                            if len(rest) > 2:
                                around.append(rest)
                            if len(q) < 3:
                                break
                    parts = around
                left += parts
            cut, n = [], len(p.pos)
            for q in left:
                cut += [[n, n + k, n + k + 1] for k in range(1, len(q) - 1)]
                n += len(q)
            if left:
                q = np.concatenate(left)
                p.pos, p.nrm, p.uv = (np.concatenate([a, b]) for a, b in ((p.pos, q[:, :3]), (p.nrm, q[:, 3:6]), (p.uv, q[:, 6:8])))
                p.meshes = p.meshes + [(strips(cut), t, *look)]

    def height(self, p, worn, v):
        """how high a row of the picture is on the face"""
        tris = [t for i in worn for t in D.triangles(p.meshes[i][0])]
        best = []
        for t in tris:                  # the row crosses the edges of the face's triangles there
            for a, b in zip(t, t[1:] + t[:1]):
                (ua, va), (ub, vb) = p.uv[a] % 1.0001, p.uv[b] % 1.0001
                if (va - v) * (vb - v) <= 0 and va != vb:
                    f = (v - va) / (vb - va)
                    best.append((abs(ua + f * (ub - ua) - .5), p.pos[a][1] + f * (p.pos[b][1] - p.pos[a][1])))
        return min(best)[1] if best else None

    def cut(self, k, worn, what, box, first, show):
        """cuts the box of the picture out of the face, and gives it a copy for every other picture"""
        p, taken, faces = self.m.parts[k], [], sorted({i for i in show.values() if i})
        if not faces:
            return
        data = np.concatenate([p.pos, p.nrm, p.uv], 1)
        new, names = [], {}

        def points(rows):
            out = []
            for x in rows:
                key = tuple(np.round(x, 6))
                if key not in names:
                    names[key] = len(data) + len(new)
                    new.append(x)
                out.append(names[key])
            return out
        for i in worn:
            s, t, *look = p.meshes[i]
            keep = []
            for tri in D.triangles(s):
                poly, base, rest = data[tri], np.floor(data[tri][:, 6:8].mean(0)), []
                for axis, limit, sign in (6, box[0], 1), (6, box[2], -1), (7, box[1], 1), (7, box[3], -1):
                    poly, out = split(poly, axis, limit + base[axis - 6], sign)
                    if len(out) > 2:
                        rest.append(out)
                    if len(poly) < 3:
                        break
                if len(poly) < 3:
                    keep.append(tri)
                    continue
                taken.append(poly)
                for q in rest:
                    ids = points(q)
                    keep += [[ids[0], ids[n], ids[n + 1]] for n in range(1, len(ids) - 1)]
            p.meshes[i] = (strips(keep), t, *look)
        if not taken:
            return
        own, names, start = [], {}, len(data) + len(new)
        tris = []
        for poly in taken:
            ids = []
            for x in poly:
                key = tuple(np.round(x, 6))
                if key not in names:
                    names[key] = len(own)
                    own.append(x)
                ids.append(names[key])
            tris += [[ids[0], ids[n], ids[n + 1]] for n in range(1, len(ids) - 1)]
        own = np.array(own)
        out = {}                        # which way is out, the same for all points of one place
        for x in own:
            out[tuple(np.round(x[:3], 5))] = out.get(tuple(np.round(x[:3], 5)), 0) + x[3:6]
        out = np.array([out[tuple(np.round(x[:3], 5))] for x in own])
        out /= np.maximum(np.linalg.norm(out, axis=1), 1e-6)[:, None]
        n, all_ = len(own), [own] * (len(faces) + 1)
        _, t, *look = p.meshes[worn[0]]
        for c, i in enumerate([None] + faces):
            p.meshes = p.meshes + [(strips([[v + start + c * n for v in tri] for tri in tris]), t if i is None else first + i, *look)]
        data = np.concatenate([data] + ([np.array(new)] if new else []) + all_)
        full, frames = np.tile(own[:, :3], (len(faces) + 1, 1)), []
        away = np.tile(out, (len(faces) + 1, 1))
        for f in range(len(faces) + 1):
            deep = np.full(len(full), BEHIND)
            deep[:n] = AWAY
            deep[f * n:f * n + n] = 0
            frames.append((full - away * deep[:, None], None))
        p.pos, p.nrm, p.uv = data[:, :3], data[:, 3:6], data[:, 6:8]
        p.pos[start:] = frames[0][0]
        p.meshes = [q for q in p.meshes if q[0]]
        p.alone = True                  # the edge of the hole stays where it is
        self.face[what] = [(0, 0)] + [(pose, faces.index(i) + 1 if i else 0) for pose, i in show.items()]
        self.moves.append((k, False, np.arange(start, start + len(full)), None, frames))

    def joints(self):
        return []

    def shapes(self):
        out, k = [q for q in self.moves if q[3] is not None], self.main[1]
        face = [q for q in self.moves if q[3] is None]
        if face and not self.face['eyes']:      # what comes first are the eyes
            out.append((k, False, np.zeros(1, int), None, [(self.m.parts[k].pos[:1], None)]))
        return out + self.bust + sorted(face, key=lambda q: (self.where_is(q) != 'eyes'))

    def where_is(self, move):
        return 'eyes' if move is next((q for q in self.moves if q[3] is None), None) and self.face['eyes'] else 'mouth'

    def poses(self):
        out = {}
        if len(self.fingers) > 1:
            best = lambda i: self.fingers.index(i) if i in self.fingers else 0
            out['hand'] = [(0, 0)] + [(pose, best(i)) for pose, i in POSES.items()], []
        out.update({what: (pairs, []) for what, pairs in self.face.items() if pairs})
        return out


def split(poly, axis, limit, sign):
    """cuts a polygon in two at a line of the picture. -> (the part inside, the part outside)"""
    side = (poly[:, axis] - limit) * sign
    if (side >= -1e-7).all():
        return poly, poly[:0]
    if (side <= 1e-7).all():
        return poly[:0], poly
    a, b = [], []
    for i in range(len(poly)):
        p, q, s, t = poly[i], poly[(i + 1) % len(poly)], side[i], side[(i + 1) % len(poly)]
        if s >= 0:
            a.append(p)
        if s <= 0:
            b.append(p)
        if s * t < 0:
            x = p + (q - p) * s / (s - t)
            x[axis] = limit
            a.append(x)
            b.append(x)
    return np.array(a), np.array(b)


def strips(tris):
    return [v for i, t in enumerate(tris) for v in ([0xFFFF] if i else []) + list(t)]


def shape(slot, kind, *v):
    """something hair and cloth must not go through"""
    return struct.pack('<4B6f', slot, kind, 0, 0, *map(float, v))


def outside(p, shapes, way):
    """the nearest place in one direction that is not inside of a shape"""
    def inside(kind, v, q):
        if kind == 4:
            return np.linalg.norm((q - v[:3]) / v[3:]) < 1.01
        low, high = np.array(v[::2]), np.array(v[1::2])
        thick = (high[2] - low[2]) / 2 + .002
        return np.linalg.norm(q - np.clip(q, low + thick, high - thick)) < thick
    p = np.array(p, float)
    for _ in range(100):
        if not any(inside(kind, v, p - at) for _, kind, v, at in shapes):
            break
        p = p + .002 * way
    return p


def rest(pull, limits):
    """which way a piece points when it is still: where it is pulled to, as far as it may turn. The pieces are made hanging down,
    also the ones that the game turns up, like the ears of a rabbit. -> (the turn, the direction)"""
    down, x, y, z = pull
    x, y, z = -x, -down - y, -z
    angles = []
    for a, low, high in (np.degrees(np.arctan2(-z, -y)), *limits[:2]), (np.degrees(np.arctan2(x, np.hypot(y, z))), *limits[2:]):
        if low is not None and high is not None:
            miss = lambda v: max(low - v, v - high, 0)
            a = float(np.clip(min((a - 360, a, a + 360), key=lambda v: (miss(v), abs(v))), low, high))
        angles.append(np.radians(a))
    (a, b), (c, d) = ((np.sin(v), np.cos(v)) for v in angles)
    turn = np.array([[1, 0, 0], [0, b, -a], [0, a, b]]) @ np.array([[d, -c, 0], [c, d, 0], [0, 0, 1]])
    return turn, turn @ (0, -1, 0)


def hold(ways, step, weight, free, stiff=.5, far=.012):
    """what DOA4 needs to keep a chain like that: a push that is stronger than the weight, more of it when it can hardly turn"""
    fall = np.array([0, -.01875 if weight else 0, 0])
    side = [w * (w @ fall) - fall for w in ways]
    push = side[0] + ways[0] * (max(-(ways[0] @ fall), 0) + (.012 if not weight or ways[0] @ fall < .009 else 0) + (.04 if free < 40 else 0))
    big = [max(np.linalg.norm(s), 1e-4) for s in side]
    less = np.clip(np.mean([b / a for a, b in zip(big, big[1:])] or [.3]), .1, .95) if weight else .95
    push, weight = push / 1.5, .015 if weight else 0.
    # where DOA4 lets it come to rest with that: the points are kept from there, so a still chain has the shape of the model
    links, speed = np.array(ways) * step, np.zeros((len(ways), 3))
    for _ in range(300):
        pull, target = push, push
        for i in range(len(links)):
            speed[i] = speed[i] * .6 - (0, weight / 2, 0)
            move = speed[i] + pull + (target - links[i]) * stiff
            links[i] += move * min(1, far / max(np.linalg.norm(move), 1e-9))
            links[i] *= step / np.linalg.norm(links[i])
            pull, target = pull * less, links[i].copy()
    return links / step, tuple(map(float, push)), float(less), weight


# a skirt keeps up with the body and bends easily, so that it falls back over the legs at once (what it means: doaimport.hang)
SKIRT = .05, .6, .15, .04
# how far the cloth of a skirt stays away from the legs
ROOM = .012
# the legs reach past the middle by that much, and that high above their joint
GAP, HIGH = .14, .08
# what chains bump into on a joint: the shoulders for hair, the hips for sashes
HITS = {0: (0, .13, -.01, .15, .19, .1), 2: (0, .03, -.01, .16, .157, .115)}


def load(xpr, skeleton):
    name, s, chest, swings = ast.literal_eval(skeleton[4:].decode())
    m = Model(D.plain(xpr))
    c = Body(name, s, m, chest, swings)
    return m, c, D.places(c.places())
