"""The costumes of the mods folder for the PC Recomp of DOA4 (Dwreckgg/doa4-online). It reads extra costumes from folders in its
user data folder, each with a list (docs/COSTUME_LIBRARY.md there): this writes one of those folders. Nothing else of the Recomp is touched."""
import hashlib
import json
import os
import re
import shutil
import stat
import tomllib
from pathlib import Path

import gamedata as G

EXE, NAME, MARK = 'dead_or_alive_4.exe', 'doa4mods', '# made by DOA4 Mod Manager'
SUMS = 'sums.json'
ROWS = 16               # heads of one costume
PARTS = ('winmm.dll', 'doa4mods.bin')     # doa4mods for the Recomp (tools/make_recomp.py): the first goes beside the program, the other in its folder "doa4mods"
HERE = Path(__file__).resolve().parent
# the room for a body that is worn with a separate head (the game's table at 82C5E800); the head gets the rest
SPLIT = {2: (0xF30000, 0x200000), 3: (0xB00000, 0x200000), 5: (0xA00000, 0x200000), 7: (0xFA0000, 0x200000), 10: (0xCB0000, 0x300000), 12: (0xC00000, 0x200000), 13: (0x900000, 0x200000), 14: (0xA00000, 0x200000), 15: (0xC00000, 0x200000), 20: (0xC40000, 0x200000), 21: (0xC00000, 0x200000)}


def is_recomp(folder):
    return (Path(folder) / EXE).is_file()


def setting(folder, key, other):
    """a folder from the Recomp's settings"""
    folder = Path(folder)
    try:
        own = tomllib.loads((folder / 'dead_or_alive_4.toml').read_text('utf-8-sig')).get(key)
    except (OSError, ValueError):
        own = None
    return folder / (own or other)          # (a full path stays as it is)


def user_folder(folder):
    """where the Recomp keeps its saves and costumes: "user" beside the program, or the folder set in its settings"""
    return setting(folder, 'doa4_user_data', 'user')


def place(folder):
    return user_folder(folder) / 'costumes' / NAME


def ours(p):
    try:
        with open(p / 'manifest.txt', encoding='utf-8') as f:
            return MARK in f.read(200)
    except OSError:
        return False


def clear(p):
    """a folder this program made is removed; a folder of somebody else never is"""
    if p.exists():
        if not ours(p) and any(p.iterdir()):
            raise ValueError('there is another folder called "%s" in the Recomp\'s costumes. Rename it first' % p.name)
        shutil.rmtree(p)


def fits(char, size):
    """why the Recomp cannot hold a costume of these sizes {'tpr', 'cat', 'tpr2', 'cat2'}; None: it can. '2' at the end: only the head is too big"""
    if 'tpr2' not in size:
        big = size['tpr'] > G.MODEL_BUFFER or size['cat'] > G.CAT_BUFFER
        return 'the model is too big' if big else None
    if char not in SPLIT:
        return 'this fighter cannot use separate heads'
    a, b = SPLIT[char]
    if size['tpr'] > a:
        return "the model is too big. With a separate head, the Recomp only has room for %.0f MB" % (a / 1048576)
    if size['cat'] > b:
        return 'the .cat file is too big to use with a separate head'
    if size['tpr2'] > G.MODEL_BUFFER - a or size['cat2'] > G.CAT_BUFFER - b:
        return 'the head is too big'


class Sums:
    """SHA-1 of files; those that did not change since the last time are not read again"""

    def __init__(self, path):
        try:
            self.old = json.loads(path.read_text('utf-8'))
        except (OSError, ValueError):
            self.old = {}
        self.new = {}

    def of(self, p):
        st = p.stat()
        k, v = str(p).lower(), [st.st_size, st.st_mtime_ns]
        if k not in self.new:
            old = self.old.get(k)
            if old and old[:2] == v:
                self.new[k] = old
            else:
                with open(p, 'rb') as f:
                    self.new[k] = v + [hashlib.file_digest(f, 'sha1').hexdigest()]
        return self.new[k][2]


