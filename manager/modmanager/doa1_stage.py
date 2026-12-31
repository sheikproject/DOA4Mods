"""The rings of Dead or Alive 1 Ultimate as new stages for DOA4 (doa4mods 1.36 and later: ring =, blast =, flip =).

DOA1 has no models of its stages, only pictures and numbers. The pictures come from DOA1/data, the numbers from Doa1.xbe:
  2BF1BC  for every stage its lists of colours that change: 0, bank, first colour, how many, (1, frames, colour set) ..., 4
          bank = 16 colours of a palette: 15 the ring's side, 24.. the floor, 32.. the sky, 48.. the skyline
  2BEC30  the colour sets
  2C029C  for every stage its lists of picture pieces that change: 0, layer, x, y, wide, high (16 pixels each), (1, frames, pieces) ..., 4
  2C0304  for every stage: what it has, how far its skyline and its sky are turned and raised
DOA1 turns the skyline with the camera and the sky at half that speed; it draws the sky larger than that, 14 pixels a degree."""
import math
import re
import struct
from pathlib import Path

import numpy as np
from PIL import Image

import doa1
import doaimport as D
import stagecard
import tprwrite as W
from doaimport import u32

# file: (number in the program, name, row of the skyline where its walls stand on the ground, its sun or moon in the sky)
STAGES = {'hama1': (11, 'Beach', 240, 648), 'west1': (12, 'Western', 240, 655), 'way1': (0, 'Highway', 226, None), 'nway1': (10, 'Highway at Night', 226, None),
          'hasi1': (8, 'Bridge', 240, None), 'terab1': (1, 'Temple', 254, None), 'shi1': (3, 'Palace', 254, None),
          'kaku1': (2, 'Hangar', 250, None), 'rai1': (5, 'Laboratory', 258, None), 'ele1': (4, 'Elevator', 254, None), 'tre1': (7, 'Training', None, None)}
INSIDE = 'kaku1', 'rai1', 'ele1'
FLOOR, SAFE, TILE, SIDE, SKY, LINE = range(6)
RING, SAFE_M, SQUARE, LOW = 12.0, 5.0, 4.875, -1.0       # half the ring, half the safe square (the rule, its picture), the ground
PER_M = 1024 / 24                                       # pixels of the floor's picture
PIECES = {2: (0x2C0460, 0x2C0440), 8: (0x2C05F0, 0x2C0448), 11: (0x2C0780, 0x2C0450)}


def morton(w, h):
    x, y = np.meshgrid(np.arange(w), np.arange(h))
    out, k = np.zeros((h, w), int), 0
    for bit in range(12):
        for v, n in ((x, w), (y, h)):
            if 1 << bit < n:
                out |= (v >> bit & 1) << k
                k += 1
    return out


def pictures(b):
    """[(colour numbers, palette)] of an .xpr with 8-bit pictures"""
    head, o, found = u32(b, 8), 12, []
    while o < head and u32(b, o) not in (0, 0xFFFFFFFF):
        kind, at = u32(b, o) >> 16 & 7, u32(b, o + 4)
        if kind == 4:
            f = u32(b, o + 12)
            found.append([at, f >> 8 & 255, 1 << (f >> 20 & 15), 1 << (f >> 24 & 15), None])
            o += 20
        else:
            if kind == 3:
                for q in found:
                    q[4] = at if q[4] is None else q[4]
            o += 12
    out = []
    for at, kind, w, h, pal in found:
        if kind != 0xB or pal is None:
            raise ValueError('its pictures are stored in a way that DOA1 Ultimate does not use')
        out.append((np.frombuffer(b, np.uint8, w * h, head + at)[morton(w, h)],
                    np.frombuffer(b, np.uint8, 1024, head + pal).reshape(256, 4)[:, [2, 1, 0, 3]].copy()))
    return out


