"""The Import window: costumes of DOA2 Ultimate, DOA3 and DOA2 Hard*Core for DOA4, shown on the model viewer before they are added."""
import shutil
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tkinter import filedialog

import gamedata as G
import mods as M
import olddisc
import shine
from convert import Converter

WHITE, YELLOW, GREEN, RED = (240, 244, 244), (255, 214, 90), (124, 252, 124), (255, 112, 112)


def name(c):
    return c if isinstance(c, str) else G.CHARS[c][0]


class OldGames:
    old = None          # {'costumes': [...], 'on': [names], 'made': {name: (tpr, cat) or the reason it failed}, 'asked': set, 'hair': number}

    def old_menu(self):
        self.modal = dict(kind='menu', title='IMPORT COSTUMES', sel=0, lines=[
            'Add costumes and story characters from DOA2 Ultimate, DOA3 or DOA2 Hard*Core (PlayStation 2, Japan).',
            'Where do you have that game?'],
            items=[('Disc image (.iso)...', self.old_iso), ('Game folder...', self.old_folder),
                   ('Single files (.xpr and .cat, .afs, .psp, rom_00.bin)...', self.old_files)])
        self.dirty = True

    def old_iso(self):
        self.old_open([filedialog.askopenfilename(title='Choose the disc image of the game', initialdir=self.conf.get('old') or None,
                                                  filetypes=[('Game discs', '*.iso *.xiso'), ('All', '*.*')])])

    def old_folder(self):
        self.old_open([filedialog.askdirectory(title='Choose the game folder', initialdir=self.conf.get('old') or None)])

    def old_files(self):
        self.old_open(filedialog.askopenfilenames(title='Choose the costume files', initialdir=self.conf.get('old') or None,
                                                  filetypes=[('Costumes', '*.xpr *.cat *.afs *.psp rom_00.bin'), ('All', '*.*')]))

    def old_open(self, paths):
        paths = [p for p in paths or () if p]
        if not paths:
            return
        self.conf['old'] = str(paths[0] if Path(paths[0]).is_dir() else Path(paths[0]).parent)
        self.say('Looking for costumes...', WHITE, 600)

        def done(found, e):
            if e:
                return self.say(str(e) if isinstance(e, ValueError) else 'The files could not be read: %s' % e, RED, 10)
            self.toast = None
            self.old_end()
            self.old = dict(costumes=found, on=[], made={}, asked=set(), hair=0, helpers=Converter(paths), lock=threading.Lock(), locks={})
            self.old_fighters()
        self.later(lambda: olddisc.costumes(paths), done)

    def old_groups(self):
        out = {}
        for c in self.old['costumes']:
            out.setdefault((c.game, c.fighter), []).append(c)
        return out

    def old_fighters(self, at=None):
        """whose costumes"""
        groups = self.old_groups()
        if len(groups) == 1 and at is None:
            return self.old_list(next(iter(groups)))
        games = {g for g, _ in groups}
        items = [('%s%s   (%d)' % ('Unknown fighter' if c is None else name(c), '   ' + g if len(games) > 1 else '', len(v)),
                  lambda k=(g, c): self.old_list(k)) for (g, c), v in groups.items()]
        n = len(self.old['on'])
        if n:
            items.append(('Import the %d costume%s you chose' % (n, 's' * (n > 1)), self.old_import))
        self.modal = dict(kind='menu', title='IMPORT COSTUMES', items=items, sel=list(groups).index(at) if at in groups else 0,
                          lines=['Found %d costumes. Choose a fighter.' % len(self.old['costumes'])])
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
        n, mine = len(old['on']), [c.key for c in m['costumes']]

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
        m['items'] = [(c.title + ('   (%d hairstyles)' % (len(c.others) + 1) if c.others else '') + ('   (does not work)' if isinstance(old['made'].get(c.key), str) else ''), lambda c=c: flip(c)) for c in m['costumes']]
        if any(c.others for c in m['costumes']):
            m['items'].append(('Show the next hairstyle (%d of %d)' % (old['hair'] % styles + 1, styles), next_hair))
        if c and c.npc:
            m['items'].append(('Worn by: %s   (change)' % G.CHARS[c.char][0], lambda: wearer(c)))
        m['items'] += [('Select all', every), ('Import %d costume%s' % (n, 's' * (n != 1)) if n else 'Import', self.old_import),
                       ('Back', self.old_back)]
        if m['sel'] < len(m['costumes']):
            m['shown'] = m['costumes'][m['sel']]
            self.old_show(m['shown'])
        self.dirty = True

    def old_back(self):
        group = self.modal['group']
        self.modal, self.dirty = None, True
        if len(self.old_groups()) > 1:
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
        if not isinstance(got, list):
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
        todo = [c for c in old['costumes'] if c.key in old['on']]
        if not todo:
            return self.say('Select a costume first', YELLOW)
        n = len(todo)
        m = self.modal = dict(kind='menu', title='IMPORT', lines=['Importing %d costume%s...' % (n, 's' * (n > 1))], items=[], sel=0, must=True)
        self.dirty = True

        def job():
            made, bad = [], []
            with ThreadPoolExecutor(old['helpers'].count) as ex:
                for i, (c, r) in enumerate(zip(todo, ex.map(self.old_convert, todo))):
                    if isinstance(r, str):
                        bad.append((c, r))
                    else:
                        made.append(M.add_costume(self.lib, c.char, [(k, a.read_bytes(), b.read_bytes()) for k, a, b in r]))
                    if n > 1:
                        m['lines'] = ['Importing %d costumes... %d of them done' % (n, i + 1)]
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
                text = '%d costume%s added%s' % (len(names), 's' * (len(names) > 1), ': ' + ', '.join(names) if len(names) < 5 else '')
                self.say(text + ('. These did not work: ' + ', '.join(c.title for c, _ in bad) if bad else ''), YELLOW if bad else GREEN, 10)
            elif bad:
                self.say('%s: %s' % (bad[0][0].title, bad[0][1]), RED, 10)
        self.later(job, done)
