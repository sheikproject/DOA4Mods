"""Wet and dirty fighters in the preview: the same arithmetic as the plugin (wet.c, dirt.c).
The two amounts of a part (0 - 10, 10 = everything) are in the low byte of the last word of its first layer: 0 = not set = 10, else amount + 1."""
import struct
import numpy as np
from textures import _tiled

LEVELS = 4
DUST = (14, 23, 8)          # 5, 6, 5 bits
CLOTH, SKIN, FACE, OWN = 1, 2, 3, 4     # what a texture gets: dirt, or bruises and scrapes (the head gets fewer and smaller ones). OWN: only pictures of the model
MUCH = 0, 102, 153, 204, 256    # how much of the model's own pictures is seen after so many falls
ROUGH = 12                  # percent: how different the two colours of a block are. Skin is smoother, brown cloth and leather are not
NEAR = 18                   # how far a texture can be from the fighter's skin colour
BRUISE = (62, 104, 66), (22, 74, 62)     # what a bruise and a graze take from red, green and blue, of 256
BLOOD = (138, 52, 46)       # what a scrape leaves of them
SCRAPE = (256, 0), (237, 98), (181, 181), (98, 237), (0, 256), (-98, 237), (-181, 181), (-237, 98)


def amounts(word):
    """the last word of a part's first layer -> (wet, dirt)"""
    return tuple(10 if not v else min(v, 11) - 1 for v in (word >> 4 & 15, word & 15)) if word >> 24 in (0xF1, 0xF2) else (10, 10)


def with_amounts(word, wet, dirt):
    low = (0 if wet >= 10 else wet + 1) << 4 | (0 if dirt >= 10 else dirt + 1)
    if word >> 24 == 0xF1:
        return word & 0xFFFFFF00 | low
    return 0xF2000000 | low if low else 0


_noise = None


def noise():
    """256 x 256 patches, dark and light, without a seam. Whole numbers only, so that the plugin gets the same ones"""
    global _noise
    if _noise is None:
        y, x = np.mgrid[0:256, 0:256].astype(np.int64)
        n = np.zeros((256, 256), np.int64)
        for o, (log, weight) in enumerate(((6, 9), (5, 5), (4, 2))):
            cells, size = 256 >> log, 1 << log

            def h(a, b):
                v = (a % cells) * 374761393 + (b % cells) * 668265263 + (o + 1) * 1274126177 & 0xFFFFFFFF
                v = (v ^ v >> 13) * 1274126177 & 0xFFFFFFFF
                return (v ^ v >> 16) & 255
            a, b = x >> log, y >> log
            fx, fy = (v * v * (3 * size - 2 * v) >> 2 * log for v in (x & size - 1, y & size - 1))      # soft edges
            top = h(a, b) * (size - fx) + h(a + 1, b) * fx
            low = h(a, b + 1) * (size - fx) + h(a + 1, b + 1) * fx
            n += (top * (size - fy) + low * fy >> 2 * log) * weight
        _noise = n >> 4
    return _noise


def patch_hash(a, b, o):
    v = a * 374761393 + b * 668265263 + (o + 1) * 1274126177 & 0xFFFFFFFF
    v = (v ^ v >> 13) * 1274126177 & 0xFFFFFFFF
    return (v ^ v >> 16) & 255


def strength(py, px, level, amount):
    """how much dirt covers a block, 0 - 255: a few patches with soft edges, uneven inside. A block of 4 x 4 has one amount"""
    n, grain = noise()[py, px], noise()[py * 5 & 255, px * 5 & 255]
    return np.clip((n - 191 + 8 * level) * 4, 0, 60 + 16 * level) * (64 + grain) * amount // 2560


