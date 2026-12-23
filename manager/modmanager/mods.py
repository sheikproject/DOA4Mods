"""The DOA4Mods folder: doa4lr.ini, the model files it names, checks with the plugin's own rules,
and installing downloaded mods."""
import json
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
import sevenzip
import shine
from ini import Ini, parse_floats

INI = 'doa4lr.ini'
RECORD = 'doa4_mod_manager.json'   # in the mods folder: what was installed from where
COSTUME_KEYS = set('char tpr cat model extra extra_tpr extra_cat hair alpha_look alpha_tint alpha_aura alpha_refract material'.split())
STAGE_KEYS = set('stage picture tag variant story hel_event dat collision collision2 count grid fence water debris move'.split())
ALPHA_KEYS = ('alpha_tint', 'alpha_aura', 'alpha_refract', 'alpha_look')
SPECIAL = ('options', 'bgm', 'song_names')
HAIR_MAX, HAIR_TEXT = 16, 255   # heads of one costume, characters of its hair = line (doa4mods.c)
FATX_NAME = 42   # the longest file name the console's disk takes

DEFAULT_INI = '''; doa4mods manifest
[options]
hidden_costumes = 1
tag_all_stages  = 1
keep_debris     = 0
alpha_select    = 1
trace           = 0
'''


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
        p = self.folder / name.replace('\\', '/')
        return p if p.is_file() else None

    def part(self, part, ext):
        """a costume part by its game name, like the plugin's ResolvePart: (path or None, where)"""
        for n in (part + ext, part + '/' + part + ext):
            p = self.mod_file(n)
            if p:
                return p, 'mod'
        if self.game:
            p = self.game.part(part, ext)
            if p and p.stat().st_size > 2048:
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
        for cat in sorted(self.folder.glob('*.cat')):
            who = head_char(cat.stem)
            if (who == char or (who is None and users.get(cat.name.lower(), {str(char)}) >= {str(char)})) and \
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
        """{'tpr','cat','tpr2','cat2': (path or None, 'mod' | 'game' | 'missing')} of a costume"""
        out = {}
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

    # -- what is what
    @staticmethod
    def is_stage(s):
        return s.get('stage') is not None

    def costumes(self):
        return [s for s in self.ini.sections() if not self.is_stage(s) and s.name.lower() not in SPECIAL]

    def stages(self):
        return [s for s in self.ini.sections() if self.is_stage(s)]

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
        return self.save_models(s, {k: (v, None) for k, v in data.items()}, hair, want)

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

    def used_files(self, skip=None):
        """mods-folder files any section (off ones too) names, lower case"""
        out = set()
        for s in self.ini.sections():
            if s.name == skip:
                continue
            for k, v, _ in s.keys:
                if k in ('tpr', 'cat', 'dat', 'extra_tpr', 'extra_cat'):
                    out.add(v.lower())
                elif k == 'water' and len(v.split()) > 1:
                    out.add(v.split()[1].lower())
                elif k in ('hair', 'extra', 'model'):
                    for x in re.split(r'[,/]', v):
                        x = x.strip().lower()
                        out |= {x} if '.' in x else {x + '.tpr', x + '.cat'}
        return out

    def own_files(self, s):
        """the files only this section uses"""
        mine = set()
        for k in ('tpr', 'cat', 'dat', 'extra_tpr', 'extra_cat'):
            if s.get(k):
                mine.add(s.get(k))
        if s.get('model'):
            mine |= {s.get('model') + '.tpr', s.get('model') + '.cat'}
        for a, b in self.hair_items(s):
            mine |= {a if '.' in a else a + '.tpr', b if '.' in b else b + '.cat'}
        if s.get('water') and len(s.get('water').split()) > 1:
            mine.add(s.get('water').split()[1])
        rest = self.used_files(s.name)
        return sorted(n for n in mine if n.lower() not in rest and self.mod_file(n))

    def remove(self, name, files=()):
        """takes the section out; its files leave the mods folder, for the Recycle Bin"""
        self.edit(lambda ini: ini.remove(name))
        self.discard(files)

    def discard(self, files):
        ps = [p for n in files for p in (self.mod_file(n), self.mod_file('_original/' + n)) if p]
        if ps and not trash(ps):
            raise ValueError('these files could not be deleted, close any program that uses them: ' + ', '.join(p.name for p in ps if p.exists()))

    # -- checks (doa4mods.c: ParseManifest, AddCostume, AddStage)
    def check(self):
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
        if own:
            for k in ('tpr', 'dat'):
                if not s.get(k):
                    yield 'stop', 'it needs both a tpr and a dat file'
                elif not self.mod_file(s.get(k)):
                    yield 'stop', 'the file %s is not in the mods folder' % s.get(k)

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
                size[side] = (p.stat().st_size + 2047) & ~2047 if p else 0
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


