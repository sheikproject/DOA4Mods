"""The game's look: its sprites, portraits, stage pictures, text font and chrome letters."""
import re
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

import afs
from afsmap import AFS
from fontmap import CELLS
from sprites import Package

W, H = 1280, 720
FACES = {5: (3, 0), 21: (3, 1), 6: (3, 2), 1: (3, 3), 8: (4, 0), 2: (4, 1), 20: (4, 2), 4: (4, 3), 0: (5, 0), 9: (5, 2),
         24: (5, 3), 12: (6, 0), 7: (6, 1), 13: (6, 2), 17: (6, 3), 3: (7, 0), 11: (7, 3), 19: (8, 1), 10: (8, 2),
         15: (8, 3), 14: (9, 0), 16: (9, 1), 18: (9, 2), None: (5, 1)}   # spChrW image, quarter
SMALL = ['STORY SETTINGS VERSUS', 'TIME ATTACK WATCH UPS', 'SURVIVAL COLLECTION', 'TAG BATTLE CG GALLERY',
         'TEAM BATTLE SPARRING', 'BATTLE VIEWER RANKING', 'DOA ONLINE OPTIMATCH', 'USER PROFILES FRIENDS',
         "QUICK MATCH ZACK'S SHOP", 'CREATE MATCH DOLL', 'ONLINE OPTIONS HOUSE', 'WORLD RANKING ALBUM',
         'CHARACTER CUSTOMIZE', 'RANKED MATCH', 'PLAYER MATCH', 'CUSTOM MATCH']
BIG = ['MODE SELECTSETTINGS', 'STAGE SELECTCOLLECTION', 'CHARACTER SELECTXBOX LIVE', 'PLAYER ENTRYUSER PROFILES',
       'BATTLE VIEWER RATING', 'TIMEATTACK RESULT', 'SURVIVAL RESULTALBUM', 'MOVIE THEATERRANKING']


class GameFiles:
    """the game's files: extracted (a folder with dat\\...), or still in the disc's .afs archives"""

    def __init__(self, folder, cache):
        self.cache = Path(cache)
        self.roots = [p for p in (Path(folder), Path(folder) / 'extracted') if (p / 'dat').is_dir()]
        self.afs = next((p for p in (Path(folder), Path(folder).parent) if (p / 'spr.afs').is_file()), None)

    def path(self, rel):
        """rel like dat/sprite/base/spBase.xpr"""
        for r in self.roots:
            if (r / rel).is_file():
                return r / rel
        at = AFS.get(rel.lower())
        if not self.afs or not at:
            return None
        out = self.cache / 'game' / rel
        if not out.is_file():
            with open(self.afs / (at[0] + '.afs'), 'rb') as f:
                f.seek(8 + 8 * at[1])
                o, n = struct.unpack('<II', f.read(8))
                f.seek(o)
                data = f.read(n)
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(data)
        return out

    def stage(self, code, dat=False):
        """a stage of the game: its .tpr or its s.._dat.bin"""
        name = 's%s_dat.bin' % code if dat else 'stage_%s.tpr' % code
        rel = 'dat/stage/stage_%s/%s' % (code, name)
        for r in self.roots:
            if (r / rel).is_file():
                return r / rel
        if not self.afs or not (self.afs / 'stg.afs').is_file():
            return None
        out = self.cache / 'game' / rel
        if not out.is_file():
            at = next((e for e in afs.entries(self.afs / 'stg.afs') if len(e[0]) > 6 and e[2] > 2048 and
                       name.lower() in (e[0].lower(), re.sub(r'\.(t|tp)$', '.tpr', e[0].lower()), re.sub(r'\.(b|bi)$', '.bin', e[0].lower()))), None)
            if not at:
                return None
            with open(self.afs / 'stg.afs', 'rb') as f:
                f.seek(at[1])
                data = f.read(at[2])
            out.parent.mkdir(parents=True, exist_ok=True)
            tmp = out.with_name(name + '.part')
            tmp.write_bytes(data)
            tmp.replace(out)
        return out

    def part(self, name, ext):
        return self.path('dat/char/%s/%s%s' % (name, name, ext))


