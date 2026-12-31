"""The Import window: costumes of DOA1 Ultimate, DOA2 Ultimate, DOA3 and DOA2 Hard*Core for DOA4, shown on the model viewer before they are added,
and the stages of DOA1 Ultimate."""
import shutil
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tkinter import filedialog

from PIL import Image

import gamedata as G
import mods as M
import olddisc
import shine
from convert import Converter

MOST, PAIRS = 250, 250          # costumes and hairstyles of one fighter (doa4mods.c: MAX_COSTUMES, MAX_COSTUME_MAP)
WHITE, YELLOW, GREEN, RED = (240, 244, 244), (255, 214, 90), (124, 252, 124), (255, 112, 112)


def name(c):
    return c if isinstance(c, str) else G.CHARS[c][0]


class OldGames:
    old = None          # {'costumes': [...], 'on': [names], 'made': {name: (tpr, cat) or the reason it failed}, 'asked': set, 'hair': number}

    def old_places(self):
        """{game: its folder or .iso} of the old games that were set and are still there"""
        have = self.conf.get('old_games')
        return {g: have[g] for g in olddisc.GAMES if isinstance(have, dict) and have.get(g) and Path(have[g]).exists()}

    def old_menu(self):
        have = self.old_places()
        # the disc of DOA2 Ultimate has some costumes of DOA3 too
        items = [(g, lambda g=g: self.old_open([have[g]], [g] + [olddisc.DOA3] * (g == olddisc.DOA2))) for g in have]
        if len(have) > 1:
            items.append(('All of them', lambda: self.old_open(list(dict.fromkeys(have.values())), list(have))))
        other = 'Another disc' if have else 'Disc'
        self.modal = dict(kind='menu', title='IMPORT', sel=0, lines=[
            'Add costumes and story characters from DOA1 Ultimate, DOA2 Ultimate, DOA3 or DOA2 Hard*Core (PlayStation 2, Japan). DOA1 Ultimate also has its stages.',
            'Which game?' if have else 'Where do you have that game? Set the game folders once, and you are not asked again.'],
            items=items + [(other + ' image (.iso)...', self.old_iso), ('Another game folder...' if have else 'Game folder...', self.old_folder),
                           ('Single files (.xpr and .cat, .afs, .psp, rom_00.bin)...', self.old_files), ('Set the game folders...', self.old_places_menu)])
        self.dirty = True

    def old_places_menu(self, at=0):
        """where the old games are"""
        have = self.old_places()

        def short(p):
            return p if len(p) < 44 else '..' + p[-42:]
        self.modal = dict(kind='menu', title='OLD GAME FOLDERS', sel=at, lines=['Click a game to choose its folder or its disc image (.iso). IMPORT... then opens it without asking.'],
                          items=[('%s:   %s' % (g, short(have[g]) if g in have else 'not set'), lambda g=g: self.old_place(g)) for g in olddisc.GAMES] + [('Close', None)])
        self.dirty = True

    def old_place(self, game):
        def folder():
            check(filedialog.askdirectory(title='Choose the folder of %s' % game, initialdir=self.old_places().get(game) or self.conf.get('old') or None))

        def image():
            check(filedialog.askopenfilename(title='Choose the disc image of %s' % game, initialdir=self.conf.get('old') or None, filetypes=[('Game discs', '*.iso *.xiso'), ('All', '*.*')]))

        def back():
            self.old_places_menu(olddisc.GAMES.index(game))

        def keep(new):
            self.conf['old_games'] = {**self.old_places(), **new}
            self.save_conf()

        def forget():
            keep({game: ''})
            back()

        def check(path):
            if not path:
                return back()
            self.modal, self.dirty = None, True
            self.say('Looking for the costumes of %s...' % game, WHITE, 600)

            def done(found, e):
                self.toast = None
                games = {c.game for c in found or ()}
                if game in games:       # one folder can have several of the games
                    old = self.old_places()
                    keep({g: str(path) for g in games if g == game or g not in old and g in (olddisc.DOA1, olddisc.DOA2)})
                    self.say('%s: found %d costumes' % (game, sum(c.game == game for c in found)), GREEN)
                else:
                    self.say(str(e) if isinstance(e, ValueError) else 'It could not be read: %s' % e if e else 'This is %s, not %s' % (' and '.join(sorted(games)), game), RED, 10)
                back()
            self.later(lambda: olddisc.costumes([path]), done)
        items = [('Choose the folder...', folder), ('Choose a disc image (.iso)...', image)]
        if game in self.old_places():
            items.append(('Forget this folder', forget))
        self.modal = dict(kind='menu', title=game.upper().replace('*', ' '), lines=[self.old_places().get(game) or 'Where do you have this game?'], items=items + [('Back', back)], sel=0)
        self.dirty = True

    def old_iso(self):
        self.old_open([filedialog.askopenfilename(title='Choose the disc image of the game', initialdir=self.conf.get('old') or None,
                                                  filetypes=[('Game discs', '*.iso *.xiso'), ('All', '*.*')])])

    def old_folder(self):
        self.old_open([filedialog.askdirectory(title='Choose the game folder', initialdir=self.conf.get('old') or None)])

    def old_files(self):
        self.old_open(filedialog.askopenfilenames(title='Choose the costume files', initialdir=self.conf.get('old') or None,
                                                  filetypes=[('Costumes', '*.xpr *.cat *.afs *.psp rom_00.bin'), ('All', '*.*')]))

    def old_stages(self):
        """from the Stages tab: straight to the list when the game's folder is known"""
        have = self.old_places().get(olddisc.DOA1)
        if have:
            self.old_open([have], [olddisc.DOA1], True)
        else:
            self.old_menu()

    def old_open(self, paths, games=(), rings_first=False):
        paths = [p for p in paths or () if p]
        if not paths:
            return
        self.conf['old'] = str(paths[0] if Path(paths[0]).is_dir() else Path(paths[0]).parent)
        self.say('Looking for costumes...', WHITE, 600)

        def done(found, e):
            if e:
                return self.say(str(e) if isinstance(e, ValueError) else 'The files could not be read: %s' % e, RED, 10)
            found, rings = [c for c in found[0] if not games or c.game in games], found[1]
            if not found and not rings:
                return self.say('There are no costumes of %s any more in the folder you set' % ' and '.join(games), RED, 10)
            self.toast = None
            self.old_end()
            self.old = dict(costumes=found, stages=rings, on=[], made={}, asked=set(), hair=0, helpers=Converter(paths), lock=threading.Lock(), locks={})
            if rings and rings_first:
                return self.old_rings()
            self.old_fighters()
        self.later(lambda: (olddisc.costumes(paths), olddisc.stages(paths) if not games or olddisc.DOA1 in games else []), done)

    def old_groups(self):
        out = {}
        for c in self.old['costumes']:
            out.setdefault((c.game, c.fighter), []).append(c)
        return out

    def old_again(self):
        """the list of the games again"""
        self.old_end()
        self.model = None
        self.old_menu()

    def old_fighters(self, at=None):
        """whose costumes"""
        groups = self.old_groups()
        rings = self.old['stages']
        if len(self.old['costumes']) == 1 and not rings:
            return self.old_list(next(iter(groups)))
        games = {g for g, _ in groups}
        items = [('%s%s   (%d)' % ('Unknown fighter' if c is None else name(c), '   ' + g if len(games) > 1 else '', len(v)),
                  lambda k=(g, c): self.old_list(k)) for (g, c), v in groups.items()]
        n = len(self.old['on'])
        if n:
            items.append(('Import the %d %s you chose' % (n, self.old_what(self.old['on'])), self.old_import))
        if len(self.old['costumes']) > 1:
            items.insert(0, ('Import all costumes...', lambda: self.old_all(at)))
        items.insert(1, ('Back to the list of games', self.old_again))
        if rings:
            items.insert(2, ('Stages of DOA1 Ultimate   (%d)' % len(rings), self.old_rings))
        self.modal = dict(kind='menu', title='IMPORT', items=items, back=self.old_again,
                          sel=2 if at == 'stages' else list(groups).index(at) + 2 + bool(rings) if at in groups else 0,
                          lines=['Found %d costumes%s. Import all costumes, or choose a fighter%s to select them one by one.' % (
                              len(self.old['costumes']), ' and %d stages' % len(rings) if rings else '', ' or the stages' if rings else '')])
        self.dirty = True

    @staticmethod
    def old_what(keys):
        """what these are called"""
        n = sum(k[0] == 'stage' for k in keys)
        return ('stage' if n == len(keys) else 'costume' if not n else 'costumes and stages') + 's' * (len(keys) > 1 and n in (0, len(keys)))

    def old_rings(self):
        """the stages, with a picture beside the list"""
        self.modal = dict(kind='old', title='STAGES', group='stages', stages=True, costumes=self.old['stages'], items=[], sel=0, lines=[
            'DOA1 Ultimate. Every stage is a new one: it does not replace a stage of DOA4. The floor outside the safe square explodes, and a fighter who falls from the ring loses the round.',
            'DOA4 has room for %d new stages.' % M.NEW_MAX])
        self.scroll['modal'] = 0
        self.old_rows()

    def old_picture(self, im, box, path):
        if self.old.get('picture', ('',))[0] != path:
            with Image.open(path) as p:
                self.old['picture'] = path, p.convert('RGB')
        p, w = self.old['picture'][1], box[2] - box[0] - 4
        p = p.resize((w, w * p.height // p.width))
        h = min(p.height, box[3] - box[1] - 4)
        im.paste(p.crop((0, (p.height - h) // 2, w, (p.height + h) // 2)), (box[0] + 2, (box[1] + box[3] - h) // 2))

    def old_room(self, costumes):
        """-> (the ones that fit, the ones that do not): DOA4 can show MOST costumes and hairstyles of one fighter"""
        used, fit, left = {i: list(G.LISTED.get(i, (0, 0))) for i in G.CHARS}, [], []

        def add(i, hairs):
            files, pairs = used[i][0] + 1 + hairs, used[i][1] + max(1, hairs)
            if files > MOST or pairs > PAIRS:
                return False
            used[i] = [files, pairs]
            return True
        for s in self.lib.costumes():
            if (s.get('char') or '').isdigit() and int(s.get('char')) in used:
                add(int(s.get('char')), len(self.lib.hair_items(s)))
        for c in costumes:
            (fit if add(c.char, len(c.others) + 1 if c.others else 0) else left).append(c)
        return fit, left

    def old_all(self, at=None, people=True):
        """every costume at once, without the ones that are in the list already"""
        have = {Path((s.get('tpr') or '').lower()).stem for s in self.lib.costumes()}
        new = [c for c in self.old['costumes'] if c.stem.lower() not in have and c.char is not None and not isinstance(self.old['made'].get(c.key), str)]
        npc = sum(c.npc for c in new)
        fit, left = self.old_room([c for c in new if people or not c.npc])
        lines = ['This adds %d costumes to your list, with all their hairstyles.%s' % (len(fit), ' %d of them are story characters.' % sum(c.npc for c in fit) if npc and people else '') if fit else 'There is nothing to add.']
        if len(new) < len(self.old['costumes']):
            k = len(self.old['costumes']) - len(new)
            lines.append('%d costume%s in your list already.' % (k, ' is' if k == 1 else 's are'))
        if left:
            who = {}
            for c in left:
                who[c.char] = who.get(c.char, 0) + 1
            lines.append('No room: DOA4 can only have %d costumes and hairstyles per fighter. Left out: %s.' % (MOST, ', '.join('%d of %s' % (n, G.CHARS[i][0]) for i, n in who.items())))

        def go():
            self.old['on'] = [c.key for c in fit]
            self.old_import()
        items = [('Import %d costume%s' % (len(fit), 's' * (len(fit) != 1)), go)] if fit else []
        if npc:
            items.append(('Leave the story characters out' if people else 'Add the story characters too', lambda: self.old_all(at, not people)))
        self.modal = dict(kind='menu', title='IMPORT ALL COSTUMES', lines=lines, items=items + [('Back', lambda: self.old_fighters(at))], sel=0)
        self.dirty = True

    def old_list(self, group):
        """the costumes of one fighter, with the model beside the list"""
        if group[1] is None:
            return self.old_whose(group)
        npc = self.old_groups()[group][0].npc
        self.modal = dict(kind='old', title=name(group[1]).upper().replace('-', ' '), group=group, costumes=self.old_groups()[group], items=[], sel=0,
                          lines=['%s. Select the characters you want, and choose which fighter wears each one. You can rename them after the import.' % group[0] if npc else
                                 '%s. Select the costumes you want. All their hairstyles come with them.' % group[0]])
        self.scroll['modal'] = 0
        self.old_rows()

    def old_whose(self, group):
        """single files with a name that does not say whose costume it is"""
        ids = sorted(G.CHARS, key=lambda k: G.CHARS[k][0])

        def pick(i):
            for c in self.old['costumes']:
                if (c.game, c.fighter) == group:
                    c.char = i
            self.old_list((group[0], i))
        self.modal = dict(kind='menu', title='FIGHTER', lines=['Which fighter is this costume for?'],
                          items=[(G.CHARS[i][0], lambda i=i: pick(i)) for i in ids], sel=0)
        self.dirty = True

    def old_rows(self):
        m, old = self.modal, self.old

        def flip(c):
            if c.key in old['on']:
                old['on'].remove(c.key)
            elif isinstance(old['made'].get(c.key), str):
                self.say('%s: %s' % (c.title, old['made'][c.key]), RED, 8)
            else:
                old['on'].append(c.key)
            self.old_rows()
        n, mine, kind = len(old['on']), [c.key for c in m['costumes']], self.old_what(old['on']) if old['on'] else ''
        have = {Path((s.get('tpr') or '').lower()).stem for s in self.lib.stages()} if m.get('stages') else ()

        def every():
            keep = [k for k in old['on'] if k not in mine]
            old['on'] = keep if all(k in old['on'] for k in mine) else keep + [k for k in mine if not isinstance(old['made'].get(k), str)]
            self.old_rows()
        def next_hair():
            old['hair'] += 1
            self.old_rows()

        def wearer(c):
            ids = sorted(G.CHARS, key=lambda k: G.CHARS[k][0])
            group, at = m['group'], m['costumes'].index(c)

            def pick(i=None):
                if i is not None and i != c.char:
                    c.char = i
                    old['made'].pop(c.key, None)        # it is fitted to the body of the fighter
                    self.model = None
                self.old_list(group)
                self.modal['sel'] = at
                self.old_rows()
            self.modal = dict(kind='menu', title='FIGHTER', lines=['Who should wear "%s"?' % c.title],
                              items=[(G.CHARS[i][0], lambda i=i: pick(i)) for i in ids] + [('Back', pick)], sel=ids.index(c.char))
            self.dirty = True
        c = m['costumes'][m['sel']] if m['sel'] < len(m['costumes']) else m.get('shown')
        got = old['made'].get(c.key) if c else None
        styles = len(got) - 1 if isinstance(got, list) and got[1:] else len(c.others) + 1 if c else 1
        m['items'] = [(c.title + ('   (%d hairstyles)' % (len(c.others) + 1) if c.others else '') + ('   (in your list already)' if m.get('stages') and 'stage_' + c.stem in have else '') + ('   (does not work)' if isinstance(old['made'].get(c.key), str) else ''), lambda c=c: flip(c)) for c in m['costumes']]
        if any(c.others for c in m['costumes']):
            m['items'].append(('Show the next hairstyle (%d of %d)' % (old['hair'] % styles + 1, styles), next_hair))
        if c and not m.get('stages') and c.npc:
            m['items'].append(('Worn by: %s   (change)' % G.CHARS[c.char][0], lambda: wearer(c)))
        m['items'] += [('Select all', every), ('Import %d %s' % (n, kind) if n else 'Import', self.old_import),
                       ('Back', self.old_back)]
        if m['sel'] < len(m['costumes']):
            m['shown'] = m['costumes'][m['sel']]
            self.old_show(m['shown'])
        self.dirty = True

    def old_back(self):
        group = self.modal['group']
        self.modal, self.dirty = None, True
        if len(self.old['costumes']) > 1 or self.old['stages']:
            self.old_fighters(group)

    def old_convert(self, c, still=lambda: True):
        """-> [(name, tpr path, cat path)] in the cache folder, the costume and its hairstyles, or the reason it did not work.
        Several threads can ask at the same time; the work itself is done by other programs (convert.py)"""
        old = self.old
        with old['lock']:
            lock = old['locks'].setdefault(c.key, threading.Lock())
        with lock:
            while c.key not in old['made']:
                char = c.char
                d = self.cache / 'import'
                d.mkdir(parents=True, exist_ok=True)
                try:
                    r = old['helpers'].convert(c, d, still)
                except ValueError as e:
                    r = str(e), None
                if r is None:
                    return None
                if c.char != char:      # another fighter was chosen meanwhile
                    continue
                if r[1] is not None:
                    with old['lock']:
                        lost, c.others = [x for x in c.others if x.name not in r[1]], [x for x in c.others if x.name in r[1]]
                        at = old['costumes'].index(c) + 1
                        old['costumes'][at:at] = lost       # not the same costume after all
                old['made'][c.key] = r[0]
            return old['made'][c.key]

    def old_show(self, c):
        """converts a costume for the viewer, unless the list has moved on by then. The one below it is next"""
        at = self.modal['costumes'].index(c)
        self.old_ask(c)
        if c.key in self.old['made'] and at + 1 < len(self.modal['costumes']):
            self.old_ask(self.modal['costumes'][at + 1])

    def old_ask(self, c):
        old = self.old
        if c.key in old['made'] or c.key in old['asked']:
            return
        old['asked'].add(c.key)

        def wanted():
            m = self.modal
            if self.old is not old or not m or m['kind'] != 'old' or not m.get('shown') or c not in m['costumes']:
                return False
            return 0 <= m['costumes'].index(c) - m['costumes'].index(m['shown']) < 2

        def done(r, e):
            old['asked'].discard(c.key)
            if self.old is not old:
                return
            if e:
                old['made'][c.key] = 'The file could not be read: %s' % e
            if self.modal and self.modal['kind'] == 'old':
                self.old_rows()

        def job():
            try:
                r = self.old_convert(c, wanted), None
            except Exception as e:      # shown to the user
                r = None, e
            self.results.put((done, r))
        threading.Thread(target=job, daemon=True).start()

    def old_end(self):
        """the import window was closed"""
        if self.old:
            self.old['helpers'].stop()
            self.old = None
            shutil.rmtree(self.cache / 'import', ignore_errors=True)

    def old_model(self):
        """what the viewer shows while the list is open"""
        c = self.modal.get('shown')
        got = self.old['made'].get(c.key) if c else None
        if not isinstance(got, list) or self.modal.get('stages'):
            self.model = None
            return
        head = got[1:] and got[1 + self.old['hair'] % (len(got) - 1)]
        paths = [str(p) for p in got[0][1:]] + ([str(p) for p in head[1:]] if head else ['', ''])
        if self.model and self.model['paths'] == paths:
            return
        mats = [((k, o, m), v) for k in range(2 if head else 1) for o, m, v in M.meshes(paths[2 * k], shine.table(c.char, paths[2 * k + 1]))]
        self.model, self.sent = dict(paths=paths, char=str(c.char), mats=mats, base=dict(mats)), None

    def old_import(self):
        old = self.old
        todo = [c for c in old['costumes'] + old['stages'] if c.key in old['on']]
        if not todo:
            return self.say('Select a %s first' % ('stage' if self.modal and self.modal.get('stages') else 'costume'), YELLOW)
        n, what, off = len(todo), self.old_what(old['on']), []
        m = self.modal = dict(kind='menu', title='IMPORT', lines=['Importing %d %s...' % (n, what)], items=[], sel=0, must=True)
        self.dirty = True

        def stop():
            old['stop'] = True
            m.update(items=[], lines=['Stopping...'])
            self.modal, self.dirty = m, True
        if n > 3:
            m['items'] = [('Stop', stop)]

        def job():
            made, bad = [], []
            with ThreadPoolExecutor(old['helpers'].count) as ex:
                for i, (c, r) in enumerate(zip(todo, ex.map(lambda c: None if old.get('stop') else self.old_convert(c), todo))):
                    if r is None:
                        continue
                    if isinstance(r, str):
                        bad.append((c, r))
                    elif c.key[0] == 'stage':
                        names = M.install(self.lib, {p.name: p.read_bytes() for p in Path(r[0][2]).iterdir()}, '')[0]
                        made += names
                        if len([s for s in self.lib.stages() if self.lib.is_own_stage(s) and not s.off]) > M.NEW_MAX:
                            self.lib.edit(lambda ini: [ini.enable(x, False) for x in names])
                            off.append(c.title)
                    else:
                        made.append(M.add_costume(self.lib, c.char, [(k, a.read_bytes(), b.read_bytes()) for k, a, b in r]))
                    if n > 1 and not old.get('stop'):
                        m['lines'] = ['Importing %d %s... %d of them done' % (n, what, i + 1)]
                        self.results.put((lambda *_: None, (None, None)))       # draw it
            return made, bad

        def done(r, e):
            self.modal = None
            self.old_end()
            self.changed()
            if e:
                return self.say('The import did not work: %s' % e, RED, 10)
            names, bad = r
            if names:
                self.show_added(names)
                text = '%d %s added%s' % (len(names), what if len(names) == n else 'of the %d %s' % (n, what), ': ' + ', '.join(names) if len(names) < 5 else '')
                if off:
                    text += '. DOA4 has room for %d new stages, so these are turned off: %s' % (M.NEW_MAX, ', '.join(off))
                self.say(text + ('. These did not work: ' + ', '.join(c.title for c, _ in bad) if bad else ''), YELLOW if bad or off else GREEN, 10)
            elif old.get('stop'):
                self.say('Nothing was imported', YELLOW)
            elif bad:
                self.say('%s: %s' % (bad[0][0].title, bad[0][1]), RED, 10)
        self.later(job, done)
