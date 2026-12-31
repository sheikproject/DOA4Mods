"""The DOA4Mods folder: doa4lr.ini, the model files it names, checks with the plugin's own rules,
and installing downloaded mods."""
import io
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

import gamedata as G
import numpy as np
import sevenzip
import shine
import stagecard
from PIL import Image, ImageOps

from ini import Ini, parse_floats

INI = 'doa4lr.ini'
RECORD = 'doa4_mod_manager.json'   # in the mods folder: what was installed from where
COSTUME_KEYS = set('char tpr cat model extra extra_tpr extra_cat hair alpha_look alpha_tint alpha_aura alpha_refract material'.split())
STAGE_KEYS = set('stage picture tag variant story hel_event dat collision collision2 count grid fence water debris move '
                 'name image card light lamp fog wind below fall break pieces snow steps ice ground select ring blast flip'.split())
ALPHA_KEYS = ('alpha_tint', 'alpha_aura', 'alpha_refract', 'alpha_look')
SPECIAL = ('options', 'bgm', 'song_names')
HAIR_MAX, HAIR_TEXT = 16, 255   # heads of one costume, characters of its hair = line (doa4mods.c)
FATX_NAME = 42   # the longest file name the console's disk takes

NEW_MAX = 9      # stage numbers the game leaves free (newstage.c: NS_IDS)

DEFAULT_INI = '''; doa4mods manifest
[options]
hidden_costumes = 1
tag_all_stages  = 1
keep_debris     = 0
alpha_select    = 1
trace           = 0
'''


def card_picture(src):
    """any picture as 160 x 96: the middle of it, nothing is stretched"""
    im = src if isinstance(src, Image.Image) else Image.open(io.BytesIO(src) if isinstance(src, bytes) else src)
    im = ImageOps.exif_transpose(im).convert('RGB')
    return np.asarray(ImageOps.fit(im, (stagecard.PIC_W, stagecard.PIC_H), Image.LANCZOS))


def meshes(tpr, table=None):
    """the materials of a .tpr, shadow meshes left out: [(object, mesh, record)], record =
    [specular r, g, b, power, diffuse x 4, ambient x 4] as the game uses them (shine.py; the file's
    own values without a table)"""
    b = tpr if isinstance(tpr, bytes) else Path(tpr).read_bytes()

    def be(o):
        return struct.unpack_from('>I', b, o)[0]
    if b[:4] != b'XPR2':
        raise ValueError('this is not a DOA4 model file')
    geo = None
    for i in range(be(0xC)):
        e = 0x10 + 16 * i
        o = 0xC + be(e + 4)
        if b[e:e + 4] == b'USER' and b[o:o + 7] == b'MdlGeo\0' and b[o + 8] == 0xFF:
            geo = o
    if geo is None:
        raise ValueError('there is no model in this file')

    def kids(c):
        t = c + be(c + 0x20)
        return [c + be(t + 4 * k) for k in range(be(c + 0x14))]
    out = []
    for o, obj in enumerate(kids(geo)):
        for m, ms in enumerate(kids(obj)):
            if be(ms + 0x30) != 7:
                v = struct.unpack_from('>13f', b, ms + 0x80)
                e = (table or {}).get(shine.shine_key(v[8:12]))
                out.append((o, m, list(e) if e else list(v[8:11] + v[12:13] + v[0:8])))
    return out


def trash(paths):
    """files to the Windows Recycle Bin (a drive without one: Windows asks before they are gone for good)"""
    if sys.platform != 'win32':
        for p in paths:
            Path(p).unlink()
        return True
    import ctypes
    from ctypes import wintypes as W

    class Op(ctypes.Structure):
        _fields_ = [('hwnd', W.HWND), ('func', W.UINT), ('src', W.LPCWSTR), ('dst', W.LPCWSTR), ('flags', W.WORD),
                    ('aborted', W.BOOL), ('names', W.LPVOID), ('title', W.LPCWSTR)]
    src = ctypes.create_unicode_buffer('\0'.join(str(Path(p).resolve()) for p in paths) + '\0')
    # delete; allow undo, no confirmation, silent, no error box, but warn before a delete for good
    op = Op(None, 3, ctypes.cast(src, W.LPCWSTR), None, 0x40 | 0x10 | 0x4 | 0x400 | 0x4000)
    ctypes.windll.shell32.SHFileOperationW(ctypes.byref(op))
    return not any(Path(p).exists() for p in paths)


def object_count(tpr):
    """how many objects a model has: its .cat names them by number, and the game crashes on one that is not there"""
    def be(o):
        return struct.unpack_from('>I', tpr, o)[0]
    if tpr[:4] == b'XPR2':
        for i in range(be(0xC)):
            e = 0x10 + 16 * i
            o = 0xC + be(e + 4)
            if tpr[e:e + 4] == b'USER' and tpr[o:o + 7] == b'MdlGeo\0' and tpr[o + 8] == 0xFF:
                return be(o + 0x14)
    raise ValueError('this is not a DOA4 model file')


def too_big(size):
    """why the game does not hold a costume of these file sizes {'tpr', 'cat', 'tpr2', 'cat2'} (None: it does)"""
    a, b = size['tpr'], size.get('tpr2', 0)
    if a + b > G.MODEL_BUFFER and not (b and a <= G.BODY_MAX and b <= G.PART_MAX):
        return 'the model is too big: %.1f MB, and the game can only load %.0f MB' % ((a + b) / 1048576, G.MODEL_BUFFER / 1048576)
    if size['cat'] + size.get('cat2', 0) > G.CAT_BUFFER:
        return 'the .cat file is too big: %.1f MB, and the game can only load 4 MB' % ((size['cat'] + size.get('cat2', 0)) / 1048576)


def writable(path):
    """without the read-only mark that unpacked and copied files can have"""
    try:
        if path.is_file() and not path.stat().st_mode & stat.S_IWRITE:
            path.chmod(stat.S_IWRITE | stat.S_IREAD)
    except OSError:
        pass
    return path


