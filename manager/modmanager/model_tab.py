"""The MODEL EDITOR of the mod manager's window: the parts of a model (colours, shine, pictures, movement of the pictures) and its
taunt effects. The third page, the textures, is tex_tab.py. All pages are saved together, into the costume's .tpr and .cat."""
import math
import os
import tempfile
from pathlib import Path
from tkinter import colorchooser, filedialog

import numpy as np
from PIL import Image

import gamedata as G
import modeledit as E
import dirt
import mods as M
import shine
import textures as T
from tex_tab import BIG, BLUE, BOTTOM, DIM, GREEN, NAMED, PICTURES, RED, TOP, WHITE, YELLOW

BOX = (800, TOP, 1240, BOTTOM)
PAGES = (('PARTS', 'Change the color, specular, textures and animation of each part'),
         ('TEXTURES', 'Recolor, paint, import or export textures'),
         ('EFFECTS', 'Add fire, lights or your own pictures that appear after a taunt or during attacks'))
KINDS = (('COLOR', 'Color in the light, color in the shade, and transparency'), ('SPECULAR', 'Color, brightness and sharpness of the specular'),
         ('PICTURES', 'The textures of this part: color, UV light, specular, normal map and reflection'), ('ANIMATION', 'Slide the texture, or play several pictures'),
         ('WET/DIRT', 'How wet and how dirty each part can get'))
KIND_X = 808, 874, 964, 1049, 1143, 1237
OWN = (('Dirt texture', 'A picture with transparency that goes over the color texture after falls. It replaces the normal dirt'),
       ('Bruise texture', 'A picture with transparency that goes over the color texture after falls. It replaces the normal bruises'),
       ('Wet specular', 'The specular texture this part has while it is wet. White shines and black does not'))
VIEWS = 'Dry and clean', 'Wet', 'Dirty', 'Wet and dirty'
SEES = (('solid', 'Solid'), ('cut', 'Cut-out'), ('soft', 'See-through'), ('add', 'Glow'))
SLOTS = (('colour', 'Color', 'The main texture of this part'), ('light', 'UV light', 'A second texture that makes the color darker or brighter, also called a lightmap'),
         ('shine', 'Specular', 'Shows where this part shines. White shines and black does not'), ('normal', 'Normal map', 'Adds bumps and folds to the surface'),
         ('reflection', 'Reflection', 'What metal and glass reflect'))
TURNS = (('particles', 'Particles facing you'), ('fixed', 'Particles on the body'), ('light', 'Light with a trail'))
#  key, label, lowest, highest, step, what one is in the window
SPOTS = (('Left / right', 0), ('Up / down', 1), ('Forward', 2))
NUMBERS = (('size', 'Size', 0, 5, .05), ('growth', 'Growth', -.3, .3, .01), ('strength', 'Brightness', 0, 1, .02), ('fade', 'Fade', -.3, 0, .005),
           ('push', 'Speed', 0, .1, .002), ('rise', 'Rise', -.02, .02, .001), ('up', 'Aim up / down', -90, 90, 5), ('side', 'Aim left / right', -180, 180, 5),
           ('spread', 'Spread', 0, 180, 5), ('every', 'Interval (frames)', 1, 60, 1), ('speed', 'Picture speed', 0, 1, .02))


def next_step(now, d, step):
    """one step up or down, onto a round number: 0.634 goes to 0.64 and then to 0.65"""
    n = now / step
    return (math.floor(n + 1e-4) + 1 if d > 0 else math.ceil(n - 1e-4) - 1) * step


def flames(n=64, count=4):
    """the pictures of a blue flame"""
    y, x = np.mgrid[0:n, 0:n] / (n - 1.0)
    y, out = 1 - y, []
    for k in range(count):
        t = 2 * np.pi * k / count
        sway = .05 * np.sin(9 * y + t) * y + .03 * np.sin(17 * y - 2 * t) * y
        wide = .24 * np.sqrt(np.clip(y / .18, 0, 1)) * np.clip(1.05 - y, 0, 1) ** .8
        heat = np.exp(-((x - .5 - sway) / np.maximum(wide, 1e-3)) ** 2) * (.75 + .25 * np.sin(26 * (x - .5) + 7 * y + t) * np.sin(11 * y - t))
        heat = heat * np.clip(y / .08, 0, 1) * np.clip((.97 - y) / .35, 0, 1) * np.clip(np.minimum(np.minimum(x, 1 - x), np.minimum(y, 1 - y)) / .06, 0, 1)
        out.append(np.dstack([np.clip(np.stack([heat ** 3 * .75, heat ** 1.7 * .8, heat ** .9], -1), 0, 1) * 255, np.full((n, n), 255)]).astype(np.uint8))
    return out


def petals(n=64, count=6):
    """the pictures of a cherry blossom petal that tumbles"""
    y, x = (np.mgrid[0:n, 0:n] + .5) / n * 2 - 1
    out = []
    for k in range(count):
        t = 2 * np.pi * k / count
        u, v = x * np.cos(t) + y * np.sin(t), y * np.cos(t) - x * np.sin(t)
        u = u / (.55 + .45 * abs(np.cos(t)))                    # seen from the side it is narrower
        wide = .5 * np.sqrt(np.clip(1 - ((v + .05) / .8) ** 2, 0, 1)) * (1.1 + .35 * v) ** 1.5
        inside = np.clip((wide - abs(u)) / .08, 0, 1) * np.clip((abs(u) * 1.3 + .62 - v) / .08, 0, 1)      # a notch at the tip
        light = inside * (.72 + .28 * np.clip(v, -1, 1))
        out.append(np.dstack([np.clip(light * c, 0, 1) * 255 for c in (1.0, .5, .66)] + [np.full((n, n), 255)]).astype(np.uint8))
    return out


def ball(colour, n=128):
    """a ball of light: white in the middle, its colour around it"""
    y, x = (np.mgrid[0:n, 0:n] + .5) / n * 2 - 1
    r, turn = np.hypot(x, y), np.arctan2(y, x)
    rays = np.clip(np.cos(5 * turn + .7), 0, 1) ** 40 + .7 * np.clip(np.cos(7 * turn + 2), 0, 1) ** 60
    b = np.clip(np.clip((.92 - r) / .55, 0, 1) ** 1.3 + .25 * rays * np.clip(.95 - r, 0, 1), 0, 1)
    m = np.clip((.42 - r) / .32, 0, 1) ** 1.2
    return np.dstack([np.clip(b * c / 255 * (1 - m) + m, 0, 1) * 255 for c in colour] + [np.full((n, n), 255)]).astype(np.uint8)


