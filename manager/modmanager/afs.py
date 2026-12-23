"""The models inside the game's .afs archives, for export: names come from the archive's own list."""
import hashlib
import re
import shutil
import struct
from pathlib import Path

import gamedata as G

WHO = {p: n for n, p in G.CHARS.values()}
WHO['rtm'] = 'Story characters'
STAGES, OTHER = 'Stages', 'Other objects'


def entries(path):
    """[(name, offset, size)]"""
    total = Path(path).stat().st_size
    with open(path, 'rb') as f:
        head = f.read(8)
        n = struct.unpack('<4xI', head)[0] if len(head) == 8 and head[:4] == b'AFS\0' else 0
        if not 0 < n < 100000:
            raise ValueError('this is not an .afs file')
        t = f.read(8 * n + 8)
        if len(t) < 8 * n + 8:
            raise ValueError('this .afs file is incomplete')
        t = struct.unpack('<%dI' % (2 * n + 2), t)
        f.seek(t[-2])
        d = f.read(48 * n) if t[-2] and t[-1] >= 48 * n else b''
    out = []
    for k in range(n):
        name = d[48 * k:48 * k + 32].split(b'\0')[0].decode('latin-1')
        name = re.sub(r'[^A-Za-z0-9_.\-]', '_', name.replace('\\', '/').rsplit('/', 1)[-1])
        if t[2 * k] + t[2 * k + 1] <= total:
            out.append((name or 'file_%04d' % k, t[2 * k], t[2 * k + 1]))
    return out


def models(path):
    """{group: [dict(name, folder, files=[(name, offset, size)], size)]}: each .tpr with what belongs to it; the empty
    stand-ins the disc has for unused costumes are left out"""
    es = entries(path)
    out, taken, low = {}, {}, {}
    for e in es:
        low.setdefault(e[0].lower(), e)
    with open(path, 'rb') as f:
        def magic(at):
            f.seek(at)
            return f.read(4)
        for k, (name, at, size) in enumerate(es):
            if size <= 4096 or name.lower().endswith('.xpr') or magic(at) != b'XPR2':
                continue
            stem = re.sub(r'\.(t|tp|tpr)$', '', name, flags=re.I)     # the list cuts long names off
            stage = re.match(r'stage_(\w+)$', stem, re.I)
            files = [(stem + '.tpr', at, size)]
            if stage:
                files += [e for e in [low.get('s%s_dat.bin' % stage.group(1).lower())] if e]
            elif k + 1 < len(es) and magic(es[k + 1][1]) == b'CAT\0':
                # its .cat comes next; helAB on the disc is listed as helAA.tpr + helAB.cat
                stem = re.sub(r'\.(c|ca|cat)$', '', es[k + 1][0], flags=re.I)
                files = [(stem + '.tpr', at, size), (stem + '.cat',) + es[k + 1][1:]]
            if stem.lower() in taken and taken[stem.lower()][1] == size:
                sums = []
                for p in (at, taken[stem.lower()][0]):
                    f.seek(p)
                    sums.append(hashlib.sha1(f.read(size)).digest())
                if sums[0] == sums[1]:
                    continue        # twice on the disc (alp01)
            n, folder = 1, stem
            while folder.lower() in taken:
                n += 1
                folder = '%s_%d' % (stem, n)
            taken[folder.lower()] = at, size
            group = STAGES if stage else WHO.get(stem[:3].lower(), OTHER) if len(stem) == 5 and len(files) > 1 else OTHER
            out.setdefault(group, []).append(dict(name=folder, folder=folder, files=files, size=sum(e[2] for e in files)))
    if not out:
        raise ValueError('there are no models in this .afs file')
    order = sorted(out, key=lambda g: (g in (STAGES, OTHER), g == OTHER, g))
    return {g: out[g] for g in order}


def export(path, ms, folder, step=None):
    """each model into a folder of its own, as the Blender plugin wants them (.tpr and .cat side by side). A file
    that is there with other contents stays. Returns (files written, files left alone)"""
    done, kept = 0, []
    with open(path, 'rb') as f:
        for k, m in enumerate(ms):
            if step:
                step(k, len(ms), m['name'])
            d = Path(folder) / m['folder']
            d.mkdir(parents=True, exist_ok=True)
            for name, at, size in m['files']:
                f.seek(at)
                data = f.read(size)
                if len(data) != size:
                    raise ValueError('this .afs file is incomplete: it ends at %s' % name)
                p = d / name
                if p.is_file():
                    if p.stat().st_size != size or p.read_bytes() != data:
                        kept.append(m['folder'] + '/' + name)
                    continue
                tmp = p.with_name(name + '.part')
                tmp.write_bytes(data)
                tmp.replace(p)
                done += 1
    return done, kept


def copy(files, folder):
    """a costume's files into a folder, like export()"""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    done, kept = 0, []
    for p in files:
        to = folder / Path(p).name
        if to.is_file():
            if to.stat().st_size != Path(p).stat().st_size or to.read_bytes() != Path(p).read_bytes():
                kept.append(to.name)
            continue
        shutil.copyfile(p, to)
        done += 1
    return done, kept
