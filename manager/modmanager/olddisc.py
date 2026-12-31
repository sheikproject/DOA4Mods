"""Finds the costumes of Dead or Alive 1 Ultimate, 2 Ultimate, 3 and 2 Hard*Core in an .iso, in a game folder or in
single files."""
import os
import re
import struct
from pathlib import Path

import numpy as np

import doa1
import doa1_stage
import doa2hc
import doaimport as D
import gamedata as G

# characters of the old games that nobody can play, called by their file names: the fighter who is built most like them
PEOPLE = {'lor': 7, 'mam': 7, 'yti': 7, 'wba': 9, 'chi': 6, 'rai': 2, 'tra': 13}
NPC = 'Other characters'
DOA1, DOA2, DOA3, DOAH = 'DOA1 Ultimate', 'DOA2 Ultimate', 'DOA3', 'DOA2 Hard*Core'
GAMES = DOA1, DOA2, DOA3, DOAH
STEM = {DOA1: 'doa1_', DOA2: 'doa2_', DOA3: 'doa3_', DOAH: 'doahc_'}
# whose costumes the old names are, by DOA4's number of the fighter
WHO = {DOA1: dict(zac=0, tin=1, jan=2, ryu=4, kas=5, gen=6, lei=12, sam=24),
       DOA2: dict(zac=0, tin=1, jan=2, ein=3, ryu=4, kas=5, gen=6, hel=7, leo=8, bas=9, lei=12, aya=13, tng=17, kor=21, bay=24),
       DOA3: dict(zac=0, tin=1, jan=2, kte=3, ryu=4, kas=5, gen=6, hik=7, bay=8, bas=9, nin=11, lei=12, aya=13, sui=19, gok=20, kor=21, sam=24, bni=4),
       DOAH: dict(zac=0, tin=1, jan=2, kte=3, ryu=4, kas=5, gen=6, hik=7, bay=8, bas=9, lei=12, aya=13, tng=17, sam=24)}
for g, who in (DOA1, ('rai', 'tra')), (DOA2, ('lor', 'mam', 'yti', 'wba')), (DOA3, ('chi',)), (DOAH, ('lor', 'mam', 'yti', 'wba')):
    WHO[g].update({p: PEOPLE[p] for p in who})
EXTRA = {'bni': 'Omega'} if G.TESTING else {}        # a fighter DOA4 does not have: he takes the place of the one above, in the Extras window of character select
SECTOR = 2048
IMAGES = '.iso', '.xiso'
HARD = '.psp', '.tgs', '.apv', '.dat'       # the four files of a costume of Hard*Core
ROM = 'slps_250.26', 'rom_00.bin'               # its program, and the file that everything else is in


# Hard*Core has a costume of its own for every hairstyle of Kasumi: these wear the same clothes, the first with the braid, the
# second with the ponytail. The rest has the ponytail and gets the braid of kas00
HAIRS = {'kas00': ('kas07',), 'kas01': ('kas11',), 'kas03': ('kas12',), 'kas06': ('kas13',)}
HAIR_NAMES = {'kas00': 'doahc_braid_kasAA', 'kas04': 'doahc_long_kasAA'}


class Span:
    """a file, or a file inside an .iso"""

    def __init__(self, path, at=0, size=None):
        self.path, self.at = Path(path), at
        self.size = Path(path).stat().st_size - at if size is None else size

    def read(self, at=0, n=None):
        n = self.size - at if n is None else min(n, self.size - at)
        if at < 0 or n <= 0:
            return b''
        with open(self.path, 'rb') as f:
            f.seek(self.at + at)
            return f.read(n)

    def part(self, at, n):
        if at + n > self.size:
            raise ValueError('%s is incomplete' % self.path.name)
        return Span(self.path, self.at + at, n)