class Rules(doa1.Program):
    """what the program says about the stages"""

    def words(self, va, n):
        return struct.unpack_from('<%dH' % n, self.d, self.at(va))

    def numbers(self, va, n):
        return struct.unpack_from('<%di' % n, self.d, self.at(va))

    def lists(self, table, stage):
        t = u32(self.d, self.at(table + 4 * stage))
        while u32(self.d, self.at(t)) != 0xFFFFFFFF:
            yield u32(self.d, self.at(t))
            t += 4

    def cycles(self, stage):
        """[(bank, first colour, [(frames, colours)])]"""
        out = []
        for va in self.lists(0x2BF1BC, stage):
            _, bank, first, n = self.words(va, 4)
            va, steps = va + 8, []
            if bank == 255:         # not colours: a flash of the whole screen
                continue
            while self.words(va, 1)[0] == 1:
                _, frames, which = self.words(va, 3)
                p = self.at(u32(self.d, self.at(0x2BEC30 + 4 * which)))
                steps.append((frames, np.frombuffer(self.d, np.uint8, 4 * n, p).reshape(n, 4)[:, [2, 1, 0, 3]].copy()))
                va += 6
            out.append((bank, first, steps))
        return out

    def pieces(self, stage):
        """[(is it the skyline, x, y, [(frames, picture, x, y, wide, high)])]"""
        out = []
        for k, va in enumerate(self.lists(0x2C029C, stage)):
            rects, sheets = PIECES[stage]
            _, layer, x, y, w, h = self.words(va, 6)
            va, steps, sheet = va + 12, [], self.numbers(sheets + 4 * k, 1)[0]
            while self.words(va, 1)[0] == 1:
                a, b, c, d = self.numbers(rects + 16 * (5 * k + len(steps)), 4)
                steps.append((self.words(va, 2)[1], sheet, a, b, c - a, d - b))
                va += 4 + w * h * (2 if layer < 2 else 4)
            out.append((layer >= 2, x * 16, y * 16, steps))
        return out

    def place(self, stage):
        """how far the skyline and the sky are turned and raised"""
        return struct.unpack_from('<4f', self.d, self.at(0x2C0308 + 24 * stage))


# ---- what moves -----------------------------------------------------------------------------------

def one_clock(lists):
    """lists [(frames, thing)] that take the same time together -> [(frames, (thing of each list))]"""
    ends = sorted({int(e) for steps in lists for e in np.cumsum([f for f, _ in steps])})
    out, start = [], 0
    for e in ends:
        now = []
        for steps in lists:
            t = start
            for f, k in steps:
                if t < f:
                    break
                t -= f
            now.append(k)
        if out and out[-1][1] == tuple(now):
            out[-1] = out[-1][0] + e - start, out[-1][1]
        else:
            out.append((e - start, tuple(now)))
        start = e
    return out


class Clock:
    """something that goes through `states` pictures: steps [(frames, which)]"""

    def __init__(self, steps):
        self.states, self.steps = [], []
        for f, what in steps:
            if what not in self.states:
                self.states.append(what)
            while f > 0:                        # flip = takes at most 255 frames in one go
                self.steps.append((min(f, 255), self.states.index(what)))
                f -= 255

    def text(self, step):
        return 'x%d ' % step + ' '.join('%d:%d' % (k, f) for f, k in self.steps)


def cell(n):
    k = 64
    while k < n:
        k *= 2
    return k


