"""A new doa4lr.ini from what is in the mods folder."""
import re
from pathlib import Path

import gamedata as G
from ini import Ini
from mods import DEFAULT_INI, SPECIAL, dat_of, default_hair, is_dat, lonely, stage_name, stage_settings


def generate(lib, scan=True, keep=False):
    """[options], [bgm] and [song_names] stay. scan: an entry for every costume and stage in the folder
    (as the old manifest had it, else a fresh one); keep: also the old entries that only use the game's
    own files. The old file becomes doa4lr_old.ini. Returns (added names, notes)"""
    if lib.changed_outside():
        lib.load()
        lib.undo = []
    old, notes = lib.ini, []
    names = {p.name.lower(): p.name for p in lib.folder.iterdir() if p.is_file()}
    new = Ini(DEFAULT_INI.replace('\n', '\r\n'))
    added, used = [], set()

    def copy(s):
        at = new.add(s.name, [(k, v) for k, v, _ in s.keys])
        if s.off:
            new.enable(at, False)
        added.append(at)

    def special(sec):
        s = old.find(sec, False)
        for k, v, _ in s.keys if s else ():
            new.set(sec, k, v)

    special('options')
    for s in old.sections():
        if s.name.lower() in SPECIAL or not s.keys:
            continue
        own = [f for k, f, _ in s.keys if k in ('tpr', 'cat', 'dat', 'extra_tpr', 'extra_cat')]
        m = s.get('model')
        if m and (m + '.tpr').lower() in names:
            own += [m + '.tpr', m + '.cat']
        if not own:
            if keep:
                copy(s)
            continue
        gone = [f for f in own if f.lower() not in names]
        if gone:
            notes.append('%s: left out, %s is not in the folder' % (s.name, gone[0]))
        elif scan:
            copy(s)
            used |= {f.lower() for f in own}
    alone = lonely(names.values())
    bins = [n for k, n in names.items() if k.endswith('_dat.bin') and is_dat((lib.folder / n).read_bytes())] if scan else []
    for low, name in sorted(names.items()) if scan else ():
        stem, ext = Path(name).stem, Path(low).suffix
        if ext != '.tpr' or low in used:
            continue
        m = re.match(r'(?:(.*)_)?stage_([a-z0-9]+)$', stem.lower())
        if m:
            code = m.group(2).upper()
            dat = names.get('%ss%s_dat.bin' % (m.group(1) + '_' if m.group(1) else '', code.lower()))
            if dat and (code in G.STAGES or code in G.FREE_STAGES):
                added.append(new.add(stem, [('stage', code), ('tpr', name), ('dat', dat)]))
                notes.append('%s: a new stage can need count = and collision = lines from its page' % stem)
            else:
                notes.append('%s: left out, no s%s_dat.bin with it' % (name, code))
            continue
        dat = dat_of(name, bins, False) if name in alone and stage_name(name) else None
        if dat:                     # a stage with a name of its own (stage = NEW), with Blender's settings when they are there
            q = names.get(stem.lower() + '.doa4lr.ini')
            told = stage_settings({q: (lib.folder / q).read_bytes()}) if q else []
            keys = [(k, v) for k, v in told[0][1] if k not in ('stage', 'tpr', 'dat', 'card')] if told else []
            keys = [('stage', 'NEW'), ('tpr', name), ('dat', dat)] + keys
            if (stem + '.dsc').lower() in names:
                keys.append(('card', names[(stem + '.dsc').lower()]))
            if not told:
                keys.append(('name', stage_name(name)[1].replace('_', ' ')))
                notes.append('%s: a new stage without its settings has a flat floor and no walls. Import it again to get them' % stem)
            added.append(new.add(stem, keys))
            continue
        cat = names.get(stem.lower() + '.cat')
        who = re.search(r'(?:^|_)(%s)(\d\d|[a-z]{2})(?:_|$)' % '|'.join(G.PREFIX), stem.lower())
        if not who:
            notes.append('%s: left out, the name does not say whose costume it is' % name)
        elif not who.group(2).isdigit():
            continue   # an extra part (hair): costumes name it
        elif not cat:
            notes.append('%s: left out, it has no .cat' % name)
        else:
            char = G.PREFIX[who.group(1)]
            hair = default_hair(who.group(1) + who.group(2), lib.folder / cat, char)
            added.append(new.add(stem, [('char', str(char)), ('tpr', name), ('cat', cat)] + lib.hair_keys(hair)))
    for sec in SPECIAL[1:]:
        special(sec)
    new.order()
    if lib.disk is not None:
        to, k = lib.folder / 'doa4lr_old.ini', 2
        while to.exists():
            to, k = lib.folder / ('doa4lr_old_%d.ini' % k), k + 1
        to.write_bytes(lib.disk)
        notes.insert(0, 'Your old list was renamed to %s' % to.name)
    lib.edit(lambda ini: setattr(ini, 'text', new.text))
    if not lib.exists:
        lib.save()
    return added, notes