def disc(path):
    """{path in lower case: Span} of an Xbox .iso"""
    whole = Span(path)
    for base in (0, 0x18300000, 0x0FD90000, 0x02080000, 0x89D80000):
        head = whole.read(base + 32 * SECTOR, 28)
        if head[:20] == b'MICROSOFT*XBOX*MEDIA':
            break
    else:
        raise ValueError('%s is not an Xbox game disc' % Path(path).name)
    out, todo, seen = {}, [('', *struct.unpack('<2I', head[20:28]))], set()
    while todo:
        folder, sector, size = todo.pop()
        if (sector, size) in seen or size > 1 << 24:
            continue
        seen.add((sector, size))
        d, at = whole.read(base + sector * SECTOR, size), 0
        while at + 14 <= len(d):
            left, right, start, n, kind, length = struct.unpack_from('<2H2I2B', d, at)
            if left == 0xFFFF:                  # the rest of the sector is empty
                at = (at // SECTOR + 1) * SECTOR
                continue
            name = folder + d[at + 14:at + 14 + length].decode('latin-1').lower()
            if kind & 0x10:
                todo.append((name + '/', start, n))
            elif base + start * SECTOR + n <= whole.size:
                out[name] = whole.part(base + start * SECTOR, n)
            at += 14 + length + 3 & ~3
    return out


def disc2(path):
    """{name in lower case: Span} of the files of a PlayStation 2 .iso that are not in a folder"""
    whole = Span(path)
    head = whole.read(16 * SECTOR, 190)
    if head[1:6] != b'CD001':
        return {}
    start, size = struct.unpack_from('<I4xI', head, 158)
    d, at, out = whole.read(start * SECTOR, size), 0, {}
    while at + 34 <= len(d):
        if not d[at]:                           # the rest of the sector is empty
            at = (at // SECTOR + 1) * SECTOR
            continue
        start, size = struct.unpack_from('<I4xI', d, at + 2)
        if not d[at + 25] & 2 and start * SECTOR + size <= whole.size:
            out[d[at + 33:at + 33 + d[at + 32]].decode('latin-1').lower().split(';')[0]] = whole.part(start * SECTOR, size)
        at += d[at]
    return out


def inside_rom(program, rom):
    """{path in lower case: Span} of the costumes in rom_00.bin. Their names and places are only in the program"""
    d, base, names, places, out = program.read(), 0x1FF000, 0x30C6CC, 0x30FC98, {}
    for i in range(1722):
        if len(d) < places + 8 * i + 8:
            break
        v, (at, size) = struct.unpack_from('<I', d, names + 8 * i)[0] - base, struct.unpack_from('<2I', d, places + 8 * i)
        n = d[v:v + 80].split(b'\0')[0].decode('latin-1').lower() if 0 < v < len(d) else ''
        if n.startswith('host0:dat/char/') and at + size <= rom.size:
            out[n[6:]] = rom.part(at, size)
    return out


def folder_files(folder):
    """{path in lower case: Span}, four folders deep at most"""
    folder, out = Path(folder), {}
    for top, dirs, names in os.walk(folder):
        if len(Path(top).relative_to(folder).parts) >= 4:
            dirs.clear()
        for n in names:
            if Path(n).suffix.lower() in ('.afs', '.xbe', '.xpr', '.cat') + HARD + IMAGES or n.lower() in ROM or n.lower()[:-4] in doa1_stage.STAGES:
                p = Path(top) / n
                out[p.relative_to(folder).as_posix().lower()] = Span(p)
    return out


def entries(span):
    """[(name or '', Span)] of an .afs"""
    head = span.read(0, 8)
    n = struct.unpack('<4xI', head)[0] if len(head) == 8 and head[:4] == b'AFS\0' else 0
    if not 0 < n < 100000:
        return []
    t = span.read(8, 8 * n + 8)
    if len(t) < 8 * n + 8:
        return []
    t = struct.unpack('<%dI' % (2 * n + 2), t)
    d = span.read(t[-2], 48 * n) if t[-2] else b''          # (the size given for this list can be wrong)
    names = [d[48 * k:48 * k + 32].split(b'\0')[0].decode('latin-1').lower() for k in range(n)]
    return [(names[k], span.part(t[2 * k], t[2 * k + 1]) if t[2 * k] + t[2 * k + 1] <= span.size else None) for k in range(n)]


def names_in(xbe, files):
    """the names of an .afs that has none: DOA3's program lists them, in the order of the files"""
    d = xbe.read()
    if d[:4] != b'XBEH':
        return None
    base, count, table = struct.unpack_from('<I', d, 0x104)[0], *struct.unpack_from('<2I', d, 0x11C)
    parts = [struct.unpack_from('<4I', d, table - base + 56 * i + 4) for i in range(count)]     # address, size, place in the file, size
    n, isx = len(files), None

    def text(va):
        for a, _, at, size in parts:
            if a <= va < a + size:
                s = d[at + va - a:at + va - a + 128].split(b'\0')[0]
                return s.decode('latin-1').lower() if s.isascii() else ''
        return ''
    for a, _, at, size in parts:
        w = np.frombuffer(d, '<u4', size // 4, at)
        ok = np.zeros(len(w), bool)
        for b, _, _, z in parts:
            ok |= (w >= b) & (w < b + z)
        edge = np.flatnonzero(np.diff(np.r_[False, ok, False].astype(np.int8)))
        for i, j in zip(edge[::2], edge[1::2]):
            if j - i < n * 3 // 4:
                continue
            said = [text(int(v)).replace('\\', '/').rsplit('/', 1)[-1] for v in w[i:j]]
            if isx is None:
                isx = [None if s is None or s.size < 64 else s.read(0, 4) == b'XPR0' for s in files]
            for k in range(max(1, len(said) - n + 9)):
                q = [(s.endswith('.xpr'), x) for s, x in zip(said[k:], isx) if x is not None]
                if sum(s == x for s, x in q) > .97 * len(q) and any(s for s, _ in q):
                    return (said[k:k + n] + [''] * n)[:n]
    return None


class Hard:
    """two of the four files of a costume of Hard*Core as one, for doaimport"""

    def __init__(self, name, spans, which):
        self.name, self.spans, self.which = name, spans, which

    def read(self):
        return doa2hc.pack(self.name, *[s.read() for s in self.spans])[self.which]


class Skeleton:
    """what stands in for the .cat of a costume of DOA1 Ultimate, which has none: its part of the game's program"""
    size = 1 << 12

    def __init__(self, program, name):
        self.program, self.name = program, name

    def read(self):
        return self.program.pack(self.name)


def first_game(files, paths):
    """{name: (.xpr, Skeleton)} of the costumes of DOA1 Ultimate"""
    mine = {Path(k).stem: s for k, s in files.items() if re.fullmatch(r'[a-z]{3}\d\d\.xpr', Path(k).name) and Path(k).stem[:3] in doa1.WHO and k[:-4] + '.cat' not in files}
    if not mine:
        return {}
    for s in programs(files, paths):
        if doa1.is_program(s):
            program = doa1.Program(s.read())
            return {n: (x, Skeleton(program, n)) for n, x in mine.items() if program.pack(n)}
    return {}


def programs(files, paths):
    programs = [s for k, s in files.items() if k.endswith('.xbe')]
    for p in map(Path, paths):              # only the folder with the models was chosen: the program is above it
        if p.suffix.lower() not in IMAGES:
            for up in list(p.resolve().parents)[:3]:
                try:
                    programs += [Span(q) for q in up.iterdir() if q.suffix.lower() == '.xbe']
                except OSError:
                    pass
    return programs


def stages(paths):
    """[Found] the stages of DOA1 Ultimate in folders and .isos"""
    for p in map(Path, paths):
        files = {}
        if p.is_dir():
            files = folder_files(p)
            if not any(k.endswith('.xpr') for k in files):          # a folder with the .iso in it
                for k, s in list(files.items()):
                    if k.endswith(IMAGES[0]):
                        files.update(disc(s.path) if not disc2(s.path) else {})
        elif p.suffix.lower() in IMAGES and not disc2(p):
            files = disc(p)
        if any(Path(k).stem in doa1_stage.STAGES for k in files):
            found = doa1_stage.stages(files, programs(files, [p]))
            if found:
                return found
    return []


class Costume:
    def __init__(self, game, name, xpr, cat):
        self.game, self.name, self.xpr, self.cat = game, name, xpr, cat
        self.char = WHO[game].get(name[:3])
        self.npc = name[:3] in PEOPLE
        self.others = []        # the same costume with other hairstyles

    @property
    def key(self):
        return self.game, self.name

    @property
    def fighter(self):
        """whose list it is in: the number of a DOA4 fighter, or the name of one DOA4 does not have"""
        return NPC if self.npc else EXTRA.get(self.name[:3]) or self.char

    @property
    def title(self):
        if self.npc:
            return self.name
        n, who = re.search(r'\d+', self.name), EXTRA.get(self.name[:3]) or G.CHARS[self.char][0]
        if re.fullmatch(r'[a-z]{3}a\d', self.name):
            return '%s, bonus costume %d' % (who, int(n[0]) + 1)
        return '%s %s' % (who, int(n[0]) + 1 if n else self.name)

    @property
    def stem(self):
        """the name of its files in the mods folder"""
        n = re.search(r'(?<=^...)a\d$|\d+[a-z]?$', self.name)
        if n and self.name[:3] in EXTRA:        # the plugin knows these fighters by this name
            return 'extra_%s%s' % (EXTRA[self.name[:3]].lower(), n[0])
        return STEM[self.game] + (G.CHARS[self.char][1] + n[0] if n and self.char is not None and not self.npc else self.name)

    def convert(self, char=None, note=None, only=None):
        """-> (.tpr, .cat) for DOA4"""
        if self.game == DOAH and self.name in doa2hc.TABLES.HEADS and only != 'head':
            raise ValueError('only the hairstyle of %s is used' % self.name)
        return self._safe(lambda prefix: D.convert(self.xpr.read(), self.cat.read(), prefix, self.char if char is None else char, note, only))

    def _safe(self, go):
        try:
            return go(self.name[:3] if self.char is not None else '')
        except D.ImportFailed:
            raise
        except (ValueError, IndexError, KeyError, struct.error, ZeroDivisionError) as e:
            raise ValueError('this costume is damaged, or it is not from DOA1 Ultimate, DOA2 Ultimate, DOA3 or DOA2 Hard*Core (%s)' % e)

    def head(self):
        """the same hairstyle is used by several costumes"""
        self.done = self.done or self.convert(only='head')
        return self.done

    done = None

    def files(self):
        """-> [(name, .tpr, .cat)]: the costume, then its hairstyles when it has more than one"""
        if self.game == DOAH and self.others:
            return [(self.stem, *self.convert(only='body'))] + [(HAIR_NAMES.get(c.name) or c.stem + '_kasAA', *c.head()) for c in [self] + self.others]

        def body(c):
            return c._safe(lambda prefix: D.body_of(c.xpr.read(), c.cat.read(), prefix))
        if self.others:
            neck, mine = body(self)
            for c in list(self.others):
                n, b = body(c)
                if n != neck or len(b & mine) < .7 * len(mine):
                    self.others.remove(c)       # a changed game: not the same costume after all
        if not self.others or self.char not in G.HAIR:
            return [(self.stem, *self.convert())]
        p = G.CHARS[self.char][1]
        return [(self.stem, *self.convert(only='body'))] + \
            [('%s_%s%sA' % (self.stem, p, chr(65 + i)), *c.convert(only='head')) for i, c in enumerate([self] + self.others)]


def same_body(game, name):
    """the first costume that has the same body: Kasumi and Lei Fang have theirs with several hairstyles"""
    m = re.fullmatch(r'(kas|lei)(\d\d)', name)
    if not m or game in (DOA1, DOAH):
        return name
    n = int(m[2])
    if game == DOA2:
        n %= 20
    elif m[1] == 'kas':
        n = {2: 0, 3: 0, 4: 1, 5: 1, 7: 6, 8: 6, 12: 11, 13: 11, 15: 14, 16: 14}.get(n, n)
    return '%s%02d' % (m[1], n)


def game_of(cat):
    """which game a .cat is from, None: neither"""
    d = cat.read()
    if d[:4] == b'CAT\0' or len(d) < 64:
        return None
    try:
        return DOA2 if struct.unpack_from('<I', D.plain(d))[0] == 0x20 else DOA3
    except (ValueError, IndexError, struct.error):
        return None


def costumes(paths):
    """[Costume] of folders, .isos and single files. Every folder and disc is read on its own: two games have files of the same name"""
    whole = [p for p in paths if Path(p).is_dir() or Path(p).suffix.lower() in IMAGES]
    single, out = [p for p in paths if p not in whole], {}
    for some in [[p] for p in whole] + [single] * bool(single or not whole):
        for c in read(some):
            out.setdefault(c.key, c)
    return in_order(out.values())


def in_order(costumes):
    order = {i: k for k, i in enumerate(sorted(G.CHARS, key=lambda i: G.CHARS[i][0]))}
    return sorted(costumes, key=lambda c: (c.game, 100 if c.npc else order.get(c.char, 99), len(c.name) == 5 and c.name[3] == 'a', c.name))


def read(paths):
    """[Costume] of an .iso, a game folder, or single files (.xpr with .cat, .afs, rom_00.bin, the four of Hard*Core)"""
    files, single = {}, False
    for p in map(Path, paths):
        if p.is_dir():
            files.update(folder_files(p))
        elif p.suffix.lower() in IMAGES:
            files.update(disc2(p) or disc(p))
        else:
            files[p.as_posix().lower()] = Span(p)
            single = True
            if p.suffix.lower() in ('.xpr', '.cat'):        # one of the two is enough
                other = p.with_suffix({'.xpr': '.cat', '.cat': '.xpr'}[p.suffix.lower()])
                if other.is_file():
                    files.setdefault(other.as_posix().lower(), Span(other))
            elif p.suffix.lower() in HARD:                      # one of the four is enough
                files.update({p.with_suffix(e).as_posix().lower(): Span(p.with_suffix(e)) for e in HARD if p.with_suffix(e).is_file()})
            elif p.suffix.lower() == '.afs':                # DOA3's names are in the program beside it
                files.update({q.as_posix().lower(): Span(q) for q in p.parent.iterdir() if q.suffix.lower() == '.xbe'})
    if not single and not any(k.endswith(('.afs', '.xpr', '.psp') + ROM) for k in files):     # a folder with the .iso in it
        for k, s in list(files.items()):
            if k.endswith(IMAGES):
                files.update(disc2(s.path) or disc(s.path))
    roms = {k: s for k, s in files.items() if Path(k).name == ROM[1]}
    for k, s in roms.items():
        program = files.get(k[:-len(ROM[1])] + ROM[0]) or next((Span(q) for q in s.path.parent.iterdir() if q.name.lower() == ROM[0]), None)
        if program is None:
            raise ValueError("SLPS_250.26 has to be in the same folder as rom_00.bin. The names of the costumes are in it")
        for n, q in inside_rom(program, s).items():
            files.setdefault(k[:-len(ROM[1])] + n, q)
    out, heads = {}, {}

    def add(name, xpr, cat, any_name=False, game=None):
        if xpr is None or cat is None or xpr.size < 256 or cat.size < 256:
            return
        game = game or game_of(cat)
        if game and (any_name or name[:3] in WHO[game]):
            out.setdefault((game, name), Costume(game, name, xpr, cat))
        return game
    for k, s in sorted(files.items()):
        if not k.endswith('.afs') or s.size < 1 << 20:
            continue
        have = entries(s)
        if have and not any(n for n, _ in have) and any(x is not None and x.read(0, 4) == b'XPR0' for _, x in have[-40:] + have[:200:10]):
            for x, xbe in sorted(files.items()):
                named = names_in(xbe, [q for _, q in have]) if x.endswith('.xbe') else None
                if named:
                    have = [(n, q) for n, (_, q) in zip(named, have)]
                    break
        by, game = dict(reversed(have)), None       # all costumes of an archive are from one game...
        for n in by:
            if re.fullmatch(r'[a-z]{3}\d\d[a-z]?\.xpr', n):
                game = add(n[:-4], by[n], by.get(n[:-4] + '.cat'), game=game) or game
            elif re.fullmatch(r'[a-z]{3}a\d\.xpr', n):     # ... but the bonus costumes on the disc of DOA2 Ultimate are DOA3's
                add(n[:-4], by[n], by.get(n[:-4] + '.cat'))
    for k, s in sorted(files.items()):
        if k.endswith('.xpr') and k[:-4] + '.cat' in files and s.size > 256:
            add(Path(k).stem, s, files[k[:-4] + '.cat'], single)
    for n, (x, s) in first_game(files, paths).items():
        add(n, x, s, game=DOA1)
    for k in sorted(files):
        four, name = [files.get(k[:-4] + e) for e in HARD], Path(k).stem
        if k.endswith('.psp') and name in doa2hc.KNOWN and name[:3] in WHO[DOAH] and all(q and q.size > (256, 256, 16, 256)[i] for i, q in enumerate(four)):
            (heads if name in doa2hc.TABLES.HEADS else out).setdefault((DOAH, name), Costume(DOAH, name, Hard(name, four, 0), Hard(name, four, 1)))
    if any(k[0] == DOAH for k in out):          # Kasumi's costumes get her braid, her ponytail and her long hair, like those of DOA3
        have = {n: c for (g, n), c in {**out, **heads}.items() if g == DOAH}
        for n, c in have.items():
            if n[:3] == 'kas' and (DOAH, n) in out:
                c.others = [have[x] for x in (*HAIRS.get(n, ('kas00',)), 'kas04') if x in have]
        for n, *_ in HAIRS.values():
            if n in have and any(have[n] in c.others for c in have.values() if c is not have[n]):
                out.pop((DOAH, n), None)
    if not out:
        if single and any(k.endswith(HARD) for k in files):
            raise ValueError('A costume of DOA2 Hard*Core has four files with the same name (.psp, .tgs, .apv, .dat) in the same folder. '
                             'Do not rename them, the name says which costume it is')
        if roms:
            raise ValueError('Only the Japanese version of DOA2 Hard*Core (SLPS_250.26) can be used')
        if any(re.search(r'(werone|wertwo)\.afs$', k) for k in files):
            raise ValueError('This is Dead or Alive Xtreme 2. Its costumes cannot be imported yet, only the ones of DOA1 Ultimate, DOA2 Ultimate, DOA3 and DOA2 Hard*Core')
        if single and any(k.endswith(('.xpr', '.cat')) for k in files):
            raise ValueError('A costume has two files with the same name, one .xpr and one .cat, in the same folder')
        raise ValueError('There is no costume of DOA1 Ultimate, DOA2 Ultimate, DOA3 or DOA2 Hard*Core in it')
    for k in list(out):             # hairstyles are not costumes of their own
        first = out.get((k[0], same_body(*k)))
        if first and first.key != k and first.char in G.HAIR:
            first.others.append(out.pop(k))
    return list(out.values())
