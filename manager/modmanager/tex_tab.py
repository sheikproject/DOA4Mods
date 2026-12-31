"""The TEXTURES tab of the mod manager's window: the pictures of the model on show, changed here,
with every change on the model at once."""
import time
from pathlib import Path
from tkinter import colorchooser, filedialog

import numpy as np
from PIL import Image, ImageDraw, ImageTk

import dirt
import gamedata as G
import textures as T

WHITE, DIM, YELLOW, BLUE, GREEN, RED = (240, 244, 244), (150, 164, 168), (255, 214, 90), (130, 190, 255), (124, 252, 124), (255, 112, 112)
TOP, BOTTOM = 132, 596
TEX_VIEW = (40, TOP, 456, BOTTOM)
CANVAS = (466, TOP, 896, 528)
SIDE = (906, TOP, 1240, BOTTOM)
SLIDERS = (('Hue', -180, 180), ('Saturation', -100, 100), ('Brightness', -100, 100), ('Contrast', -100, 100), ('Tint', 0, 100))
PICTURES = [('Pictures', '*.png *.dds *.tga *.jpg *.jpeg *.bmp *.webp'), ('All', '*.*')]
UNDO_BYTES = 96 << 20
UV_LINE = (120, 255, 160)
UV_ROW = 70, 70, 62, 38, 50, 60, 62        # how wide the buttons of the second row are
THUMB, ROW, BIG = 65, 69, 112
NAMED = {'Colour': 'Color', 'Normal': 'Normal map', 'Lightmap': 'Shading', 'Shine mask': 'Specular', 'Not used': 'Not used'}


def named(t):
    return 'Not used' if t.unused else NAMED.get(t.role, t.role)


DRAWN = {'see': 'See-through: the darker a spot is in ALPHA, the more you see through it on the model',
         'cut': 'Cut-out: spots that are dark in ALPHA are holes in the model, all others are solid',
         'solid': 'Always solid: the game ignores the transparency of this texture on this part of the model'}