def plan(lib):
    """([(section, fighter, body {'tpr', 'cat'}, [(row name, tpr, cat)])], [(section, why it stays out)])"""
    out, left = [], []
    for s in lib.costumes():
        if s.off:
            continue
        why = next((t for level, t in lib.check_costume(s) if level == 'out'), None)
        if why:
            left.append((s.name, why))
            continue
        char, heads, rows, own = int(s.get('char')), lib.hair_items(s), [], False
        for k in range(max(1, len(heads))):
            f = lib.files(s, k)
            if any(p is None for p, _ in f.values()):
                why = 'it uses files of the game that were not found. Set the game folder first'
                continue
            bad = fits(char, {n: p.stat().st_size for n, (p, _) in f.items()})
            if bad:
                why = bad
                continue
            own |= any(where == 'mod' for _, where in f.values())
            if heads:
                rows.append((Path(heads[k][1]).stem, f['tpr2'][0], f['cat2'][0]))
        if heads and not rows or not heads and why:
            left.append((s.name, why))
        elif not own and (s.get('model') or '').lower().startswith(G.CHARS[char][1].lower()):
            left.append((s.name, "it only changes the look of one of the game's own costumes, which the Recomp cannot do yet"))
        else:
            out.append((s.name, char, {n: f[n][0] for n in ('tpr', 'cat')}, rows[:ROWS]))
    return out, left


def write(lib, folder, progress=None, stop=lambda: False):
    """writes the costumes that are turned on for the Recomp in this folder: (how many, [(section, why it stays out)])"""
    to = place(folder)
    todo, left = plan(lib)
    tmp, old = to.with_name(NAME + '.new'), to.with_name(NAME + '.old')
    if to.exists() and not ours(to) and any(to.iterdir()):
        clear(to)               # (says what is wrong)
    for p in (tmp, old):
        shutil.rmtree(p, ignore_errors=True)
    tmp.mkdir(parents=True)
    sums, names, files, parts, outfits, seen, used = Sums(to / SUMS), {}, [], [], [], set(), {'.tpr': set(), '.cat': set()}

    def word(text, most, taken, upper=False):
        t = re.sub(r'[^A-Za-z0-9_]+' if upper else r'[^A-Za-z0-9_\-]+', '_', text).strip('_')[:most] or 'X'
        t = t.upper() if upper else t
        n, k = t, 1
        while n.lower() in taken:
            k += 1
            n = '%s_%d' % (t[:most - len(str(k)) - 1], k)
        taken.add(n.lower())
        return n

    def add(p):
        """the file under its name in the folder: a second name of the same file when it is on the same disk, or a copy"""
        sha = sums.of(p)
        key = sha, p.suffix.lower()
        if key not in names:
            name = word(p.stem, 50, used[p.suffix.lower()]) + p.suffix.lower()
            try:
                os.link(p, tmp / name)
            except OSError:
                shutil.copyfile(p, tmp / name)
            names[key] = name
            files.append('file %s %d %s' % (name, p.stat().st_size, sha))
        return names[key]
    ids, labels, id_names = {}, set(), set()
    try:
        for k, (name, char, body, rows) in enumerate(todo):
            if stop():
                raise InterruptedError('stopped')
            if progress:
                progress(k, len(todo))
            b, row_ids = (add(body['tpr']), add(body['cat'])), []
            for text, tpr, cat in rows:
                key = char, add(tpr), add(cat)
                if key not in ids:
                    ids[key] = word(text, 24, id_names, True)
                    parts.append('part %d %s %s %s %s' % (char, ids[key], key[1], key[2], ids[key]))
                if ids[key] not in row_ids:
                    row_ids.append(ids[key])
            key = char, b, tuple(row_ids)
            if key in seen:
                left.append((name, 'it uses the same files as another costume. The Recomp cannot show Alpha looks and specular changes yet'))
                continue
            seen.add(key)
            outfits.append('outfit %d %s 1 %s\nbody %s %s' % (char, word(name, 32, labels), ','.join(row_ids) or 'none', *b))
        text = '\n'.join(['doa4-costumes 2', MARK] + files + parts + outfits) + '\n'
        if len(text) > 1 << 20:
            raise ValueError('these are too many costumes for the Recomp')
        (tmp / 'manifest.txt').write_text(text, 'utf-8', newline='\n')
        (tmp / SUMS).write_text(json.dumps(sums.new), 'utf-8')
        if to.exists():
            to.rename(old)
        tmp.rename(to)
    except PermissionError:
        raise PermissionError('close the Recomp first, then try again') from None
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
        if old.exists() and not to.exists():
            old.rename(to)
        shutil.rmtree(old, ignore_errors=True)
    return len(outfits), left