class Library:
    def __init__(self, folder, game=None):
        self.folder = Path(folder)
        self.game = game   # skin.GameFiles, or None
        self.backed_up = False
        self.undo = []
        self.load()

    # -- the manifest
    @property
    def path(self):
        return self.folder / INI

    def load(self):
        raw = self.path.read_bytes() if self.path.is_file() else None
        self.ini = Ini(raw.decode('latin-1') if raw is not None else DEFAULT_INI.replace('\n', '\r\n'))
        self.disk = raw
        self.exists = raw is not None

    def changed_outside(self):
        raw = self.path.read_bytes() if self.path.is_file() else None
        return raw != self.disk

    def save(self, before=None):
        """writes the manifest; the file as it was first goes to doa4lr.bak (like the game's editor)"""
        raw = self.ini.text.encode('latin-1', 'replace')
        try:
            if self.disk is not None and not self.backed_up:
                writable(self.folder / 'doa4lr.bak').write_bytes(self.disk)
                self.backed_up = True
            tmp = writable(self.folder / (INI + '.tmp'))
            tmp.write_bytes(raw)
            try:
                tmp.replace(writable(self.path))
            except PermissionError:   # another program has it open: into the file itself
                self.path.write_bytes(raw)
                tmp.unlink(missing_ok=True)
        except PermissionError:
            raise PermissionError('Windows blocks saving in %s. Move your mods folder somewhere else, such as Documents, or turn off "Read-only" in its Properties' % self.folder) from None
        if before is not None:
            self.undo = self.undo[-49:] + [before]
        self.disk, self.exists = raw, True

    def edit(self, fn):
        """fn(ini) changes the manifest, then it is saved; nothing changes when fn fails"""
        if self.changed_outside():
            self.load()
            self.undo = []
        before = self.ini.text
        try:
            r = fn(self.ini)
            if self.ini.text != before:
                self.save(before)
            return r
        except Exception:
            self.ini.text = before
            raise

    def undo_last(self):
        if self.changed_outside():
            self.load()
            self.undo = []
        if not self.undo:
            return False
        self.ini.text = self.undo.pop()
        self.save()
        return True

    # -- files
    def mod_file(self, name):
        name = name.replace('\\', '/')
        p = self.folder / name
        if self.listing is not None and '/' not in name:
            return p if name.lower() in self.listing else None
        return p if p.is_file() else None

    listing = None      # the names and sizes of the files in the folder, while check() runs: asking for hundreds of files one by one is slow

    def part(self, part, ext):
        """a costume part by its game name, like the plugin's ResolvePart: (path or None, where)"""
        for n in (part + ext, part + '/' + part + ext):
            p = self.mod_file(n)
            if p:
                return p, 'mod'
        if self.game:
            p = self.game.part(part, ext)
            if p:
                with open(p, 'rb') as f:   # the disc's empty stand-ins are 16 letters w; rtm04.cat is a real file of 224 bytes
                    real = f.read(4) not in (b'wwww', b'')
                if real:
                    return p, 'game'
        return None, 'game' if part in G.DISC or part in G.DISC_PARTS else 'missing'

    def hair_items(self, s):
        """[(tpr spec, cat spec)] of a costume's extra parts"""
        if s.get('extra_tpr') or s.get('extra_cat'):
            return [(s.get('extra_tpr', ''), s.get('extra_cat', ''))]
        out = []
        for item in (s.get('extra') or s.get('hair') or '').split(','):
            item = item.strip()
            if item:
                a, _, b = item.partition('/')
                out.append((a.strip(), (b or a).strip()))
        return out

    def head_key(self, text):
        """what a head is, however it is written: kasEA = kasEA.tpr/kasEA.cat when that is in the mods folder"""
        a, _, b = text.partition('/')
        out = []
        for spec, ext in ((a.strip(), '.tpr'), ((b or a).strip(), '.cat')):
            out.append((spec + ext if '.' not in spec and self.mod_file(spec + ext) else spec).lower())
        return '/'.join(out)

    def heads(self, char, model=None):
        """the heads a costume of this fighter can wear: the game's, and those among the mods folder's files"""
        out = {self.head_key(h): h for h in G.heads(char, model)}
        users = {}
        for s in self.costumes():
            for a, b in self.hair_items(s):
                users.setdefault((b if '.' in b else b + '.cat').lower(), set()).add(s.get('char'))
        for r in self.record().values():        # a head that came with a costume stays its fighter's, whatever it is called
            of = {x.get('char') for x in map(self.ini.find, r.get('sections', [])) if x and x.get('char')}
            for f in r.get('files', []) if len(of) == 1 else ():
                users.setdefault(f.lower(), set()).update(of)
        for cat in sorted(self.folder.glob('*.cat')):
            who, of = head_char(cat.stem), users.get(cat.name.lower())
            if (str(char) in of or who == char if of else who in (char, None)) and \
                    self.mod_file(cat.stem + '.tpr') and is_head(cat):
                h = '%s.tpr/%s' % (cat.stem, cat.name)
                out.setdefault(self.head_key(h), h)
        return list(out.values())

    def import_heads(self, files):
        """the head models among files ({path: bytes}) into the mods folder: [(tpr/cat text, fighter or None)]"""
        found = [x for x in pairs_of(files).values() if 'tpr' in x and 'cat' in x]
        good = [x for x in found if x['tpr'][:4] == b'XPR2' and 0 not in body_slots(x['cat'])]
        if not good:
            raise ValueError('this is a full costume, not a head' if found else 'a head needs both files, .tpr and .cat')
        return [('%s/%s' % (self.put_file(loose_name(x['stem']) + '.tpr', x['tpr']),
                            self.put_file(loose_name(x['stem']) + '.cat', x['cat'])), head_char(x['stem'])) for x in good]

    def add_head(self, name, char, old, tpr, cat):
        """a head of its own in the mods folder, under a name that says whose it is (new_kasAA): HEADS offers it"""
        p = G.CHARS[char][1]
        m = re.search(p + r'[A-Za-z0-9]{2}', old)
        stem = '%s_%s' % (slug(name, 20), m.group(0) if m else p + 'ZZ')
        k, n = 1, stem
        while (self.folder / (n + '.tpr')).exists() or (self.folder / (n + '.cat')).exists():
            k += 1
            n = '%s_%d' % (stem, k)
        (self.folder / (n + '.tpr')).write_bytes(tpr)
        (self.folder / (n + '.cat')).write_bytes(cat)
        return n

    def _side(self, spec, ext):
        if '.' in spec:
            p = self.mod_file(spec)
            return p, 'mod' if p else 'missing'
        return self.part(spec, ext)

    def files(self, s, hair=0):
        """{'tpr','cat','tpr2','cat2': (path or None, 'mod' | 'game' | 'missing')} of a costume; 'tpr','dat' of a stage"""
        out = {}
        if self.is_stage(s):
            for k in ('tpr', 'dat'):
                if s.get('tpr') or s.get('dat'):
                    p = self.mod_file(s.get(k)) if s.get(k) else None
                    out[k] = p, 'mod' if p else 'missing'
                else:
                    out[k] = self.game_stage(s.get('stage').upper(), k == 'dat'), 'game'
            return out
        for ext in ('tpr', 'cat'):
            if s.get('model'):
                out[ext] = self.part(s.get('model'), '.' + ext)
            else:
                n = s.get(ext)
                p = self.mod_file(n) if n else None
                out[ext] = p, 'mod' if p else 'missing'
        items = self.hair_items(s)
        if items:
            a, b = items[hair % len(items)]
            out['tpr2'], out['cat2'] = self._side(a, '.tpr'), self._side(b, '.cat')
        return out

    def game_stage(self, code, dat=False):
        try:
            p = self.game.stage(code, dat) if self.game and code in G.STAGE_NUMBER else None
        except (OSError, ValueError):
            p = None
        return p if p and p.stat().st_size > 2048 else None

    def stage_number(self, s, path):
        """for the preview: the game's number of this stage when the model has the same objects, else -1"""
        code = s.get('stage', '').upper()
        if s.get('count') or code not in G.STAGE_NUMBER:
            return -1
        if s.get('tpr'):
            old = self.game_stage(code)
            try:
                if not old or object_count(old.read_bytes()) != object_count(Path(path).read_bytes()):
                    return -1
            except (OSError, ValueError, struct.error):
                return -1
        return G.STAGE_NUMBER[code]

    # -- what is what
    @staticmethod
    def is_stage(s):
        return s.get('stage') is not None

    def costumes(self):
        return [s for s in self.ini.sections() if not self.is_stage(s) and s.name.lower() not in SPECIAL]

    def stages(self):
        return [s for s in self.ini.sections() if self.is_stage(s)]

    @staticmethod
    def game_of(s):
        """'1', '2', '3' or 'hc': imported from DOA1 Ultimate, DOA2 Ultimate, DOA3 or DOA2 Hard*Core (their files are called so), '': a mod"""
        m = re.match(r'doa(1|2|3|hc)_[a-z]{3}a?\d', Path((s.get('tpr') or '').lower()).name)
        return m[1] if m else ''

    @staticmethod
    def is_new(s):
        """a new model (its own files, or a game folder name the disc does not have), else a
        recolor / variation of one of the game's costumes"""
        m = (s.get('model') or '').lower()
        return not m or m not in G.DISC or m.startswith('rtm')

    @staticmethod
    def is_alpha(s):
        return s.get('alpha_look') == '1' or any(s.get(k) for k in ALPHA_KEYS[:3]) or s.get('char') == '16'

    def look(self, s):
        """(tint, aura) of a costume's Alpha look"""
        t, a = list(G.TINT), list(G.AURA)
        try:
            if s.get('alpha_tint'):
                t = parse_floats(s.get('alpha_tint'), 3, 3)
            v = s.get('alpha_aura') or s.get('alpha_refract')
            if v:
                v = parse_floats(v, 3, 4)
                a[:len(v)] = v
        except ValueError:
            pass
        return t, a

    @staticmethod
    def materials(s):
        """{(part, object, mesh): [r, g, b, power]}"""
        out = {}
        for v in s.all('material'):
            p = v.split()
            try:
                out[(1 if p[0].lower() == 'extra' else 0, int(float(p[1])), int(float(p[2])))] = [float(x) for x in p[3:7]]
            except (ValueError, IndexError):
                pass
        return out

    # -- saving what the editors changed, as the game's editors write it
    @staticmethod
    def look_text(tint, aura):
        return '%.3f %.3f %.3f' % tuple(tint), '%.3f %.3f %.3f %.1f' % tuple(aura)

    def save_look(self, name, tint, aura):
        t, a = self.look_text(tint, aura)

        def go(ini):
            ini.set(name, 'alpha_tint', t)
            ini.set(name, 'alpha_aura', a, 'alpha_refract')
        self.edit(go)

    def save_materials(self, name, mats):
        self.edit(lambda ini: ini.set_lines(name, 'material', self.material_lines(mats)))

    @staticmethod
    def material_lines(mats):
        return ['%s %d %d %.3f %.3f %.3f %.1f' % (('extra' if p else 'body', o, m) + tuple(v))
                for (p, o, m), v in sorted(mats.items())]

    def save_new(self, source, want, char, model, hair, tint=None, aura=None, mats=None):
        """a new costume: a copy of section `source`, or of a game costume (model, hair)"""
        if mats is None:
            t, a = self.look_text(tint, aura)
            keys, drop = [('alpha_tint', t), ('alpha_aura', a)], ALPHA_KEYS
        else:
            keys, drop = [('material', v) for v in self.material_lines(mats)], ('material',)
        if source:
            return self.edit(lambda ini: ini.copy(source, want, drop, keys))
        base = [('char', str(char)), ('model', model)] + self.hair_keys(hair)
        return self.edit(lambda ini: ini.add(want, base + keys))

    def save_textures(self, s, data, hair=0, want=None):
        """new contents for a costume's models: data {0: body .tpr, 1: extra part's .tpr}. want: as a new costume of
        this name (a costume of the game always needs one); else into its own files, and what the game's
        disc has goes to new files in the mods folder. Returns (section name, what to tell)"""
        if self.is_stage(s):
            return self.save_stage(s, data[0], want)
        return self.save_models(s, {k: (v, None) for k, v in data.items()}, hair, want)

    def save_stage(self, s, tpr, want=None):
        """a changed model for a stage. Into its own file, whose first version stays in _original; a stage of the game
        (or want: a new name) gets files of its own, the disc is never changed"""
        if len(tpr) > G.STAGE_MAX:
            raise ValueError("the stage would be %.1f MB, and the game's biggest one is %.1f MB. Use smaller textures" % (len(tpr) / 1048576, G.STAGE_MAX / 1048576))
        f = self.files(s)
        if want is None and not any(x.name == s.name and x.get('stage') == s.get('stage') and x.first == s.first for x in self.stages()):
            want = self.ini.free_name(s.name.lower() + '_new')      # a stage of the game has no entry yet
        if want is None and f['tpr'][1] == 'mod':
            p = f['tpr'][0]
            self.over(p, tpr)
            users = [x.name for x in self.stages() if x.name != s.name and (x.get('tpr') or '').lower() == p.name.lower()]
            return s.name, 'Saved: ' + p.name + (' (also changes %s, which uses the same file)' % ', '.join(users[:4]) if users else '')
        if not f['dat'][0]:
            raise ValueError('its s.._dat.bin file was not found')
        code, before = s.get('stage').upper(), {p.name for p in self.folder.iterdir()}
        stem = slug(want or s.name, 20)
        made = {'tpr': self.put_file('stage_%s.tpr' % stem, tpr)}
        try:
            made['dat'] = s.get('dat') if f['dat'][1] == 'mod' else self.put_file('s%s_dat.bin' % stem, f['dat'][0].read_bytes())

            def go(ini):
                if want is None:
                    for k, v in made.items():
                        ini.set(s.name, k, v)
                    return s.name
                keys = [('stage', code)] + list(made.items()) + [(k, v) for k, v, _ in s.keys if k not in ('stage', 'tpr', 'dat')]
                if not s.get('picture') and code not in G.SELECTABLE and code in G.STAGE_PICTURE:
                    keys.append(('picture', G.STAGE_PICTURE[code]))
                return ini.add(want, keys)
            name = self.edit(go)
        except Exception:
            for n in made.values():
                if n and n not in before:
                    (self.folder / n).unlink(missing_ok=True)
            raise
        return name, 'New stage added: %s' % name if want is not None else 'Saved: ' + ', '.join(made.values())

    def users_of(self, path, skip):
        return [x.name for x in self.costumes() if x.name != skip and any(
            q[0] == path for k in range(max(1, len(self.hair_items(x)))) for q in self.files(x, k).values())]

    def over(self, p, b):
        """into a file that is there; how it was first stays in _original"""
        keep = self.folder / '_original' / p.name
        if not keep.exists():
            keep.parent.mkdir(exist_ok=True)
            shutil.copyfile(p, keep)
        tmp = p.with_name(p.name + '.tmp')
        tmp.write_bytes(b)
        tmp.replace(writable(p))

    def replace_model(self, s, data, hair=0, want=None):
        """other models for a costume: data {0: body, 1: head} of (.tpr, .cat or None: the costume keeps its .cat).
        Files another costume wears too are left alone: this one gets files of its own"""
        f = self.files(s, hair)
        for part, (tpr, cat) in data.items():
            n, side = object_count(tpr), '2' if part else ''
            if cat is None:
                now = f['tpr' + side][0]
                if not now or object_count(now.read_bytes()) != n:
                    raise ValueError('this model needs its own .cat file. Put it in the same folder as the .tpr, with the same name')
            else:
                slots = body_slots(cat)
                if part and 0 in slots:
                    raise ValueError('this is a full costume, not a head')
                if not part and 0 not in slots:
                    raise ValueError('this is a head, not a body' if 1 in slots else 'this .cat file does not belong to a costume')
        return self.save_models(s, data, hair, want, True)

    def save_models(self, s, data, hair, want, swap=False):
        f, items = self.files(s, hair), self.hair_items(s)
        made, said, notes = [], [], []

        def new(stem, ext, b):
            before = {p.name for p in self.folder.iterdir()}
            n = self.put_file(loose_name(stem) + ext, b)
            if n not in before:
                made.append(n)
            return n

        def own(part, cat):
            """can it go into the files that are there"""
            side = '2' if part else ''
            ps = [f['tpr' + side]] + ([f['cat' + side]] if cat is not None else [])
            return want is None and all(w == 'mod' for _, w in ps) and not (swap and any(self.users_of(p, s.name) for p, _ in ps))

        def over(part, tpr, cat):
            side = '2' if part else ''
            for p, b in ((f['cat' + side][0], cat), (f['tpr' + side][0], tpr)):
                if b is not None:
                    self.over(p, b)
                    users = self.users_of(p, s.name)
                    said.append(p.name + (' (also changes %s, which uses the same file)' % ', '.join(users[:4]) if users else ''))

        # its head: a body that brings its own is worn without an extra part, and the other way round
        drop_heads, first_head = False, ''
        if 0 in data and data[0][1] is not None and f['cat'][0]:
            mine = own_head(data[0][1])
            if mine != own_head(f['cat'][0].read_bytes()):
                if mine and items:
                    drop_heads = True
                    data = {0: data[0]}
                    notes.append('the new body has its own head, so the separate head was removed')
                elif not mine and not items and int(s.get('char', -1)) in G.HAIR:
                    first_head = G.hair_of(s.get('model') or '', int(s.get('char'))) or ''
                    notes.append('the new body has no head, so it uses %s' % first_head.split(',')[0] if first_head else 'it has no head yet: press HEADS to choose one')
        size = {k: (p.stat().st_size + 2047) & ~2047 if p else 0 for k, (p, _) in f.items() if not (drop_heads and k.endswith('2'))}
        for part, pair in data.items():
            for k, b in zip(('tpr', 'cat'), pair):
                if b is not None:
                    size[k + '2' * part] = (len(b) + 2047) & ~2047
        if too_big(size):
            raise ValueError(too_big(size))
        stem = slug(want or s.name, 24)
        keys, spec = {}, None
        try:
            late = []       # the files that are there last: nothing to take back when something before fails
            if 0 in data:
                tpr, cat = data[0]
                if own(0, cat):
                    late.append((0, tpr, cat))
                else:
                    if cat is None and not f['cat'][0]:
                        raise ValueError('its .cat file is missing')
                    keys['tpr'] = new(stem, '.tpr', tpr)
                    keys['cat'] = new(Path(keys['tpr']).stem, '.cat', cat) if cat is not None else \
                        s.get('cat') or new(Path(keys['tpr']).stem, '.cat', f['cat'][0].read_bytes())
            if 1 in data:
                tpr, cat = data[1]
                if own(1, cat):
                    late.append((1, tpr, cat))
                else:
                    if cat is None and not f['cat2'][0]:
                        raise ValueError("the head's .cat file is missing")
                    n = new('%s_%s' % (stem, Path(items[hair % len(items)][0]).stem), '.tpr', tpr)
                    c = items[hair % len(items)][1]
                    spec = n, new(Path(n).stem, '.cat', cat) if cat is not None else \
                        c if '.' in c else new(Path(n).stem, '.cat', f['cat2'][0].read_bytes())
            heads = first_head or None
            if spec:
                heads = ', '.join('%s/%s' % (spec if k == hair % len(items) else x) if '.' in ''.join(x) or x[0] != x[1] or k == hair % len(items)
                                  else x[0] for k, x in enumerate(items))

            def go(ini):
                if want is not None:
                    drop = (('model', 'tpr', 'cat') if 'tpr' in keys else ()) + (('extra', 'hair', 'extra_tpr', 'extra_cat') if heads or drop_heads else ())
                    put = [(k, v) for k, v, _ in s.keys if k not in drop]
                    at = 1 if put and put[0][0] == 'char' else 0
                    return ini.add(want, put[:at] + list(keys.items()) + (self.hair_keys(heads) if heads else []) + put[at:])
                if 'tpr' in keys:
                    ini.set(s.name, 'tpr', keys['tpr'], 'model')
                    ini.set(s.name, 'cat', keys['cat'])
                if heads or drop_heads:
                    for k in ('extra', 'hair', 'extra_tpr', 'extra_cat'):
                        ini.set_lines(s.name, k, [])
                    for k, v in self.hair_keys(heads):
                        ini.set(s.name, k, v)
                return s.name
            name = self.edit(go) if keys or heads or drop_heads else s.name
            for x in late:
                over(*x)
        except Exception:
            for n in made:
                if n.lower() not in self.used_files():
                    (self.folder / n).unlink(missing_ok=True)
            raise
        if swap and 0 in data and s.get('material'):
            notes.append('check SPECULAR: its values were made for the old model')
        return name, ('New costume added: %s' % name if want is not None else 'Saved: ' + ', '.join(said + made)) + ''.join('. ' + n[0].upper() + n[1:] for n in notes)

    def originals(self, s):
        """the files of a costume whose first version is in _original: [path in the mods folder]"""
        out = []
        for k in range(max(1, len(self.hair_items(s)))):
            for p, where in self.files(s, k).values():
                if where == 'mod' and p not in out and (self.folder / '_original' / p.name).is_file():
                    out.append(p)
        return out

    def bring_back(self, s):
        """the first version of its files again; what is there now goes to _removed"""
        ps = self.originals(s)
        for p in ps:
            to = self.folder / '_removed' / p.name
            to.parent.mkdir(exist_ok=True)
            k = 1
            while to.exists():
                k += 1
                to = to.with_name('%s_%d%s' % (p.stem, k, p.suffix))
            shutil.copyfile(p, to)
            tmp = p.with_name(p.name + '.tmp')
            shutil.copyfile(self.folder / '_original' / p.name, tmp)
            tmp.replace(writable(p))
        return ', '.join(p.name for p in ps)

    def write_model(self, path, tpr, cat):
        """a model into a .tpr of the user's choice, its .cat beside it. A .cat that is there stays when it fits (the
        same number of objects), else it is kept as .cat.bak. Returns what to tell"""
        path = Path(path)
        beside, fits = path.with_suffix('.cat'), False
        if beside.is_file():
            try:
                fits = path.is_file() and object_count(path.read_bytes()) == object_count(tpr)
            except (ValueError, struct.error):
                pass
        inside = path.parent.resolve() == self.folder.resolve()
        said = [path.name]
        if not fits:
            if beside.is_file() and beside.read_bytes() != cat:
                if inside:
                    self.over(beside, cat)
                else:
                    bak = beside.with_name(beside.name + '.bak')
                    k = 1
                    while bak.exists():
                        k += 1
                        bak = beside.with_name('%s.bak%d' % (beside.name, k))
                    beside.replace(bak)
                    beside.write_bytes(cat)
                    said.append('the old .cat was renamed to %s' % bak.name)
            else:
                beside.write_bytes(cat)
            said.insert(1, beside.name)
        if inside and path.is_file():
            self.over(path, tpr)
        else:
            tmp = path.with_name(path.name + '.tmp')
            tmp.write_bytes(tpr)
            tmp.replace(path)
        return 'Saved: ' + ', '.join(said)

    @staticmethod
    def hair_keys(hair):
        if not hair:
            return []
        return [('extra' if ',' not in hair and '/' not in hair else 'hair', hair)]

    def set_hair(self, name, hair):
        def go(ini):
            for k in ('extra', 'hair', 'extra_tpr', 'extra_cat'):
                ini.set_lines(name, k, [])
            for k, v in self.hair_keys(hair):
                ini.set(name, k, v)
        self.edit(go)

    def body_alone(self, s):
        """whether the costume needs a separate head: its body has none"""
        cat = self.files(s)['cat'][0]
        return bool(cat) and not own_head(cat)

    def change_fighter(self, sections, char, keep=False):
        """gives costumes to another fighter; a game costume (off the disc) becomes a new entry. keep: with the heads they
        have now, or else with the new fighter's. -> (the names of the moved ones, the names of those that cannot be moved)"""
        todo, bad = [], []
        for s in sections:
            hair = ', '.join(a if a == b else '%s/%s' % (a, b) for a, b in self.hair_items(s))
            if char not in G.HAIR:
                if self.body_alone(s):
                    bad.append(s.name)
                    continue
                hair = ''
            elif not keep and hair:
                hair = G.hair_of('', char) if self.body_alone(s) else ''
            todo.append((s, hair))

        def go(ini):
            out = []
            for s, hair in todo:
                if ini.find(s.name) and s.last > s.first:
                    ini.set(s.name, 'char', str(char))
                    for k in ('extra', 'hair', 'extra_tpr', 'extra_cat'):
                        ini.set_lines(s.name, k, [])
                    for k, v in self.hair_keys(hair):
                        ini.set(s.name, k, v)
                    ini.move(s.name)
                    out.append(s.name)
                else:
                    out.append(ini.add('%s_%s' % (G.CHARS[char][1], s.get('model')), [('char', str(char)), ('model', s.get('model'))] + self.hair_keys(hair)))
            return out
        return self.edit(go) if todo else [], bad

    def used_files(self, skip=()):
        """mods-folder files any section (off ones too) names, lower case"""
        out = set()
        for s in self.ini.sections():
            if s.name in skip:
                continue
            for k, v, _ in s.keys:
                if k in ('tpr', 'cat', 'dat', 'extra_tpr', 'extra_cat', 'card', 'image'):
                    out.add(v.lower())
                elif k == 'water' and len(v.split()) > 1:
                    out.add(v.split()[1].lower())
                elif k in ('hair', 'extra', 'model'):
                    for x in re.split(r'[,/]', v):
                        x = x.strip().lower()
                        out |= {x} if '.' in x else {x + '.tpr', x + '.cat'}
        return out

    def own_files(self, *sections):
        """the files only these sections use"""
        rest = self.used_files([s.name for s in sections])
        return sorted({n for s in sections for n in self.files_of(s) if n.lower() not in rest and self.mod_file(n)})

    def files_of(self, s):
        mine = set()
        for k in ('tpr', 'cat', 'dat', 'extra_tpr', 'extra_cat', 'card', 'image'):
            if s.get(k):
                mine.add(s.get(k))
        if s.get('model'):
            mine |= {s.get('model') + '.tpr', s.get('model') + '.cat'}
        for a, b in self.hair_items(s):
            mine |= {a if '.' in a else a + '.tpr', b if '.' in b else b + '.cat'}
        if s.get('water') and len(s.get('water').split()) > 1:
            mine.add(s.get('water').split()[1])
        return mine

    def remove(self, names, files=()):
        """takes the sections out; their files leave the mods folder, for the Recycle Bin"""
        names = [names] if isinstance(names, str) else names
        self.edit(lambda ini: [ini.remove(n) for n in names] and None)
        self.discard(files)

    def discard(self, files):
        ps = [p for n in files for p in (self.mod_file(n), self.mod_file('_original/' + n)) if p]
        if ps and not trash(ps):
            raise ValueError('these files could not be deleted, close any program that uses them: ' + ', '.join(p.name for p in ps if p.exists()))

    # -- checks (doa4mods.c: ParseManifest, AddCostume, AddStage)
    def check(self):
        try:
            with os.scandir(self.folder) as d:
                self.listing = {x.name.lower(): x.stat().st_size for x in d if x.is_file()}
        except OSError:
            pass
        try:
            return self._check()
        finally:
            self.listing = None

    def _check(self):
        """[(level, section, text)]: 'stop' = the plugin refuses the whole file, 'out' = this one is
        left out, 'warn'"""
        out, have, name = [], False, ''

        def say(level, text, sec=None):
            out.append((level, sec if sec is not None else name, text))
        for raw in self.ini.lines():
            line = raw.split(';')[0].strip()
            if not line:
                continue
            if line[0] == '[':
                if ']' not in line:
                    say('stop', 'a name in [brackets] has no closing ]', line[1:20])
                name, have = line[1:].split(']')[0].strip(), True
                continue
            if '=' not in line or not have:
                say('stop', 'this line is not understood: %s' % line[:40])
                continue
            k, v = [x.strip() for x in line.split('=', 1)]
            k, sec = k.lower(), name.lower()
            try:
                if sec in ('bgm', 'song_names'):
                    continue
                if sec == 'options':
                    if k not in [o[0] for o in G.OPTIONS]:
                        say('stop', 'there is no option called %s' % k)
                        continue
                    if k == 'versus_music':
                        ok = v.lower() in ('playlist', 'p1', 'p2', 'random')
                    elif k == 'costume_rows':
                        ok = v.isdigit() and 1 <= int(v) <= 10
                    else:
                        ok = v in ('0', '1')
                    if not ok:
                        raise ValueError
                elif k not in COSTUME_KEYS | STAGE_KEYS:
                    say('stop', 'there is no setting called %s' % k)
                elif k in ('char', 'variant', 'hel_event'):
                    int(v, 10 if not v.lower().startswith('0x') else 16)
                elif k in ('alpha_look', 'tag'):
                    if v not in ('0', '1'):
                        raise ValueError
                elif k == 'alpha_tint':
                    parse_floats(v, 3, 3)
                elif k in ('alpha_aura', 'alpha_refract'):
                    parse_floats(v, 3, 4)
                elif k == 'story':
                    parse_floats(v, 2, 2)
                elif k == 'material':
                    w, rest = v.split(None, 1)
                    p = parse_floats(rest, 6, 6)
                    if w.lower() not in ('body', 'extra') or not 0 <= p[0] < 1024 or not 0 <= p[1] < 256:
                        raise ValueError
            except ValueError:
                say('stop', '%s cannot be set to %s' % (k, v[:30]))
        names = set()
        for s in self.ini.sections():
            if s.off or s.name.lower() in SPECIAL:
                continue
            if s.name.lower() in names:
                say('warn', 'two entries have this name', s.name)
            names.add(s.name.lower())
            for level, text in self.check_stage(s) if self.is_stage(s) else self.check_costume(s):
                say(level, text, s.name)
        return out

    def check_stage(self, s):
        code, own = s.get('stage', '').upper(), s.get('tpr') or s.get('dat')
        if code not in G.STAGES and code not in G.FREE_STAGES:
            yield 'stop', 'the game has no stage %s' % code
        elif code in G.FREE_STAGES and not own:
            yield 'stop', '%s is not on the game disc, so it needs its own tpr and dat files' % code
        if s.get('card') and code != 'NEW' and not self.card(s):
            yield 'warn', 'the file %s with its name and picture is missing or damaged' % s.get('card')
        if own:
            for k in ('tpr', 'dat'):
                if not s.get(k):
                    yield 'stop', 'it needs both a tpr and a dat file'
                elif not self.mod_file(s.get(k)):
                    yield 'stop', 'the file %s is not in the mods folder' % s.get(k)
        if code == 'NEW':
            if not own:
                yield 'stop', 'a new stage needs its own tpr and dat files'
            if len([x for x in self.stages() if self.is_own_stage(x) and not x.off]) > NEW_MAX:
                yield 'stop', 'the game has room for %d new stages (a stage below counts too). Turn one off' % NEW_MAX
            if s.get('select') != '0' and not self.card(s):
                yield 'warn', 'it has no name and picture for the game yet. Press Name or Picture'
            low = s.get('below')
            if low:
                other = next((x for x in self.stages() if x.name.lower() == low.lower()), None)
                if not other or other.off or not self.is_own_stage(other):
                    yield 'warn', 'the stage below it (%s) is missing or turned off, so nobody can fall down' % low

    # -- new stages (doa4mods 1.11): a stage number of their own, with a name and a picture
    @staticmethod
    def is_own_stage(s):
        return s.get('stage', '').upper() == 'NEW'

    def card(self, s):
        """(picture, name) as the game shows them, or None"""
        p = self.mod_file(s.get('card')) if s.get('card') else None
        try:
            return stagecard.show(p.read_bytes()) if p else None
        except (OSError, ValueError):
            return None

    def set_card(self, s, name=None, picture=None):
        """a new name and / or picture (file name or image) for any stage"""
        text = ' '.join((name if name is not None else s.get('name') or s.name.replace('_', ' ')).split())
        text = text.replace(';', ',').encode('latin-1', 'ignore').decode('latin-1').strip()
        if not text:
            raise ValueError('type a name')
        if picture is not None:
            rgb = card_picture(picture)
        else:
            old = self.card(s)
            rgb = old[0][..., :3] if old else None
            if rgb is None and s.get('image') and self.mod_file(s.get('image')):
                rgb = card_picture(self.mod_file(s.get('image')))
        data = stagecard.make(rgb, text)
        old = s.get('card')
        new = self.put_file((s.name + '.dsc')[-FATX_NAME:], data)

        def go(ini):
            ini.set(s.name, 'name', text)
            ini.set(s.name, 'card', new)
        self.edit(go)
        if old and old != new and old.lower() not in self.used_files() and self.mod_file(old):
            self.mod_file(old).unlink()
        return text

    def drop_card(self, s):
        """back to the name and picture of the game"""
        old = s.get('card')

        def go(ini):
            for k in ('name', 'card', 'image'):
                if s.get(k) is not None:
                    ini.set_lines(s.name, k, [])
        self.edit(go)
        if old and old.lower() not in self.used_files() and self.mod_file(old):
            self.mod_file(old).unlink()

    def rename(self, name, want):
        """a section's new name; a stage that has it below keeps it"""
        def go(ini):
            new = ini.rename(name, want)
            for x in ini.sections():
                if (x.get('below') or '').lower() == name.lower():
                    ini.set(x.name, 'below', new)
            return new
        return self.edit(go)

    def check_costume(self, s):
        try:
            cid = int(s.get('char', ''))
        except ValueError:
            yield 'out', 'the fighter is missing (char =)'
            return
        if cid not in G.CHARS:
            yield 'out', 'fighter number %d cannot be picked in the game' % cid
            return
        if s.get('model') and (s.get('tpr') or s.get('cat')):
            yield 'out', 'it has both "model" and "tpr / cat": use only one of them'
            return
        if not s.get('model') and not (s.get('tpr') and s.get('cat')):
            yield 'out', 'it needs a tpr and a cat file (or a model)'
            return
        if bool(s.get('extra')) + bool(s.get('hair')) + bool(s.get('extra_tpr') or s.get('extra_cat')) > 1:
            yield 'out', 'the head is set twice: use only "hair"'
            return
        if self.hair_items(s) and cid not in G.HAIR:
            yield 'out', '%s cannot use separate heads' % G.CHARS[cid][0]
            return
        for k in range(max(1, len(self.hair_items(s)))):
            size = {}
            for side, (p, where) in self.files(s, k).items():
                if where == 'missing':
                    if side in ('tpr', 'cat'):
                        want = '%s.%s' % (s.get('model'), side) if s.get('model') else s.get(side)
                    else:
                        want = '.'.join((self.hair_items(s)[k][side == 'cat2'], side[:3])).replace('.%s.%s' % (side[:3], side[:3]), '.' + side[:3])
                    yield 'out', 'the file %s is missing' % want
                    return
                n = self.listing.get(p.name.lower()) if p and self.listing and p.parent == self.folder else None
                size[side] = ((p.stat().st_size if n is None else n) + 2047) & ~2047 if p else 0
            big = too_big(size)
            if big:
                yield 'out', big
                return

    # -- installing
    def record(self):
        try:
            return json.loads((self.folder / RECORD).read_text('utf-8'))
        except (OSError, ValueError):
            return {}

    def write_record(self, rec):
        (self.folder / RECORD).write_text(json.dumps(rec, indent=1), 'utf-8')

    def put_file(self, want, data):
        """a file into the mods folder under a free name; an equal file there is used again"""
        stem, ext = Path(want).stem, Path(want).suffix.lower()
        stem = re.sub(r'[^A-Za-z0-9_\-]+', '_', stem)[:FATX_NAME - len(ext) - 3]
        k, name = 1, stem + ext
        while (self.folder / name).exists():
            if (self.folder / name).read_bytes() == data:
                return name
            k += 1
            name = '%s_%d%s' % (stem, k, ext)
        (self.folder / name).write_bytes(data)
        return name