class Stage:
    """the stage, piece by piece"""

    def __init__(self, name, xpr, rules, effects):
        self.key, (self.no, self.name, self.foot, self.sun) = name, STAGES[name]
        self.pics, self.rules = pictures(xpr), rules
        if len(self.pics) < (5 if name == 'tre1' else 6):
            raise ValueError('some of its pictures are missing')
        self.cycles = rules.cycles(self.no)
        self.objs, self.images, self.flips, self.walls = [], [], [], []
        self.place = rules.place(self.no)
        self.level = 240 + self.place[1] + 24 if self.foot else 0       # row of the skyline on the height of the eyes
        self.sky_level = 322 + self.place[3]
        self.r = 80.0 if not self.foot or self.foot <= self.level else min(80.0, max(36.0, 2.5 * 2048 / 2 / math.pi / (self.foot - self.level)))
        self.end = min(40.0, .7 * self.r)
        self.px = 2 * math.pi * self.r / 2048
        self.low_row = max(self.level, self.foot or 0)
        self.build(effects)

    # -- pictures
    def colours(self, pic, changes=()):
        pal = self.pics[pic][1].copy()
        for first, c in changes:
            pal[first:first + len(c)] = c
        return pal

    def image(self, px, see=False, small=False):
        px = np.asarray(px, np.uint8)
        self.images.append((px, see, True) if small else (px, see))
        return len(self.images) - 1

    def add(self, pos, uv, tris, image, look='solid'):
        """one object of DOA4. uv: v down. Returns its number"""
        self.objs.append(W.Obj('o%d' % len(self.objs), None, (0, 0, 0), np.asarray(pos, float), np.zeros((len(pos), 3)), np.asarray(uv, float),
                               [W.Mesh(sum(([a, b, c, 0xFFFF] for a, b, c in tris), [])[:-1], image, False, True, paint=look)]))
        return len(self.objs) - 1

    def moving(self, clocks, make):
        """an object for every state of the clocks together: make(state of each clock)"""
        first, n = len(self.objs), int(np.prod([len(c.states) for c in clocks]))
        for k in range(n):
            now = []
            for c in clocks:
                now.append(c.states[k % len(c.states)])
                k //= len(c.states)
            make(now)
        step, words = 1, []
        for c in clocks:
            words.append(c.text(step))
            step *= len(c.states)
        if n > 1:
            self.flips.append('%d %s' % (first, ' '.join(words)))
        return first

    def of(self, low, high, base):
        """the colour lists of a picture: [(first colour, steps by number)], one clock for those that take the same time"""
        mine = [(16 * (bank - base) + first, steps) for bank, first, steps in self.cycles if low <= bank < high]
        by = {}
        for first, steps in mine:
            by.setdefault(sum(f for f, _ in steps), []).append((first, steps))
        return [([(first, [c for _, c in steps]) for first, steps in same], one_clock([[(f, k) for k, (f, _) in enumerate(steps)] for _, steps in same])) for same in by.values()]

    @staticmethod
    def now(same, state):
        return [(first, sets[k]) for (first, sets), k in zip(same, state)]

    @staticmethod
    def clock(same, steps):
        """equal colours are one state"""
        first = {}
        return Clock([(f, first.setdefault(b''.join(sets[k].tobytes() for (_, sets), k in zip(same, st)), st)) for f, st in steps])

    # -- the ring
    def ring(self):
        ground = []
        if self.key == 'tre1':                  # it has no picture of the whole floor, only the tiles
            safe, block = self.pics[SAFE][1][self.pics[SAFE][0]], np.tile(self.pics[TILE][0], (4, 4))
            q, uv, floor = SQUARE, SQUARE / 3, TILE
            safe_uv = [(-uv, -uv), (uv, -uv), (uv, uv), (-uv, uv)]
            look = 'solid+'
        else:
            whole = self.pics[FLOOR][0]
            safe, block = whole[256:768, 256:768], whole[:256, :256]
            q, e, floor = SQUARE, (512 - 2 * SQUARE * PER_M) / 1024, FLOOR
            safe_uv, look = [(e, e), (1 - e, e), (1 - e, 1 - e), (e, 1 - e)], 'solid'
        sq = [(-q, 0, -q), (q, 0, -q), (q, 0, q), (-q, 0, q)]
        two = [(0, 1, 2), (0, 2, 3)]
        # a rim that goes under the tiles around it: no gap between them (and the model viewer hides what is less than 10 m wide around the middle)
        n = SAFE_M + .02
        sq += [(x / q * n, -.02, z / q * n) for x, _, z in sq]
        safe_uv += safe_uv
        for k in range(4):
            two += [(k, k + 4, (k + 1) % 4 + 4), (k, (k + 1) % 4 + 4, (k + 1) % 4)]
        same = self.of(24, 32, 24)

        def used(px, lists):
            return any(((px >= f) & (px < f + len(sets[0]))).mean() > .02 for f, sets in lists)
        if self.key == 'tre1':
            ground.append(self.add(sq, safe_uv, two, self.image(safe, small=True), look))
        else:
            part = whole[304:720, 304:720]
            lists = [(s, st) for s, st in same if used(part, s)]
            clocks = [self.clock(*x) for x in lists]
            first = self.moving(clocks, lambda now: self.add(sq, safe_uv, two, self.image(self.colours(FLOOR, sum((self.now(s, k) for (s, _), k in zip(lists, now)), []))[safe], small=True), look))
            ground += range(first, len(self.objs))
        g, pos, tris = [-RING, -q, q, RING], [], []
        for i in range(3):
            for j in range(3):
                if (i, j) != (1, 1):
                    b = len(pos)
                    pos += [(g[i], 0, g[j]), (g[i + 1], 0, g[j]), (g[i + 1], 0, g[j + 1]), (g[i], 0, g[j + 1])]
                    tris += [(b, b + 1, b + 2), (b, b + 2, b + 3)]
        uv = [((x + RING) / 6, (z + RING) / 6) for x, _, z in pos]
        lists = [(s, st) for s, st in same if used(block, s)]
        first = self.moving([self.clock(*x) for x in lists],
                            lambda now: self.add(pos, uv, tris, self.image(self.colours(floor, sum((self.now(s, k) for (s, _), k in zip(lists, now)), []))[block], small=True), 'solid+'))
        ground += range(first, len(self.objs))
        # its side, a metre high
        pos, uv, tris, c = [], [], [], [(-1, -1), (1, -1), (1, 1), (-1, 1)]
        for k in range(4):
            a, b, n = c[k], c[(k + 1) % 4], len(pos)
            pos += [(a[0] * RING, 0, a[1] * RING), (b[0] * RING, 0, b[1] * RING), (b[0] * RING, LOW, b[1] * RING), (a[0] * RING, LOW, a[1] * RING)]
            uv += [(0, 0), (3, 0), (3, .5), (0, .5)]
            tris += [(n, n + 1, n + 2), (n, n + 2, n + 3)]
        px = self.pics[SIDE][0]
        px = np.tile(px, (64 // len(px), 256 // px.shape[1]))
        lists = self.of(15, 16, 15)
        self.moving([self.clock(*x) for x in lists],
                    lambda now: self.add(pos, uv, tris, self.image(self.colours(SIDE, sum((self.now(s, k) for (s, _), k in zip(lists, now)), []))[px]), 'solid+'))
        return ground

    # -- far away
    def line_at(self, u, v, r=0.):
        """a point of the skyline; the boat of the beach (460) is straight ahead at the start, the others as DOA1 turns them"""
        a = (u - 460 - (self.place[0] + 90)) / 2048 * 2 * math.pi
        return (self.r - r) * math.sin(a), LOW + (self.low_row - v) * self.px, -(self.r - r) * math.cos(a)

    def sky_at(self, turn, u, v, r=0.):
        """a point of the sky. It is drawn 14 pixels a degree. With a sun it is there only twice, as in DOA1: the sun keeps its size and
        the even rest is stretched; the others are repeated five times instead"""
        deg = 1024 / 72
        if self.sun:
            u0, w = self.sun - 128, 256
            part = (u - u0) % 1024 if u != u0 + 1024 else 1024
            a0, wide = -w / 2 / deg, w / deg
            a = a0 + (part / deg if part <= w else wide + (part - w) / (1024 - w) * (180 - wide)) + 180 * turn
        else:
            a = (u + 1024 * turn) / deg
        a = math.radians(a)
        R = self.r + 4 - r
        # both horizons are at the same height
        return R * math.sin(a), LOW + (self.low_row - self.level) * self.px + (self.sky_level - v) / deg * math.radians(1) * R, -R * math.cos(a)

    def far(self, pic):
        """the sky or the skyline: what stays, then what changes"""
        line = pic == LINE
        px, h, w = self.pics[pic][0], *self.pics[pic][0].shape
        turns = 1 if line else 2 if self.sun else 5
        where = (lambda t, u, v, r=0.: self.line_at(u, v, r)) if line else self.sky_at
        bottom = min(h - 2, int(self.low_row + 8 if line else self.sky_level + 30))
        look = 'cut' if line else 'solid'
        still = self.image(self.colours(pic)[px], line)
        us, vs = list(range(0, w + 1, 32)), sorted({1, bottom, *range(64, bottom, 64)})
        if not line and self.sun:
            us = sorted({(u, (self.sun - 128) % 1024 + u)[1] for u in [*range(0, 257, 16), *range(288, 1025, 32)]})
        pos, uv, tris = [], [], []
        for t in range(turns):
            for v in vs:
                for u in us:
                    pos.append(where(t, u, v))
                    uv.append((u / w, v / h))
        n = len(us)
        for t in range(turns):
            for j in range(len(vs) - 1):
                for i in range(n - 1):
                    k = (t * len(vs) + j) * n + i
                    tris += [(k, k + 1, k + n + 1), (k, k + n + 1, k + n)]
        self.add(pos, uv, tris, still, look + '+')
        # above it: the colour of its first row
        if not line or self.key in INSIDE:
            top = self.colours(pic)[px[1]].astype(float)
            c = top[top[:, 3] > 128][:, :3].mean(0) if (top[:, 3] > 128).any() else np.zeros(3)
            self.cap(c, max(p[1] for p in pos), self.r + (0 if line else 4))
        if not line:
            c = self.colours(pic)[px[bottom]].astype(float)[:, :3].mean(0)
            if self.key == 'tre1':
                self.cap(c, min(p[1] for p in pos), self.r + 4, -60)
        # pieces of the picture that are replaced, then the colours that change
        lists = self.of(48, 64, 48) if line else self.of(32, 48, 32)
        clocks, taken = [self.clock(*x) for x in lists], np.zeros((h, w), bool)
        groups = {}
        for is_line, x, y, steps in self.rules.pieces(self.no):
            if is_line == line:
                groups.setdefault(tuple(f for f, *_ in steps), []).append((x, y, steps))
        for same in groups.values():
            areas = []
            for x, y, steps in same:
                a = np.zeros((h, w), bool)
                a[y:y + steps[0][5], x:x + steps[0][4]] = True
                taken |= a
                areas.append(a)
            # the same sizes as this one
            swap = Clock([(steps[0], k) for k, steps in enumerate(same[0][2])])
            frames = []
            for k in swap.states:
                p = px.copy()
                for x, y, steps in same:
                    _, sheet, a, b, c, d = steps[k]
                    p[y:y + d, x:x + c] = self.pics[sheet][0][b:b + d, a:a + c]
                frames.append(p)
            area = np.any(areas, 0)
            mine = [i for i, (s, _) in enumerate(lists) if any(((p >= f) & (p < f + len(sets[0])) & area).any() for p in frames for f, sets in s)]
            self.layer(pic, where, turns, area, [swap] + [clocks[i] for i in mine], lambda now, m=mine, fr=frames: (fr[now[0]], sum((self.now(lists[i][0], k) for i, k in zip(m, now[1:])), [])), whole=True)
        for (s, _), c in zip(lists, clocks):
            area = np.any([(px >= f) & (px < f + len(sets[0])) for f, sets in s], 0) & ~taken
            area[bottom:] = False
            if area.any() and len(c.states) > 1:
                self.layer(pic, where, turns, area, [c], lambda now, s=s: (px, self.now(s, now[0])))

    def layer(self, pic, where, turns, area, clocks, frame, whole=False):
        """the blocks of 62 x 62 pixels that `area` touches, a little in front of the picture, for every state of the clocks"""
        h, w = area.shape
        B, blocks = 62, []
        for y in range(0, h, B):
            for x in range(0, w, B):
                part = area[y:y + B, x:x + B]
                if part.any():
                    yy, xx = np.nonzero(part)
                    blocks.append((x + xx.min(), y + yy.min(), xx.max() - xx.min() + 1, yy.max() - yy.min() + 1))
        across = cell(64 * math.ceil(math.sqrt(len(blocks)))) // 64
        down = cell(64 * math.ceil(len(blocks) / across)) // 64
        pos, uv, tris = [], [], []
        for t in range(turns):
            for k, (x, y, bw, bh) in enumerate(blocks):
                cx, cy, n = k % across * 64 + 1, k // across * 64 + 1, len(pos)
                steps = sorted({0, bw, *(q for q in range(0, bw, 16))})
                for i, q in enumerate(steps):
                    pos += [where(t, x + q, y, .3), where(t, x + q, y + bh, .3)]
                    uv += [((cx + q) / across / 64, cy / down / 64), ((cx + q) / across / 64, (cy + bh) / down / 64)]
                    if i:
                        m = n + 2 * i
                        tris += [(m - 2, m, m + 1), (m - 2, m + 1, m - 1)]

        def make(now):
            px, changes = frame(now)
            rgba = self.colours(pic, changes)[px]
            if not whole:
                rgba[~area, 3] = 0
            out = np.zeros((down * 64, across * 64, 4), np.uint8)
            for k, (x, y, bw, bh) in enumerate(blocks):       # with one more pixel all round
                ys, xs = np.clip(np.arange(y - 1, y + 63), 0, h - 1), np.arange(x - 1, x + 63) % w
                if whole:
                    ys, xs = np.clip(ys, y, y + bh - 1), np.clip(np.arange(x - 1, x + 63), x, x + bw - 1)
                out[k // across * 64:k // across * 64 + 64, k % across * 64:k % across * 64 + 64] = rgba[ys[:, None], xs]
            self.add(pos, uv, tris, self.image(out, True), 'cut')
        self.moving(clocks, make)

    def cap(self, colour, y, r, up=14):
        n = 24
        pos = [(r * math.sin(2 * math.pi * k / n), y - .05 * up / abs(up), -r * math.cos(2 * math.pi * k / n)) for k in range(n)] + [(0, y + up, 0)]
        self.add(pos, [(.5, .5)] * (n + 1), [(k, (k + 1) % n, n) for k in range(n)], self.image(np.full((4, 4, 4), [*np.rint(colour), 255], np.uint8)))

    def ground(self):
        px = self.pics[LINE][0]
        if self.key.endswith('way1'):       # the lanes of the road, as far as the picture shows them from the ring
            near, k = 17.6, (self.low_row - self.level) * self.r
            pos, uv, tris, n, rows = [], [], [], 96, 10
            for j in range(rows):
                d = self.r - .1 + (near - self.r) * j / (rows - 1)
                for i in range(n + 1):
                    u = 2048 * i / n
                    x, _, z = self.line_at(u, 0)
                    pos.append((x * d / self.r, LOW + .004, z * d / self.r))
                    uv.append((u / 2048, (self.level + k / d) / 512))
                    if i and j:
                        m = j * (n + 1) + i
                        tris += [(m - n - 2, m - n - 1, m), (m - n - 2, m, m - 1)]
            self.add(pos, uv, tris, self.image(self.colours(LINE)[px]), 'solid+')
        rows = self.colours(LINE)[px][256:512, :256].astype(float)
        # it gets darker and lighter from top to bottom, and would show stripes where it repeats
        each = rows[..., :3].mean(1)
        soft = np.stack([np.convolve(np.pad(each[:, i], 16, mode='edge'), np.ones(33) / 33, 'valid') for i in range(3)], 1)
        rows[..., :3] = np.clip(rows[..., :3] * (each.mean(0) / np.maximum(soft, 1))[:, None], 0, 255)
        k, r = 48, self.r - .2
        pos = [(0, LOW, 0)] + [(r * math.sin(2 * math.pi * i / k), LOW, -r * math.cos(2 * math.pi * i / k)) for i in range(k)]
        return self.add(pos, [(x / 8, z / 8) for x, _, z in pos], [(0, 1 + i, 1 + (i + 1) % k) for i in range(k)], self.image(np.rint(rows), small=True), 'solid+')

    # -- the explosion of the danger floor: flame, smoke, a spark (efc0.xpr). The game code places them
    def blast(self, effects):
        fx, made = doa1.Model(effects), {}
        for i in (0, 0, 4, 4) + (2,) * 12:
            p, meshes, pos = fx.parts[i], [], np.asarray(fx.parts[i].pos) + [0, 0, .5 if i == 2 else 0]
            for strip, t, _, _, look in p.meshes:
                if (i, t) not in made:
                    px = np.array(fx.picture(t)).copy()
                    px[..., 3] = np.rint(px[..., 3] * look[2][3])
                    made[i, t] = self.image(np.kron(px, np.ones((4, 4, 1), int)), True)
                meshes.append(W.Mesh(list(strip), made[i, t], True, True, paint='blend'))
            self.objs.append(W.Obj('o%d' % len(self.objs), None, (0, 0, 0), pos, np.zeros((len(pos), 3)), np.asarray(p.uv, float), meshes))
        return len(self.objs) - 16

    def build(self, effects):
        self.far(SKY) if self.key not in INSIDE[1:] else None
        ground = []
        if self.key != 'tre1':
            self.far(LINE)
            ground.append(self.ground())
        ground += self.ring()
        self.first_blast, self.ground_objects = self.blast(effects), ground

    # -- files
    def files(self, stem):
        """{name: bytes} for the mods folder"""
        dat, numbers = collision(self.end)
        light = {'hama1': '0.62 0.52 0.48 0.75 0.42 0.2 4096 32768 0.45 0.4 0.4 9000 0'}.get(self.key) or self.light()
        lines = ['[stage_%s]' % stem, 'stage = NEW', 'name = %s' % self.name, 'card = stage_%s.dsc' % stem, 'tpr = stage_%s.tpr' % stem, 'dat = s%s_dat.bin' % stem,
                 'collision = ' + numbers, 'ring = %g' % RING, 'blast = %d' % self.first_blast]
        if self.flips:
            lines.append('flip = ' + '  '.join(self.flips))
        lines += ['fog = 100000 255 96 0 90000 255 96 0 80000 0.01', 'steps = 0', 'light = ' + light, 'ground = ' + ' '.join(map(str, self.ground_objects))]
        return {'stage_%s.tpr' % stem: W.model(self.objs, self.images), 's%s_dat.bin' % stem: dat, 'stage_%s.dsc' % stem: stagecard.make(self.view(160, 96), self.name),
                'stage_%s.doa4lr.ini' % stem: ('\n'.join(lines) + '\n').encode()}

    def light(self):
        """DOA1 has no light of its own for a stage here: a white one from above in front, a little like the colours around"""
        px = self.colours(SKY if self.key == 'tre1' else LINE)[self.pics[SKY if self.key == 'tre1' else LINE][0]][:240].astype(float)
        c = px[px[..., 3] > 128][:, :3].mean(0) / 255
        c = c / max(c.max(), .01) * .25 + .75
        return '%.2f %.2f %.2f' % tuple(c * .6) + ' %.2f %.2f %.2f 6000 32768' % tuple(c * .6) + ' %.2f %.2f %.2f 9000 0' % tuple(c * .4)

    def view(self, wide, high, eye=(0, 1.9, 13.), aim=(0, 2.6, 0), degrees=60, skip=()):
        """a picture of it, made from the very points, pictures and triangles of the .tpr. The first state of what moves"""
        zoom = 2
        W_, H_ = wide * zoom, high * zoom
        eye, aim = np.array(eye, float), np.array(aim, float)
        f = (aim - eye) / np.linalg.norm(aim - eye)
        r = np.cross(f, (0, 1, 0))
        r /= np.linalg.norm(r)
        up, s = np.cross(r, f), W_ / 2 / math.tan(math.radians(degrees / 2))
        depth, out = np.full((H_, W_), np.inf), np.zeros((H_, W_, 3))
        later = set()
        for t in self.flips:
            first = int(t.split()[0])
            n = 1
            for tr in t.split('x')[1:]:
                n *= 1 + max(int(q.split(':')[0]) for q in tr.split()[1:])
            later |= set(range(first + 1, first + n))
        for no, o in enumerate(self.objs[:self.first_blast]):
            if no in later or no in skip:
                continue
            q = o.pos - eye
            cam = np.stack([q @ r, q @ up, q @ f], 1)
            for m in o.meshes:
                img = np.asarray(self.images[m.texture][0])
                for k in range(0, len(m.strips), 4):
                    tri = m.strips[k:k + 3]
                    poly = [np.r_[cam[v], o.uv[v]] for v in tri]
                    cut = []                            # what is behind the eye goes
                    for a, b in zip(poly, poly[1:] + poly[:1]):
                        if a[2] >= .1:
                            cut.append(a)
                        if (a[2] >= .1) != (b[2] >= .1):
                            cut.append(a + (b - a) * (.1 - a[2]) / (b[2] - a[2]))
                    for j in range(1, len(cut) - 1):
                        a, b, c = cut[0], cut[j], cut[j + 1]
                        p = np.array([[W_ / 2 + v[0] / v[2] * s, H_ / 2 - v[1] / v[2] * s] for v in (a, b, c)])
                        x0, y0 = np.maximum(np.floor(p.min(0)), 0).astype(int)
                        x1, y1 = np.minimum(np.ceil(p.max(0)), (W_ - 1, H_ - 1)).astype(int)
                        d = (p[1, 0] - p[0, 0]) * (p[2, 1] - p[0, 1]) - (p[2, 0] - p[0, 0]) * (p[1, 1] - p[0, 1])
                        if x1 < x0 or y1 < y0 or abs(d) < 1e-9:
                            continue
                        x, y = np.meshgrid(np.arange(x0, x1 + 1) + .5, np.arange(y0, y1 + 1) + .5)
                        w1 = ((x - p[0, 0]) * (p[2, 1] - p[0, 1]) - (p[2, 0] - p[0, 0]) * (y - p[0, 1])) / d
                        w2 = ((p[1, 0] - p[0, 0]) * (y - p[0, 1]) - (x - p[0, 0]) * (p[1, 1] - p[0, 1])) / d
                        w0 = 1 - w1 - w2
                        iz = w0 / a[2] + w1 / b[2] + w2 / c[2]
                        ok = (w0 >= -1e-7) & (w1 >= -1e-7) & (w2 >= -1e-7)
                        z = 1 / np.where(ok, iz, 1)
                        u, v = ((w0 * a[i] / a[2] + w1 * b[i] / b[2] + w2 * c[i] / c[2]) * z for i in (3, 4))
                        part = depth[y0:y1 + 1, x0:x1 + 1]
                        t = img[(np.floor(v * img.shape[0])).astype(int) % img.shape[0], np.floor(u * img.shape[1]).astype(int) % img.shape[1]]
                        ok &= (z < part) & (t[..., 3] > 127)
                        part[ok] = z[ok]
                        out[y0:y1 + 1, x0:x1 + 1][ok] = t[ok][:, :3]
        return np.rint(out.reshape(high, zoom, wide, zoom, 3).mean((1, 3))).astype(np.uint8)


# ---- the floor of the .dat -------------------------------------------------------------------------

def collision(end):
    """-> (the .dat, the numbers of collision =): the ring a metre above the ground, explosive (kind 7) outside its safe square, and walls far
    outside. There are no walls at the ring's edge"""
    xs, v, tris, kinds = [-end, -RING, -SAFE_M, SAFE_M, RING, end], [], [], []
    for i in range(5):
        for j in range(5):
            on = 1 <= i <= 3 and 1 <= j <= 3
            n, b = 1 if on else 4, len(v)
            v += [(x, 0. if on else LOW, z) for x in np.linspace(xs[i], xs[i + 1], n + 1) for z in np.linspace(xs[j], xs[j + 1], n + 1)]
            for m in range(n):
                for k in range(n):
                    a = b + m * (n + 1) + k
                    tris += [(a, a + 1, a + n + 2), (a, a + n + 2, a + n + 1)]
                    kinds += [0x0700 if on and (i, j) != (2, 2) else 0] * 2
    n, low = 2 * math.ceil(end) + 2, -math.ceil(end) - 1
    cells = [[] for _ in range(n * n)]
    p = np.array(v)
    reach = .02
    for t, tri in enumerate(tris):
        q = p[list(tri)][:, [0, 2]]
        lo, hi = np.floor(q.min(0) - low - reach).astype(int), np.floor(q.max(0) - low + reach).astype(int)
        side = [(a, np.array([a[1] - b[1], b[0] - a[0]])) for a, b in ((q[0], q[1]), (q[1], q[2]), (q[2], q[0]))]
        side = [(a, w if (q - a) @ w @ np.ones(3) > 0 else -w) for a, w in side]            # w points inwards
        for i in range(max(lo[0], 0), min(hi[0], n - 1) + 1):
            for j in range(max(lo[1], 0), min(hi[1], n - 1) + 1):
                box = np.array([(i + x, j + z) for x in (-reach, 1 + reach) for z in (-reach, 1 + reach)]) + low
                if all(((box - a) @ w).max() >= 0 for a, w in side):        # the game does not find the floor when a cell names triangles that are not in it
                    cells[i * n + j].append(t)
    table, lists = b'', b''
    for c in cells:
        table += struct.pack('>2H', len(lists), len(c) | 0x8000)
        lists += struct.pack('>%dH' % len(c), *c) + b'\xff\xff' * (len(c) % 2)
    if len(lists) > 0xFFFF:
        raise ValueError('the floor is too large')
    wall = [(-end, LOW, -end), (end, LOW, -end), (end, LOW, end), (-end, LOW, end)]
    parts = [b''.join(struct.pack('>3fI', *q, 0x01000000) for q in v), b''.join(struct.pack('>4H', *t, k) for t, k in zip(tris, kinds)), table + lists,
             b''.join(struct.pack('>3f', *q) for q in wall),
             b''.join(struct.pack('>4HI', k, (k + 1) % 4, a, 0x1212, 0x7F000100) for k, a in enumerate((0x8000, 0x4000, 0, 0xC000)))]
    at, head = 0x28, []
    for q in parts:
        head.append(at)
        at += len(q)
    # the first 16 KB stay free: other parts of the game keep their things there, and the floor would be overwritten
    free = struct.pack('>10I', 0x10, 0, 0, 0, 0x18, 0x35EC, 0x3BBC, 0x3F9C, 0, 0)
    return free + bytes(0x4000 - len(free)) + struct.pack('>5I20x', *head) + b''.join(parts), '0x4000 %d %d 4 %d %d 1 %d %d 0' % (len(v), len(tris), low, low, n, n)


# ---- what a folder or a disc has ---------------------------------------------------------------------

class Found:
    """a stage that can be imported"""

    def __init__(self, key, xpr, program, effects):
        self.ring, self.xpr, self.program, self.effects = key, xpr, program, effects
        self.key = 'stage', key
        self.title = STAGES[key][1]
        self.stem = 'doa1_' + key.rstrip('1')

    char, others = None, ()         # a costume has these

    def stage(self):
        try:
            return Stage(self.ring, self.xpr.read(), Rules(self.program.read()), self.effects.read())
        except (IndexError, KeyError, TypeError, struct.error, ZeroDivisionError) as e:
            raise ValueError('this stage is damaged, or it is not from DOA1 Ultimate (%s)' % e)

    def write(self, folder):
        """its files, and a picture of it. -> (the picture, the folder with the files)"""
        s, d = self.stage(), Path(folder) / self.stem
        d.mkdir(parents=True, exist_ok=True)
        for n, b in s.files(self.stem).items():
            (d / n).write_bytes(b)
        picture = Path(folder) / (self.stem + '.png')
        Image.fromarray(s.view(480, 320)).save(picture)
        return picture, d


def stages(files, programs):
    """[Found] in {path in lower case: Span}"""
    program = next((s for s in programs if doa1.is_program(s)), None)
    names = {re.sub(r'\.(bin|xpr)$', '', Path(k).name): s for k, s in sorted(files.items()) if re.search(r'\.(bin|xpr)$', k)}
    if program is None or 'efc0' not in names:
        return []
    return [Found(k, names[k], program, names['efc0']) for k in STAGES if k in names and names[k].read(0, 4) == b'XPR0']