def remove(folder):
    """takes the costumes out of the Recomp again; the files in the mods folder stay"""
    p = place(folder)
    if not p.exists():
        return False
    clear(p)
    return True


# ---- doa4mods itself: everything it can do, in the Recomp
def source():
    """the folder with the two files that come with this program, None: they are not here"""
    for d in (HERE / 'recomp', HERE.parents[1] / 'build' / 'recomp'):
        if all((d / n).is_file() for n in PARTS):
            return d


def is_link(p):
    """a folder that only points to another one"""
    try:
        return bool(os.lstat(p).st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)
    except (OSError, AttributeError):
        return False


def mod_dll(p):
    """the winmm.dll there is ours"""
    try:
        return b'doa4mods.bin' in p.read_bytes() or 'doa4mods.bin'.encode('utf-16-le') in p.read_bytes()
    except OSError:
        return False


def mod_state(folder):
    """'' it is not there, 'old' this program has another version, 'new' """
    folder, src = Path(folder), source()
    have = folder / PARTS[0], folder / NAME / PARTS[1]
    if not mod_dll(have[0]) or not have[1].is_file():
        return ''
    return 'new' if not src or all(a.read_bytes() == (src / n).read_bytes() for a, n in zip(have, PARTS)) else 'old'


def same(a, b):
    try:
        return os.path.samefile(a, b)
    except OSError:
        return False


def mod_install(folder, mods):
    """puts doa4mods into the Recomp; mods: the folder with the mods. The folder that is used"""
    folder, mods, src = Path(folder), Path(mods), source()
    dll, own, link = folder / PARTS[0], folder / NAME, setting(folder, 'doa4_game_files', 'game') / 'DOA4Mods'
    if not src:
        raise ValueError('the files for the Recomp are missing. Download this program again')
    if dll.exists() and not mod_dll(dll):
        raise ValueError('there is another winmm.dll in the folder of the Recomp. Remove it first')
    if not link.parent.is_dir():
        raise ValueError("the Recomp has no game files yet. Start it once and choose your copy of the game")
    if link.exists() and not is_link(link):
        mods = link             # mods that are there already are used
    elif mods.name.lower() != 'doa4mods':
        raise ValueError('your mods folder has to be called DOA4Mods')
    try:
        own.mkdir(exist_ok=True)
        shutil.copyfile(src / PARTS[1], own / PARTS[1])
        (own / 'folder.txt').write_text(str(mods.parent.resolve() if mods != link else link.parent.resolve()), 'utf-8')
        if mods != link:        # the game reads the music from its own folder
            import _winapi
            if is_link(link):
                os.rmdir(link)
            _winapi.CreateJunction(str(mods.resolve()), str(link))
        shutil.copyfile(src / PARTS[0], dll)
    except PermissionError:
        raise PermissionError('close the Recomp first, then try again') from None
    return mods


def mod_remove(folder):
    """takes it out again; the mods stay"""
    folder = Path(folder)
    link, own = setting(folder, 'doa4_game_files', 'game') / 'DOA4Mods', folder / NAME
    if mod_dll(folder / PARTS[0]):
        os.remove(folder / PARTS[0])
    if is_link(link):
        os.rmdir(link)          # (only the link)
    for n in (PARTS[1], 'folder.txt', 'bridge.log', 'doa4mods_log.txt'):
        (own / n).unlink(missing_ok=True)
    if own.is_dir() and not any(own.iterdir()):
        own.rmdir()