def set_shine(tpr, mats):
    """a stage's shine is in its model: {(0, object, mesh): (r, g, b, power)} into the .tpr"""
    b = bytearray(tpr)

    def be(o):
        return struct.unpack_from('>I', b, o)[0]

    def kids(c):
        t = c + be(c + 0x20)
        return [c + be(t + 4 * k) for k in range(be(c + 0x14))]
    for i in range(be(0xC)):
        o = 0xC + be(0x14 + 16 * i)
        if b[0x10 + 16 * i:0x14 + 16 * i] == b'USER' and b[o:o + 7] == b'MdlGeo\0' and b[o + 8] == 0xFF:
            objs = kids(o)
    meshes_ = {}
    for (_, o, m), v in mats.items():
        if o not in meshes_:
            meshes_[o] = kids(objs[o])
        at = meshes_[o][m] + 0x80
        struct.pack_into('>3f', b, at + 32, *v[:3])
        struct.pack_into('>f', b, at + 48, v[3])
    return bytes(b)


# ---------------------------------------------------------------- archives

FILES = ('.tpr', '.cat', '.bin', '.ini', '.png', '.jpg', '.jpeg', '.bmp', '.dsc')   # the last ones: a new stage's


def read_archive(path):
    """{path in the archive: bytes}, only file kinds the mods folder can use"""
    want = FILES
    with open(path, 'rb') as fh:
        head = fh.read(8)
    if head[:2] == b'PK':
        with zipfile.ZipFile(path) as z:
            infos = [i for i in z.infolist() if not i.is_dir() and i.filename.lower().endswith(want)]
            if sum(i.file_size for i in infos) > 1 << 30:
                raise ValueError('this archive is too big')
            return {i.filename: z.read(i) for i in infos}
    if head[:6] == b"7z\xbc\xaf'\x1c":
        try:
            return {k: v for k, v in sevenzip.read(path).items() if k.lower().endswith(want)}
        except sevenzip.Unsupported:
            pass
    for exe in (r'C:\Program Files\7-Zip\7z.exe', r'C:\Program Files (x86)\7-Zip\7z.exe', r'C:\Windows\System32\tar.exe'):
        if not Path(exe).is_file():
            continue
        with tempfile.TemporaryDirectory() as d:
            args = [exe, 'x', '-y', '-o' + d, str(path)] if '7z' in exe else [exe, '-xf', str(path), '-C', d]
            r = subprocess.run(args, capture_output=True, stdin=subprocess.DEVNULL,
                               creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            got = {str(p.relative_to(d)): p.read_bytes() for p in Path(d).rglob('*')
                   if p.is_file() and not p.is_symlink() and p.suffix.lower() in want}
            if r.returncode == 0 and got:
                return got
    raise ValueError('this archive could not be opened. Installing 7-Zip may help')


def body_slots(cat):
    """the body slots a .cat gives to its objects: a body has 0, a head model has 1 but not 0 (so for every
    model of the game)"""
    b = cat if isinstance(cat, bytes) else Path(cat).read_bytes()
    out = set()
    try:
        at = struct.unpack_from('>I', b, 4)[0]
        while b[:4] == b'CAT\0' and struct.unpack_from('>I', b, at)[0]:
            cmd, q = struct.unpack_from('>2I', b, at)
            while cmd & 0xFFFF == 0x200 and b[q]:
                if b[q] == 0x90:
                    out.add(b[q + 1])
                q += (b[q] >> 6) + 1
            at += 4 * ((b[at] & 3) + 1)
    except (struct.error, IndexError):
        pass
    return out


def hidden_objects(cat):
    """{object: 'reflections' or 'shadow'}: the objects a .cat keeps for the low poly model and for the shadow"""
    out, seen, b = {}, set(), cat if isinstance(cat, bytes) else Path(cat).read_bytes()
    try:
        at = struct.unpack_from('>I', b, 4)[0]
        while b[:4] == b'CAT\0' and struct.unpack_from('>I', b, at)[0]:
            cmd, q = struct.unpack_from('>2I', b, at)
            what = None
            while cmd & 0xFFFF == 0x200 and b[q]:
                if b[q] in (2, 4):
                    what = 'reflections' if b[q] == 2 else 'shadow'
                elif b[q] == 0x90:
                    out.setdefault(b[q + 2], what) if what else seen.add(b[q + 2])
                q += (b[q] >> 6) + 1
            at += 4 * ((b[at] & 3) + 1)
    except (struct.error, IndexError):
        pass
    return {k: v for k, v in out.items() if k not in seen}


def own_head(cat):
    """whether a costume has its own head in it: such a costume is worn without an extra part"""
    return 1 in body_slots(cat)


def is_head(cat):
    s = body_slots(cat)
    return 1 in s and 0 not in s


def head_char(stem):
    """whose head a file is, by a name such as kasEA or flower_kasEA_2 (None: it does not say)"""
    m = re.search(r'(?:^|_)([a-z]{3})[a-z0-9]{2}(?:_\d+)?$', stem.lower())
    return G.PREFIX.get(m.group(1)) if m else None


def words(text):
    return ' %s ' % ' '.join(re.findall('[a-z0-9]+', text.lower().replace("'", ' ')))


def costume_char(stem, folder='', title=''):
    """whose costume a file is: kas06 anywhere in its name, else the only fighter that the file, its folder or the
    mod is called after, else a name that starts like the game's own (None: nothing says it). mod_core.h does the same"""
    for m in re.finditer(r'(?<![a-z])([a-z]{3})\d\d(?!\d)', stem.lower()):
        if m.group(1) in G.PREFIX:
            return G.PREFIX[m.group(1)]
    text = words('%s %s %s' % (title or '', folder, stem))
    named = [i for i, (n, _) in G.CHARS.items() if words(n) in text or ' %s ' % words(n).replace(' ', '') in text]
    return named[0] if len(named) == 1 else G.PREFIX.get(stem.lower()[:3])


def near(costumes, folder):
    """those of the costumes whose folder is nearest to this one"""
    def shared(c):
        a, b = Path(c['folder']).parts, Path(folder).parts
        n = next((i for i, (x, y) in enumerate(zip(a, b)) if x.lower() != y.lower()), min(len(a), len(b)))
        return n
    best = max(map(shared, costumes), default=0)
    return [c for c in costumes if shared(c) == best]


def loose_name(stem):
    """a name for a file of its own: not one of the game's, a kas06.tpr in the mods folder would also be what
    `model = kas06` means"""
    return 'new_' + stem if stem.lower() in G.DISC | {x.lower() for x in G.DISC_PARTS} else stem


def default_hair(stem, cat, char):
    return '' if own_head(cat) else G.hair_of(stem, char)


def slug(text, n=18):
    return re.sub(r'[^A-Za-z0-9]+', '_', text).strip('_')[:n].strip('_').lower() or 'mod'


def pairs_of(files):
    """{(folder, name in lower case): {'stem', 'tpr', 'cat'}}"""
    pairs = {}
    for k, v in files.items():
        p = Path(k.replace('\\', '/'))
        if p.suffix.lower() in ('.tpr', '.cat'):
            pairs.setdefault((str(p.parent), p.stem.lower()), {'stem': p.stem})[p.suffix.lower()[1:]] = v
    return pairs


def stage_settings(low):
    """[(section, keys)] of the stages in the .ini files among an archive's files"""
    out = []
    for k, v in sorted(low.items()):
        if k.lower().endswith('.ini') and len(v) < 1 << 20:
            for s in Ini(v.decode('latin-1')).sections():
                if s.get('stage') and not s.off:
                    out.append((s.name, [(a, b) for a, b, _ in s.keys if a in STAGE_KEYS or a == 'tpr']))
    return out


def is_dat(b):
    """a stage's s.._dat.bin: it starts with the places of its parts"""
    if len(b) < 64:
        return False
    n = struct.unpack_from('>I', b)[0]
    return 16 <= n <= 0x800 and n % 16 == 0 and n < len(b) and all(x <= len(b) for x in struct.unpack_from('>%dI' % (n // 4), b))


def plain_stem(path):
    """a file's name without what Windows adds to a second copy: 'stage_NY (1).tpr' -> stage_ny"""
    return re.sub(r'( - copy)?( ?\(\d+\))?$', '', Path(path).stem.lower()).strip()


def stage_name(path):
    """(mod's prefix, stage) of a file called [prefix_]stage_XX.tpr or [prefix_]sXX_dat.bin, else None"""
    stem = plain_stem(path)
    if path.lower().endswith('.tpr'):
        m = re.match(r'(?:(.+)_)?stage_(.+)$', stem)
    else:       # one of the game's codes at the end, else the first s: sthe_white_storm_dat is not 'torm'
        m = re.match(r'(?:(.+)_)?s([a-z0-9]+)_dat$', stem)
        if not m or m.group(2).upper() not in tuple(G.STAGE_NUMBER) + G.FREE_STAGES:
            m = re.match(r'(?:(.+?)_)??s(.+)_dat$', stem)
    return m and ((m.group(1) or ''), m.group(2))


def dat_of(tpr, bins, alone):
    """which of bins is the other half of a stage's .tpr (all are names in one folder). alone: it is the only
    .tpr without a .cat there, so an only .bin is its other half whatever it is called"""
    me, stem = stage_name(tpr), plain_stem(tpr)
    for b in bins:
        if me and plain_stem(b) == (me[0] + '_' if me[0] else '') + 's%s_dat' % me[1] or plain_stem(b) in (stem, stem + '_dat'):
            return b
    for b in bins:
        if me and re.search(r'(^|_)s%s_dat$' % re.escape(me[1]), plain_stem(b)):
            return b
    return bins[0] if alone and len(bins) == 1 else None


def lonely(names):
    """the .tpr files among names that have no .cat"""
    cats = {Path(n).stem.lower() for n in names if n.lower().endswith('.cat')}
    return [n for n in names if n.lower().endswith('.tpr') and Path(n).stem.lower() not in cats]


def loose_files(names):
    """{path: bytes} of the files the user chose, with what belongs to them in the same folder: a costume's other
    half, a stage's other half and the settings of a stage"""
    names = [str(n) for n in names if Path(n).suffix.lower() in FILES]
    out = {n: Path(n).read_bytes() for n in names}

    def take(p):
        if p.is_file() and not any(Path(k) == p for k in out):
            out[str(p)] = p.read_bytes()
    for n in names:
        p = Path(n)
        ext = p.suffix.lower()
        if ext in ('.tpr', '.cat'):
            take(p.with_suffix('.cat' if ext == '.tpr' else '.tpr'))
        if ext not in ('.tpr', '.bin') or ext == '.tpr' and p.with_suffix('.cat').is_file():
            continue
        here = [q.name for q in p.parent.iterdir() if q.suffix.lower() in ('.tpr', '.cat', '.bin') and q.is_file()]
        bins, tprs = [], lonely(here)
        for q in here:
            if q.lower().endswith('.bin') and (p.parent / q).stat().st_size < 1 << 25 and is_dat((p.parent / q).read_bytes()):
                bins.append(q)
        if ext == '.tpr':
            mine = dat_of(p.name, bins, len(tprs) == 1)
        else:
            mine = next((t for t in tprs if p.name in bins and dat_of(t, bins, len(tprs) == 1) == p.name), None)
        if mine:
            take(p.parent / mine)
    # the settings of a stage: the file Blender writes beside it, or its entry in the doa4lr.ini of that folder
    for n in [n for n in out if n.lower().endswith('.tpr')]:
        p = Path(n)
        q = p.with_name(p.stem + '.doa4lr.ini')
        if q.is_file():
            take(q)
        elif p.with_name(INI).is_file() and not p.with_suffix('.cat').is_file():
            mine = [(s, keys) for s, keys in stage_settings({INI: p.with_name(INI).read_bytes()}) if (dict(keys).get('tpr') or '').lower() == p.name.lower()]
            if mine:
                out[str(p.with_name(p.stem + '.entry.ini'))] = '\n'.join(
                    '\n'.join(['[%s]' % s] + ['%s = %s' % kv for kv in keys]) for s, keys in mine[:1]).encode('latin-1', 'replace')
    for n in [n for n in out if n.lower().endswith('.ini')]:
        for _, keys in stage_settings({n: out[n]}):
            for k, v in keys:
                if k in ('tpr', 'dat', 'card', 'image') and v:
                    take(Path(n).with_name(Path(v).name))
                elif k == 'water' and len(v.split()) > 1:
                    take(Path(n).with_name(Path(v.split()[1]).name))
    return out


def plan(files, title='', spare=None):
    """what an archive holds: (costumes, stages, notes). spare: gets the heads that no costume is sure to own. A costume: dict(char, stem, tpr, cat, parts);
    char None when the file name does not say it; parts: the head models that come with it"""
    low = {k.replace('\\', '/'): v for k, v in files.items()}
    notes, parts, costumes, stages = [], {}, [], []

    def at(folder, name):
        return next(k for k in low if str(Path(k).parent) == folder and Path(k).name == name)
    told, by_name = stage_settings(low), {}
    for k, v in low.items():
        by_name.setdefault(Path(k).name.lower(), v)
    taken = set()
    for name, keys in told:                         # stages with their settings beside them (Blender's .doa4lr.ini)
        d = dict(keys)
        code = d['stage'].upper()
        tpr, dat = by_name.get((d.get('tpr') or '?').lower()), by_name.get((d.get('dat') or '?').lower())
        card, image = by_name.get((d.get('card') or '?').lower()), by_name.get((d.get('image') or '?').lower())
        if not d.get('tpr') and not d.get('dat') and code in G.STAGE_NUMBER and (card or image):
            stages.append(dict(code=code, tpr=None, dat=None, name=name, keys=keys, card=card, image=image))    # a stage of the disc with a new name
            continue
        if tpr is None or dat is None or code not in tuple(G.STAGES) + G.FREE_STAGES:
            if d.get('tpr') or d.get('dat'):
                notes.append('%s was skipped: %s is not with it' % (name, d.get('dat' if tpr is not None else 'tpr')))
            continue
        taken |= {d['tpr'].lower(), d['dat'].lower()}
        stages.append(dict(code=code, tpr=tpr, dat=dat, name=name, keys=keys, card=card, image=image,
                           water=by_name.get(((d.get('water') or '').split() + ['?', '?'])[1].lower())))
    # stages without settings: a .tpr that has no .cat, and its s.._dat.bin
    folders = {}
    for k in low:
        if k.lower().endswith(('.tpr', '.cat', '.bin')) and Path(k).name.lower() not in taken:
            folders.setdefault(str(Path(k).parent), []).append(Path(k).name)
    lone = [(d, t) for d, ns in folders.items() for t in lonely(ns)]
    bins = {d: [n for n in ns if n.lower().endswith('.bin') and is_dat(low[at(d, n)])] for d, ns in folders.items()}
    every, skip, used = [(d, n) for d, ns in bins.items() for n in ns], set(), set()
    for d, t in lone:
        b = low[at(d, t)]
        mine = dat_of(t, bins[d], len(lonely(folders[d])) == 1)
        mine = (d, mine) if mine else next(((e, n) for e, n in every if dat_of(t, [n], len(lone) == len(every) == 1)), None)
        who = stage_name(t) or (mine and stage_name(mine[1]))
        code = who[1].upper() if who else ''
        if not mine and not who:
            continue                                # a costume's half: told below
        skip.add((d, Path(t).stem.lower()))
        if b[:4] != b'XPR2':
            notes.append('%s was skipped: it is not a DOA4 model' % t)
        elif not mine and code not in G.STAGE_NUMBER:
            notes.append('%s was skipped: a stage has two files, and the s%s_dat.bin file is not with it' % (t, who[1]))
        else:
            used.add(mine)
            stages.append(dict(code=code if code in G.STAGE_NUMBER or code in G.FREE_STAGES else 'NEW', tpr=b, dat=low[at(*mine)] if mine else None,
                               name=re.sub(r'^stage_', '', Path(t).stem, flags=re.I), card=by_name.get(Path(t).stem.lower() + '.dsc')))
    for d, n in every:
        if (d, n) not in used:
            notes.append('%s was skipped: a stage has two files, and its .tpr file is not with it' % n)
    for (folder, stem), f in sorted(pairs_of(files).items()):
        if stem + '.tpr' in taken or (folder, stem) in skip:
            continue
        if 'tpr' in f and 'cat' not in f:
            notes.append('%s.tpr was skipped: a costume also needs its .cat file, and a stage also needs its s.._dat.bin file' % stem)
            continue
        if 'tpr' not in f or 'cat' not in f:
            notes.append('%s.%s was skipped: its .%s file is missing' % (stem, 'tpr' if 'tpr' in f else 'cat', 'cat' if 'tpr' in f else 'tpr'))
            continue
        if f['tpr'][:4] != b'XPR2':
            notes.append('%s.tpr was skipped: it is not a DOA4 model' % stem)
            continue
        if stem in {x.lower() for x in G.DISC_PARTS} or is_head(f['cat']):
            parts.setdefault(folder, []).append((stem, f))
            continue
        costumes.append(dict(char=costume_char(stem, folder, title), stem=stem, tpr=f['tpr'], cat=f['cat'], folder=folder, parts=[]))
    for folder, ps in parts.items():
        for stem, f in ps:
            cid = head_char(stem)               # a head can have any name: what it says only counts with a costume of that fighter
            owners = near([c for c in costumes if c['char'] == cid] if cid is not None and cid in {c['char'] for c in costumes} else costumes, folder)
            if len({c['char'] for c in owners}) > 1:
                owners = []
            for c in owners:
                c['parts'].append((stem, f))
            if not owners:
                if spare is not None and costumes:
                    spare.append((stem, f))
                    notes.append('%s is a head. To use it, choose a costume and press HEADS' % stem)
                else:
                    notes.append('%s was skipped: it is a head, and there is no costume with it' % stem)
    stages.sort(key=lambda s: dict(s.get('keys', ())).get('select') == '0')      # a stage below comes after
    return costumes, stages, notes


def add_costume(lib, char, models):
    """a costume from [(name, .tpr, .cat)]: the costume, then its hairstyles. -> its section name"""
    before, names = {p.name for p in lib.folder.iterdir()}, []
    try:
        for stem, tpr, cat in models:
            names.append([lib.put_file(loose_name(stem) + ext, d) for ext, d in (('.tpr', tpr), ('.cat', cat))])
        keys = [('char', str(char)), ('tpr', names[0][0]), ('cat', names[0][1])]
        if names[1:]:
            keys.append(('hair', ', '.join('/'.join(x) for x in names[1:])))
        return lib.edit(lambda ini: ini.add(loose_name(models[0][0]), keys))
    except Exception:
        for p in list(lib.folder.iterdir()):
            if p.name not in before and p.suffix in ('.tpr', '.cat'):
                p.unlink(missing_ok=True)
        raise


def install(lib, files, title, source=None, char=None, ask=None):
    """puts an archive's costumes and stages in the mods folder and the manifest.
    Returns (section names, notes); the costumes that came without a head and have more than one to choose
    from go to the list `ask`"""
    spare = []
    costumes, stages, notes = plan(files, title, spare)
    for c in costumes:
        if c['char'] is None:
            c['char'] = char
    notes += ['%s: choose the fighter first, the file name does not say whose costume it is' % c['stem'] for c in costumes if c['char'] is None]
    costumes = [c for c in costumes if c['char'] is not None]
    if not costumes and not stages:
        raise ValueError(notes[0] if notes else 'there is no costume (.tpr and .cat) and no stage (.tpr and s.._dat.bin) in it')
    written = []
    # without a title (loose files) the names stay, but not one of the game's: a kas06.tpr in the
    # mods folder would also be what `model = kas06` means
    pre = slug(title) + '_' if title else ''
    before = {p.name for p in lib.folder.iterdir()}

    def name_of(stem):
        return pre + stem if pre else loose_name(stem)

    def put(want, data):
        n = lib.put_file(want, data)
        if n not in before and n not in written:
            written.append(n)
        return n
    secs, bare = [], []
    try:
        for c in costumes:
            keys = [('char', str(c['char'])), ('tpr', put(name_of(c['stem']) + '.tpr', c['tpr'])),
                    ('cat', put(name_of(c['stem']) + '.cat', c['cat']))]
            if c['parts'] and c['char'] not in G.HAIR:
                notes.append('%s: %s cannot use separate heads, so the head was not added' % (c['stem'], G.CHARS[c['char']][0]))
            elif c['parts']:
                keys.append(('hair', ', '.join('%s/%s' % (put(name_of(s) + '.tpr', f['tpr']), put(name_of(s) + '.cat', f['cat']))
                                               for s, f in c['parts'])))
            else:
                if not own_head(c['cat']) and c['char'] in G.HAIR:
                    bare.append(len(secs))
                keys += lib.hair_keys(default_hair(c['stem'], c['cat'], c['char']))
            secs.append((name_of(c['stem']), keys))
        renamed = {}
        for s in stages:
            if 'keys' in s:
                new, keys = s['code'] == 'NEW', dict(s['keys'])
                stem = pre + Path(keys['tpr'] if s['tpr'] else 'stage_' + s['name']).stem
                old = {'tpr': put(stem + '.tpr', s['tpr']), 'dat': put(pre + Path(keys['dat']).stem + '.bin', s['dat'])} if s['tpr'] else {}
                if s.get('water'):
                    w = keys['water'].split()
                    old['water'] = ' '.join([w[0], put(pre + w[1], s['water'])] + w[2:])
                own = [(k, old.get(k, v)) for k, v in s['keys'] if k not in ('card', 'image')]
                if new or s['card'] or s['image']:
                    title_ = keys.get('name') or s['name'].replace('_', ' ')
                    card = s['card']
                    if card is None or len(card) != stagecard.SIZE:
                        card = stagecard.make(card_picture(s['image']) if s['image'] else None, title_)
                    own.insert(1, ('card', put(stem + '.dsc', card)))
                renamed[len(secs)] = s['name'].lower()
                secs.append((pre + s['name'], own))
                continue
            code = s['code']
            if s['dat'] is None:            # a repainted stage of the game: the other half is the game's own
                own = lib.game_stage(code), lib.game_stage(code, True)
                if not all(own) or [x[:2] for x in meshes(own[0].read_bytes())] != [x[:2] for x in meshes(s['tpr'])]:
                    notes.append('stage_%s was skipped: a stage has two files, and the s%s_dat.bin file is not with it' % (code, code))
                    continue
                s['dat'] = own[1].read_bytes()
                notes.append("%s came without its s%s_dat.bin file, so the game's own one is used" % (Path(s['name']).name, code))
            tag = code if code != 'NEW' else re.sub(r'[^A-Za-z0-9]+', '_', s['name']).strip('_') or 'new'
            keys = [('stage', code), ('tpr', put(pre + 'stage_%s.tpr' % tag, s['tpr'])), ('dat', put(pre + 's%s_dat.bin' % tag, s['dat']))]
            if code == 'NEW':
                title_ = tag.replace('_', ' ')
                keys[1:1] = [('name', title_), ('card', put(pre + 'stage_%s.dsc' % tag, stagecard.make(None, title_)))]
                notes.append('%s has no settings file (.doa4lr.ini), so its floor is flat and has no walls. Export it again from Blender to get one' % title_)
            else:
                notes.append('%s: this stage may need extra settings (count =, collision =). Look on its download page' % code)
            if s.get('card') and len(s['card']) == stagecard.SIZE:
                keys = [x for x in keys if x[0] != 'card'] + [('card', put(pre + 'stage_%s.dsc' % tag, s['card']))]
            secs.append((pre + 'stage_' + tag.lower(), keys))
        if not secs:
            raise ValueError(notes[0])
        for stem, f in spare:
            put(name_of(stem) + '.tpr', f['tpr']), put(name_of(stem) + '.cat', f['cat'])

        def add(ini):
            names = [ini.add(n, k) for n, k in secs]
            now = {old: names[i] for i, old in renamed.items()}
            for i in renamed:                       # the stage below has a new section name too
                low_ = dict(secs[i][1]).get('below', '').lower()
                if low_ in now:
                    ini.set(names[i], 'below', now[low_])
            return names
        added = lib.edit(add)
    except Exception:
        for n in written:
            (lib.folder / n).unlink(missing_ok=True)
        raise
    if ask is not None:
        ask += [added[i] for i in bare if len(lib.heads(int(lib.ini.find(added[i]).get('char')))) > 1]
    if source:
        rec = lib.record()
        rec[str(source['id'])] = dict(source, sections=added, files=written)
        lib.write_record(rec)
    return added, notes