class Skin:
    def __init__(self, files):
        def pkg(rel):
            p = files.path('dat/sprite/' + rel)
            if not p:
                raise FileNotFoundError(rel)
            return Package(p)
        self.base, self.sel = pkg('base/spBase.xpr'), pkg('selcmn/spSelcmn.xpr')
        self.chr, self.stg, self.opt = pkg('chrsel/spChrW.xpr'), pkg('stgsel/spStgW.xpr'), pkg('option/spOption.xpr')
        self._pkg = pkg
        self.cells, self.glyphs, self.memo, self.fonts = {}, {}, {}, {}
        for name, image, rows, words in (('small', 3, 32, SMALL), ('big', 2, 28, BIG)):
            self.fonts[name] = self._letters(self.sel.image(image), rows, words)
        for c in 'XJ4':         # no word has one
            self.fonts['small'].setdefault(c, self._draw(self.fonts['small']['E'], c))

    # -- chrome letters, cut out of the game's own words
    @staticmethod
    def _letters(im, height, words):
        a = np.array(im).astype(int)
        bright = (a[..., :3].max(2) * (a[..., 3] > 120)) > 150
        out = {}
        for r, word in enumerate(words):
            on = np.append(bright[r * height:(r + 1) * height].any(0), False)
            runs, start = [], None
            for x, v in enumerate(on):
                if v and start is None:
                    start = x
                elif not v and start is not None:
                    if x - start > 2:
                        runs.append((start, x))
                    start = None
            text = word.replace(' ', '')
            if len(runs) == len(text):
                for c, (x0, x1) in zip(text, runs):
                    out.setdefault(c, im.crop((x0 - 2, r * height, x1 + 2, (r + 1) * height)))
        return out

    @staticmethod
    def _draw(e, letter):
        """an X, J or 4 like the small letters: as high, slanted and wide as the E, with its dark rim"""
        p = np.array(e).astype(int)
        ink = (p[..., :3].max(2) > 150) & (p[..., 3] > 120)
        r = np.nonzero(ink.any(1))[0]
        y0, y1, k = int(r[0]), int(r[-1]) + 1, 8
        h, w, thick, lean = y1 - y0, 19, 6.2, .3
        x0 = 4
        big = Image.new('L', ((x0 + w + 9) * k, 32 * k))
        d = ImageDraw.Draw(big)
        right, bar = w - thick, 4.6
        # strokes: left end at the top and at the bottom, how wide, from where to where down the letter
        for a, b, wide, top, end in {'X': ((0, right, thick, 0, h), (right, 0, thick, 0, h)),
                                     'J': ((right, right, thick, 0, h), (0, 0, w, h - bar, h), (0, 0, thick, h * .6, h)),
                                     '4': ((right, right, thick, 0, h), (0, 0, w, h * .5, h * .5 + bar), (0, 0, thick, 0, h * .5 + bar))}[letter]:
            d.polygon([(q * k, v * k) for q, v in ((x0 + a + lean * (h - top), y0 + top), (x0 + a + wide + lean * (h - top), y0 + top),
                                                   (x0 + b + wide + lean * (h - end), y0 + end), (x0 + b + lean * (h - end), y0 + end))], fill=255)
        m = big.resize((big.width // k, 32), Image.BOX)
        rim = np.array(m.filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.BoxBlur(.6))) / 255
        dark = p[~ink & (p[..., 3] > 40)]
        dark = np.median(dark, 0) if len(dark) else np.array([50, 50, 50, 200])
        m = np.array(m)[..., None] / 255
        fill = np.median(p[ink], 0)[:3]
        out = np.empty((32, m.shape[1], 4))
        out[..., :3] = dark[:3] * (1 - m) + fill * m
        out[..., 3] = np.maximum(m[..., 0] * 255, rim * dark[3])
        return Image.fromarray(np.uint8(out)).crop((1, 0, m.shape[1] - 1, 32))

    def chrome(self, text, font='small', height=32, tint=None):
        key = ('chrome', text, font, height, tint)
        if key not in self.memo:
            f, x, parts = self.fonts[font], 0, []
            for c in text:
                if c in f:
                    parts.append((x, f[c]))
                    x += f[c].width - (1 if font == 'small' else -1)
                else:
                    x += 14
            rows = 32 if font == 'small' else 28
            im = Image.new('RGBA', (x + 4, rows))
            for px, g in parts:
                im.alpha_composite(g, (px, 0))
            if tint:
                r, g, b, al = im.split()
                im = Image.merge('RGBA', [c.point(lambda v, k=k: min(255, int(v * k))) for c, k in zip((r, g, b, al), tint + (1,))])
            if height != rows:
                im = im.resize((round(im.width * height / rows), height), Image.LANCZOS)
            self.memo[key] = im
        return self.memo[key]

    # -- text
    LIKE = {'\u201c': '"', '\u201d': '"', '\u201e': '"', '\u2018': "'", '\u2013': '-', '\u2014': '-', '\u2212': '-', '\u2022': '-'}      # signs the font does not have

    def _glyph(self, ch, size):
        ch = self.LIKE.get(ch, ch)
        key = (ch, size)
        if key not in self.glyphs and ch == '"':        # the font has none: two of the other
            one, gap = self._glyph("'", size), max(1, round(size / 16))
            m = Image.new('L', (one.width * 2 + gap, one.height))
            m.paste(one, (0, 0))
            m.paste(one, (one.width + gap, 0))
            self.glyphs[key] = m
        if key not in self.glyphs:
            at = CELLS.get(ord(ch)) or (CELLS.get(0x2019) if ch == "'" else None) or CELLS.get(0x3F)
            page, cell = at >> 10, at & 1023
            x, y = cell % 32 * 32, cell // 32 * 32
            m = self.base.image(page).getchannel('A').crop((x, y, x + 32, y + 32))
            box = m.point(lambda v: 255 if v > 24 else 0).getbbox() or (0, 0, 8, 32)
            m = m.crop((box[0], 0, box[2], 32))
            if ch == '_':
                m = m.crop((0, 0, m.width * 3 // 5, 32))
            w = max(1, round(m.width * size / 32))
            self.glyphs[key] = m.resize((w, size), Image.LANCZOS) if size != 32 else m
        return self.glyphs[key]

    def width(self, text, size):
        gap = max(1, round(size / 16))
        return sum(round(size * .34) if c in ' \t' else self._glyph(c, size).width + gap for c in text)

    def fit(self, text, size, width):
        if self.width(text, size) <= width:
            return text
        while text and self.width(text + '..', size) > width:
            text = text[:-1]
        return text.rstrip() + '..'

    def wrap(self, text, size, width, lines=99):
        out = []
        for para in text.split('\n'):
            cur = ''
            for word in para.split():
                if cur and self.width(cur + ' ' + word, size) > width:
                    out.append(cur)
                    cur = word
                else:
                    cur = (cur + ' ' + word).strip()
            out.append(cur)
        if len(out) > lines:
            out = out[:lines]
            out[-1] = self.fit(out[-1] + ' ....', size, width)
        return [self.fit(x, size, width) for x in out]

    def _mask(self, text, size):
        key = ('text', text, size)
        if key not in self.memo:
            if len(self.memo) > 3000:
                self.memo.clear()
            m, x, gap = Image.new('L', (max(1, self.width(text, size)), size)), 0, max(1, round(size / 16))
            for c in text:
                if c in ' \t':
                    x += round(size * .34)
                else:
                    g = self._glyph(c, size)
                    m.paste(g, (x, 0))
                    x += g.width + gap
            self.memo[key] = m
        return self.memo[key]

    def text(self, im, x, y, text, size=20, color=(255, 255, 255), align='l', shadow=True, width=None):
        text = self.fit(text, size, width) if width else text
        m = self._mask(text, size)
        x = int(x - (m.width if align == 'r' else m.width // 2 if align == 'c' else 0))
        if shadow:
            im.paste((0, 0, 0), (x + 1, int(y) + 2), m)
        im.paste(color, (x, int(y)), m)
        return m.width

    # -- pictures
    def put(self, im, sprite, x, y, scale=1.0, bright=None):
        if scale != 1.0 or bright is not None:
            key = ('put', id(sprite), scale, bright)
            if key not in self.memo:
                s = sprite.resize((max(1, round(sprite.width * scale)), max(1, round(sprite.height * scale))), Image.LANCZOS) if scale != 1 else sprite
                if bright is not None:
                    al = s.getchannel('A')
                    s = ImageEnhance.Brightness(s.convert('RGB')).enhance(bright).convert('RGBA')
                    s.putalpha(al)
                self.memo[key] = (s, sprite)   # the sprite is kept, so its id stays its own
            sprite = self.memo[key][0]
        im.paste(sprite, (int(x), int(y)), sprite)

    def _once(self, key, make):
        if key not in self.memo:
            self.memo[key] = make()
        return self.memo[key]

    def button(self, name, height=30):
        """A B X Y LB RB"""
        x, y, w, h, image = {'A': (0, 0, 46, 46, 12), 'B': (46, 0, 46, 46, 12), 'X': (92, 0, 46, 46, 12), 'Y': (138, 0, 46, 46, 12),
                             'LB': (0, 0, 80, 51, 13), 'RB': (80, 0, 80, 51, 13)}[name]
        return self._once(('btn', name, height), lambda: self.base.image(image).crop((x, y, x + w, y + h)).resize(
            (round(w * height / h), height), Image.LANCZOS))

    def arrow(self, d, size=22):
        x, y = {'down': (0, 0), 'up': (29, 0), 'left': (0, 29), 'right': (29, 29)}[d]
        return self._once(('arrow', d, size), lambda: self.base.image(26).crop((x, y, x + 29, y + 29)).resize((size, size), Image.LANCZOS))

    def face(self, char, w, h, on=True):
        def make():
            image, q = FACES[char]
            x, y = (q & 1) * 107, (q >> 1) * 58
            im = self.chr.image(image).crop((x, y, x + 106, y + 58)).convert('RGB').resize((w, h), Image.LANCZOS)
            return im if on else ImageEnhance.Brightness(ImageEnhance.Color(im).enhance(.25)).enhance(.45)
        return self._once(('face', char, w, h, on), make)

    def stage(self, at, w, h, on=True):
        def make():
            if at:
                im = self.stg.image(at[0]).crop((0, at[1] * 96, 160, at[1] * 96 + 96))
            else:
                im = self.stg.image(11).crop((0, 0, 160, 96))
            im = im.convert('RGB').resize((w, h), Image.LANCZOS)
            return im if on else ImageEnhance.Brightness(ImageEnhance.Color(im).enhance(.25)).enhance(.45)
        return self._once(('stage', at, w, h, on), make)

    def backdrop(self, tab):
        """a select-screen background with the game's metal bars"""
        def make():
            im = Image.new('RGB', (W, H))
            p = self._pkg('chrselBG/spChrBG%d.xpr' % (1, 5, 6, 6, 2, 7, 4, 7)[tab % 8])
            im.paste(p.image(0).convert('RGB'), (0, 0))
            im.paste(p.image(1).convert('RGB'), (1024, 0))
            im = ImageEnhance.Brightness(im).enhance(.62)
            for a, b, y, h in ((21, 22, 0, 64), (23, 24, 654, 64)):
                bar = Image.new('RGBA', (W, 128 if a == 21 else 64))
                bar.paste(self.base.image(a), (0, 0))
                bar.paste(self.base.image(b), (1024, 0))
                if a == 21:
                    bar = bar.resize((W, 84), Image.LANCZOS)
                im.paste(bar, (0, y), bar)
            return im
        return self._once(('back', tab), make)

    @staticmethod
    def dark(im, box, alpha=.62, color=(6, 12, 14), edge=(70, 92, 98)):
        x0, y0, x1, y1 = [int(v) for v in box]
        im.paste(im.crop((x0, y0, x1, y1)).point([int(v + (c - v) * alpha) for c in color for v in range(256)]), (x0, y0))
        if edge:
            ImageDraw.Draw(im).rectangle((x0, y0, x1 - 1, y1 - 1), outline=edge)

    def glow(self, im, box, color=(40, 96, 190), strength=1.0):
        """the selected row: a bar that fades out to both sides"""
        x0, y0, x1, y1 = [int(v) for v in box]
        w, h = x1 - x0, y1 - y0

        def make():
            x = np.linspace(0, 1, w)
            m = np.clip(np.minimum(x * 14, (1 - x) * 3.2), 0, 1) * 235 * strength
            return Image.fromarray(np.repeat(m[None].astype(np.uint8), h, 0), 'L')
        im.paste(color, (x0, y0), self._once(('glow', w, h, strength), make))
        ImageDraw.Draw(im).line((x0 + 8, y0, x0 + w * 2 // 3, y0), fill=tuple(min(255, c + 70) for c in color))

    def plate(self, im, box, label, size=17, state=''):
        """a metal button like the select screen's COS. plates"""
        x0, y0, x1, y1 = [int(v) for v in box]
        w, h = x1 - x0, y1 - y0

        def make():
            y = np.linspace(0, 1, h)
            v = {'': 1.0, 'hot': 1.12, 'on': 1.0, 'off': .42}[state]
            g = np.clip((205 - 70 * np.abs(y - .45) * 2 + 26 * (y < .12)) * v, 0, 255)
            a = np.repeat(np.repeat(g[:, None, None], w, 1), 3, 2)
            if state == 'on':
                a *= np.array([.62, .82, 1.25])
            p = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), 'RGB')
            d = ImageDraw.Draw(p)
            d.rectangle((0, 0, w - 1, h - 1), outline=(60, 64, 66))
            d.line((1, 1, w - 2, 1), fill=(250, 250, 250) if state != 'off' else (120, 120, 120))
            return p
        im.paste((0, 0, 0), (x0 + 3, y0 + 3, x1 + 3, y1 + 3))
        im.paste(self._once(('plate', w, h, state), make), (x0, y0))
        self.text(im, (x0 + x1) / 2, y0 + (h - size) / 2 - 1, label, size, (30, 34, 38) if state != 'off' else (20, 20, 20), 'c', False, w - 8)

    def slider(self, im, x, y, w, value, hot=False):
        """the options screen's slider, value 0-1"""
        def make():
            s = self.opt.image(0).crop((0, 0, 212, 22))
            r = Image.new('RGBA', (w, 22))
            r.paste(s.crop((0, 0, 12, 22)), (0, 0))
            r.paste(s.crop((12, 0, 200, 22)).resize((w - 24, 22)), (12, 0))
            r.paste(s.crop((200, 0, 212, 22)), (w - 12, 0))
            return r
        bar = self._once(('slider', w), make)
        im.paste(bar, (int(x), int(y)), bar)
        n = int((w - 20) * max(0.0, min(1.0, value)))
        if n > 0:
            im.paste((90, 160, 255) if hot else (90, 120, 160), (int(x) + 10, int(y) + 7, int(x) + 10 + n, int(y) + 15))
        im.paste((255, 255, 255), (int(x) + 7 + n, int(y) + 3, int(x) + 13 + n, int(y) + 19))


def dim(im, k=.35):
    return im.point([(x * int(255 * k) + 127) // 255 for x in range(256)] * 3)