def normal_map(p):
    """a picture as the game wants its normal maps, for add_pictures"""
    p = np.clip(np.rint(E.T._repair_normals(p / 255.) * 255), 0, 255).astype(np.uint8)
    return (E.T.DXT5, *p.shape[1::-1], E.T.encode(E.T.blocks(p), E.T.DXT5, True), E.T.NORMAL_SWIZZLE), True


def read_pictures(paths, most=512, one=False):
    """[RGBA]: picture files in the order of their names, or every picture of a .gif. All get the size of the first one, a power of two"""
    out = []
    for p in sorted(paths, key=lambda p: [int(x) if x.isdigit() else x.lower() for x in __import__('re').split(r'(\d+)', Path(p).name)]):
        im = Image.open(p)
        for k in range(1 if one else getattr(im, 'n_frames', 1)):
            im.seek(k)
            f = im.convert('RGBA')
            size = out[0].shape[1::-1] if out else tuple(min(most, max(4, 1 << round(np.log2(v)))) for v in f.size)
            out.append(np.asarray(f.resize(size, Image.LANCZOS) if f.size != size else f).copy())
    if len(out) > 64:
        raise ValueError('that is %d pictures, and an animation can have 64' % len(out))
    return out


class ModelTab:
    def me_init(self):
        self.me_all, self.me_kind, self.me_fx, self.me_dir, self.me_n = {}, 0, 0, None, 0
        self.me_sorted = None, ({}, (0, 0, 0), {})
        self.me_view, self.me_felt, self.me_dusty = 0, {}, {}         # what the preview shows on the page WET / DIRT (VIEWS), the textures with dust now
        self.me_more, self.me_clip = (None, set()), {}       # the other chosen parts (Ctrl+click), what was copied

    # ------------------------------------------------------------ the model that is being changed

    def me_paths(self):
        f = self.lib.files(self.section(), self.hair_i)
        return tuple(str(f[k][0]) if k in f and f[k][0] else '' for k in ('tpr', 'cat', 'tpr2', 'cat2'))

    def me_on(self):
        """the changes to the model on show, or None"""
        return self.me_all.get((self.cur, tuple(self.model['paths']))) if self.model and not self.model.get('stage') else None

    def me_forget(self, name=None):
        """without saving: all costumes, or the one with this name"""
        self.me_all = {k: w for k, w in self.me_all.items() if name and k[0] != ('sec', name)}

    def me_keys(self):
        return {k[0] for k in self.me_all}

    def me_changed(self):
        w = self.me_on()
        return bool(w and w['ops'])

    def me_open(self):
        """the model on show, ready to be changed"""
        w = self.me_on()
        if w:
            return w
        w = dict(key=self.cur, paths=tuple(self.model['paths']), ops=[], rev=0, shown=None, late=False, base={}, char=int(self.model['char'] or -1))
        w['lines'] = {k: list(v) for k, v in self.lib.materials(self.section()).items()}
        for (p, o, m), v in self.model['mats']:
            v = w['lines'].get((p, o, m), v[:4]) + v[4:]
            w['base'][p, o, m] = dict(shine=v[:3], power=v[3], colour=v[4:7], shade=v[8:11])
        self.me_fill(w)
        self.me_n += 1
        w['name'] = 'm%d' % self.me_n
        self.me_all[w['key'], w['paths']] = w
        return w

    def me_fill(self, w):
        """the models with all changes so far, from the files"""
        w['models'], w['cats'], w['looks'] = {}, {}, {}
        for p in (0, 1):
            if w['paths'][2 * p]:
                w['models'][p] = E.Model(Path(w['paths'][2 * p]).read_bytes())
                w['cats'][p] = Path(w['paths'][2 * p + 1]).read_bytes() if w['paths'][2 * p + 1] else None
                w['models'][p].cat = w['cats'][p]
                if w['models'][p].repair() + w['models'][p].repair_pattern():
                    w['cats'][p] = w['models'][p].cat
        for op in w['ops']:
            self.me_apply(w, op)

    @staticmethod
    def me_apply(w, op):
        if op[0] == 'look':
            _, k, field, value = op
            w['looks'].setdefault(k, {q: v if q == 'power' else list(v) for q, v in w['base'][k].items()})[field] = value
        elif op[0] == 'feel':
            w['models'][op[1][0]].set_feel(*op[1][1:], *op[2])
        else:
            op[1](w)

    def me_do(self, fn, live=None):
        """a change that is more than a colour: fn(w). The preview loads the model again, or live(w) shows it without that"""
        try:
            new = not self.me_on()
            w = self.me_open()
            try:
                fn(w)
            except Exception:
                self.me_fill(w)         # half a change is none
                if new:
                    self.me_all.pop((w['key'], w['paths']), None)
                raise
            w['ops'].append(('do', fn))
            if live:
                live(w)
                w['late'] = self.dirty = True
            else:
                self.me_show(w)
            return True
        except (ValueError, OSError, IndexError, KeyError, E.struct.error) as e:
            self.say(str(e)[:1].upper() + str(e)[1:], RED, 9)
            return False

    def me_look(self, k, field, value):
        """another colour, shine ... for part k. Dragging a slider is one change"""
        w = self.me_open()
        op = ('look', k, field, value)
        if w['ops'] and w['ops'][-1][:3] == op[:3]:
            w['ops'][-1] = op
        else:
            w['ops'].append(op)
        self.me_apply(w, op)
        self.dirty = True

    def me_feel(self, k, which, wet, dust):
        """how wet and dirty part k can get. Dragging a slider is one change"""
        w, op = self.me_open(), ('feel', k, (wet, dust), which)
        if w['ops'] and w['ops'][-1][::3] == op[::3] and w['ops'][-1][1] == k:
            w['ops'][-1] = op
        else:
            w['ops'].append(op)
        self.me_apply(w, op)
        self.dirty = True

    def me_feels(self):
        """{part: (wet, dirt)} for the preview; {} when it shows a dry and clean fighter"""
        if not (self.me_view and self.tab == self.SPEC and self.me_kind == 4 and self.model and not self.model.get('stage')):
            return {}
        w = self.me_on()
        try:
            looks = {k: w['models'][k[0]].look(*k[1:]) if w else self.me_first(k) for k, _ in self.model['mats']}
        except (ValueError, OSError, E.struct.error, IndexError, KeyError):
            return {}
        return {k: (q['wet'], q['dirt'], q) for k, q in looks.items() if q['power'] > 0}

    def me_wet_key(self):
        return str([(k, q[0]) for k, q in self.me_felt.items()]) if self.me_view & 1 else ''

    def me_wet(self, k, v):
        q = self.me_felt.get(k) if self.me_view & 1 else None
        return dirt.wet(v, q[0]) if q else v

    def me_kinds(self):
        """({(0 body / 1 head, texture): cloth, skin or face}: what falls leave on it, the skin color, {texture: the model's own [dirt, bruises,
        wet specular]}). The rest stays clean"""
        parts = [self.tx_part(p) for p in (0, 1)]
        if self.me_sorted[0] != parts:
            worn, seen, own = {}, {}, {}
            for p, t in enumerate(parts):
                path = self.me_shown()[2 * p + 1]
                try:
                    w = dirt.head_only(t, Path(path).read_bytes() if path else b'') if t else {}
                    seen.update({(p, x): v for x, v in dirt.look_at(t.b[t.data:], [t.b[x.at:x.at + 0x28] for x in t.textures], w).items()} if t else {})
                    worn.update({(p, x): v or p == 1 for x, v in w.items()})
                    own.update({(p, x): v for x, v in dirt.own_list(t.b).items()} if t else {})
                except (OSError, E.struct.error, IndexError):
                    pass
            sort, skin = dirt.sort_out(seen, worn)
            sort.update({k: dirt.OWN for k, v in own.items() if k in seen and k not in sort and v[:2] != [None, None]})
            self.me_sorted = parts, (sort, skin, own)
        return self.me_sorted[1]

    def me_dust(self):
        """{(0 body / 1 head, texture): (how dirty, cloth / skin / face, its own dirt and bruises), or the number of the texture that is there
        while it is wet} on the page WET / DIRT"""
        out, (sort, _, own) = {}, self.me_kinds() if self.me_view and self.me_felt else ({}, 0, {})
        for k, (wet, _, q) in (self.me_felt if self.me_view & 1 and own else {}).items():
            t, s = own.get((k[0], q['worn']['colour']), (None,) * 3)[2], q['worn'].get('shine')
            if wet and t is not None and s is not None:
                out[k[0], s] = t
        for k, (_, d, q) in (self.me_felt if self.me_view & 2 else {}).items():
            t = q['worn']['colour']
            if d and (k[0], t) in sort and q['see'] != 'add' and not q['pictures']:
                out[k[0], t] = max(d, out.get((k[0], t), (0,))[0]), sort[k[0], t], tuple(own.get((k[0], t), (None,) * 3)[:2])
        return out

    def me_dust_tick(self):
        """the textures whose dust changed go to the preview again"""
        self.me_felt = self.me_feels()
        now = self.me_dust()
        if now != self.me_dusty:
            for k in set(now) | set(self.me_dusty):
                if now.get(k) != self.me_dusty.get(k):
                    self.tx_send[k] = None
            self.me_dusty = now

    def me_undo(self):
        w = self.me_on()
        if not w or not w['ops']:
            return self.say('There is nothing to undo', DIM)
        op = w['ops'].pop()
        self.me_fill(w)
        if op[0] == 'do':
            self.me_show(w)
        self.dirty = True

    def me_tick(self):
        w = self.me_on() if self.lib and self.me_all else None
        if w and w['late'] and not isinstance(self.drag, tuple):        # the preview shows it already: only its file is behind
            w['late'] = False
            Path(w['shown'][1]).write_bytes(w['cats'][0])

    def me_show(self, w):
        """the changed model for the preview and the texture page"""
        if self.me_dir is None:
            self.me_dir = tempfile.TemporaryDirectory(prefix='doa4mm_')
        w['rev'], w['late'] = w['rev'] + 1, False
        out = []
        for p in (0, 1):
            for ext, b in ((('.tpr', w['models'][p].write()), ('.cat', w['cats'][p])) if p in w['models'] else ((None, None),) * 2):
                n = '' if b is None else os.path.join(self.me_dir.name, '%s%s%d%s' % (w['name'], 'head' if p else 'body', w['rev'] % 2, ext))
                if n:
                    Path(n).write_bytes(b)
                out.append(n)
        w['shown'] = out
        self.sent, self.model['loaded'] = None, None
        self.tx_memo, self.tx_stale, self.dirty = (None,), True, True

    def me_shown(self):
        """the files the preview shows"""
        w = self.me_on()
        return w['shown'] if w and w['shown'] else self.model['paths']

    def me_values(self, k, v):
        """(shine, power, colour, shade: 12 numbers) of a part, v: what its file and the game's lists say"""
        w = self.me_on()
        if not w:
            return self.mats_of().get(k, v[:4]) + v[4:]
        q = w['looks'].get(k) or w['base'].get(k)
        return [*q['shine'], q['power'], *q['colour'], 1, *q['shade'], 1] if q else v

    def me_files(self):
        """{0: (body .tpr, .cat), 1: (the head's)} with the changes; only the files that change"""
        w, out = self.me_on(), {}
        if not w or not w['ops']:
            return out
        looks = {k: {q: v if q == 'power' else list(v) for q, v in w['base'][k].items()} for k in w['lines'] if k in w['base']}      # doa4lr.ini's lines go into the files too
        looks.update(w['looks'])
        for p, model in w['models'].items():
            mine = {k[1:]: v for k, v in looks.items() if k[0] == p}
            cat = w['cats'][p]
            if mine:
                if cat is None:
                    raise ValueError('its .cat file is missing, so the specular cannot be saved')
                cat = E.save_looks(model, cat, mine, w['char'], {k for q, c in w['cats'].items() if q != p and c for k, _ in E.look_records(c)})
            pair = model.write(), cat
            if mine or any(op[0] != 'look' for op in w['ops']):
                out[p] = pair
        self.me_fill(w)
        return out

    def me_saved(self, w, name):
        """after saving: the lines of doa4lr.ini that are in the files now would only do the same again"""
        if w:
            self.me_all.pop((w['key'], w['paths']), None)
        s = self.lib.ini.find(name)
        if w and s and self.lib.materials(s):
            self.lib.save_materials(name, {})

    # ------------------------------------------------------------ PARTS

    def me_part(self):
        """(key, its look now) of the chosen part"""
        mats = self.model['mats'] if self.model else []
        if not mats:
            return None, None
        self.part_i %= len(mats)
        k, v = mats[self.part_i]
        w = self.me_on()
        if w:
            q = w['models'][k[0]].look(*k[1:])
        else:
            q = self.me_first(k)
        v = self.me_values(k, v)
        return k, dict(q, shine=list(v[:3]), power=v[3], colour=list(v[4:7]), shade=list(v[8:11]))

    def me_first(self, k):
        """how a part is in its file"""
        path = self.model['paths'][2 * k[0]]
        if getattr(self, 'me_read', (None,))[0] != (path, Path(path).stat().st_mtime_ns):
            self.me_read = (path, Path(path).stat().st_mtime_ns), E.Model(Path(path).read_bytes())
        return self.me_read[1].look(*k[1:])

    def me_rows(self):
        """the rows of PARTS, as editor_rows gives them: (label, value, 0-1, change(step), set(0-1), press)"""
        try:
            k, q = self.me_part()
        except (ValueError, OSError, E.struct.error, IndexError):
            return []
        if k is None:
            return []
        n = len(self.model['mats'])
        rows = [('Part', '%s %d.%d  (%d / %d)' % ('head' if k[0] else 'body', k[1], k[2], self.part_i + 1, n), None, lambda d: self.set_part(self.part_i + (1 if d > 0 else -1)), None, None)]

        def number(label, field, i, top, curve=1.0, text='%.2f', step=.01):
            now = q[field] if i is None else q[field][i]

            def put(v):
                v = round(max(0.0, min(top, v)), 3)
                self.me_look(k, field, v if i is None else [v if j == i else x for j, x in enumerate(q[field])])
            rows.append((label, text % now, (max(0, now) / top) ** curve, lambda d: put(next_step(now, d, step)), lambda f: put(round(f ** (1 / curve) * top / step) * step), None))
        if self.me_kind == 0:
            for i, c in enumerate(('red', 'green', 'blue')):
                number('Color ' + c, 'colour', i, 2.0)
            for i, c in enumerate(('red', 'green', 'blue')):
                number('Shade ' + c, 'shade', i, 2.0)
            names = [a for a, _ in SEES]

            def see(d):
                to = names[(names.index(q['see']) + (1 if d > 0 else -1)) % 4]
                self.me_do(lambda w: w['models'][k[0]].set_see(*k[1:], to))
            rows.append(('Transparency', dict(SEES)[q['see']], None, see, None, None))
            rows.append(('Seen from', 'both sides' if q['both'] else 'outside', None, lambda d: self.me_do(lambda w: w['models'][k[0]].set_both(*k[1:], not q['both'])), None, None))
        elif self.me_kind == 1:
            for i, c in enumerate(('red', 'green', 'blue')):
                number('Specular ' + c, 'shine', i, 4.0, .5)
            number('Sharpness', 'power', None, 100.0, 1.0, '%.1f', 1)
        elif self.me_kind == 2:
            can = self.me_can(k)
            for slot, label, _ in SLOTS:
                t = None if slot in q['empty'] else q['worn'][slot]
                rows.append((label, ('none' if slot in can else 'not on this part') if t is None else '%s %d' % ('head' if k[0] else 'body', t), None, None, None, lambda s=slot: self.me_choose(k, s)))
        elif self.me_kind == 4:
            if not q['power'] > 0:
                return rows
            for i, label in enumerate(('Wet', 'Dirt')):
                now = q[label.lower()]

                def put(v, i=i):
                    v = max(0, min(10, int(v)))
                    self.me_view = self.me_view if self.me_view & i + 1 else i + 1
                    self.me_feel(k, i, *(v if j == i else q[f] for j, f in enumerate(('wet', 'dirt'))))
                rows.append((label, '%d%%' % (now * 10), now / 10, lambda d, f=put, v=now: f(v + (1 if d > 0 else -1)), lambda x, f=put: f(round(x * 10)), None))

            own = self.me_kinds()[2].get((k[0], q['worn']['colour']), (None,) * 3)
            for i, (label, _) in enumerate(OWN):
                rows.append((label, 'none' if own[i] is None else '%s %d' % ('head' if k[0] else 'body', own[i]), None, None, None, lambda i=i: self.me_choose_own(k, i)))

            def view(d):
                self.me_view, self.dirty = (self.me_view + (1 if d > 0 else -1)) % 4, True
            rows.append(('Preview', VIEWS[self.me_view], None, view, None, None))
            rows.append(('Apply to all parts', None, None, None, None, lambda: self.me_feel_all(q)))
        else:
            for i, label in enumerate(('Slide left / right', 'Slide up / down')):
                now = round(q['scroll'][i] * 256)

                def put(v, i=i, now=now):
                    v = max(-32, min(32, int(v)))
                    a = [round(x * 256) for x in q['scroll']]
                    a[i] = v
                    if v != now:
                        self.me_do(lambda w: w['models'][k[0]].set_scroll(*k[1:], *a))
                rows.append((label, '%d' % now, None, lambda d, f=put, v=now: f(v + (1 if d > 0 else -1)), None, None))
            rows.append(('Picture animation', '%d' % q['pictures'] if q['pictures'] else 'none', None, None, None, lambda: self.me_film(k, q)))
            if q['pictures']:
                hold = q['hold']

                def keep(d):
                    v = max(1, min(120, hold + (1 if d > 0 else -1)))
                    self.me_do(lambda w: w['models'][k[0]].set_pictures(*k[1:], q['pictures'], v))
                rows.append(('Frames per picture', '%d' % hold, None, keep, None, None))
        if self.me_kind < 2:
            same = self.me_same(k)
            if len(same) > 1:
                rows.append(('Apply to all %d matching parts' % len(same), None, None, None, None, lambda: self.me_spread(k, q, same)))
        return rows

    def me_feel_all(self, q):
        parts = [p for p, _ in self.model['mats']]

        def fn(w):
            for p in parts:
                self.me_apply(w, ('feel', p, (q['wet'], q['dirt'])))
        if self.me_do(fn):
            self.say('%d parts changed' % len(parts))

    def me_same(self, k):
        mats = self.model['mats']
        v = next(v for q, v in mats if q == k)
        return [q for q, b in mats if b == v]

    def me_spread(self, k, q, same):
        fields = ('colour', 'shade') if self.me_kind == 0 else ('shine', 'power')

        def fn(w):
            for p in same:
                for f in fields:
                    self.me_apply(w, ('look', p, f, q[f]))
        if self.me_do(fn):
            self.say('%d parts changed' % len(same))

    def me_ask(self, title='Choose a picture', many=False):
        ask = filedialog.askopenfilenames if many else filedialog.askopenfilename
        n = ask(title=title, filetypes=[('Pictures', PICTURES[0][1] + ' *.gif'), PICTURES[1]])
        if not n:
            return []
        try:
            return read_pictures(n if many else [n], 512 if many else 2048, not many)
        except Exception as e:
            self.say('That picture could not be read: %s' % e, RED, 9)
            return []

    def me_choose(self, k, slot):
        """what a part wears in one of its slots"""
        label, what = next((b, c) for a, b, c in SLOTS if a == slot)

        def wear(w, t):
            m = w['models'][k[0]]
            m.cat = w['cats'][k[0]]         # a part that the game moves: the places of its points are in there
            m.wear(*k[1:], **{slot: t})
            w['cats'][k[0]] = m.cat

        def new():
            for p in self.me_ask('Choose a picture')[:1]:
                def fn(w):
                    m = w['models'][k[0]]
                    wear(w, m.add_pictures([normal_map(p) if slot == 'normal' else E.specular(p) if slot == 'shine' else p],
                                           True if slot in ('normal', 'reflection') else None))
                if self.me_do(fn):
                    hint()

        def hint():
            if slot == 'shine':
                self.say('Specular only shows where light hits this part. Turn the fighter to see it, or raise the numbers on the SPECULAR page', GREEN, 10)
        t, q = self.tx_part(k[0]), self.me_part()[1]
        now = None if slot in q['empty'] else q['worn'][slot]
        if slot not in self.me_can(k):
            return self.say('This part can only have a color texture', YELLOW, 9)
        items = [('Import...', new, 'new')] + ([('None', lambda: self.me_do(lambda w: wear(w, None)), 'none')] if slot != 'colour' else [])
        for i, x in enumerate(t.textures if t else ()):
            if not x.removed and (x.role == 'Normal') == (slot == 'normal') and (slot != 'reflection' or x.role in ('Reflection', 'Not used')):
                items.append(('%d  (%d x %d)' % (i, x.w, x.h), lambda i=i: self.me_do(lambda w: wear(w, i)), (k[0], i)))
        self.modal = dict(kind='pics', title=label.upper(), lines=[what + '. Choose a texture of this model, or import a new one.'], items=items,
                          now=(k[0], now) if now is not None else 'none', sel=next((j for j, x in enumerate(items) if x[2] == (k[0], now)), 0))
        self.scroll['modal'] = 0
        self.scroll.pop(('modal', 'sel'), None)
        self.dirty = True

    def me_choose_own(self, k, i):
        """the dirt, the bruises or the wet specular of the color texture of part k"""
        t, c = self.tx_part(k[0]), self.me_part()[1]['worn']['colour']
        if t is None or c is None or c >= len(t.textures):
            return self.say('This part has no color texture', YELLOW, 9)
        now, size = self.me_kinds()[2].get((k[0], c), (None,) * 3)[i], (t.textures[c].w, t.textures[c].h)

        def use(picture=None, number=None):
            if picture is not None and i < 2:
                picture = np.asarray(Image.fromarray(picture).resize(size, Image.LANCZOS)).copy() if picture.shape[1::-1] != size else picture
                if (picture[..., 3] == 255).all():
                    return self.say('This picture has no transparency, so it would cover the whole texture. Save it as a .png with a transparent background', RED, 10)

            def fn(w):
                m = w['models'][k[0]]
                m.cat = w['cats'][k[0]]
                m.set_own(*k[1:], i, number if picture is None else m.add_pictures([picture if i < 2 else E.specular(picture)], True))
                w['cats'][k[0]] = m.cat
            self.me_view |= 1 if i == 2 else 2
            self.me_do(fn)

        def new():
            for p in self.me_ask('Choose a picture')[:1]:
                use(p)

        def pick(n):
            x = t.textures[n]
            use(None, n) if i == 2 or (x.w, x.h) == size and x.format == T.DXT5 else use(t.decode(n))
        items = [('Import...', new, 'new'), ('None', use, 'none')]
        items += [('%d  (%d x %d)' % (n, x.w, x.h), lambda n=n: pick(n), (k[0], n)) for n, x in enumerate(t.textures) if x.role != 'Normal' and not x.removed]
        self.modal = dict(kind='pics', title=OWN[i][0].upper(), lines=[OWN[i][1] + '. All parts with the same color texture get it.'], items=items,
                          now=(k[0], now) if now is not None else 'none', sel=next((j for j, x in enumerate(items) if x[2] == (k[0], now)), 0))
        self.scroll['modal'] = 0
        self.scroll.pop(('modal', 'sel'), None)
        self.dirty = True

    def draw_pics(self, im):
        """the window with the textures to choose from"""
        s, m, wide, high = self.skin, self.modal, 126, 146
        lines = s.wrap(m['lines'][0], 18, 740, 3)
        n = (len(m['items']) + 5) // 6
        w, h = 6 * wide + 40, 64 + 24 * len(lines) + high * min(n, 3) + 12
        x0, y0 = (1280 - w) // 2, (720 - h) // 2 - 10
        s.dark(im, (x0, y0, x0 + w, y0 + h), .95, (8, 16, 22), (130, 150, 158))
        im.paste((32, 48, 72), (x0 + 1, y0 + 1, x0 + w - 1, y0 + 42))
        s.put(im, s.chrome(m['title'], 'small', 28), x0 + 14, y0 + 8)
        self.way_out(im, (x0, y0, x0 + w, y0 + h), self.back)
        y = y0 + 52
        for t in lines:
            s.text(im, x0 + 22, y, t, 18, DIM)
            y += 24

        def draw(row, b):
            for i in range(6 * row, min(6 * row + 6, len(m['items']))):
                label, _, what = m['items'][i]
                x, sel = b[0] + i % 6 * wide, i == m['sel']
                box = x + 3, b[1] + 3, x + wide - 3, b[1] + high - 3
                hot = self.hit(box, lambda i=i: self.modal_pick(i), '', ('mi', i))
                im.paste((40, 96, 190) if sel else (60, 70, 76) if hot else (22, 32, 38), box)
                p = x + 7, b[1] + 7
                pic = self.tx_thumb_of(what, BIG) if isinstance(what, tuple) else None
                im.paste(pic if pic else (14, 22, 26), p if pic else (*p, p[0] + BIG, p[1] + BIG))
                if not isinstance(what, tuple):
                    s.text(im, p[0] + BIG // 2, p[1] + BIG // 2 - 28, '+' if what == 'new' else '-', 46, WHITE, 'c')
                s.text(im, x + wide // 2, b[1] + high - 25, ('Now: ' if what == m['now'] else '') + label, 15, GREEN if what == m['now'] else YELLOW if sel else WHITE, 'c', width=wide - 8)
        self.rows_view(im, 'modal', (x0 + 14, y + 4, x0 + w - 8, y + 4 + high * min(n, 3)), n, high, m['sel'] // 6, draw)

    def me_can(self, k):
        """the slots part k has room for"""
        w = self.me_on()
        if not w:
            self.me_first(k)            # reads the file
        return (w['models'][k[0]] if w else self.me_read[1]).can_wear(*k[1:])

    # copy and paste: the page COLOR copies the color, the page SHINE copies the shine

    def me_chosen(self):
        """the numbers of all chosen parts"""
        key = self.cur, tuple(self.model['paths'])
        more = self.me_more[1] if self.me_more[0] == key else set()
        return sorted({i for i in more if i < len(self.model['mats'])} | {self.part_i})

    def me_click(self, i):
        """a small box was clicked. With Ctrl: one more, or one less"""
        more = set(self.me_chosen()) if self.with_ctrl else set()
        if self.with_ctrl and i in more and len(more) > 1:
            more.discard(i)
            i = self.part_i if i != self.part_i else min(more)
        else:
            more.add(i)
        self.set_part(i)
        self.me_more = (self.cur, tuple(self.model['paths'])), more
        self.dirty = True

    def me_fields(self):
        return {0: ('color', ('colour', 'shade')), 1: ('specular', ('shine', 'power'))}.get(self.me_kind)

    def me_copy(self):
        what = self.me_fields()
        if not what:
            return self.say('Copy and paste work on the COLOR and SPECULAR pages', DIM)
        k, q = self.me_part()
        if k:
            self.me_clip[what[0]] = {f: q[f] if f == 'power' else list(q[f]) for f in what[1]}
            self.say('Copied. Choose one or more parts (Ctrl+click) and press PASTE', GREEN, 6)

    def me_paste(self):
        what = self.me_fields()
        if not what:
            return self.say('Copy and paste work on the COLOR and SPECULAR pages', DIM)
        q = self.me_clip.get(what[0])
        if not q:
            return self.say('Copy the %s of a part first' % what[0], YELLOW)
        mats = self.model['mats'] if self.model else []
        parts = [mats[i][0] for i in self.me_chosen()] if mats else []

        def fn(w):
            for p in parts:
                for f in what[1]:
                    self.me_apply(w, ('look', p, f, q[f] if f == 'power' else list(q[f])))
        if parts and self.me_do(fn):
            self.say('Pasted on %d part%s' % (len(parts), 's' * (len(parts) > 1)), GREEN)

    def me_film(self, k, q):
        def new():
            ps = self.me_ask('Choose all pictures of the animation, or one animated .gif', True)
            if len(ps) == 1:
                return self.say('Choose two pictures or more, or an animated .gif', RED, 8)
            if ps:
                def fn(w):
                    m = w['models'][k[0]]
                    see = any((p[..., 3] < 255).any() for p in ps)
                    m.wear(*k[1:], colour=m.add_pictures(ps, see))
                    m.set_pictures(*k[1:], len(ps), 4)
                if self.me_do(fn):
                    self.say('%d pictures added. The game needs doa4mods 1.31 to play them' % len(ps), GREEN, 8)
        items = [('Import the pictures...', new)]
        if q['pictures']:
            items.append(('Remove the animation', lambda: self.me_do(lambda w: w['models'][k[0]].set_pictures(*k[1:], 0))))
        self.modal = dict(kind='menu', title='ANIMATION', sel=0, items=items,
                          lines=['Choose all pictures at once, or an animated .gif. Pictures play in the order of their names.'])
        self.dirty = True

    def me_color(self, k, q, field):
        v = q[field]
        top = max(1.0, *v)
        c = colorchooser.askcolor('#%02x%02x%02x' % tuple(int(x / top * 255) for x in v), title='Color')[0]
        if c:
            self.me_look(k, field, [round(x / 255 * top, 3) for x in c])

    # ------------------------------------------------------------ TAUNT EFFECTS

    def me_effects(self):
        """the taunt effects of the costume on show"""
        w = self.me_on()
        if w:
            cat = w['cats'].get(0)
        else:
            p = self.model['paths'][1] if self.model else ''
            cat = Path(p).read_bytes() if p else None
        return E.effect_list(cat) if cat else []

    def me_fx_put(self, i, **new):
        """other numbers for effect i. Dragging a slider is one change"""
        w = self.me_open()

        def fn(w):
            w['cats'][0] = E.change_effect(w['cats'][0], {**E.effect_list(w['cats'][0])[i], **new})
        fn.what = i, tuple(new)
        if w['ops'] and getattr(w['ops'][-1][1], 'what', None) == fn.what:
            w['ops'].pop()

        def live(w):
            if not w['shown']:          # the first change: from now on the preview's files are its own. They are loaded already
                loaded = self.model.get('loaded') == tuple(self.me_shown())
                self.me_show(w)
                if loaded:
                    self.model['loaded'] = tuple(w['shown'])
            at, now = E.effect_bytes(w['cats'][0], E.effect_list(w['cats'][0])[i]['at'])
            self.taunt = True
            self.preview.send('taunt 1')
            self.preview.send('effect %d %s' % (at, now.hex()))
        self.me_do(fn, live)

    def fx_rows(self):
        try:
            fx = self.me_effects()
        except (OSError, E.struct.error, IndexError):
            return []
        rows = [('Add an effect...', '%d of %d used' % (len(fx), E.ROOM) if fx else None, None, None, None, self.me_fx_new)]
        if not fx:
            return rows
        self.me_fx %= len(fx)
        i, e = self.me_fx, fx[self.me_fx]

        def step(names, now, d):
            return names[(names.index(now) + (1 if d > 0 else -1)) % len(names)] if now in names else names[0]
        bones = list(E.BONES.values())
        rows.append(('Effect', '%d / %d' % (i + 1, len(fx)), None, lambda d: (setattr(self, 'me_fx', self.me_fx + (1 if d > 0 else -1)), setattr(self, 'dirty', True)), None, None))
        rows.append(('Attached to', next((k for k, v in E.BONES.items() if v == e['bone']), 'Joint %d' % e['bone']), None, lambda d: self.me_fx_put(i, bone=step(bones, e['bone'], d)), None, None))
        rows.append(('Type', dict(TURNS)[e['kind']], None, lambda d: self.me_fx_put(i, kind=step([a for a, _ in TURNS], e['kind'], d)), None, None))

        def slider(label, now, lo, hi, st, put, text):
            f = lambda v: put(round(max(lo, min(hi, v)), 4))
            rows.append((label, text % now, max(0, min(1, (now - lo) / (hi - lo))), lambda d: f(next_step(now, d, st)), lambda x: f(round((lo + x * (hi - lo)) / st) * st), None))
        rows.append(('Appears', 'During attacks' if e['when'] else 'After a taunt', None, lambda d: self.me_fx_put(i, when=1 - e['when']), None, None))
        for label, a in SPOTS:
            slider(label + ' (cm)', e['place'][a] * 100, -60, 60, 1, lambda v, a=a: self.me_fx_put(i, place=[v / 100 if j == a else x for j, x in enumerate(e['place'])]), '%.0f')
        for key, label, lo, hi, st in NUMBERS[:1] if e['kind'] == 'light' else NUMBERS:
            slider(label, e[key], lo, hi, st, lambda v, key=key: self.me_fx_put(i, **{key: v}), '%.0f' if st >= 1 else '%.2f' if st > .005 else '%.3f')
        return rows

    def me_fx_remove(self):
        fx = self.me_effects()
        if fx:
            i = self.me_fx % len(fx)

            def fn(w):
                w['cats'][0] = E.remove_effect(w['cats'][0], E.effect_list(w['cats'][0])[i]['at'])
            self.me_do(fn)

    def me_fx_new(self):
        def add(pictures, height, e):
            def fn(w):
                if w['cats'].get(0) is None:
                    raise ValueError('its .cat file is missing, so it cannot have effects')
                if E.free_room(w['cats'][0]) < 1:
                    raise ValueError('a fighter has room for %d effects, and this costume already uses all of them' % E.ROOM)
                w['cats'][0] = E.add_effect(w['cats'][0], dict(e, pictures=E.effect_objects(w['models'][0], pictures, height)))
            if self.me_do(fn):
                self.me_fx = len(self.me_effects()) - 1
                if not self.taunt:
                    self.taunt = True
                    self.sent = None

        def own(e, height):
            ps = self.me_ask('Choose one or more pictures, or an animated .gif', True)
            if ps:
                add(ps[:16], height, dict(e, speed=.3 if len(ps) > 1 else 0))

        def light():
            c = colorchooser.askcolor('#f20059', title='The color of the light')[0]
            if c:
                add([ball(c)], .15, dict(E.LIGHT, place=[0.0, .35, 0.0]))
        self.modal = dict(kind='menu', title='NEW EFFECT', sel=0, lines=['A taunt turns the effect on or off, and a hit turns it off. You can also make it appear during attacks. Black areas of a picture are invisible.'],
                          items=[('My pictures as particles...', lambda: own(dict(E.FIRE, bone=0, place=[0.0, .1, .12]), .13)),
                                 ('My picture as a light with a trail...', lambda: own(dict(E.LIGHT, place=[0.0, .35, 0.0]), .15)),
                                 ('Blue fire', lambda: add(flames(), .13, dict(E.FIRE, place=[0.0, .05, .1]))), ('Cherry blossoms', lambda: add(petals(), .06, E.PETALS)), ('Colored light...', light)])
        self.dirty = True

    # ------------------------------------------------------------ drawing

    def me_pages(self, im, now):
        """the pages of the model editor, beside its name"""
        for i, (label, tip) in enumerate(PAGES):
            self.btn(im, (432 + 119 * i, 33, 546 + 119 * i, 60), label, lambda i=i: self.me_go(i), tip, on=i == now, size=13)

    def me_frame(self, im, rows, y, height=27):
        """the rows, each in one line"""
        s, x0, x1 = self.skin, BOX[0] + 6, BOX[2] - 6
        self.row[self.tab] %= len(rows)
        for i, (label, value, frac, change, put, press) in enumerate(rows):
            b = (x0, y, x1, y + height - 1)

            def click(i=i, press=press):
                self.row[self.tab] = i
                self.dirty = True
                if press:
                    press()
            hot, on = self.hit(b, click, '', ('erow', i)), i == self.row[self.tab]
            if on:
                s.glow(im, b)
            col = YELLOW if on else BLUE if hot else WHITE
            s.text(im, x0 + 8, y + 3, label, 17, col)
            if frac is not None:
                s.slider(im, x0 + 186, y + 1, 154, frac, on)
                self.hits.append(((x0 + 184, y, x0 + 342, y + height - 1), ('slide', i, x0 + 196, x0 + 330, put), '', ('slide', i)))
                for d, x in (('left', x0 + 163), ('right', x0 + 345)):
                    s.put(im, s.arrow(d, 18), x, y + 4)
                    self.hit((x - 3, y, x + 20, y + height - 1), lambda i=i, c=change, k=1 if d == 'right' else -1: (self.row.__setitem__(self.tab, i), c(k)), '', ('step', i, d))
                s.text(im, x1 - 10, y + 3, value, 17, col, 'r')
            elif value is not None:
                s.text(im, x1 - (36 if change else 12), y + 3, value, 17, col, 'r')
                if change:
                    for d, x in (('left', x1 - 62 - s.width(value, 17)), ('right', x1 - 30)):
                        s.put(im, s.arrow(d, 18), x, y + 4)
                        self.hit((x - 4, y, x + 24, y + height - 1), lambda i=i, c=change, k=1 if d == 'right' else -1: (self.row.__setitem__(self.tab, i), c(k)), '', ('arr', i, d))
            y += height
        return y

    def me_heads(self):
        """whether the costume on show can have different heads"""
        s = self.section() if self.cur and not self.cur_stage() else None
        return bool(s and str(s.get('char', '')).isdigit() and int(s.get('char')) in self.G.HAIR and (self.cur[0] == 'sec' or len(self.lib.hair_items(s)) > 1))

    def me_top(self, im):
        s = self.skin
        self.ensure_cur()
        self.draw_view(im, (40, TOP, 780, BOTTOM))
        self.load_model()
        self.panel(im, BOX)
        im.paste((32, 48, 72), (BOX[0] + 1, TOP + 1, BOX[2] - 1, TOP + 36))
        s.text(im, 814, TOP + 7, self.title() + (' *' if self.me_changed() or self.tx_dirty() else ''), 20, YELLOW, width=192 if self.me_heads() else 330)
        if self.me_heads():
            items = self.lib.hair_items(self.section())
            self.btn(im, (1012, TOP + 5, 1144, TOP + 31), 'HEAD %d / %d' % (min(self.hair_i + 1, len(items)), len(items)) if items else 'HEAD', self.head_menu,
                     'Choose the head you want to see and change' + (', now ' + Path(items[self.hair_i % len(items)][0]).stem if items else ''))
        self.btn(im, (1150, TOP + 5, 1232, TOP + 31), 'CHOOSE', self.choose_costume, 'Choose a different costume or stage')

    def me_buttons(self, im):
        real, ok = self.cur[0] == 'sec', self.me_changed() or self.tx_dirty()
        y = BOTTOM - 34
        self.btn(im, (808, y, 898, y + 28), 'SAVE', self.tx_save, 'Save all changes. The original files are kept in the _original folder' if real else
                 "The game's own costumes cannot be changed. Use SAVE AS NEW", enabled=ok and real, size=14)
        self.btn(im, (904, y, 1038, y + 28), 'SAVE AS NEW', self.tx_save_as, 'Save as a new costume and keep this one', enabled=ok, size=14)
        self.btn(im, (1044, y, 1124, y + 28), 'UNDO', self.me_undo, 'Undo the last change (Ctrl+Z)', enabled=self.me_changed(), size=14)
        return y

    def draw_parts(self, im):
        s = self.skin
        self.me_top(im)
        for i, (label, tip) in enumerate(KINDS):
            self.btn(im, (KIND_X[i], TOP + 41, KIND_X[i + 1] - 2, TOP + 66), label, lambda i=i: self.me_set_kind(i), tip, on=i == self.me_kind, size=13)
        rows = self.me_rows()
        if not rows:
            return s.text(im, 814, TOP + 80, 'This model could not be read' if self.model else 'Loading the model...', 18, DIM)
        y = self.me_frame(im, rows, TOP + 72, 27 if len(rows) < 8 else 24) + 4
        k, q = self.me_part()
        where = self.model.get('hidden', {}).get(k[:2])
        if where:
            for line in s.wrap('This part belongs to the low poly model, which only shows in reflections.' if where == 'reflections' else
                               'This part only makes the shadow.', 16, 410, 2):
                s.text(im, 814, y, line, 16, YELLOW)
                y += 20
        if self.me_kind < 2:
            for i, (f, label) in enumerate((('colour', 'Color'), ('shade', 'Shade')) if self.me_kind == 0 else (('shine', 'Specular'),)):
                x = 814 + 212 * i
                s.text(im, x, y + 3, label, 16, DIM)
                box = x + 10 + max(46, s.width(label, 16)), y + 2, x + 196, y + 24
                im.paste(WHITE if self.hit(box, lambda f=f: self.me_color(k, q, f), 'Choose a color', ('mecol', f)) else (90, 100, 104), box)
                im.paste(tuple(int(min(1, max(0, v)) * 255) for v in q[f]), (box[0] + 2, box[1] + 2, box[2] - 2, box[3] - 2))
            y += 32
        elif self.me_kind == 2:
            x = 814
            for slot, label, _ in SLOTS:
                t = None if slot in q['empty'] else q['worn'][slot]
                pic = self.tx_thumb_of((k[0], t)) if t is not None else None
                box = x, y + 4, x + 69, y + 73
                im.paste(BLUE if self.hit(box, lambda s=slot: self.me_choose(k, s), 'Change the %s' % (label if label[:2] == 'UV' else label.lower() + ' texture' * (slot in ('colour', 'shine'))), ('mepic', slot)) else (44, 56, 62), box)
                im.paste(pic if pic else (24, 32, 36), (x + 2, y + 6) if pic else (x + 2, y + 6, x + 67, y + 71))
                x += 84
            y += 82
            left = [label.lower() for slot, label, _ in SLOTS if slot not in self.me_can(k)]
            if left:
                for line in s.wrap('This part can only have a color texture.', 16, 410, 4):
                    s.text(im, 814, y, line, 16, DIM)
                    y += 20
        elif self.me_kind == 4:
            for line in s.wrap('With 0% this part always stays dry or clean.' if q['power'] > 0 else
                               'This part has no specular, so it never gets wet or dirty.', 16, 410, 4):
                s.text(im, 814, y, line, 16, DIM)
                y += 20
        end = self.me_buttons(im) - 6
        # every part as a small square: changed ones yellow; click = choose
        base, w = self.model['mats'], self.me_on()
        mine = set(w['looks']) if w else set(self.mats_of())
        d = 20
        while d > 6 and (len(base) + 418 // d - 1) // (418 // d) * d > end - y - 28:
            d -= 1
        what = self.me_fields()
        s.text(im, 814, y + 3, 'All parts, by specular color', 15, DIM)
        if what:
            self.btn(im, (1084, y, 1154, y + 22), 'COPY', self.me_copy, 'Copy the %s of this part (Ctrl+C)' % what[0], size=13)
            self.btn(im, (1160, y, 1230, y + 22), 'PASTE', self.me_paste, 'Paste the %s on all chosen parts (Ctrl+V)' % what[0] if what[0] in self.me_clip else
                     'Copy the %s of a part first' % what[0], enabled=what[0] in self.me_clip, size=13)
        cols, y0, lines, chosen = 418 // d, y + 28, {} if w else self.mats_of(), set(self.me_chosen())
        dots, seen = [], self.model.get('hidden', {})
        for i, (p, v) in enumerate(base):
            x, yy = 814 + i % cols * d, y0 + i // cols * d
            if yy + d > end:
                break
            v = self.me_values(p, v) if w else lines.get(p, v)
            top = max(1.0, *v[:3])
            on = i in chosen
            e = 3 if on and d > 10 else 2 if on or p in mine and d > 8 else 1
            dots.append(((40, 120, 255) if on else YELLOW if p in mine else (50, 60, 66), e, tuple(int(max(0, c / top) ** .5 * 255) for c in v[:3])))      # brighter than it is, or most would look black
            tip = '' if self.hover != ('dot', i) else '%s %d.%d, specular %.2f %.2f %.2f%s%s. Ctrl+click to choose several parts' % (
                'head' if p[0] else 'body', p[1], p[2], *v[:3], ' (changed)' if p in mine else '', {'reflections': ', only seen in reflections', 'shadow': ', only the shadow'}.get(seen.get(p[:2]), ''))
            self.hit((x, yy, x + d, yy + d), lambda i=i: self.me_click(i), tip, ('dot', i))
        if dots:
            key = d, tuple(dots)
            if self.me_dots[0] != key:      # one picture, made again when a square changes
                pic = Image.new('RGBA', (cols * d, (len(dots) + cols - 1) // cols * d))
                for i, (edge, e, col) in enumerate(dots):
                    x, yy = i % cols * d, i // cols * d
                    pic.paste((*edge, 255), (x, yy, x + d - 1, yy + d - 1))
                    pic.paste((*col, 255), (x + e, yy + e, x + d - 1 - e, yy + d - 1 - e))
                self.me_dots = key, pic
            im.paste(self.me_dots[1], (814, y0), self.me_dots[1])
        self.tip = 'Drag to turn, right-drag to move, wheel to zoom. Press F to flash the chosen part'

    me_dots = None, None

    def me_set_kind(self, i):
        self.me_kind, self.row[self.tab], self.dirty = i, 0, True

    def draw_effects(self, im):
        s = self.skin
        self.me_top(im)
        if self.cur_stage():
            return s.text(im, 814, TOP + 60, 'Stages have no taunt effects', 18, DIM)
        rows = self.fx_rows()
        if not rows:
            return s.text(im, 814, TOP + 60, 'This model could not be read', 18, DIM)
        y = self.me_frame(im, rows, TOP + 42, min(27, (BOTTOM - 40 - TOP - 42) // len(rows)))
        if len(rows) == 1:
            for line in s.wrap('This costume has no taunt effects. Add blue fire, a light or your own pictures. They appear after a taunt or during attacks, and the game needs doa4mods to show them.', 17, 408, 6):
                s.text(im, 814, y + 10, line, 17, DIM)
                y += 23
        self.me_buttons(im)
        self.btn(im, (1130, BOTTOM - 34, 1232, BOTTOM - 6), 'REMOVE', self.me_fx_remove, 'Remove this effect from the costume', enabled=len(rows) > 1, size=14)