def place(n):
    """where the n blocks of one direction are on the patches: two steps a block at most. A smaller picture gets a part of them,
    there and back, so that it still fits together when it repeats"""
    k = np.arange(n)
    return k * (65536 // n) >> 8 & 255 if n >= 128 else 96 + np.minimum(k, n - 1 - k) * 2


def colours(c0, c1, a, one_bit):
    """the two colours of the blocks with dust on them. DXT1: the order of the two says if a block has holes, so it stays"""
    def mix(c):
        r, g, b = c >> 11, c >> 5 & 63, c & 31
        return r + ((DUST[0] - r) * a + 128 >> 8) << 11 | g + ((DUST[1] - g) * a + 128 >> 8) << 5 | b + ((DUST[2] - b) * a + 128 >> 8)
    n0, n1 = mix(c0), mix(c1)
    if one_bit:
        keep_order(c0, c1, n0, n1)
    return n0, n1


def skin_coloured(c0, c1):
    """which blocks have the colour of skin"""
    r, g, b = ((c0 >> 11) + (c1 >> 11)) * 2, (c0 >> 5 & 63) + (c1 >> 5 & 63), ((c0 & 31) + (c1 & 31)) * 2
    d, h = r - b, (g - b) * 60
    return (h >= 8 * d) & (h <= 34 * d) & (d * 100 >= 18 * r) & (d * 100 <= 68 * r) & (r >= 30), r, g, b


def blocks(pool, tx, step=1):
    """(where the two colours of each block are, 8 or 16 bytes a block), None for a texture that never gets dirty"""
    f = struct.unpack_from('>6I', tx, 0x10)
    kind = f[1] & 63
    if kind not in (18, 20) or not f[0] >> 31:
        return None
    size, log = (8, 3) if kind == 18 else (16, 4)
    w, h = (f[2] & 0x1FFF) + 4 >> 2, (f[2] >> 13 & 0x1FFF) + 4 >> 2
    wide = max((f[0] >> 22 & 0x1FF) * 8, w + 31 & ~31)
    y, x = np.mgrid[0:h:step, 0:w:step]
    return (f[1] & 0xFFFFF000) + _tiled(x, y, wide, log) * size + size - 8, size, w, h


def colours_at(b, at):
    return ((b[at + k].astype(np.int64) << 8 | b[at + k + 1]) for k in (0, 2))


def look_at(pool, tx, worn):
    """what sort_out() needs to know. worn: {texture: True when only the head wears it}. The skin of a fighter is the colour that most of
    the skin-coloured textures have; leather and wood have another one. Hair, teeth and hats stay clean"""
    seen, b = {}, np.frombuffer(pool, np.uint8)
    for t in worn:
        f = struct.unpack_from('>6I', tx[t], 0x10)
        n, step = ((f[2] & 0x1FFF) + 4 >> 2) * ((f[2] >> 13 & 0x1FFF) + 4 >> 2), 1
        while n > 512 * step * step:
            step *= 2
        q = blocks(pool, tx[t], step)
        if q:
            c0, c1 = colours_at(b, q[0])
            m, *rgb = skin_coloured(c0, c1)
            c = int(m.sum())
            p0, p1 = (((v >> 11) * 2 + (v >> 5 & 63) + (v & 31) * 2)[m] for v in (c0, c1))
            if n >= 2048 and int((abs(p0 - p1) * 100 // (p0 + p1)).sum()) >= c * ROUGH:
                c, m = 0, m & False
            seen[t] = c, m.size, tuple(int(v[m].sum()) // c if c else 0 for v in rgb), min(n, 16384)
    return seen


def sort_out(seen, worn):
    """({texture: CLOTH, SKIN or FACE}, the skin colour). seen: look_at() of the body and of the head file together"""
    def near(a, b, d):
        return all(abs(x - y) <= d for x, y in zip(a, b))
    sure = [v for v in seen.values() if v[0] * 10 >= v[1] * 9]
    best, skin = 0, None
    for v in sure:
        n = sum(q[3] for q in sure if near(v[2], q[2], 12))
        if n > best:
            best, skin = n, v[2]
    out = {}
    for t, v in seen.items():
        if skin and v[0] * 4 >= v[1] and near(v[2], skin, NEAR):
            out[t] = FACE if worn[t] else SKIN
        elif not worn[t]:
            out[t] = CLOTH
    return out, skin or (0, 0, 0)


def is_skin(r, g, b, skin):
    """how much pixels look like the skin of the fighter, 0 - 256: stockings and gloves on the same texture get no bruises"""
    g = g // 2
    d, h = r - b, (g - b) * 60
    own = (skin[0] - skin[2]) * 256 // max(skin[0], 1)
    like = d * 256 // np.maximum(r, 1)
    fine = (d > 0) & (h >= 0) & (h <= 42 * d) & (r * 8 >= skin[0] * 18) & (like <= own * 2)
    return np.where(fine, np.clip(np.sign(like * 2 - own) * (abs(like * 2 - own) * 512 // (own + 1)), 0, 256), 0)


def radius(seed, w, h, kind, k):
    return max(min(w, h) * 4 * (40 + (patch_hash(seed, k * 64, 9) & 31)) >> (10 if kind == FACE else 9), 20)


def places(seed, w, h, kind, skin, at):
    """where the bruises of a texture are: [(x, y) or None]. at(u, v): the colour of a block, in 24ths"""
    out = []
    for k in range(LEVELS):
        r, found = radius(seed, w, h, kind, k), None
        for j in range(12):
            x, y = (n * 4 * (16 + patch_hash(seed, k * 64 + 2 + 2 * j + i, 9) * 7 // 8) >> 8 for i, n in enumerate((w, h)))
            spots = [((x + a * r // 4) // 4, (y + b * r // 4) // 4) for a, b in ((0, 0), (-3, 0), (3, 0), (0, -3), (0, 3))]
            if all(0 <= u < w and 0 <= v < h and is_skin(*at(u, v), skin) >= 192 for u, v in spots):
                found = x, y
                break
        out.append(found)
    return out


def wounds(seed, w, h, level, kind, where):
    """[(x, y, radius, how strong, direction or -1 for a bruise)] in pixels, w x h: blocks. The same places for a texture every time"""
    n = level if w * h >= 8192 else level + 1 >> 1 if w * h >= 2048 else 0
    if kind == FACE:
        n = n + 1 >> 1
    return [(*where[k], radius(seed, w, h, kind, k), (110 + 40 * (level - k - 1)) * (4 if min(w, h) > 64 else 3) >> 2, patch_hash(seed, k * 64 + 1, 9) & 7 if k & 1 else -1)
            for k in range(n) if where[k]]


def bruise(x, y, one):
    """how strong a bruise is at a pixel, 0 - 256"""
    cx, cy, r, strong, _ = one
    dx, dy = x - cx, y - cy
    d = (dx * dx + dy * dy) * 256 // (r * r) + noise()[cy + dy * 64 // r & 255, cx + dx * 64 // r & 255] - 128
    return np.clip(256 - d, 0, 256) * strong >> 8


def scrape(x, y, one, m):
    """how much blood is on a pixel, 0 - 256: three thin lines side by side. m: the shorter side of the texture"""
    cx, cy, r, strong, way = one
    c, s = SCRAPE[way]
    dx, dy = x - cx, y - cy
    u, v, out = dx * c + dy * s >> 8, dy * c - dx * s, 0
    for j in range(3):
        q = patch_hash(cx, cy, j)
        long, gap = r * (4 + (q & 7)) // 12 + 2, ((j - 1) * 44 + (q >> 3 & 15) - 8) * r
        t = u - ((q >> 5) - 4) * r // 12
        half = max(m * 3 // 8, 150) * np.maximum(long * long - t * t, 0) // (long * long)
        out = np.maximum(out, np.where(half > 0, np.clip(half + 128 - abs(v - gap - t * ((q & 15) - 8) * 2), 0, 256), 0))
    return out


def hurt(px, x, y, one, m, amount, skin):
    """pixels (..., 3) in 24ths with a bruise or a scrape on them, and which ones have changed"""
    s = is_skin(px[..., 0], px[..., 1], px[..., 2], skin)
    a, b = bruise(x, y, one) * amount // 10 * s >> 8, (scrape(x, y, one, m) * amount // 10 if one[4] >= 0 else 0) * s >> 8
    out = px * (256 - (a[..., None] * np.array(BRUISE[one[4] >= 0]) >> 8)) >> 8
    return out - ((out - (out * np.array(BLOOD) >> 8)) * b[..., None] >> 8), (a | b) > 0


def around(one, w, h):
    """the blocks a bruise can reach: x0, x1, y0, y1, the last ones not included"""
    x, y, r = one[:3]
    far = r * 4 // 3 + 4
    return max((x - far) // 4, 0), min((x + far) // 4 + 1, w), max((y - far) // 4, 0), min((y + far) // 4 + 1, h)


def opened(c0, c1, pick, two):
    """the pixels (..., 16, 3) of blocks in 24ths of 5, 6 and 5 bits, and which blocks have holes"""
    a, b = (np.stack((c >> 11, c >> 5 & 63, c & 31), -1).astype(np.int64) for c in (c0, c1))
    pick = pick[..., None] >> 2 * np.arange(16) & 3
    four = ((c0 > c1) | two)[..., None]
    pal = np.stack((a * 24, b * 24, np.where(four, a * 16 + b * 8, (a + b) * 12), np.where(four, a * 8 + b * 16, 0)), -2)
    return np.take_along_axis(pal, pick[..., None], -2), ~four[..., 0] & (pick == 3).any(-1)


def shut(px, two):
    """blocks from their pixels -> their two colours and the choice of each pixel"""
    s = px[..., 0] * 2 + px[..., 1] + px[..., 2] * 2
    a, b = ((np.take_along_axis(px, f(s, -1)[..., None, None], -2)[..., 0, :] + up) // 24 for f, up in ((np.argmax, 23), (np.argmin, 0)))
    c0, c1 = (v[..., 0] << 11 | v[..., 1] << 5 | v[..., 2] for v in (a, b))
    if not two:
        turn = c0 < c1
        c0, c1 = np.where(turn, c1, c0), np.where(turn, c0, c1)
        a, b = np.where(turn[..., None], b, a), np.where(turn[..., None], a, b)
    d, k = a - b, np.array((4, 1, 4))
    n = (d * d * k).sum(-1) * 24
    t = ((px - b[..., None, :] * 24) * d[..., None, :] * k).sum(-1)
    t = np.where(t <= 0, 0, np.minimum((t * 6 + n[..., None]) // np.maximum(2 * n[..., None], 1), 3))
    pick = np.where(n[..., None] > 0, np.array((1, 3, 2, 0))[t], 0)
    return c0, c1, (pick << 2 * np.arange(16)).sum(-1)


def words(b, at):
    """the two colours and the choices of the blocks at these places"""
    h = [b[at + k].astype(np.int64) << 8 | b[at + k + 1] for k in (0, 2, 4, 6)]
    return h[0], h[1], h[2] | h[3] << 16


def put(b, at, c0, c1, pick):
    for k, v in zip((0, 2, 4, 6), (c0, c1, pick & 0xFFFF, pick >> 16)):
        b[at + k], b[at + k + 1] = v >> 8, v & 255


def alphas(b, at):
    """the alpha of DXT5 blocks (..., 16)"""
    a1, a0 = (b[at + k].astype(np.int64)[..., None] for k in (0, 1))
    bits = sum((b[at + k].astype(np.int64) << 8 | b[at + k + 1]) << 16 * i for i, k in enumerate((2, 4, 6)))
    s = bits[..., None] >> 3 * np.arange(16) & 7
    return np.where(s == 0, a0, np.where(s == 1, a1, np.where(a0 > a1, ((8 - s) * a0 + (s - 1) * a1) // 7, np.where(s < 6, ((6 - s) * a0 + (s - 1) * a1) // 5, np.where(s == 6, 0, 255)))))


def keep_order(c0, c1, n0, n1):
    """DXT1: the order of the two colours says if a block has holes, so it stays"""
    for big, p, q in ((c0 > c1, n0, n1), (c0 <= c1, n1, n0)):
        wrong = big & ((p <= q) if p is n0 else (p < q))
        up = wrong & (p >> 11 < 31)
        p += 0x800 * up
        q -= 0x800 * (wrong & ~up)


def texture(pool, tx, level, amount, kind=CLOTH, skin=(0, 0, 0), dust=None, own=(None, None)):
    """what the plugin makes of a texture in memory. level: falls, dust: those whose dirt is still there, own: the model's own dirt and
    bruises, textures of the same size"""
    q, dust = blocks(pool, tx), level if dust is None else dust
    if not q or not amount:
        return
    at, size, w, h = q
    b, seed, two = np.frombuffer(pool, np.uint8), struct.unpack_from('>I', tx, 0x14)[0] >> 12, size == 16
    y, x = np.mgrid[0:h, 0:w]
    c0, c1 = colours_at(b, at)
    if kind in (SKIN, FACE) and level and not own[1]:
        def look(u, v):
            p, r = int(c0[v, u]), int(c1[v, u])
            return ((p >> 11) + (r >> 11)) * 12, ((p >> 5 & 63) + (r >> 5 & 63)) * 12, ((p & 31) + (r & 31)) * 12
        i = np.arange(16)
        for one in wounds(seed, w, h, level, kind, places(seed, w, h, kind, skin, look)):
            x0, x1, y0, y1 = around(one, w, h)
            a = at[y0:y1, x0:x1]
            px, holes = opened(*words(b, a), two)
            px, on = hurt(px, x[y0:y1, x0:x1, None] * 4 + (i & 3), y[y0:y1, x0:x1, None] * 4 + (i >> 2), one, min(w, h) * 4, amount, skin)
            on = on.any(-1) & ~holes
            put(b, a[on], *shut(px[on], two))
    if kind == CLOTH and dust and not own[0]:
        a = strength(place(h)[y] + seed * 29 & 255, place(w)[x] + seed * 83 & 255, dust, amount)
        n0, n1 = colours(c0, c1, a, not two)
        for k, c in zip((0, 2), (n0, n1)):
            b[at + k], b[at + k + 1] = c >> 8, c & 255
    for t, n in ((own[1], level), (own[0], dust)):
        o = blocks(pool, t) if t and n else None
        if not o or o[1:] != (16, w, h):
            continue
        a = alphas(b, o[0] - 8)
        a = (a + (a >> 7)) * MUCH[n] * amount // 2560
        px, holes = opened(*words(b, at), two)
        px += (opened(*words(b, o[0]), True)[0] - px) * a[..., None] >> 8
        on = a.any(-1) & ~holes
        put(b, at[on], *shut(px[on], two))


# a model's own pictures: a list right before the pool of the .tpr. A colour texture, its dirt, its bruises, its specular when wet
TAG, FFFF = 0x57454152, 0xFFFF


def own_list(tpr):
    """{texture: [dirt, bruises, wet specular], None where there is none}"""
    end = 12 + struct.unpack_from('>I', tpr, 4)[0]
    n, tag = struct.unpack_from('>2I', tpr, end - 8)
    if tag != TAG or n > 256:
        return {}
    q = [struct.unpack_from('>4H', tpr, end - 8 - 8 * (n - i)) for i in range(n)]
    return {t: [None if v == FFFF else v for v in r] for t, *r in q}


def own_bytes(own):
    rows = [(t, *(FFFF if v is None else v for v in r)) for t, r in sorted(own.items()) if any(v is not None for v in r)]
    return b''.join(struct.pack('>4H', *r) for r in rows) + struct.pack('>2I', len(rows), TAG) if rows else b''


def head_only(t, cat):
    """{texture: True when only the head wears it}, for all textures that can get dirty. t: textures.Textures"""
    slot, stay, all_, out = slots(cat), eyes(t, cat), {}, {}
    for o, ob in enumerate(t.kids(t.geo)):
        for m in t.kids(ob):
            if not t.be(m + 0x18):
                continue
            x, s = t.be(m + t.be(m + 0x1C) + 8), slot.get(o, set())
            all_.setdefault(x, [False, False])
            all_[x][0] |= 1 in s
            all_[x][1] |= any(v != 1 and v < 15 for v in s)
            if struct.unpack_from('>f', t.b, m + 0xB0)[0] > 0 and not (t.be(m + 0x50) and t.be(m + 0x58) == 1) and x not in stay and x != 0xFFFFFFFF:
                out[x] = None
    return {x: all_[x][0] and not all_[x][1] for x in out}


def slots(cat):
    """{object: its numbers in the list of a .cat file}"""
    slot, u32 = {}, lambda o: struct.unpack_from('>I', cat, o)[0]
    if cat and len(cat) > 8:
        cmd, at = u32(4), 0
        while cmd and cmd + 8 <= len(cat) and u32(cmd):
            if u32(cmd) & 0xFFFF == 0x200:
                at = u32(cmd + 4)
            cmd += 4 * ((cat[cmd] & 3) + 1)
        while at and at + 2 < len(cat) and cat[at]:
            if cat[at] >> 6 == 2:
                slot.setdefault(cat[at + 2], set()).add(cat[at + 1])
            at += (cat[at] >> 6) + 1
    return slot


def eyes(t, cat):
    """the textures of the eyes, which stay clean. t: textures.Textures, cat: its .cat file"""
    slot = slots(cat)
    if not slot:
        return set()
    wear, single, out = {}, {}, set()
    for o, ob in enumerate(t.kids(t.geo)):
        ms = [(t.be(m + t.be(m + 0x1C) + 8), struct.unpack_from('>f', t.b, m + 0xB0)[0], t.be(m + 0x30)) for m in t.kids(ob) if t.be(m + 0x18)]
        for x, power, shader in ms:
            wear.setdefault(x, set()).add(o)
            if slot.get(o, set()) & {17, 21} or shader == 1 and not power > 0:
                out.add(x)
        if len(ms) == 1 and ms[0][1] > 0 and o not in slot:
            single.setdefault(ms[0][0], []).append(o)
    # fighters without a head of their own (aya01): a left and a right object with a texture nobody else wears
    return out | {x for x, o in single.items() if len(o) == 2 and len(wear[x]) == 2 and o[1] - o[0] > 4}


def on_picture(px, level, amount, kind=CLOTH, seed=0, skin=(0, 0, 0), own=(None, None)):
    """a picture (h, w, 4) of the preview with the same dirt, bruises and scrapes as on its blocks. own: pictures of the same size"""
    out = px.copy()
    if not level or not amount:
        return out
    high, wide = px.shape[:2]
    h, w = high + 3 >> 2, wide + 3 >> 2
    full = np.array((744, 1512, 744))
    c = px[..., :3].astype(np.int64)
    if kind in (SKIN, FACE) and own[1] is None:
        c = c * full // 255
        small = c[np.minimum(np.arange(h) * 4 + 1, high - 1)][:, np.minimum(np.arange(w) * 4 + 1, wide - 1)]
        for one in wounds(seed, w, h, level, kind, places(seed, w, h, kind, skin, lambda u, v: small[v, u].tolist())):
            x0, x1, y0, y1 = around(one, w, h)
            y, x = np.mgrid[y0 * 4:min(y1 * 4, high), x0 * 4:min(x1 * 4, wide)]
            c[y, x] = hurt(c[y, x], x, y, one, min(w, h) * 4, amount, skin)[0]
        c = c * 255 // full
    if kind == CLOTH and own[0] is None:
        y, x = np.mgrid[0:h, 0:w]
        a = strength(place(h)[y] + seed * 29 & 255, place(w)[x] + seed * 83 & 255, level, amount).repeat(4, 0).repeat(4, 1)[:high, :wide, None]
        c += (np.array((DUST[0] * 255 // 31, DUST[1] * 255 // 63, DUST[2] * 255 // 31)) - c) * a >> 8
    for p in (own[1], own[0]):
        if p is not None and p.shape[:2] == (high, wide):
            a = p[..., 3:].astype(np.int64)
            c += (p[..., :3] - c) * ((a + (a >> 7)) * MUCH[level] * amount // 2560) >> 8
    out[..., :3] = c
    return out


def wet(v, amount):
    """(specular, sharpness, colour, shade: 12 numbers, as the preview has them) of a part, wet"""
    if not v[3] > 0:
        return list(v)
    k = amount / 10
    return [*(c * (1 + .6 * k) + .3 * k for c in v[:3]), v[3] + max(0, 30 - v[3]) * k,
            *(c * (1 - .25 * k) for c in v[4:7]), v[7], *(c * (1 - .25 * k) for c in v[8:11]), v[11]]