# ---------------------------------------------------------------- archives

def read_archive(path):
    """{path in the archive: bytes}, only file kinds the mods folder can use"""
    want = ('.tpr', '.cat', '.bin')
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


def plan(files):
    """what an archive holds: (costumes, stages, notes). A costume: dict(char, stem, tpr, cat, parts);
    char None when the file name does not say it; parts: the head models that come with it"""
    low = {k.replace('\\', '/'): v for k, v in files.items()}
    notes, parts, costumes, stages = [], {}, [], []
    for (folder, stem), f in sorted(pairs_of(files).items()):
        m = re.match(r'stage_([a-z0-9]+)$', stem)
        if m:
            code = m.group(1).upper()
            dat = next((v for k, v in low.items() if Path(k).name.lower() == 's%s_dat.bin' % code.lower()), None)
            if dat is None or 'tpr' not in f:
                notes.append('%s: this stage needs the file s%s_dat.bin' % (stem, code))
            elif code in G.STAGES or code in G.FREE_STAGES:
                stages.append(dict(code=code, tpr=f['tpr'], dat=dat))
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
        costumes.append(dict(char=G.PREFIX.get(stem[:3]), stem=stem, tpr=f['tpr'], cat=f['cat'], folder=folder, parts=[]))
    for folder, ps in parts.items():
        for stem, f in ps:
            cid = head_char(stem)
            if cid is None and len({c['char'] for c in costumes}) == 1:
                cid = costumes[0]['char']
            owners = [c for c in costumes if c['char'] == cid and c['folder'] == folder] or \
                [c for c in costumes if c['char'] == cid]
            for c in owners:
                c['parts'].append((stem, f))
            if not owners:
                notes.append('%s was skipped: it is a head, and no costume uses it' % stem)
    return costumes, stages, notes


def install(lib, files, title, source=None, char=None, ask=None):
    """puts an archive's costumes and stages in the mods folder and the manifest.
    Returns (section names, notes); the costumes that came without a head and have more than one to choose
    from go to the list `ask`"""
    costumes, stages, notes = plan(files)
    for c in costumes:
        if c['char'] is None:
            c['char'] = char
    notes += ['%s: choose the fighter first, the file name does not say whose costume it is' % c['stem'] for c in costumes if c['char'] is None]
    costumes = [c for c in costumes if c['char'] is not None]
    if not costumes and not stages:
        raise ValueError(notes[0] if notes else 'no DOA4 costume was found in it (.tpr and .cat files)')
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
        for s in stages:
            secs.append((pre + 'stage_' + s['code'].lower(), [
                ('stage', s['code']), ('tpr', put(pre + 'stage_%s.tpr' % s['code'], s['tpr'])),
                ('dat', put(pre + 's%s_dat.bin' % s['code'], s['dat']))]))
            notes.append('%s: this stage may need extra settings (count =, collision =). Look on its download page' % s['code'])
        added = lib.edit(lambda ini: [ini.add(n, k) for n, k in secs])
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