def over_checks(px, x0=0, y0=0, z=1.0, step=8):
    """(h, w, 4) -> an RGB picture with a checkerboard where it is transparent; x0, y0, z: the place of the squares"""
    h, w = px.shape[:2]
    a = px[..., 3:].astype(np.float32) / 255
    y, x = np.mgrid[0:h, 0:w]
    sq = ((((x + .5) * z + x0) // step + ((y + .5) * z + y0) // step) % 2)[..., None]
    return np.clip(px[..., :3] * a + (96 + 56 * sq) * (1 - a) + .5, 0, 255).astype(np.uint8)


def adjust(px, v, color):
    """(h, w, 4) with hue, saturation, brightness, contrast and tint applied; alpha stays"""
    hue, sat, bri, con, tint = v
    out = px[..., :3].astype(np.float32)
    grey = np.array([.299, .587, .114], np.float32)
    m = np.eye(3, dtype=np.float32)
    if hue:
        a = np.radians(hue)
        k = np.full((3, 3), 1 / 3, np.float32)      # turns around the grey axis
        x = np.array([[0, -1, 1], [1, 0, -1], [-1, 1, 0]], np.float32) / np.sqrt(3)
        m = np.cos(a) * m + (1 - np.cos(a)) * k + np.sin(a) * x
    if sat:
        s = 1 + sat / 100 * (1 if sat < 0 else 2)
        m = (s * np.eye(3) + (1 - s) * np.repeat(grey[None], 3, 0)) @ m
    if tint:
        c = np.array(color, np.float32) / max(1.0, float(grey @ np.array(color, np.float32)))
        m = (1 - tint / 100) * m + tint / 100 * np.minimum(c, 4)[:, None] * (grey @ m)[None]
    if hue or sat or tint:
        out = out @ m.T.astype(np.float32)
    if con:
        k = 1 + con / 100 * (1 if con < 0 else 2)
        out = (out - 128) * k + 128
    if bri:
        out = out * (1 + bri / 100) if bri < 0 else out + (255 - out) * (bri / 100) * .6 + out * (bri / 100) * .4
    res = px.copy()
    res[..., :3] = np.clip(out + .5, 0, 255)
    return res


class Edit:
    """one changed texture"""

    def __init__(self, base):
        self.base, self.img = base, base.copy()
        self.adj, self.sel, self.color = [0] * 5, None, (255, 0, 0)
        self.undo, self.memo = [], None

    def area(self):
        h, w = self.img.shape[:2]
        return self.sel or (0, 0, w, h)

    def out(self):
        """the picture with the sliders applied"""
        if not any(self.adj):
            return self.img
        key = tuple(self.adj), self.color, self.sel
        if not self.memo or self.memo[0] != key:
            x0, y0, x1, y1 = self.area()
            r = self.img.copy()
            r[y0:y1, x0:x1] = adjust(self.img[y0:y1, x0:x1], self.adj, self.color)
            self.memo = key, r
        return self.memo[1]

    def keep(self, box=None, tag=None):
        """remembers the state before a change of the pixels in box (None: only of the sliders)"""
        if tag and self.undo and self.undo[-1][5] == tag and time.time() - self.undo[-1][6] < 1:
            self.undo[-1][6] = time.time()
            return
        x0, y0, x1, y1 = box or (0, 0, 0, 0)
        self.undo.append([box, self.img[y0:y1, x0:x1].copy() if box else None, list(self.adj), self.sel, self.color, tag, time.time()])
        size = 0
        for k in range(len(self.undo) - 1, -1, -1):
            size += self.undo[k][1].nbytes if self.undo[k][1] is not None else 0
            if size > UNDO_BYTES or len(self.undo) - k > 60:
                del self.undo[:k + 1]
                break

    def whole(self):
        h, w = self.img.shape[:2]
        return 0, 0, w, h

    def bake(self):
        """the sliders go into the pixels"""
        if any(self.adj):
            self.keep(self.area())
            self.img, self.adj, self.memo = self.out().copy(), [0] * 5, None

    def back(self):
        if not self.undo:
            return False
        box, px, self.adj, self.sel, self.color, _, _ = self.undo.pop()
        if box:
            x0, y0, x1, y1 = box
            if px.shape[:2] != self.img[y0:y1, x0:x1].shape[:2] or (box == (0, 0, px.shape[1], px.shape[0]) and px.shape != self.img.shape):
                self.img = px
            else:
                self.img[y0:y1, x0:x1] = px
        self.memo = None
        return True

    def put(self, px):
        """a whole new picture, of any size"""
        self.keep(self.whole())
        self.img, self.adj, self.sel, self.memo = px, [0] * 5, None, None

    @property
    def changed(self):
        o = self.out()
        return o.shape != self.base.shape or not np.array_equal(o, self.base)


def read_picture(path, now):
    """a picture file as (h, w, 4); without alpha of its own it keeps the one of `now` (when the size is the same)"""
    with Image.open(path) as im:
        im.load()
        has = im.mode in ('RGBA', 'LA', 'PA') or 'transparency' in im.info
        px = np.array(im.convert('RGBA'))
    h, w = px.shape[:2]
    for v in (w, h):
        if v & (v - 1) or not 4 <= v <= 4096:
            raise ValueError('your picture is %d x %d. The width and height must each be 64, 128, 256, 512, 1024, 2048 or 4096' % (w, h))
    if not has and now is not None and now.shape == px.shape:
        px[..., 3] = now[..., 3]
    return px


def far_parts(cat):
    """the parts of a costume that are only for the low-detail model and the shadow"""
    try:
        b = Path(cat).read_bytes()
        at, tier, near, far = T.struct.unpack_from('>I', b, 4)[0], 1, set(), set()
        while T.struct.unpack_from('>I', b, at)[0]:
            cmd, q = T.struct.unpack_from('>2I', b, at)
            while cmd & 0xFFFF == 0x200 and b[q]:
                if b[q] <= 4:
                    tier = b[q]
                elif b[q] >> 6 == 2:
                    (near if tier == 1 else far).add(b[q + 2])
                q += (b[q] >> 6) + 1
            at += 4 * ((b[at] & 3) + 1)
        return far - near
    except (OSError, IndexError, T.struct.error):
        return set()


class TexTab:
    G = G
    def tx_init(self):
        self.tx_i, self.tx_files, self.tx_edit, self.tx_thumb = (0, 0), {}, {}, {}
        self.tx_side = 0        # 0 the body's textures, 1 the head's
        self.tx_tool, self.tx_color, self.tx_size, self.tx_alpha = 'paint', (220, 40, 60), 12, False
        self.tx_zoom, self.tx_at, self.tx_last, self.tx_stroke = None, (0, 0), None, None
        self.tx_send, self.tx_flash = {}, None
        self.tx_item = self.canvas.create_image(0, 0, anchor='nw', state='hidden')
        self.tx_stale, self.tx_img = True, None
        self.tx_uv, self.tx_lines = False, (None, None)     # the UV layout over the picture

    # ------------------------------------------------------------ the model's textures

    def tx_part(self, part):
        """the textures of the body (0) or the extra part (1) on show, or None"""
        p = self.model['paths'][2 * part] if self.model else ''
        if not p:
            return None
        try:
            f = self.me_shown()[2 * part]       # with the changes of the other pages
            st = Path(f).stat()
            key = (f, st.st_mtime_ns, st.st_size)
            if p not in self.tx_files or self.tx_files[p][0] != key:
                for k in [k for k in self.tx_files if k not in self.model['paths']]:
                    del self.tx_files[k]
                self.tx_files[p] = key, T.Tpr(Path(f).read_bytes())
                self.tx_thumb = {k: v for k, v in self.tx_thumb.items() if k[0] != p}
        except (OSError, ValueError, IndexError, T.struct.error):
            return None
        return self.tx_files[p][1]

    def tx_list(self):
        """[(part, index)] of the body or the head: the textures in use, then the others"""
        out = []
        if self.tx_side and not self.tx_part(1):
            self.tx_side = 0
        for part in (self.tx_side,):
            t = self.tx_part(part)
            if t:
                out += sorted(((part, i) for i in range(len(t.textures))), key=lambda k: t.textures[k[1]].unused)
                out = [k for k in out if not t.textures[k[1]].removed]
        return out

    def tx_key(self, k=None):
        part, i = k or self.tx_i
        return self.model['paths'][2 * part], i

    def tx_now(self, make=False):
        """the texture on the canvas: (Texture, Edit or None)"""
        t = self.tx_part(self.tx_i[0])
        if not t or self.tx_i[1] >= len(t.textures):
            return None, None
        e = self.tx_edit.get(self.tx_key())
        if not e and make:
            e = self.tx_edit[self.tx_key()] = Edit(t.decode(self.tx_i[1]))
        return t.textures[self.tx_i[1]], e

    def tx_pixels(self):
        t, e = self.tx_now()
        if not t:
            return None
        if e:
            return e.out()
        key = self.tx_key()
        if getattr(self, 'tx_memo', (None,))[0] != (key, id(t)):
            self.tx_memo = (key, id(t)), self.tx_part(self.tx_i[0]).decode(self.tx_i[1])
        return self.tx_memo[1]

    def tx_pick(self, k):
        if k != self.tx_i:
            self.tx_i, self.tx_zoom = k, None
        self.tx_stale = self.dirty = True

    def tx_show_side(self, side):
        self.tx_side = side
        ks = self.tx_list()
        if ks and self.tx_i not in ks:
            self.tx_pick(ks[0])
        self.dirty = True

    def tx_clear(self, k):
        """the alpha of this texture is transparency on the model"""
        t = self.tx_part(k[0])
        return bool(t) and t.textures[k[1]].see_through

    def tx_step(self, d):
        ks = self.tx_list()
        if ks:
            i = ks.index(self.tx_i) if self.tx_i in ks else 0
            self.tx_pick(ks[max(0, min(len(ks) - 1, i + d))])

    def tx_mine(self):
        """the changed textures of the model on show: {(part, index): Edit}"""
        ps = self.model['paths'] if self.model else []
        return {(part, i): e for (p, i), e in self.tx_edit.items() for part in (0, 1)
                if len(ps) > 2 and p and p == ps[2 * part] and (part == 0 or ps[0] != p)}

    def tx_changed(self, box=None, k=None):
        """what is on the canvas goes to the model too (box: only that part)"""
        k = k or self.tx_i
        old = self.tx_send.get(k, 0)
        if box and old is not None:
            box = box if old == 0 else (min(box[0], old[0]), min(box[1], old[1]), max(box[2], old[2]), max(box[3], old[3]))
            self.tx_send[k] = box
        else:
            self.tx_send[k] = None
        self.tx_stale = True

    def tx_thumb_of(self, k, size=THUMB):
        own, t = self.tx_key(k), self.tx_part(k[0])
        key = own if size == THUMB else (*own, size)
        if t is None or k[1] >= len(t.textures):
            return None
        if key not in self.tx_thumb:
            self.tx_thumb[key] = None
            e, clear = self.tx_edit.get(own), self.tx_clear(k)

            def job():
                px = e.out() if e else t.decode(k[1])
                im = Image.fromarray(px if clear else px[..., :3])
                if clear:
                    im = im.convert('RGBa')
                im = im.resize((size, size), Image.BILINEAR if px.shape[0] < size else Image.BOX)
                return Image.fromarray(over_checks(np.array(im.convert('RGBA')))) if clear else im

            def done(im, err):
                if key in self.tx_thumb:
                    self.tx_thumb[key] = im or Image.new('RGB', (size, size), (60, 20, 20))
            self.later(job, done)
        return self.tx_thumb[key]

    def tx_touch(self):
        """after a change: a new small picture"""
        self.tx_thumb.pop(self.tx_key(), None)
        self.tx_thumb.pop((*self.tx_key(), BIG), None)
        self.dirty = True

    # ------------------------------------------------------------ every tick

    def tx_tick(self):
        on = self.tab == self.TEX and not self.modal and self.lib and self.cur and self.model
        if not on:
            if self.canvas.itemcget(self.tx_item, 'state') != 'hidden':
                self.canvas.itemconfigure(self.tx_item, state='hidden')
            self.tx_stale = True
        self.me_dust_tick()
        if self.view_state_now == 'shown' and self.preview.tex_ready() and self.model:
            self.tx_push()
        if on and self.tx_stale:
            self.tx_stale = False
            self.tx_show()

    view_state_now = 'off'

    def tx_resend(self):
        """a fresh model in the viewer: it has the file's textures"""
        self.tx_send = {k: None for k in self.tx_mine()}
        self.me_dusty = {}

    def tx_push(self):
        if self.tx_flash:
            k, until, sent = self.tx_flash
            if not sent:
                t = self.tx_part(k[0])
                e = self.tx_edit.get(self.tx_key(k))
                px = (e.out() if e else t.decode(k[1])).copy()
                px[..., :3] = (255, 40, 200) if t.textures[k[1]].role != 'Normal' else (128, 128, 0)
                self.preview.texture(k[0], k[1], px)
                self.tx_flash[2] = True
            elif time.time() > until:
                self.tx_flash = None
                self.tx_send[k] = None
            return
        if not self.tx_send:
            return
        k, box = self.tx_send.popitem()
        t, e = self.tx_part(k[0]), self.tx_edit.get(self.tx_key(k)) if self.model['paths'][2 * k[0]] else None
        if t and k[1] < len(t.textures):
            def picture(i):
                e = None if i is None or i >= len(t.textures) else self.tx_edit.get(self.tx_key((k[0], i)))
                return e.out() if e else None if i is None or i >= len(t.textures) else t.decode(i)
            now = self.me_dusty.get(k)
            if isinstance(now, int):                    # wet: another specular texture
                px, box = picture(now), None
            else:
                px = e.out() if e else t.decode(k[1])
                if now:
                    size, box = px.shape[1::-1], None
                    own = [p if p is None or p.shape[1::-1] == size else np.asarray(Image.fromarray(p).resize(size)) for p in map(picture, now[2])]
                    px = dirt.on_picture(px, dirt.LEVELS, now[0], now[1], t.textures[k[1]].addr >> 12, self.me_kinds()[1], own)
            if px is not None:
                self.preview.texture(k[0], k[1], px, box)

    def tx_find(self):
        """the parts of the model with this texture light up for a moment"""
        if self.tx_now()[0]:
            if self.tx_flash and self.tx_flash[0] != self.tx_i:
                self.tx_send[self.tx_flash[0]] = None
            self.tx_flash = [self.tx_i, time.time() + .6, False]
            uses = self.tx_now()[0].uses
            if self.cur_stage() and uses:       # a stage is big: the camera goes to a part with it, the next one each time
                self.tx_seen = getattr(self, 'tx_seen', -1) + 1
                objs = sorted({u[0] for u in uses})
                self.preview.send('aim %d' % objs[self.tx_seen % len(objs)])

    # ------------------------------------------------------------ the canvas

    def tx_fit(self, px):
        h, w = px.shape[:2]
        k = min((CANVAS[2] - CANVAS[0] - 4) / w, (CANVAS[3] - CANVAS[1] - 4) / h)
        self.tx_zoom = k
        self.tx_at = (w / 2, h / 2)

    def tx_show(self):
        """the texture at the window's own resolution"""
        px = self.tx_pixels()
        if px is None:
            return self.canvas.itemconfigure(self.tx_item, state='hidden')
        im = self.tx_image(px, self.scale)
        self.tx_img = ImageTk.PhotoImage(im)
        self.canvas.itemconfigure(self.tx_item, image=self.tx_img, state='normal')
        self.canvas.coords(self.tx_item, self.off[0] + (CANVAS[0] + 2) * self.scale, self.off[1] + (CANVAS[1] + 2) * self.scale)

    def tx_image(self, px, scale):
        if self.tx_zoom is None:
            self.tx_fit(px)
        W, H = max(1, int((CANVAS[2] - CANVAS[0] - 4) * scale)), max(1, int((CANVAS[3] - CANVAS[1] - 4) * scale))
        z = self.tx_zoom * scale
        h, w = px.shape[:2]
        x0, y0 = self.tx_at[0] - W / 2 / z, self.tx_at[1] - H / 2 / z
        a, b = max(0, int(x0)), max(0, int(y0))
        c, d = min(w, int(x0 + W / z) + 2), min(h, int(y0 + H / z) + 2)
        out = Image.new('RGB', (W, H), (18, 24, 27))
        if c > a and d > b:
            part = px[b:d, a:c]
            size, how = (max(1, round((c - a) * z)), max(1, round((d - b) * z))), Image.NEAREST if z >= 2 else Image.BOX if z < 1 else Image.BILINEAR
            at = round((a - x0) * z), round((b - y0) * z)
            if not self.tx_alpha and self.tx_clear(self.tx_i) and (part[..., 3] < 255).any():
                im = Image.fromarray(np.ascontiguousarray(part)).convert('RGBa').resize(size, how).convert('RGBA')
                im = Image.fromarray(over_checks(np.array(im), at[0], at[1], 1, max(4, round(9 * scale))))
            else:
                part = np.repeat(part[..., 3:], 3, 2) if self.tx_alpha else part[..., :3]
                im = Image.fromarray(np.ascontiguousarray(part)).resize(size, how)
            out.paste(im, at)
        if self.tx_uv:
            lines = self.tx_uv_lines(W, H, x0, y0, z, w, h)
            out.paste(UV_LINE, (0, 0), lines)
        _, e = self.tx_now()
        if e and e.sel:
            r = [(v - o) * z for v, o in zip(e.sel, (x0, y0, x0, y0))]
            ImageDraw.Draw(out).rectangle(r, outline=(0, 0, 0))
            ImageDraw.Draw(out).rectangle((r[0] - 1, r[1] - 1, r[2] + 1, r[3] + 1), outline=YELLOW)
        return out

    def tx_layout(self):
        """the edges of the triangles that wear the texture, without the low-detail model's when the full one wears it too"""
        t = self.tx_part(self.tx_i[0])
        skip = getattr(t, 'far', None)
        if skip is None:
            skip = t.far = () if self.cur_stage() else far_parts(self.model['paths'][2 * self.tx_i[0] + 1])
        return t.layout(self.tx_i[1], skip)

    def tx_uv_lines(self, W, H, x0, y0, z, w, h):
        """the UV layout as a mask over the canvas, kept until the view moves"""
        key = self.tx_key(), id(self.tx_part(self.tx_i[0])), W, H, x0, y0, z, w, h
        if self.tx_lines[0] != key:
            e = self.tx_layout() * np.float32([w, h, w, h]) * z - np.float32([x0, y0, x0, y0]) * z
            e = e[(np.minimum(e[:, 0], e[:, 2]) < W) & (np.maximum(e[:, 0], e[:, 2]) > 0) & (np.minimum(e[:, 1], e[:, 3]) < H) & (np.maximum(e[:, 1], e[:, 3]) > 0)]
            m = Image.new('L', (W, H))
            d = ImageDraw.Draw(m)
            for q in e.tolist():
                d.line(q, fill=150)
            self.tx_lines = key, m
        return self.tx_lines[1]

    def tx_show_uv(self):
        self.tx_uv = not self.tx_uv
        self.tx_stale = self.dirty = True
        if self.tx_uv and not len(self.tx_layout()):
            self.say('This texture has no UV layout: no part of the model uses it, or it is a reflection', WHITE)

    def tx_texel(self, x, y):
        """window place (1280 x 720) -> texel"""
        z = self.tx_zoom or 1
        return (self.tx_at[0] + (x - (CANVAS[0] + CANVAS[2]) / 2) / z, self.tx_at[1] + (y - (CANVAS[1] + CANVAS[3]) / 2) / z)

    def in_canvas(self, x, y):
        return self.tab == self.TEX and not self.modal and self.model and CANVAS[0] <= x < CANVAS[2] and CANVAS[1] <= y < CANVAS[3]

    def tx_wheel(self, x, y, up):
        px = self.tx_pixels()
        if px is None:
            return
        tx, ty = self.tx_texel(x, y)
        self.tx_zoom = max(.05, min(40, self.tx_zoom * (1.25 if up else .8)))
        nx, ny = self.tx_texel(x, y)
        self.tx_at = (self.tx_at[0] + tx - nx, self.tx_at[1] + ty - ny)
        self.tx_stale = True

    def tx_down(self, x, y):
        """the left button on the canvas; returns what dragging does"""
        px = self.tx_pixels()
        t, _ = self.tx_now()
        if px is None:
            return None
        u, v = self.tx_texel(x, y)
        h, w = px.shape[:2]
        if self.tx_tool == 'pick':
            if 0 <= u < w and 0 <= v < h:
                self.tx_color = tuple(int(c) for c in (px[int(v), int(u), :3] if not self.tx_alpha else px[int(v), int(u), [3, 3, 3]]))
                self.tx_tool = 'paint'
                self.dirty = True
            return None
        if not t.can_edit:
            self.say('This texture cannot be edited, only viewed', RED)
            return None
        _, e = self.tx_now(True)
        if self.tx_tool == 'select':
            if not (0 <= u < w and 0 <= v < h):     # beside it: the whole picture again
                e.bake()
                e.keep()
                e.sel = None
                self.tx_stale = self.dirty = True
                return None
            e.bake()
            e.keep()
            self.tx_last = (int(u), int(v))
            e.sel = None
            return 'tx-select'
        e.bake()
        self.tx_stroke = [e.img.copy(), None]
        self.tx_last = (u, v)
        self.tx_line((u, v), (u, v))
        return 'tx-paint'

    def tx_move(self, x, y):
        _, e = self.tx_now()
        u, v = self.tx_texel(x, y)
        if self.drag == 'tx-paint' and self.tx_stroke:
            self.tx_line(self.tx_last, (u, v))
            self.tx_last = (u, v)
        elif self.drag == 'tx-select':
            h, w = e.img.shape[:2]
            (a, b), c, d = self.tx_last, int(max(0, min(w, u + 1))), int(max(0, min(h, v + 1)))
            box = (min(a, c), min(b, d), max(a + 1, c), max(b + 1, d))
            e.sel = box if box[2] - box[0] > 1 and box[3] - box[1] > 1 else None
            self.tx_stale = True

    def tx_up(self):
        if self.drag == 'tx-paint' and self.tx_stroke:
            _, e = self.tx_now()
            old, box = self.tx_stroke
            if box:
                x0, y0, x1, y1 = box
                new, e.img = e.img, old
                e.keep(box)
                e.img = new
            self.tx_stroke = None
            self.tx_touch()
        elif self.drag == 'tx-select':
            self.dirty = True

    def tx_line(self, a, b):
        """a stroke of the round brush from texel a to b"""
        _, e = self.tx_now()
        r = max(.5, self.tx_size / 2)
        h, w = e.img.shape[:2]
        sx0, sy0, sx1, sy1 = e.area()
        x0, y0 = max(sx0, int(min(a[0], b[0]) - r - 1)), max(sy0, int(min(a[1], b[1]) - r - 1))
        x1, y1 = min(sx1, int(max(a[0], b[0]) + r + 2)), min(sy1, int(max(a[1], b[1]) + r + 2))
        if x1 <= x0 or y1 <= y0:
            return
        y, x = np.mgrid[y0:y1, x0:x1].astype(np.float32) + .5
        dx, dy = b[0] - a[0], b[1] - a[1]
        q = np.clip(((x - a[0]) * dx + (y - a[1]) * dy) / max(1e-6, dx * dx + dy * dy), 0, 1)
        far = np.hypot(x - a[0] - q * dx, y - a[1] - q * dy)
        m = np.clip(r - far + .5, 0, 1)[..., None]
        if self.tx_tool == 'erase' and e.base.shape == e.img.shape:
            to = e.base[y0:y1, x0:x1].astype(np.float32)
        else:
            to = e.img[y0:y1, x0:x1].astype(np.float32)
            if self.tx_alpha:
                to[..., 3] = sum(self.tx_color) / 3
            else:
                to[..., :3] = self.tx_color
        part = e.img[y0:y1, x0:x1]
        part[...] = np.clip(part * (1 - m) + to * m + .5, 0, 255)
        e.memo = None
        s = self.tx_stroke[1]
        self.tx_stroke[1] = (x0, y0, x1, y1) if not s else (min(s[0], x0), min(s[1], y0), max(s[2], x1), max(s[3], y1))
        self.tx_changed((x0, y0, x1, y1))

    # ------------------------------------------------------------ what the buttons do

    def tx_slider(self, i, value):
        t, e = self.tx_now(True)
        if not t or not t.can_edit or t.role == 'Normal':
            return
        if i == 4 and not e.adj[4]:
            e.color = self.tx_color
        e.keep(tag='s%d' % i)
        e.adj[i] = round(max(SLIDERS[i][1], min(SLIDERS[i][2], value)))
        self.tx_changed()
        self.tx_touch()

    def tx_choose_color(self):
        c = colorchooser.askcolor(self.tx_color, title='Color', parent=self.root)[0]
        if c:
            self.tx_color = tuple(int(v) for v in c)
            _, e = self.tx_now()
            if e and e.adj[4]:
                e.keep()
                e.color = self.tx_color
                self.tx_changed()
                self.tx_touch()
            self.dirty = True

    def tx_undo(self):
        _, e = self.tx_now()
        if e and e.back():
            self.tx_changed()
            self.tx_touch()
        else:
            self.say('Nothing to undo in this texture', DIM)

    def tx_remove(self):
        """textures that nothing uses leave the model"""
        t, k = self.tx_now()[0], self.tx_i
        if not t:
            return
        free = [q for q in self.tx_list() if self.tx_part(q[0]).textures[q[1]].unused]

        def drop(ks):
            keys = [self.tx_key(q) for q in ks]
            if self.me_do(lambda w: w['models'][k[0]].drop([i for _, i in ks])):
                for q in keys:
                    self.tx_edit.pop(q, None)
                left = self.tx_list()
                if left and self.tx_i not in left:
                    self.tx_pick(left[0])
                self.say('%d texture%s removed. Save to keep this change' % (len(ks), 's' * (len(ks) > 1)), GREEN, 8)
        items = [('This texture', lambda: drop([k]))] if k in free else []
        items += [('All %d textures that are not used' % len(free), lambda: drop(free))] if len(free) > (k in free) else []
        if not items:
            return self.say('Every texture here is used. First choose another texture for its parts on the PICTURES page', YELLOW, 9)
        self.modal = dict(kind='menu', title='REMOVE', sel=0, items=items, lines=[
            'No part of this model uses %s.' % ('it' if k in free else 'these textures') if k in free else 'The texture you chose is still used by the model, so it stays. You can remove the unused ones.',
            "In the game's original costumes, keep them: the game can use them by itself, for example in animations. To get a texture back, press UNDO on the PARTS page."])
        self.dirty = True

    def tx_reset(self):
        _, e = self.tx_now()
        if e and e.changed:
            e.put(e.base.copy())
            self.tx_zoom = None
            self.tx_changed()
            self.tx_touch()

    def tx_name(self, k=None):
        p, i = self.tx_key(k)
        return '%s_%02d' % (Path(p).stem, i)

    def tx_put(self, k, path):
        """a picture file as the texture k"""
        key = self.tx_key(k)
        t = self.tx_part(k[0])
        if not t.textures[k[1]].can_edit:
            raise ValueError('this texture cannot be edited, only viewed')
        e = self.tx_edit.get(key)
        px = read_picture(path, e.out() if e else t.decode(k[1]))
        if not e:
            e = self.tx_edit[key] = Edit(t.decode(k[1]))
        e.put(px)
        if k == self.tx_i:
            self.tx_zoom = None
        self.tx_changed(k=k)
        self.tx_thumb.pop(key, None)
        self.dirty = True

    def tx_import(self):
        t, _ = self.tx_now()
        if not t:
            return
        n = filedialog.askopenfilename(title='Choose a picture for this texture (now %d x %d)' % (t.w, t.h), filetypes=PICTURES)
        if n:
            try:
                self.tx_put(self.tx_i, n)
            except Exception as e:
                self.say('%s: %s' % (Path(n).name, e), RED, 9)

    def tx_write(self, k, path):
        e, t = self.tx_edit.get(self.tx_key(k)), self.tx_part(k[0])
        Image.fromarray(e.out() if e else t.decode(k[1])).save(path)

    def tx_export(self):
        if not self.tx_now()[0]:
            return
        k = self.tx_i

        def one():
            n = filedialog.asksaveasfilename(title='Texture', defaultextension='.png', initialfile=self.tx_name(k) + '.png', filetypes=[('PNG', '*.png')])
            if n:
                self.do_quiet(lambda: self.tx_write(k, n), 'Saved: %s' % Path(n).name)

        def every():
            d = filedialog.askdirectory(title='Choose a folder for the textures')
            if not d:
                return
            jobs = [(q, Path(d) / (self.tx_name(q) + '.png')) for q in self.tx_list()]
            jobs = [(q, p) for q, p in jobs if not p.exists()]      # nothing there is written over
            parts = {q: (self.tx_edit.get(self.tx_key(q)), self.tx_part(q[0])) for q, _ in jobs}

            def job():
                for q, p in jobs:
                    e, t = parts[q]
                    Image.fromarray(e.out() if e else t.decode(q[1])).save(p)
                return len(jobs)
            self.say('Saving %d textures...' % len(jobs), WHITE, 60)
            self.later(job, lambda n, err: self.say('That did not work: %s' % err, RED, 8) if err else self.say('%d textures saved in %s' % (n, d), GREEN, 8))
        self.modal = dict(kind='menu', title='EXPORT', lines=['Save as PNG pictures. Transparency is kept.'], sel=0,
                          items=[('Only this texture', one), ('All textures of this list', every)])
        self.dirty = True

    def do_quiet(self, fn, text):
        try:
            fn()
            self.say(text)
            return True
        except Exception as e:
            self.say('That did not work: %s' % e, RED, 8)

    def tx_dirty(self):
        return any(e.changed for e in self.tx_mine().values())

    def tx_save(self, want=None):
        if not self.tx_dirty() and not self.me_changed():
            return self.say('You have not changed anything yet', RED)
        s, hair, key, w = self.section(), self.hair_i, self.cur, self.me_on()
        try:
            files = self.me_files()
        except (ValueError, OSError, T.struct.error) as e:
            return self.say('It was not saved: %s' % e, RED, 9)

        def put(data):
            r = self.do(lambda: self.lib.save_models(s, {k: (v, files[k][1] if k in files else None) for k, v in data.items()}, hair, want) if files else
                        self.lib.save_textures(s, data, hair, want))
            if r and files:
                self.me_saved(w, r[0])
            if r and (key == self.cur or want):
                self.cur = ('sec', r[0])
                self.view_of = self.cur if self.view_of == key else self.view_of
            return r and r[1]
        self.tx_build((), put)

    def tx_build(self, also, put, keep=False, only=None):
        """the models with the painted textures (and those of the parts in also) to put({part: .tpr}); it gives the
        text to show, and the painting counts as saved (keep: it does not; only: just this part)"""
        mine = {k: e for k, e in self.tx_mine().items() if e.changed and only in (None, k[0])}
        files = {} if self.cur_stage() else self.me_files()
        tprs = {part: files[part][0] if part in files else self.tx_part(part).b for part in {k[0] for k in mine} | set(also) | (set(files) if only is None else set())}
        px = {k: e.out() for k, e in mine.items()}
        old_keys = [self.tx_key(k) for k in mine]
        self.modal = dict(kind='menu', title='SAVING', lines=['Saving %d texture%s...' % (len(px), '' if len(px) == 1 else 's') if px else 'Saving the model...'], items=[], sel=0, must=True)
        self.dirty = True

        def job():
            data = {}
            for part, t in tprs.items():
                t = T.Tpr(t)
                for (p, i), v in px.items():
                    if p == part:
                        t.replace(i, v)
                t.fit_own()
                data[part] = bytes(t.b)
            return data

        def done(data, err):
            self.modal = None
            if err:
                return self.say('It was not saved: %s' % err, RED, 9)
            text = put(data)
            if not text:
                return
            if keep:
                return self.say(text, GREEN, 9)
            for k in old_keys:
                self.tx_edit.pop(k, None)
            self.tx_memo = (None,)
            self.model = None       # shown again from the new file
            self.tx_stale = True
            self.say(text, GREEN, 9)
        self.later(job, done)

    def tx_save_to(self):
        """the body or the head on show, with its painted textures, in place of another one"""
        s, side = self.section(), self.tx_side
        if not self.model:
            return
        if self.cur_stage():
            return self.tx_stage_out()
        items = [('A .tpr file on this PC...', self.tx_to_file)]
        if side:
            items.append(('A new head for %s...' % self.G.CHARS[int(s.get('char'))][0], self.tx_new_head))
        for x in self.lib.costumes():
            if x.get('char') == s.get('char') and (side or x.name != self.cur[1]):
                if not side:
                    items.append(('The costume %s: replace its body' % x.name, lambda n=x.name: self.tx_to_costume(n)))
                for k, h in enumerate(self.lib.hair_items(x) if side else ()):
                    if x.name != self.cur[1] or k != self.hair_i:
                        items.append(('The costume %s: replace its head %s' % (x.name, Path(h[0]).stem), lambda n=x.name, k=k: self.tx_to_costume(n, k)))
        self.modal = dict(kind='menu', title='SAVE TO', sel=0, items=items + [('Back', None)],
                          lines=['You are saving the %s of %s, with your texture changes. Where should it go?' % ('head' if side else 'body', self.title())])
        self.dirty = True

    def tx_stage_out(self):
        """the stage with its painted textures into a folder"""
        name, dat = Path(self.model['paths'][0]).name, self.model['dat']
        d = filedialog.askdirectory(title='Choose a folder for the stage files')
        if not d:
            return

        def put(data):
            def go():
                for n, b in ((name, data[0]), (Path(dat).name, Path(dat).read_bytes() if dat else None)):
                    p = Path(d) / n
                    if b is None or p.is_file() and p.read_bytes() == b:
                        continue
                    if p.exists():
                        raise ValueError('a different %s is already in that folder. Choose another folder' % n)
                    p.write_bytes(b)
            return self.do(go) and 'Saved in %s' % d
        self.tx_build((0,), put, True)

    def tx_pair(self):
        """(.tpr path, .cat bytes) of the body or head on show"""
        f = self.lib.files(self.section(), self.hair_i)
        cat, now = f['cat2' if self.tx_side else 'cat'][0], f['tpr2' if self.tx_side else 'tpr'][0]
        if not cat or not now:
            self.say('Its .cat file is missing, so it cannot be saved', RED)
            return None
        files = self.me_files()
        return now, files[self.tx_side][1] if self.tx_side in files else cat.read_bytes()

    def tx_to_file(self):
        pair = self.tx_pair()
        if pair:
            n = filedialog.asksaveasfilename(title='Save the model as', defaultextension='.tpr', initialfile=pair[0].name, filetypes=[('DOA4 model', '*.tpr')])
            if n:
                self.tx_file(n, self.tx_side, pair[1])

    def tx_file(self, n, part, cat):
        """like an export: the painting is still to be saved in the costume"""
        self.tx_build((part,), lambda data: self.do(lambda: self.lib.write_model(n, data[part], cat)), True, part)

    def tx_new_head(self):
        s, pair = self.section(), self.tx_pair()
        if not pair:
            return

        def ok(name):
            def put(data):
                r = self.do(lambda: self.lib.add_head(name, int(s.get('char')), pair[0].stem, data[1], pair[1]))
                return r and 'New head saved: %s. To wear it, press HEADS in the COSTUMES tab' % r
            self.tx_build((1,), put, True, 1)
        self.ask_text('NEW HEAD', 'Type a name for the head (letters, digits, _ and -)', 'my', ok)

    def tx_to_costume(self, name, at=0):
        to, pair, side = self.lib.ini.find(name), self.tx_pair(), self.tx_side
        if not pair:
            return

        def put(data):
            r = self.do(lambda: self.lib.replace_model(to, {side: (data[side], pair[1])}, at))
            if r:
                self.cur, self.hair_i = ('sec', r[0]), at
            return r and '%s: %s' % (name, r[1])
        self.tx_build((side,), put, False, side)

    def tx_save_as(self):
        if not self.tx_dirty() and not self.me_changed():
            return self.say('You have not changed anything yet', RED)
        what = 'stage' if self.cur_stage() else 'costume'
        self.ask_text('NEW ' + what.upper(), 'Type a name for the new %s. Use letters, numbers, _ and - only' % what,
                      self.lib.ini.free_name((self.cur[1].lower() if what == 'stage' else self.cur[1]) + '_recolor'), self.tx_save)

    # ------------------------------------------------------------ drawing

    def tx_sides(self, im, x0, y0, x1, items, has):
        self.btn(im, (x0 + 8, y0 + 40, x0 + 98, y0 + 64), 'BODY', lambda: self.tx_show_side(0), 'Show the textures of the body', on=not self.tx_side, size=14)
        self.btn(im, (x0 + 104, y0 + 40, x1 - (46 if len(items) > 1 else 8), y0 + 64), 'HEAD: ' + Path(items[self.hair_i % len(items)][0]).stem[:14] if has and items else 'HEAD',
                 lambda: self.tx_show_side(1), 'Show the textures of the head' if has else 'This costume has no separate head: its head is part of the body', on=bool(self.tx_side), enabled=has, size=14)
        if len(items) > 1:
            self.btn(im, (x1 - 40, y0 + 40, x1 - 8, y0 + 64), '>', self.next_hair, 'Show the next head of this costume', size=14)

    def draw_textures(self, im):
        s = self.skin
        self.ensure_cur()
        self.draw_view(im, TEX_VIEW)
        self.load_model()
        s.dark(im, CANVAS, .9, (9, 14, 15))
        self.panel(im, SIDE)
        x0, y0, x1, y1 = SIDE
        im.paste((32, 48, 72), (x0 + 1, y0 + 1, x1 - 1, y0 + 36))
        ks = self.tx_list() if self.model else []
        items, stage = self.lib.hair_items(self.section()) if self.cur else [], self.cur_stage()
        has = bool(self.model and self.tx_part(1))
        if stage:
            s.text(im, x0 + 14, y0 + 44, '%d textures' % len(ks), 17, DIM)
        else:
            self.tx_sides(im, x0, y0, x1, items, has)
        if self.tx_i not in ks:
            self.tx_i, self.tx_zoom, self.tx_stale = ks[0] if ks else (0, 0), None, True
        if ks and getattr(self, 'tx_fitted', None) != self.tx_key():      # another picture: all of it in view
            self.tx_fitted, self.tx_zoom, self.tx_stale = self.tx_key(), None, True
        mine = {k for k, e in self.tx_mine().items() if e.changed}
        name, size = self.title() + (' *' if mine or self.me_changed() else ''), 20
        while size > 13 and s.width(name, size) > 220:
            size -= 1
        s.text(im, x0 + 14, y0 + 7 + (20 - size) // 2, name, size, YELLOW, width=224)
        self.btn(im, (x1 - 90, y0 + 5, x1 - 8, y0 + 31), 'CHOOSE', self.choose_costume, 'Choose a different costume or stage')
        if not ks:
            return s.text(im, x0 + 14, y0 + 60, 'This model has no textures', 18, DIM)
        # the small pictures
        cols, size = 4, 78      # the rows are ROW high
        rows = [ks[i:i + cols] for i in range(0, len(ks), cols)]

        def draw(r, b):
            for c, k in enumerate(rows[r]):
                x, y = int(b[0] + c * size), int(b[1])
                box = (x + 2, y, x + THUMB + 6, y + THUMB + 4)
                t = self.tx_part(k[0]).textures[k[1]]
                tip = '%s %d   %s   %d x %d   %s' % ('texture' if stage else 'head' if k[0] else 'body', k[1], named(t), t.w, t.h, 'changed' if k in mine else '')
                hot = self.hit(box, lambda k=k: self.tx_pick(k), tip.strip(), ('tx', k))
                im.paste(YELLOW if k == self.tx_i else GREEN if k in mine else BLUE if hot else (44, 56, 62), box)
                pic = self.tx_thumb_of(k)
                im.paste(pic if pic else (24, 32, 36), (x + 4, y + 2) if pic else (x + 4, y + 2, x + 4 + THUMB, y + 2 + THUMB))
        sel = ks.index(self.tx_i) // cols
        self.rows_view(im, 'tex', (x0 + 8, y0 + 70, x1 - 6, y0 + 70 + 3 * ROW), len(rows), ROW, sel, draw)
        t, e = self.tx_now()
        y = y0 + 70 + 3 * ROW + 3
        w, h = (e.out().shape[1::-1]) if e else (t.w, t.h)
        s.text(im, x0 + 12, y - 1, '%s %d   %s' % ('Texture' if stage else 'Head' if self.tx_i[0] else 'Body', self.tx_i[1], named(t)), 16, DIM)
        if not stage:
            self.btn(im, (x1 - 84, y - 3, x1 - 8, y + 17), 'REMOVE', self.tx_remove, 'Remove this texture, or all textures that no part uses', size=12)
        fmt = self.tx_part(self.tx_i[0]).saved_as(self.tx_i[1], e.out()) if e and e.changed and t.can_edit else t.format     # what saving makes of it
        s.text(im, x0 + 12, y + 17, '%d x %d   %s' % (w, h, T.NAMES.get(fmt, '')), 16, DIM)
        note = t.role == 'Colour' and (('see', 'See-through') if 'see' in t.drawn else ('cut', 'Cut-out') if 'cut' in t.drawn else ('solid', 'Always solid'))
        if note:
            s.text(im, x1 - 12, y + 17, note[1], 16, DIM, 'r')
            self.hit((x1 - 130, y - 1, x1 - 8, y + 34), lambda n=note[0]: self.say(DRAWN[n], WHITE, 8), DRAWN[note[0]], 'tx-drawn')
        y += 37
        adj = e.adj if e else [0] * 5
        normal = t.role == 'Normal' or not t.can_edit
        for i, (name, lo, hi) in enumerate(() if normal else SLIDERS):
            s.text(im, x0 + 12, y, name, 16, WHITE)
            s.slider(im, x0 + 98, y - 2, 176, (adj[i] - lo) / (hi - lo), adj[i] != 0)
            s.text(im, x1 - 12, y, '%d' % adj[i], 16, YELLOW if adj[i] else DIM, 'r')
            self.hits.append(((x0 + 96, y - 2, x0 + 276, y + 19), ('slide', i, x0 + 108, x0 + 264, lambda f, i=i, lo=lo, hi=hi: self.tx_slider(
                i, 0 if lo < 0 and abs(f - .5) < .02 else lo + f * (hi - lo))), '', ('slide', i)))
            y += 21
        if normal:
            for line in s.wrap('This is a normal map. It makes bumps and folds, not colors. You can import a picture or paint on it.' if t.can_edit else
                               'This texture cannot be edited, only viewed.', 16, 308, 4):
                s.text(im, x0 + 12, y + 4, line, 16, DIM)
                y += 22
        real = self.cur[0] == 'sec'
        self.btn(im, (x0 + 8, y1 - 34, x0 + 84, y1 - 6), 'SAVE', self.tx_save, 'Save your changes in this %s. A copy of the original file is kept in the _original folder' % ('stage' if stage else 'costume') if real else
                 "This is one of the game's own %s. Use SAVE AS NEW to make your own version of it" % ('stages' if stage else 'costumes'), enabled=bool(mine or self.me_changed()) and real, size=14)
        self.btn(im, (x0 + 90, y1 - 34, x0 + 194, y1 - 6), 'EXPORT' if stage else 'SAVE TO...', self.tx_save_to, 'Save the stage files with your changes to a folder' if stage else 'Save this body or head as a .tpr file, or put it on another costume', size=14)
        self.btn(im, (x0 + 200, y1 - 34, x1 - 8, y1 - 6), 'SAVE AS NEW', self.tx_save_as, 'Save as a new %s and leave this one as it is' % ('stage' if stage else 'costume'), enabled=bool(mine or self.me_changed()), size=14)
        # the tools under the picture
        a, b = CANVAS[0], CANVAS[3] + 6
        for i, (tool, label, tip) in enumerate((('paint', 'PAINT', 'Paint with the left mouse button. Right button moves the picture, wheel zooms'),
                                                ('erase', 'ERASE', 'Rub out your changes: the original picture comes back under the brush'),
                                                ('pick', 'PICK', 'Click a spot in the picture to use its color'),
                                                ('select', 'SELECT', 'Drag a box: only that area changes. Click outside the picture to remove the box'))):
            self.btn(im, (a + i * 70, b, a + i * 70 + 64, b + 28), label, lambda v=tool: self.tx_set(v), tip, on=self.tx_tool == tool, size=14)
        box = (a + 282, b, a + 318, b + 28)
        im.paste(WHITE if self.hit(box, self.tx_choose_color, 'Choose the color for the brush and for Tint', 'tx-color') else (90, 100, 104), box)
        im.paste(self.tx_color, (box[0] + 2, box[1] + 2, box[2] - 2, box[3] - 2))
        for d, x in ((-1, a + 326), (1, a + 404)):
            self.btn(im, (x, b, x + 26, b + 28), '-' if d < 0 else '+', lambda d=d: self.tx_brush(d), 'Change the brush size (keys [ and ])')
        s.text(im, a + 378, b + 6, '%d' % self.tx_size, 17, WHITE, 'c')
        b += 33
        for i, (label, fn, tip, ok) in enumerate((('IMPORT', self.tx_import, 'Replace this texture with a picture from this PC (PNG, DDS, TGA or JPG)', t.can_edit),
                                                  ('EXPORT', self.tx_export, 'Save this texture, or all of them, as PNG pictures', True),
                                                  ('ALPHA', lambda: self.tx_set(None), 'Show and paint the transparency. White is solid, black is invisible', True),
                                                  ('UV', self.tx_show_uv, 'Show the UV layout: the lines show where each part of the model sits on this texture', True),
                                                  ('FIND', self.tx_find, 'Flash the parts of the model that use this texture', True),
                                                  ('UNDO', self.tx_undo, 'Undo the last change to this texture', bool(e and e.undo)),
                                                  ('RESET', self.tx_reset, 'Remove all your changes from this texture', bool(self.tx_i in mine)))):
            self.btn(im, (a, b, a + UV_ROW[i], b + 26), label, fn, tip, on=label == 'ALPHA' and self.tx_alpha or label == 'UV' and self.tx_uv, enabled=ok, size=13)
            a += UV_ROW[i] + 3

    def tx_set(self, tool):
        if tool:
            self.tx_tool = tool
        else:
            self.tx_alpha = not self.tx_alpha
        self.tx_stale = self.dirty = True

    def tx_brush(self, d):
        s = self.tx_size
        self.tx_size = max(1, min(400, s + d * (1 if s + min(d, 0) < 8 else 4 if s + min(d, 0) < 40 else 20)))
        self.dirty = True
