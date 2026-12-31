"""DOA4 Mod Manager: the window. Everything is drawn into one 1280x720 picture with the game's own
sprites; every redraw also lists the places that can be clicked."""
import ctypes
import json
import math
import os
import queue
import subprocess
import sys
import threading
import time
import tkinter as tk
import traceback
import webbrowser
from datetime import date
from pathlib import Path
from tkinter import filedialog, messagebox

import numpy as np
from PIL import Image, ImageDraw, ImageTk

import afs
import gamebanana as GB
import gamedata as G
import mods as M
import newini
import oneclick
import recomp
import shine
import updater
from lights import SELECT as LIGHTS
from ini import Section
from music_tab import MusicTab
from old_games import OldGames
from preview import Preview
from skin import H, W, GameFiles, Skin, dim
from model_tab import ModelTab
from tex_tab import TEX_VIEW, TexTab

HERE = Path(__file__).resolve().parent
COSTUMES, ALPHA, SPECULAR, TEXTURES, STAGES, MUSIC, BANANA, OPTIONS, EFFECTS = range(9)
MODEL = SPECULAR, TEXTURES, EFFECTS         # the pages of the model editor
TABS = ('COSTUMES', 'ALPHA EDITOR', 'MODEL EDITOR', 'STAGES', 'MUSIC', 'GAMEBANANA', 'OPTIONS')
BAR = COSTUMES, ALPHA, SPECULAR, STAGES, MUSIC, BANANA, OPTIONS
WHITE, DIM, YELLOW, BLUE, GREEN, RED = (240, 244, 244), (150, 164, 168), (255, 214, 90), (130, 190, 255), (124, 252, 124), (255, 112, 112)
TOP, BOTTOM = 132, 596
BIG_VIEW = (40, TOP, 780, BOTTOM)
SMALL_VIEW = (800, TOP, 1240, 424)

# the parts of the costume list: (which costumes, button, tip)
GAMES = [('', 'ALL', 'Every costume'), ('4', 'DOA4', 'The costumes that DOA4 has itself'),
         ('1', 'DOA1U', 'The costumes you imported from Dead or Alive 1 Ultimate'),
         ('hc', 'DOA2HC', 'The costumes you imported from Dead or Alive 2 Hard*Core'),
         ('2', 'DOA2U', 'The costumes you imported from Dead or Alive 2 Ultimate'), ('3', 'DOA3', 'The costumes you imported from Dead or Alive 3'),
         ('mod', 'MODS', 'Costumes and recolors made by players')]


class App(ModelTab, TexTab, MusicTab, OldGames):
    TEX = TEXTURES

    def __init__(self, root, settings_file, mods=None, game=None, exe=None):
        self.root, self.settings_file = root, Path(settings_file)
        try:
            self.conf = json.loads(self.settings_file.read_text('utf-8'))
        except (OSError, ValueError):
            self.conf = {}
        self.conf.update({k: v for k, v in (('mods', mods), ('game', game), ('exe', exe)) if v})
        self.cache = self.settings_file.parent / 'modmanager_cache'
        root.title('DOA4 Mod Manager')
        root.configure(bg='black')
        root.minsize(960, 540)
        k = min(1.0, (root.winfo_screenwidth() - 40) / W, (root.winfo_screenheight() - 110) / H)
        root.geometry('%dx%d' % (W * k, H * k))
        self.canvas = tk.Canvas(root, bg='black', highlightthickness=0)
        self.canvas.pack(fill='both', expand=True)
        self.scale, self.off = 1.0, (0, 0)
        self.tiles, self.tiled = [], None        # the window's picture in pieces, and what they show
        self.view_item = self.canvas.create_image(0, 0, anchor='nw', state='hidden')
        self.hits, self.hover, self.drag, self.mouse = [], None, None, (0, 0)
        self.dirty, self.closed = True, False
        self.tab, self.modal, self.toast = COSTUMES, None, None
        self.char = self.conf.get('char', 5) if self.conf.get('char', 5) in G.CHARS or self.conf.get('char', 5) is None else 5
        self.cur = None                    # ('sec', name) or ('game', model)
        self.col = 1                       # costumes tab: 0 the fighters, 1 the list
        self.game_tab = 0                  # ... and whose costumes the list has (GAMES)
        self.scroll = {}
        self.row = {t: 0 for t in range(9)}
        self.look_edit, self.mat_edit = {}, {}
        self.part_i, self.hair_i = 0, 0
        self.stage_sel, self.st_page, self.st_game = None, 0, G.SELECTABLE[0]    # stages tab: 0 yours, 1 the game's
        self.model, self.sent, self.view_img, self.last_view = None, None, None, None
        self.view_kept = False
        self.view_of = None     # whose model the preview shows: it keeps its view until that is another one
        self.work, self.results = queue.Queue(), queue.Queue()
        self.gb = dict(mods=None, error=None, sel=0, info={}, pics={}, busy=None, wanted=set())
        self.problems, self.lib = [], None
        self.inbox, self.link_next, self.link_go = None, 0, None
        self.up = dict(state=None, info=None, error=None, part=0)     # new versions (updater.py)
        self.restart = None                # the new program, started when this one has closed
        self.deaf = 0                      # keys typed in the browser when a link comes in are not for this window
        self.pad_last, self.pad_next = 0, 0
        self.skin = None
        self.files = None
        self.quiet = bool(os.environ.get('DOA4MM_QUIET'))
        self.preview = Preview(self.find_exe())
        self.tx_init()
        self.me_init()
        threading.Thread(target=self.worker, daemon=True).start()
        for ev, fn in (('<Configure>', lambda e: self.resized()), ('<Motion>', self.on_move), ('<Button-1>', self.on_down),
                       ('<B1-Motion>', self.on_drag), ('<ButtonRelease-1>', self.on_up), ('<Button-3>', self.on_down3),
                       ('<B3-Motion>', self.on_drag3), ('<MouseWheel>', self.on_wheel), ('<Double-Button-1>', self.on_double)):
            self.canvas.bind(ev, fn)
        root.bind('<Key>', self.on_key)
        root.protocol('WM_DELETE_WINDOW', self.close)

    # ------------------------------------------------------------ set-up

    def find_exe(self):
        for p in (self.conf.get('exe'), HERE / 'doa4pc.exe', HERE.parents[1] / 'build' / 'Release' / 'doa4pc.exe'):
            if p and Path(p).is_file():
                return str(p)

    def set_game(self, folder):
        files = GameFiles(folder, self.cache)
        self.skin = Skin(files)
        self.files = files
        self.conf['game'] = str(folder)
        self.preview.set_xex(p for d in (Path(folder), Path(folder).parent) for p in (d / 'default.xex', d / 'default_.xex'))
        if self.lib:
            self.lib.game = files

    def set_mods(self, folder):
        folder = Path(folder)
        if not (folder / M.INI).is_file() and (folder / 'DOA4Mods').is_dir():
            folder = folder / 'DOA4Mods'   # the game folder was chosen
        self.lib = M.Library(folder, self.files)
        self.conf['mods'] = str(folder)
        self.look_edit, self.mat_edit, self.me_all, self.cur, self.stage_sel = {}, {}, {}, None, None
        if not self.lib.exists:
            r = self.do(lambda: newini.generate(self.lib))
            if r:
                self.say('This folder had no doa4lr.ini, so a new one was made. It lists the %d costumes and stages found in the folder' % len(r[0]), WHITE, 8)
        else:
            self.changed()

    def start(self):
        """the folders, asked for when they are not known; False: the user gave up"""
        near = os.environ.get('DOA4MM_NEAR')   # the folder of DOA4ModManager.exe
        guess = [self.conf.get('game'), *([near, Path(near).parent] if near else []), HERE.parents[2] if len(HERE.parents) > 2 else None, HERE]
        while not self.skin:
            for g in guess:
                try:
                    if g and Path(g).is_dir():
                        self.set_game(g)
                        break
                except (OSError, ValueError, FileNotFoundError):
                    pass
            if self.skin:
                break
            if not messagebox.askokcancel('DOA4 Mod Manager', 'Please choose your Dead or Alive 4 game folder. It has default.xex and the .afs files in it, or an extracted "dat" folder.\n\nThis program uses the game\'s own graphics for its menus.'):
                return False
            guess = [filedialog.askdirectory(title='Dead or Alive 4 game folder')]
        if self.conf.get('mods') and Path(self.conf['mods']).is_dir():
            self.set_mods(self.conf['mods'])
        else:
            self.welcome()
        self.save_conf()
        self.tick()
        if self.conf.get('update_check', True) and not self.quiet:
            self.up_check(False)
        return True

    def welcome(self):
        self.modal = dict(kind='menu', title='DOA4MODS FOLDER', lines=[
            'Where is your DOA4Mods folder? It holds your costume files (.tpr and .cat) and the mod list, doa4lr.ini.',
            'Use a folder on this PC, then copy it to your console when you are done. If it has no mod list yet, one is made for you.'],
            items=[('Choose the folder...', self.ask_mods)], sel=0, must=True)
        self.dirty = True

    def ask_mods(self):
        d = filedialog.askdirectory(title='DOA4Mods folder', initialdir=self.conf.get('mods') or None)
        if d:
            self.set_mods(d)
            self.save_conf()
        elif not self.lib:
            self.welcome()

    def ask_game(self):
        d = filedialog.askdirectory(title='Dead or Alive 4 game folder', initialdir=self.conf.get('game') or None)
        if d:
            try:
                self.set_game(d)
                self.save_conf()
                self.say('Game files found')
            except (OSError, ValueError):
                self.say('This is not a DOA4 game folder: the menu graphics were not found in it', RED)

    def save_conf(self):
        self.conf['char'] = self.char
        try:
            self.settings_file.write_text(json.dumps(self.conf, indent=1), 'utf-8')
        except OSError:
            pass

    def close(self):
        n = sum(1 for k in set(self.look_edit) | set(self.mat_edit) | self.me_keys() if self.unsaved(k))
        if n and not messagebox.askokcancel('DOA4 Mod Manager', 'You changed %d costume(s) and did not save. Close anyway and lose the changes?' % n):
            return
        self.closed = True
        self.old_end()
        self.save_conf()
        self.preview.stop()
        self.root.destroy()

    # ------------------------------------------------------------ work in the background

    def worker(self):
        while True:
            job, done = self.work.get()
            try:
                r = (job(), None)
            except Exception as e:  # shown to the user
                r = (None, e)
            self.results.put((done, r))

    def later(self, job, done):
        self.work.put((job, done))

    def tick(self):
        if self.closed:
            return
        try:
            while not self.results.empty():
                done, (value, error) = self.results.get()
                done(value, error)
                if self.closed:     # an update was installed
                    return
                self.dirty = True
            if self.toast and time.time() > self.toast[2]:
                self.toast, self.dirty = None, True
            self.pad()
            self.link_tick()
            self.hold()
            if self.dirty:
                self.dirty = self.field_dirty = False
                self.redraw()
            elif self.field_dirty:
                self.field_dirty = False
                self.redraw_field()
            if self.old and not self.modal:
                self.old_end()
            self.me_tick()
            self.show_view()
            self.tx_tick()
        except Exception:
            traceback.print_exc()
        self.root.after(15, self.tick)

    def say(self, text, color=GREEN, secs=5):
        self.toast, self.dirty = (text, color, time.time() + secs), True

    def do(self, fn, text=None):
        """an edit of the manifest, with its error on screen"""
        try:
            r = fn()
        except Exception as e:
            self.say('That did not work: %s' % (e or type(e).__name__), RED, 8)
            self.dirty = True
            return None
        self.changed()
        if text:
            self.say(text % r if '%s' in text else text)
        return r if r is not None else True

    def changed(self):
        self.problems = self.lib.check()
        self.sent = None
        self.dirty = True

    # ------------------------------------------------------------ costumes

    def game_section(self, model):
        """one of the game's costumes, as if it was in the manifest"""
        s = Section(model, 0, False, '')
        cid = G.PREFIX.get(model[:3])
        s.keys = [('char', str(cid), 0), ('model', model, 0)]
        h = G.hair_of(model, cid)
        if h:
            s.keys.append(('hair', h, 0))
        return s

    def section(self, key=None):
        key = key or self.cur
        if not key or not self.lib:
            return None
        if key[0] == 'stage':
            s = Section(key[1], 0, False, '')
            s.keys = [('stage', key[1], 0)]
            return s
        return self.lib.ini.find(key[1]) if key[0] == 'sec' else self.game_section(key[1])

    def cur_stage(self):
        """the editors show a stage, not a costume"""
        s = self.section()
        return s if s and self.lib.is_stage(s) else None

    def costume_rows(self):
        """[(kind, ...)] of the list: ('head', text) or ('row', key, section)"""
        game, out = GAMES[self.game_tab][0], []
        cs = [s for s in self.lib.costumes() if self.char is None or s.get('char') == str(self.char)]
        for g, name in (('1', 'DOA1 ULTIMATE'), ('hc', 'DOA2 HARDCORE'), ('2', 'DOA2 ULTIMATE'), ('3', 'DOA3')):
            old = [s for s in cs if self.lib.game_of(s) == g]
            if game == g or not game and old:
                out += [('head', name, len(old))] + [('row', ('sec', s.name), s) for s in old]
        if game in ('', 'mod'):
            cs = [s for s in cs if not self.lib.game_of(s)]
            for name, those in ('NEW COSTUMES', [s for s in cs if self.lib.is_new(s)]), ('RECOLORS', [s for s in cs if not self.lib.is_new(s)]):
                out += [('head', name, len(those))] + [('row', ('sec', s.name), s) for s in those]
        if game == '4' or not game and self.char is not None:
            of = [self.char] if self.char is not None else sorted(G.CHARS, key=lambda k: G.CHARS[k][0])
            disc = [m for c in of for m in sorted(G.DISC) if m[:3] == G.CHARS[c][1]]
            out += [('head', "THE GAME'S COSTUMES", len(disc))] + [('row', ('game', m), None) for m in disc]
        return out

    def next_game(self, k=None):
        """the costumes of one game only"""
        self.game_tab, self.col, self.dirty = (self.game_tab + 1) % len(GAMES) if k is None else k, 1, True
        self.scroll['list'] = 0
        self.ensure_cur()

    def keys_shown(self):
        return [r[1] for r in self.costume_rows() if r[0] == 'row']

    def ensure_cur(self):
        if self.tab in MODEL and self.cur_stage():
            return
        keys = self.keys_shown()
        if self.cur not in keys:
            self.cur = keys[0] if keys else None
            self.part_i = self.hair_i = 0

    def select(self, key):
        if key != self.cur:
            self.cur, self.part_i, self.hair_i = key, 0, 0
            self.dirty = True

    def pick_char(self, c):
        self.char, self.cur = c, None
        self.scroll['list'] = 0
        self.ensure_cur()
        self.dirty = True

    def title(self, key=None):
        key = key or self.cur
        if not key:
            return ''
        if key[0] == 'stage':
            return G.STAGES[key[1]][0]
        s = self.section(key) if key[0] == 'sec' else None
        return s.get('name') if s and self.lib.is_stage(s) and s.get('name') else key[1]

    # the model the preview shows and its materials
    def load_model(self):
        if self.modal and self.modal['kind'] == 'old':
            return self.old_model()
        s = self.section()
        if not s:
            self.model = None
            return
        if self.modal and self.modal['kind'] == 'heads':
            s = self.with_head(s, self.modal['shown'])
        f = self.lib.files(s, 0 if self.modal and self.modal['kind'] == 'heads' else self.hair_i)     # that window shows one head by itself
        if self.lib.is_stage(s):
            return self.load_stage(s, f)
        paths = [str(f[k][0]) if k in f and f[k][0] else '' for k in ('tpr', 'cat', 'tpr2', 'cat2')]
        if self.model and self.model['paths'] == paths and self.model['char'] == s.get('char'):
            return
        mats = []
        try:
            cid = int(s.get('char', '-1'))
        except ValueError:
            cid = -1
        for p in (0, 1):
            if paths[2 * p]:
                try:
                    for o, m, v in M.meshes(paths[2 * p], shine.table(cid, paths[2 * p + 1] or None)):
                        mats.append(((p, o, m), v))
                except (ValueError, OSError, IndexError, shine.struct.error):
                    pass
        self.model = dict(paths=paths, char=s.get('char'), mats=mats, base=dict(mats), hidden=self.hidden_parts(paths))
        self.part_i = min(self.part_i, max(0, len(mats) - 1))
        self.sent = None

    @staticmethod
    def hidden_parts(paths):
        """{(body 0 or head 1, object): where it is seen instead of on the model}"""
        out = {}
        for p in (0, 1):
            try:
                out.update({(p, o): v for o, v in M.hidden_objects(paths[2 * p + 1]).items()} if paths[2 * p + 1] else {})
            except OSError:
                pass
        return out

    def load_stage(self, s, f):
        paths = [str(f['tpr'][0] or ''), '', '', '']
        if self.model and self.model['paths'] == paths and self.model.get('stage') == s.get('stage'):
            return
        mats = []
        try:        # only the parts the game gives a shine
            mats = [((0, o, m), v) for o, m, v in M.meshes(paths[0]) if v[3] > 0] if paths[0] else []
        except (ValueError, OSError, IndexError, shine.struct.error):
            pass
        self.model = dict(paths=paths, char=None, mats=mats, base=dict(mats), stage=s.get('stage'), dat=str(f['dat'][0] or ''),
                          number=self.lib.stage_number(s, paths[0]) if paths[0] else -1)
        self.part_i, self.sent = min(self.part_i, max(0, len(mats) - 1)), None

    def look_of(self, key=None):
        key = key or self.cur
        if key in self.look_edit:
            return self.look_edit[key]
        return self.lib.look(self.section(key))

    def mats_of(self, key=None):
        """what is set on top of the game's values: the manifest's lines, with the edits"""
        key = key or self.cur
        if key in self.mat_edit:
            return self.mat_edit[key]
        return self.lib.materials(self.section(key))

    def unsaved(self, key):
        s = self.section(key)
        if not s:
            return False
        return any(w['ops'] for q, w in self.me_all.items() if q[0] == key) or (key in self.look_edit and M.Library.look_text(*self.look_edit[key]) != M.Library.look_text(*self.lib.look(s))) or \
            (key in self.mat_edit and M.Library.material_lines(self.mat_edit[key]) != M.Library.material_lines(self.lib.materials(s)))

    def view_box(self):
        """where the 3D view is; the buttons of view_buttons go under it"""
        b = self.view_frame()
        return b and self.over_buttons(b)

    def over_buttons(self, b):
        return b[:3] + (b[3] - 34 * any(self.view_has),)

    def view_frame(self):
        if self.lib and self.modal and self.modal['kind'] == 'old':
            return None if self.modal.get('stages') else SMALL_VIEW
        if (self.modal and self.modal['kind'] != 'heads') or not self.cur or not self.lib:
            return None   # (the head list leaves it free: it shows the head under the cursor)
        return SMALL_VIEW if self.tab == COSTUMES else BIG_VIEW if self.tab in (ALPHA, SPECULAR, EFFECTS) else TEX_VIEW if self.tab == TEXTURES else None

    def show_view(self):
        """the preview: what to show goes to the viewer, its newest frame onto the window"""
        box = self.view_box()
        self.view_state_now = 'off'
        if not box or not self.preview.available():
            if self.canvas.itemcget(self.view_item, 'state') != 'hidden':
                self.canvas.itemconfigure(self.view_item, state='hidden')
                self.preview.send('pause 1')
            return
        now = self.cur, self.hair_i, self.tab, id(self.model), self.modal and (self.modal['kind'], self.modal.get('shown'))
        if not self.model or self.dirty or now != self.looked[0] or time.time() > self.looked[1] or now[4]:     # looking at the files takes time: not for every frame
            self.load_model()
            self.looked = (*now[:3], id(self.model), now[4]), time.time() + .5
        if not self.model or not self.model['paths'][0]:
            self.canvas.itemconfigure(self.view_item, state='hidden')
            return
        s = self.section()
        old = bool(self.modal and self.modal['kind'] == 'old')
        look = None if old else self.look_of() if self.tab == ALPHA or (self.tab == COSTUMES and self.lib.is_alpha(s)) else None
        mats = {} if old else self.mats_of()
        w = None if old else self.me_on()
        want = (tuple(self.model['paths'] if old else self.me_shown()), str(look), str(sorted((w['looks'] if w else mats).items())) + ('' if old else self.me_wet_key()))
        x, y = self.off[0] + (box[0] + 2) * self.scale, self.off[1] + (box[1] + 2) * self.scale
        w, h = int((box[2] - box[0] - 4) * self.scale), int((box[3] - box[1] - 4) * self.scale)
        k = min(1.0, 1024 / max(w, h, 1))
        size = (max(16, int(w * k)), max(16, int(h * k)))
        hidden = self.canvas.itemcget(self.view_item, 'state') == 'hidden'
        if not self.preview.start():
            return
        if self.preview.loads == 0:   # a new viewer: it knows nothing yet
            self.sent = None
        fresh = self.sent is None or self.sent[0][0] != want[0] or self.preview.loads == 0
        if self.sent is None:
            self.preview.send('anim %d' % self.anim)
            self.preview.send('taunt %d' % self.taunt)
        if hidden or (self.sent and self.sent[1] != size):
            self.preview.send('pause 0')
            self.preview.send('size %d %d' % size)
        if self.sent != (want, size):
            if self.sent is None or fresh:
                if self.model.get('loaded') != want[0] or self.preview.loads == 0:
                    stage, key = self.model.get('stage'), None if old else self.cur
                    keep = key is not None and key == self.view_of and self.preview.loads > 0
                    self.view_of, self.view_kept = key, keep
                    if stage:
                        self.preview.stage(want[0][0], self.model['dat'], self.model['number'], keep)
                    else:
                        self.preview.load(*want[0], keep=keep)
                    c = self.model['char'] or ''
                    self.preview.send('lights ' + ' '.join('%g' % x for x in LIGHTS[int(c) if c.isdigit() and int(c) < len(LIGHTS) else 5]))
                    self.model['loaded'] = want[0]
                    self.tx_resend()
                    for (p, o, m), v in () if stage else self.model['mats']:
                        self.shown_colors[(p, o, m)] = None
                self.preview.send('size %d %d' % size)
            for (p, o, m), v in self.model['mats']:
                now = mats.get((p, o, m), v[:4])
                if not old and not self.model.get('stage'):
                    v = self.me_wet((p, o, m), self.me_values((p, o, m), v))
                    now = list(v[:4])
                    if self.shown_colors.get((p, o, m)) != v[4:12]:
                        self.preview.send('color %d %d %d %s' % (p, o, m, ' '.join('%g' % x for x in v[4:12])))
                        self.shown_colors[(p, o, m)] = v[4:12]
                if fresh and self.model.get('stage') and (p, o, m) not in mats:
                    self.shown_mats[(p, o, m)] = list(now[:4])      # a stage's own values are in its file
                elif fresh or self.shown_mats.get((p, o, m)) != now:
                    self.preview.send('mat %d %d %d %g %g %g %g' % ((p, o, m) + tuple(now[:4])))
                    self.shown_mats[(p, o, m)] = list(now[:4])
            t, a = look or (G.TINT, G.AURA)
            self.preview.send('look %d %s' % (look is not None, ' '.join('%g' % v for v in list(t) + list(a))))
            self.sent = (want, size)
        st = self.view_state_now = self.preview.state()
        if st != getattr(self, 'view_state', None):
            self.view_state, self.dirty = st, True
        if hidden:
            self.preview.last = None        # the same picture counts too
        f, start = self.preview.frame() if time.time() > self.view_next else None, time.time()
        if f and st == 'shown':
            has = self.preview.has()
            if has != self.view_has:
                self.view_has, self.dirty = has, True
        if st == 'shown' and (f or hidden):
            if f:
                self.last_view = f
                if f.size != (w, h):
                    f = f.resize((w, h), Image.BILINEAR)
                if self.view_img and (self.view_img.width(), self.view_img.height()) == (w, h):
                    self.view_img.paste(f)
                else:
                    self.view_img = ImageTk.PhotoImage(f)
                    self.canvas.itemconfigure(self.view_item, image=self.view_img)
                if hidden or self.view_at != (x, y):
                    self.view_at = x, y
                    self.canvas.coords(self.view_item, x, y)
                    self.canvas.itemconfigure(self.view_item, state='normal')
            if f:
                self.view_next = time.time() + 1.2 * (time.time() - start)     # the rest of the window needs its time too
        elif st != 'shown' and not hidden and not (st == 'loading' and self.view_kept):      # after a change the last picture stays until the new one is there
            self.canvas.itemconfigure(self.view_item, state='hidden')
            self.preview.send('pause 0')

    view_at, view_next, looked = None, 0, (None, 0)
    shown_mats, shown_colors = {}, {}
    anim, taunt, view_has = True, False, (False, False)

    def play(self, what):
        """the texture animations or the taunt effects of the costume on show, on or off"""
        if self.view_has[what == 'taunt']:
            setattr(self, what, not getattr(self, what))
            self.preview.send('%s %d' % (what, getattr(self, what)))
            self.dirty = True

    def view_buttons(self, im, box):
        """under the preview, only when the costume has them"""
        x = box[2] - 8
        for has, what, label, on, tip in ((self.view_has[1], 'taunt', 'TAUNT EFFECT', self.taunt, 'Show the light or the fire that this costume has after a taunt'),
                                          (self.view_has[0], 'anim', 'TEXTURE ANIMATION', self.anim, 'Play or stop the moving textures of this costume')):
            if has:
                w = 150 if what == 'taunt' else 190
                self.btn(im, (x - w, box[3] - 30, x, box[3] - 5), label + (': ON' if on else ': OFF'), lambda k=what: self.play(k), tip, on=on, size=13)
                x -= w + 8

    # ------------------------------------------------------------ drawing

    def resized(self):
        w, h = self.canvas.winfo_width(), self.canvas.winfo_height()
        self.scale = max(.1, min(w / W, h / H))
        self.off = (int((w - W * self.scale) / 2), int((h - H * self.scale) / 2))
        self.dirty = self.tx_stale = True

    def hit(self, box, fn, tip='', name=None):
        """a place that can be clicked; True when the mouse is on it"""
        name = name or (box, tip)
        self.hits.append((box, fn, tip, name))
        return self.hover == name and (not self.modal or self.in_modal)

    def picture(self):
        """the whole window as a 1280x720 picture (the preview goes on top of it)"""
        self.hits, self.in_modal = [], False
        im = self.skin.backdrop(self.tab).copy()
        self.tip = ''
        self.draw_frame(im)
        if self.lib:
            (self.draw_costumes, self.draw_alpha, self.draw_specular, self.draw_textures, self.draw_stages, self.draw_music, self.draw_banana, self.draw_options, self.draw_effects)[self.tab](im)
            if self.tab in MODEL:
                self.me_pages(im, MODEL.index(self.tab))
        if self.modal:
            box = {COSTUMES: SMALL_VIEW, ALPHA: BIG_VIEW, SPECULAR: BIG_VIEW, EFFECTS: BIG_VIEW, TEXTURES: TEX_VIEW}.get(self.tab)
            if box and self.last_view and self.cur and self.modal['kind'] != 'old':
                box = self.over_buttons(box)
                im.paste(self.last_view.resize((box[2] - box[0] - 4, box[3] - box[1] - 4)), (box[0] + 2, box[1] + 2))
            view = im.crop(SMALL_VIEW) if self.modal['kind'] in ('heads', 'old') else None
            im = dim(im)
            if view:
                im.paste(view, SMALL_VIEW[:2])
            self.hits, self.in_modal, self.tip = [h for h in self.hits if h[3][0] == 'key'], True, ''     # the footer stays
            self.draw_modal(im)
        if self.lib and self.view_frame():
            self.view_buttons(im, self.view_frame())
        self.draw_tip(im)
        return im

    def redraw(self):
        im = self.whole = self.picture()
        self.put_tiles(im)
        if self.field_item:
            self.canvas.itemconfigure(self.field_item, state='hidden')

    def put_tiles(self, im):
        """the picture onto the window. Only the pieces that changed: a whole window takes too long"""
        k = self.scale
        w, h = max(1, round(W * k)), max(1, round(H * k))
        at = w, h, self.off
        px = np.frombuffer(im.tobytes(), np.uint64).reshape(H, W * 3 // 8)      # eight bytes at a time
        if self.tiled and self.tiled[0] == at:
            new = px != self.tiled[1]
            if not new.any():
                return
        else:
            new = None
            if not self.tiled or self.tiled[0][:2] != at[:2]:
                for t in self.tiles:
                    self.canvas.delete(t[0])
                xs, ys = ([round(n * i / 8) for i in range(9)] for n in (w, h))
                self.tiles = [[None, None, (x0, y0, x1, y1)] for y0, y1 in zip(ys, ys[1:]) for x0, x1 in zip(xs, xs[1:]) if x1 > x0 and y1 > y0]
        more = 0 if k == 1 else math.ceil(max(3, 2 * k)) + 1        # what the scaling of a piece reads around it
        for t in self.tiles:
            x0, y0, x1, y1 = t[2]
            a0, b0, a1, b1 = max(0, x0 - more), max(0, y0 - more), min(w, x1 + more), min(h, y1 + more)
            box = a0 * W / w, b0 * H / h, a1 * W / w, b1 * H / h
            if new is not None and not new[int(box[1]):math.ceil(box[3]), int(box[0]) * 3 // 8:math.ceil(box[2] * 3 / 8)].any():
                continue
            if k == 1:
                part = im.crop(t[2])
            else:
                part = im.resize((a1 - a0, b1 - b0), Image.LANCZOS if k < 1 else Image.BICUBIC, box).crop((x0 - a0, y0 - b0, x1 - a0, y1 - b0))
            if t[1] is None:
                t[1] = ImageTk.PhotoImage(part)
                t[0] = self.canvas.create_image(0, 0, anchor='nw', image=t[1])
                self.canvas.tag_lower(t[0])
            else:
                t[1].paste(part)
            if new is None:
                self.canvas.coords(t[0], self.off[0] + x0, self.off[1] + y0)
        self.tiled = at, px

    whole, field_item, field_dirty = None, None, False

    def redraw_field(self):
        """while typing or selecting only the text box is drawn again: the whole window takes too long"""
        m, hits = self.modal, self.hits
        if not m or m['kind'] != 'text' or 'field' not in m or not self.whole:
            return self.redraw()
        self.hits = []
        self.draw_field(self.whole, m['box'])
        self.hits = hits
        k, b = self.scale, m['box']
        x0, y0, x1, y1 = int(b[0] * k), int(b[1] * k), min(round(W * k), int(b[2] * k) + 1), min(round(H * k), int(b[3] * k) + 1)
        im = self.whole.crop(b) if k == 1 else self.whole.resize((x1 - x0, y1 - y0), Image.LANCZOS if k < 1 else Image.BICUBIC, (x0 / k, y0 / k, min(W, x1 / k), min(H, y1 / k)))
        if k == 1:
            x0, y0 = b[:2]
        self.field_image = ImageTk.PhotoImage(im)
        if not self.field_item:
            self.field_item = self.canvas.create_image(0, 0, anchor='nw')
        self.canvas.itemconfigure(self.field_item, image=self.field_image, state='normal')
        self.canvas.coords(self.field_item, self.off[0] + x0, self.off[1] + y0)
        self.canvas.tag_raise(self.field_item)

    def draw_frame(self, im):
        s = self.skin
        s.put(im, s.chrome(TABS[self.bar()], 'big', 28), 40, 28)
        t = s.chrome('DOA MOD MANAGER', 'big', 24)
        s.put(im, t, 1240 - t.width, 30)
        # the tabs
        x, size = 46, 26
        while size > 16 and sum(s.chrome(t, 'small', size).width for t in TABS) > 1104 - 20 * len(TABS):
            size -= 1
        gap = (1104 - sum(s.chrome(t, 'small', size).width for t in TABS)) // len(TABS)
        for i, name in enumerate(TABS):
            hot = self.hover == ('tab', i)
            lab = s.chrome(name, 'small', size, None if i == self.bar() else (.85, .9, .95) if hot else (.5, .54, .56))
            if i == self.bar():
                s.glow(im, (x - 8, 97, x + lab.width + 22, 125))
            s.put(im, lab, x, 111 - size // 2)
            self.hit((x - 6, 94, x + lab.width + 6, 126), lambda i=i: self.go_bar(i), '', ('tab', i))
            x += lab.width + gap
        # the footer
        s.put(im, s.base.image(29).crop((0, 0, 384, 46)), 60, 668, .85)
        x, keys = 1236, self.keys_help()
        for key, what, cmd in reversed(keys):
            w, k = s.width(what, 19), s.width(key, 15) + 18
            x0 = x - w - k - 8
            hot = self.hover == ('key', key)
            s.text(im, x - w, 672, what, 19, YELLOW if hot else WHITE)
            im.paste((12, 14, 16), (x0, 668, x0 + k, 694))
            im.paste((70, 76, 80) if hot else (44, 48, 52), (x0 + 1, 669, x0 + k - 1, 691))
            s.text(im, x0 + k / 2, 673, key, 15, WHITE, 'c', False)
            self.hits.append(((x0, 664, x, 698), lambda c=cmd: self.modal_key(c, '') if self.modal else self.command(c), '', ('key', key)))
            x = x0 - (24 if len(keys) < 6 else 14)      # the logo is on the left

    def keys_help(self):
        """(key, what it does, command) of the footer; each can be clicked"""
        if self.modal and self.modal['kind'] == 'news':
            u = self.up
            if u['state'] == 'get':
                return [('Esc', 'Cancel', 'B')]
            return ([('Enter', 'Update now' if os.environ.get('DOA4MM_EXE') else 'Open download page', 'A'), ('F', 'Skip this version', 'X')] if u['info'] and u['info']['new'] else
                    [('Enter', 'Try again', 'A')] if u['error'] else []) + [('Up / Down', 'Scroll', 'Down'), ('Esc', 'Close', 'B')]
        if self.modal and self.modal['kind'] in ('heads', 'old'):
            return [('Enter', 'Add / remove', 'A'), ('F', 'Done', 'X'), ('Esc', 'Cancel', 'B')] if self.modal['kind'] == 'heads' else [('Enter', 'Select', 'A')] + (
                [('H', 'Next hairstyle', 'H')] if any(c.others for c in self.modal['costumes']) else []) + [('F', 'Import', 'X'), ('Esc', 'Back', 'B')]
        if self.modal and self.modal['kind'] == 'text':
            return [('Enter', 'OK', 'A'), ('Esc', 'Cancel', 'B')]
        if self.modal:
            return [('Enter', 'Select', 'A')] + ([] if self.modal.get('must') else [('Esc', 'Back', 'B')])
        return {COSTUMES: [('Enter', 'Options', 'A'), ('Space', 'On / off', 'X'), ('T', 'Select', 'tick'), ('Ins', 'Add files', 'Y'), ('Del', 'Remove', 'Del'), ('P', 'Next game', 'page')],
                ALPHA: [('Enter', 'Select', 'A'), ('F', 'Face / body', 'X'), ('C', 'Choose costume', 'Y')],
                SPECULAR: [('Enter', 'Select', 'A'), ('F', 'Show part', 'X'), ('C', 'Choose stage' if self.cur_stage() else 'Choose costume', 'Y')],
                EFFECTS: [('Enter', 'Select', 'A'), ('F', 'Face / body', 'X'), ('Ctrl+Z', 'Undo', 'undo'), ('C', 'Choose costume', 'Y')],
                TEXTURES: [('Up / Down', 'Texture', 'Down'), ('F', 'Show on model', 'X'), ('Ctrl+Z', 'Undo', 'undo'), ('C', 'Choose stage' if self.cur_stage() else 'Choose costume', 'Y')],
                STAGES: [('Enter', 'Options', 'A')] + ([] if self.st_page else [('Space', 'On / off', 'X'), ('Ins', 'Import', 'Y'), ('Del', 'Remove', 'Del')]) + [('P', 'Original stages' if not self.st_page else 'My stages', 'page')],
                MUSIC: [('Enter', 'Choose song' if self.mu_page else 'Options', 'A')] + [('Space', 'Listen', 'X')] + ([] if self.mu_page else [('Insert', 'Add song', 'Y')]) + [('Left / Right', 'Page', 'Right' if not self.mu_page else 'Left')],
                BANANA: [('Enter', 'Install', 'A'), ('O', 'Open page', 'X'), ('F5', 'Refresh', 'Y')],
                OPTIONS: [('Enter', 'Change', 'A'), ('Ctrl+Z', 'Undo', 'X')]}[self.tab]

    def draw_tip(self, im):
        s = self.skin
        text, color = self.tip, WHITE
        for box, fn, tip, name in self.hits:
            if name == self.hover and tip:
                text = tip
        if self.toast:
            text, color = self.toast[0], self.toast[1]
        elif not text and self.lib and not self.modal:
            stop = [p for p in self.problems if p[0] == 'stop']
            if stop:
                text, color = 'The game cannot read your mod list (doa4lr.ini). Problem in [%s]: %s' % stop[0][1:], RED
        if text:
            if s.width(text, 20) <= 1140:
                lines, size, y = [text], 20, 612
            else:                       # a long one: two lines of smaller letters
                lines, size, y = s.wrap(text, 16, 1140, 2), 16, 605
            w = max(s.width(x, size) for x in lines) + 60
            s.dark(im, (640 - w / 2, 602 if len(lines) > 1 else 606, 640 + w / 2, 643 if len(lines) > 1 else 640), .8, (0, 0, 0), None)
            for k, line in enumerate(lines):
                s.text(im, 640, y + 18 * k, line, size, color, 'c', width=1150)

    def panel(self, im, box, title=None):
        self.skin.dark(im, box)
        if title:
            self.skin.put(im, self.skin.chrome(title, 'small', 24), box[0] + 12, box[1] + 6)

    def btn(self, im, box, label, fn, tip='', on=False, enabled=True, size=16):
        if not enabled:         # it still says what it is for, or why it cannot be used now
            fn = (lambda: self.say(tip, DIM, 6)) if tip else (lambda: None)
        hot = self.hit(box, fn, tip, ('btn', label, box)) and enabled
        self.skin.plate(im, box, label, size, 'off' if not enabled else 'on' if on else 'hot' if hot else '')

    def rows_view(self, im, name, box, count, height, sel, draw):
        """a scrolling list: draw(k, (x0, y0, x1, y1)) for every row that is on screen"""
        x0, y0, x1, y1 = box
        n = int((y1 - y0) // height)
        top = max(0, min(self.scroll.get(name, 0), count - n))
        if sel is not None and self.scroll.get((name, 'sel')) != sel:
            top = min(max(top, sel - n + 1), sel)
            if sel <= 1:
                top = 0
            self.scroll[(name, 'sel')] = sel
        self.scroll[name] = top
        self.scroll[(name, 'box')] = box
        for k in range(top, min(count, top + n)):
            y = y0 + (k - top) * height
            draw(k, (x0, y, x1 - (12 if count > n else 0), y + height))
        if count > n:
            h = y1 - y0
            im.paste((30, 40, 44), (x1 - 8, y0, x1 - 2, y1))
            a, b = y0 + h * top // count, y0 + h * (top + n) // count
            im.paste((170, 182, 188), (x1 - 8, a, x1 - 2, b))
            if top:
                self.skin.put(im, self.skin.arrow('up', 18), (x0 + x1) / 2 - 9, y0 - 12)
            if top + n < count:
                self.skin.put(im, self.skin.arrow('down', 18), (x0 + x1) / 2 - 9, y1 - 8)

    def problem(self, name):
        for level, sec, text in self.problems:
            if sec == name and level != 'warn':
                return text

    # -- COSTUMES
    def draw_costumes(self, im):
        s = self.skin
        self.ensure_cur()
        used = {}
        for c in self.lib.costumes():
            used[c.get('char')] = used.get(c.get('char'), 0) + 1
        # the fighters
        ids = [None] + [k for k in sorted(G.CHARS, key=lambda k: G.CHARS[k][0])]
        for k, c in enumerate(ids):
            x, y = 40 + k % 3 * 92, TOP + k // 3 * 58
            on = c is None or str(c) in used
            hot = self.hit((x, y, x + 88, y + 54), lambda c=c: self.pick_char(c), 'All fighters' if c is None else G.CHARS[c][0])
            im.paste(s.face(c, 88, 54, on or hot or c == self.char), (x, y))
            if c is None:
                im.paste((20, 28, 32), (x, y, x + 88, y + 54))
                s.text(im, x + 44, y + 15, 'ALL', 24, WHITE, 'c')
            elif on:
                s.text(im, x + 84, y + 34, str(used[str(c)]), 18, YELLOW, 'r')
            if c == self.char:
                col = (255, 214, 60) if self.col == 0 else (90, 130, 255)
                for e in range(3):
                    s_ = (x - e + 1, y - e + 1, x + 86 + e, y + 52 + e)
                    ImageDraw.Draw(im).rectangle(s_, outline=col)
        # the list
        box = (330, TOP, 784, BOTTOM)
        self.panel(im, box)
        x = 338
        for k, (_, label, tip) in enumerate(GAMES):
            x, at = x + 23 + 9 * len(label), x
            self.btn(im, (at, TOP + 8, x - 4, TOP + 34), label, lambda k=k: self.next_game(k), tip, on=k == self.game_tab, size=14)
        rows = self.costume_rows()
        sel = next((i for i, r in enumerate(rows) if r[0] == 'row' and r[1] == self.cur), None)

        def draw(i, b):
            r = rows[i]
            if r[0] == 'head':
                if any(c.isdigit() for c in r[1]):      # the title letters have no numbers
                    s.text(im, b[0] + 12, b[1] + 5, r[1], 19, WHITE)
                else:
                    s.put(im, s.chrome(r[1].replace("'", ''), 'small', 22), b[0] + 8, b[1] + 4)
                s.text(im, b[2] - 12, b[1] + 6, str(r[2]), 18, DIM, 'r')
                im.paste((80, 100, 108), (b[0] + 10, b[3] - 2, b[2] - 10, b[3] - 1))
                return
            key, c = r[1], r[2]
            hot = self.hit(b, lambda: (self.select(key), setattr(self, 'col', 1)), '', ('row', key))
            if key == self.cur:
                s.glow(im, b)
            elif hot:
                s.glow(im, b, (60, 70, 76), .7)
            off, bad = c is not None and c.off, c is not None and self.problem(c.name)
            x = b[0] + 14
            if c is not None:
                on = c.name in self.ticked
                over = self.hit((b[0], b[1], b[0] + 30, b[3]), lambda: self.tick_row(c.name), 'Select several costumes to remove them or give them to another fighter', ('tick', c.name))
                im.paste(WHITE if over else (110, 128, 136), (b[0] + 8, b[1] + 6, b[0] + 25, b[1] + 23))
                im.paste((40, 150, 60) if on else (14, 22, 28), (b[0] + 10, b[1] + 8, b[0] + 23, b[1] + 21))
                x += 20
                im.paste(RED if bad else (90, 96, 98) if off else GREEN, (x, b[1] + 10, x + 8, b[1] + 18))
                x += 18
                if self.char is None and c.get('char', '').isdigit() and int(c.get('char')) in G.CHARS:
                    im.paste(s.face(int(c.get('char')), 42, 24, not off), (x, b[1] + 2))
                    x += 50
            elif self.char is None:
                im.paste(s.face(G.PREFIX[key[1][:3]], 42, 24, True), (x, b[1] + 2))
                x += 50
            name = c.name if c is not None else key[1]
            s.text(im, x, b[1] + 4, name + (' *' if self.unsaved(key) else ''), 19,
                   DIM if off else YELLOW if key == self.cur else WHITE, width=b[2] - x - 130)
            tag = 'OFF' if off else self.kind(c) if c is not None else ''
            s.text(im, b[2] - 12, b[1] + 6, tag, 15, RED if off else BLUE, 'r')
        self.rows_view(im, 'list', (box[0] + 4, box[1] + 40, box[2] - 4, box[3] - 44), len(rows), 29, sel, draw)
        if len(rows) < 2:
            t = {'1': 'No costumes from DOA1 Ultimate yet. Click IMPORT... to add some.',
                 '2': 'No costumes from DOA2 Ultimate yet. Click IMPORT... to add some.',
                 '3': 'No costumes from DOA3 yet. Click IMPORT... to add some.',
                 'hc': 'No costumes from DOA2 Hard*Core yet. Click IMPORT... to add some.'}.get(GAMES[self.game_tab][0], '')
            for k, line in enumerate(s.wrap(t, 17, box[2] - box[0] - 48, 3)):
                s.text(im, box[0] + 24, box[1] + 86 + 24 * k, line, 17, DIM)
        self.btn(im, (box[0] + 12, box[3] - 36, box[0] + 152, box[3] - 8), 'ADD FILES...', self.add_files,
                 'Add a costume from this PC: its .tpr and .cat files, or a .zip / .7z / .rar with them inside')
        self.btn(im, (box[0] + 312, box[3] - 36, box[0] + 452, box[3] - 8), 'IMPORT...', self.old_menu,
                 'Add costumes from DOA1 Ultimate, DOA2 Ultimate, DOA3 or DOA2 Hard*Core, and the stages of DOA1 Ultimate')
        self.btn(im, (box[0] + 162, box[3] - 36, box[0] + 302, box[3] - 8), 'GET MODS', lambda: self.go(BANANA), 'Find and download costumes from GameBanana')
        # the chosen costume
        self.draw_view(im, SMALL_VIEW)
        key, c = self.cur, self.section()
        box = (800, 432, 1240, BOTTOM)
        self.panel(im, box)
        cells = [(814 + i % 4 * 104, 482 + i // 4 * 28) for i in range(16)]

        def cell(i, label, *a, **k):
            x, y = cells[i]
            self.btn(im, (x, y, x + 98, y + 25), label.upper(), *a, size=14 if len(label) < 9 else 13, **k)
        self.ticked = tuple(s_.name for s_ in self.tick_sections()) if self.ticked else ()      # (some may be gone by now)
        if self.ticked:
            n = len(self.ticked)
            s.text(im, 814, 440, '%d costume%s selected' % (n, 's' * (n > 1)), 19, YELLOW)
            for i, (label, fn, tip, ok) in enumerate(self.ticked_actions()):
                cell(i, label, fn, tip, enabled=ok)
            for k, line in enumerate(s.wrap(', '.join(self.ticked), 16, 412, 2)):
                s.text(im, 814, 548 + 20 * k, line, 16, DIM, width=412)
            return
        if not c:
            return
        real = key[0] == 'sec'
        who = G.CHARS.get(int(c.get('char')) if c.get('char', '').isdigit() else -1, ('?',))[0]
        bad = self.problem(c.name) if real else None
        s.text(im, 814, 438, '%s   %s' % (who, 'game costume %s' % key[1] if not real else
                                          'model %s' % c.get('model') if c.get('model') else c.get('tpr') or ''), 17, DIM, width=412)
        hair = c.get('hair') or c.get('extra') or c.get('extra_tpr')
        s.text(im, 814, 460, 'Will not show in the game: ' + bad if bad else 'Heads: ' + (hair or 'its own') if not real or not c.off else
               'Turned off: it does not show in the game', 17, RED if bad else DIM, width=412)
        for i, (label, fn, tip, ok) in enumerate(self.costume_actions()):
            cell(i, label, fn, tip, enabled=ok)

    def kind(self, c):
        t = []
        if self.lib.is_alpha(c):
            t.append('ALPHA')
        if c.get('material'):
            t.append('SPECULAR')
        return ' + '.join(t)

    def costume_actions(self):
        """(button, what it does, tip, can be used)"""
        c, real = self.section(), self.cur and self.cur[0] == 'sec'
        if not c:
            return []
        n = len(self.lib.hair_items(c))
        same = self.beside(c) if real else []
        i = same.index(c.name) if real else -1
        return [('Turn on' if c.off else 'Turn off', self.toggle, 'Hide this costume in the game, or show it again. Nothing is deleted', real),
                ('Rename', self.rename, 'Change the name used in your mod list. The game does not show this name', real),
                ('Heads', self.choose_heads, 'Choose which heads and hairstyles this costume can use, or add your own', real and int(c.get('char', -1)) in G.HAIR),
                ('Fighter', self.ask_fighter, 'Give this costume to another fighter' if real else 'Add this costume to another fighter. The original stays where it is', True),
                ('Alpha', lambda: self.go(ALPHA), 'Make this costume look see-through and glowing, like Alpha-152', True),
                ('Model', lambda: self.go(self.me_page), 'Change its colors, specular, textures, animations and taunt effects', True),
                ('View %d/%d' % (self.hair_i + 1, n) if n > 1 else 'View', self.next_hair, 'Show the next head in the preview', n > 1),
                ('Replace', self.ask_replace, 'Swap the body or the head for another model, such as one you made in Blender', True),
                ('Export', self.export_costume, 'Copy the model files to a folder, so you can open them in Blender: body, head or both', True),
                ('Select', self.tick_row, 'Select this costume. You can select several and remove them or give them to another fighter at once', real),
                ('Remove', self.ask_remove, 'Remove this costume and move its files to the Recycle Bin', real),
                ('Move Up', lambda: self.move(-1), 'Show this costume earlier in the costume list of the game', real and i > 0),
                ('Move Down', lambda: self.move(1), 'Show this costume later in the costume list of the game', real and 0 <= i < len(same) - 1)]

    # -- several costumes at once
    ticked = ()         # the names of the costumes with a tick

    def tick_row(self, name=None):
        """the tick of one costume, or of the chosen one"""
        if name is None:
            if not self.cur or self.cur[0] != 'sec':
                return self.say('This is a costume of the game. You can only select the costumes that you added', YELLOW)
            name = self.cur[1]
        self.ticked = tuple(n for n in self.ticked if n != name) if name in self.ticked else tuple(self.ticked) + (name,)
        self.dirty = True

    def tick_all(self):
        names = [k[1] for k in self.keys_shown() if k[0] == 'sec']
        more = [n for n in names if n not in self.ticked]
        self.ticked = tuple(self.ticked) + tuple(more) if more else tuple(n for n in self.ticked if n not in names)
        self.dirty = True

    def tick_none(self):
        self.ticked, self.dirty = (), True

    def tick_sections(self):
        return [s for s in self.lib.costumes() if s.name in self.ticked]

    def tick_enable(self, on):
        names = [s.name for s in self.tick_sections()]
        self.do(lambda: self.lib.edit(lambda ini: [ini.enable(n, on) for n in names] and None), '%d costumes are %s' % (len(names), 'on' if on else 'off'))

    def ticked_actions(self):
        return [('Remove', self.ask_remove, 'Remove all selected costumes and move their files to the Recycle Bin', True),
                ('Fighter', self.ask_fighter, 'Give all selected costumes to another fighter', True),
                ('Turn on', lambda: self.tick_enable(True), 'Show all selected costumes in the game', True),
                ('Turn off', lambda: self.tick_enable(False), 'Hide all selected costumes in the game. Nothing is deleted', True),
                ('Select all', self.tick_all, 'Select every costume of this list, or none of them if they already are', True),
                ('Cancel', self.tick_none, 'Select none', True)]

    def ask_fighter(self):
        """whose costume should it be?"""
        todo = self.tick_sections() or [self.section()]
        ids = sorted(G.CHARS, key=lambda k: G.CHARS[k][0])
        same = {s.get('char') for s in todo}
        ids = [i for i in ids if same != {str(i)}]
        what = self.title() if len(todo) == 1 else '%d costumes' % len(todo)
        self.modal = dict(kind='menu', title='CHANGE FIGHTER', sel=0,
                          lines=['Who should wear %s?' % what, 'This works best between fighters with a similar body, like Kasumi and Ayane.'],
                          items=[(G.CHARS[i][0], lambda i=i: self.ask_fighter_head(todo, i)) for i in ids])
        self.dirty = True

    def ask_fighter_head(self, todo, char):
        if char not in G.HAIR or not any(self.lib.hair_items(s) for s in todo):
            return self.change_fighter(todo, char, False)
        who = G.CHARS[char][0]
        self.modal = dict(kind='menu', title='CHANGE FIGHTER', sel=0, lines=['Which head should %s have?' % ('it' if len(todo) == 1 else 'they')],
                          items=[("%s's head" % who, lambda: self.change_fighter(todo, char, False)),
                                 ('The head %s now' % ('it has' if len(todo) == 1 else 'they have'), lambda: self.change_fighter(todo, char, True)), ('Cancel', None)])
        self.dirty = True

    def change_fighter(self, todo, char, keep):
        r = self.do(lambda: self.lib.change_fighter(todo, char, keep))
        if not r:
            return
        names, bad = r
        who = G.CHARS[char][0]
        self.ticked = tuple(bad) if len(todo) > 1 else ()
        if names:
            self.show_added(names)
        text = ('%s now has %s' % (who, names[0]) if len(names) == 1 else '%s now has %d more costumes' % (who, len(names))) if names else ''
        if bad:
            text += ('. ' if text else '') + '%s cannot use separate heads, and %s no head: %s' % (who, 'this costume has' if len(bad) == 1 else 'these costumes have', ', '.join(bad))
        elif char == G.ALPHA:
            text += '. Careful: other models on Alpha-152 can crash the game. To get her look, use ALPHA on the normal fighter'
            bad = names
        self.say(text, YELLOW if bad else GREEN, 12 if bad else 6)

    def draw_view(self, im, box):
        s = self.skin
        s.dark(im, box, .9, (9, 14, 15))
        old = bool(self.modal and self.modal['kind'] == 'old')
        if not self.cur and not old:
            return
        mid = ((box[0] + box[2]) // 2, (box[1] + box[3]) // 2 - 10)
        if not self.preview.available():
            text = 'No preview: doa4pc.exe is missing'
        elif old:
            c = self.modal.get('shown')
            got = self.old['made'].get(c.key) if c else ''
            text = got if got and isinstance(got, str) else 'Loading...'
            if self.modal.get('stages') and isinstance(got, list):
                return self.old_picture(im, box, got[0][1])
        else:
            f = self.lib.files(self.section(), self.hair_i)
            text = {'mod': '', 'game': 'No preview: this model was not found in your game folder', 'missing': 'The model file (.tpr) is missing from your mods folder'}[f['tpr'][1]] \
                if not f['tpr'][0] else ''
            st = getattr(self, 'view_state', 'off')
            text = text or ('Loading...' if st in ('loading', 'off', 'shown') else st)
        s.text(im, mid[0], mid[1], text, 18, DIM, 'c', width=box[2] - box[0] - 30)

    def toggle(self):
        c = self.lib.stages() and self.stage() if self.tab == STAGES else self.section()
        if c and (self.tab == STAGES or self.cur[0] == 'sec'):
            off = c.off
            self.do(lambda: self.lib.edit(lambda i: i.enable(c.name, off)), '%s is %s' % (c.name, 'on' if off else 'off'))

    def rename(self):
        c = self.stage() if self.tab == STAGES else self.section()
        if not c:
            return

        def ok(text):
            new = self.do(lambda: self.lib.rename(c.name, text), 'Renamed to %s')
            if new:
                if self.tab == STAGES:
                    self.stage_sel = new
                else:
                    for d in (self.look_edit, self.mat_edit):
                        if ('sec', c.name) in d:
                            d[('sec', new)] = d.pop(('sec', c.name))
                    self.me_all = {(('sec', new) if k[0] == ('sec', c.name) else k[0], k[1]): dict(w, key=('sec', new) if k[0] == ('sec', c.name) else k[0]) for k, w in self.me_all.items()}
                    self.cur = ('sec', new)
        self.ask_text('RENAME', 'Type the new name. Use letters, numbers, _ and - only', c.name, ok)

    @staticmethod
    def with_head(s, head):
        """the costume as it looks with this head"""
        out = Section(s.name, 0, False, '')
        out.keys = [k for k in s.keys if k[0] not in ('hair', 'extra', 'extra_tpr', 'extra_cat')] + ([('hair', head, 0)] if head else [])
        return out

    def choose_heads(self, more=(), new=False):
        """the head list of the chosen costume; more: other costumes to ask about after it; new: just installed"""
        c = self.section()
        cid = int(c.get('char'))
        on = [a if a == b else '%s/%s' % (a, b) for a, b in self.lib.hair_items(c)]
        same = {self.lib.head_key(h): h for h in on}
        heads = [same.pop(self.lib.head_key(h), h) for h in self.lib.heads(cid, c.get('model'))]
        heads = [''] + heads + [h for h in on if h not in heads]        # '': no head
        cat = self.lib.files(c)['cat'][0]
        own = bool(cat) and M.own_head(cat)
        self.modal = dict(kind='heads', title='HEADS', name=c.name, on=on, heads=heads, items=[], more=list(more), shown='',
                          sel=heads.index(on[0]) if on else 0, own=own,
                          lines=(['%s came without a head. Choose the heads it can use, or choose No head to leave it without one.' % c.name] if new else []) + [
                              'Choose one or more. Number 1 is the normal one. You switch to the others on the character select screen.'])
        self.heads_rows()

    def heads_rows(self):
        m = self.modal

        def flip(h):
            if not h:
                m['on'].clear()
            elif h in m['on']:
                m['on'].remove(h)
            elif len(m['on']) >= M.HAIR_MAX or len(', '.join(m['on'] + [h])) > M.HAIR_TEXT:
                self.say('A costume cannot have more heads than this', RED)
            else:
                m['on'].append(h)
            self.heads_rows()
        m['items'] = [(self.head_label(h) if h else 'No extra head (the costume has its own)' if m['own'] else 'No head', lambda h=h: flip(h)) for h in m['heads']]
        m['items'] += [('Add a head from this PC...', self.import_head),
                       ('Done: ' + ('%d head%s' % (len(m['on']), 's' * (len(m['on']) > 1)) if m['on'] else 'its own head' if m['own'] else 'no head'), self.heads_done)]
        m['shown'] = m['heads'][m['sel']] if m['sel'] < len(m['heads']) else (m['on'] or [''])[0]
        self.dirty = True

    @staticmethod
    def head_label(h):
        a, _, b = h.partition('/')
        if '.' in a:
            return Path(a).stem + '   (your mod)'
        return a + ('  using the .cat of ' + b if b and b != a else '')

    def import_head(self):
        names = filedialog.askopenfilenames(title='Choose a head: its .tpr and .cat files', filetypes=[('Heads', '*.tpr *.cat *.zip *.7z *.rar'), ('All', '*.*')])
        if names:
            self.import_paths(names)

    def import_paths(self, names):
        m = self.modal
        try:
            files = self.read_loose(names)
            for n in names:
                if Path(n).suffix.lower() in ('.zip', '.7z', '.rar'):
                    files.update(M.read_archive(n))
            got = self.lib.import_heads(files)
        except Exception as e:
            return self.say('The head was not added: %s' % (e or type(e).__name__), RED, 8)
        cid = int(self.section().get('char'))
        for h, who in got:
            if h not in m['heads']:
                m['heads'].append(h)
            m['sel'] = m['heads'].index(h)
            if h not in m['on']:
                m['on'].append(h)
            if who not in (None, cid):
                self.say('%s was made for %s, so it may not fit' % (self.head_label(h), G.CHARS[who][0]), YELLOW, 8)
        self.heads_rows()

    def heads_done(self):
        m = self.modal
        s = self.lib.ini.find(m['name'])
        now = [a if a == b else '%s/%s' % (a, b) for a, b in self.lib.hair_items(s)] if s else None
        if s and now != m['on']:
            self.do(lambda: self.lib.set_hair(m['name'], ', '.join(m['on'])), 'Heads saved')
        self.heads_next()

    def heads_next(self):
        more = self.modal['more']
        self.modal, self.hair_i, self.dirty = None, 0, True
        self.scroll.pop(('modal', 'sel'), None)
        self.scroll['modal'] = 0
        if more:
            self.ask_heads(more)

    @staticmethod
    def only_heads(files):
        cs, st, _ = M.plan(files)
        return not cs and not st and any('tpr' in x and 'cat' in x and M.is_head(x['cat']) for x in M.pairs_of(files).values())

    def ask_heads(self, names):
        """for costumes that were just installed without a head"""
        s = self.lib.ini.find(names[0])
        if s:
            self.go(COSTUMES)
            self.char, self.cur, self.game_tab = int(s.get('char')), ('sec', s.name), 0
            self.choose_heads(names[1:], True)

    def next_hair(self):
        n = len(self.lib.hair_items(self.section()))
        if n > 1:
            self.set_hair((self.hair_i + 1) % n)

    def set_hair(self, i):
        """another head of the costume on show. The model editor's changes belong to the body with the head they were made on"""
        if i != self.hair_i and self.me_changed():
            return self.say('Save or undo your changes first, then choose another head', YELLOW, 8)
        self.hair_i, self.dirty = i, True

    def head_menu(self):
        """the model editor: which head of the costume is on show"""
        items = [(('Now: ' if i == self.hair_i else '') + self.head_label(a if a == b else '%s/%s' % (a, b)), lambda i=i: self.set_hair(i))
                 for i, (a, b) in enumerate(self.lib.hair_items(self.section()))]

        def more():
            if self.me_changed() or self.tx_dirty():
                return self.say('Save or undo your changes first, then add or remove heads', YELLOW, 8)
            self.choose_heads()
        if self.cur[0] == 'sec':
            items.append(('Add or remove heads...', more))
        self.modal = dict(kind='menu', title='HEAD', lines=['Choose the head you want to see and change. All of them belong to this costume.'], items=items + [('Back', None)],
                          sel=min(self.hair_i, len(items) - 1) if items else 0)
        self.dirty = True

    def beside(self, c):
        """the costumes of the same fighter in the same part of the list, in their order"""
        def part(s):
            g = self.lib.game_of(s)
            return g, g == '' and self.lib.is_new(s)
        mine = part(c)
        return [x.name for x in self.lib.costumes() if x.get('char') == c.get('char') and part(x) == mine]

    def move(self, d):
        if self.tab == STAGES:
            names, name = [x.name for x in self.lib.stages()], self.stage_sel
        else:
            c = self.section()
            names, name = self.beside(c), c.name
        i = names.index(name) if name in names else -1
        if i >= 0 and 0 <= i + d < len(names):
            self.do(lambda: self.lib.edit(lambda ini: ini.swap(name, names[i + d])), 'Moved')

    def ask_remove(self):
        todo = [self.stage()] if self.tab == STAGES else self.tick_sections() or [self.section()]
        files, names, many = self.lib.own_files(*todo), [c.name for c in todo], len(todo) > 1
        lines = [('%d costumes: ' % len(names) if many else '') + ', '.join(names)]
        lines.append('Files that go to the Recycle Bin: ' + ', '.join(files) if files else 'No files are deleted, only the line%s in your mod list.' % ('s' * many))
        self.modal = dict(kind='menu', title='REMOVE', lines=lines,
                          items=[('Remove them' if many else 'Remove it', lambda: self.remove(names, files)), ('Keep them' if many else 'Keep it', None)], sel=0)
        self.dirty = True

    def remove(self, names, files):
        text = ('%d costumes' % len(names) if len(names) > 1 else names[0]) + ' removed' + ('. The files are in the Recycle Bin' if files else '')
        if self.do(lambda: self.lib.remove(names, files), text):
            for name in names:
                self.look_edit.pop(('sec', name), None)
                self.mat_edit.pop(('sec', name), None)
                self.me_forget(name)
            self.stage_sel, self.ticked = None, ()

    # -- another model for a costume
    def ask_replace(self):
        s = self.section()
        items = [('The body, with files from this PC...', lambda: self.replace_files(0)), ('The body, with the one from another costume...', self.replace_from)]
        for k, h in enumerate(self.lib.hair_items(s)):
            items.append(('The head %s, with files from this PC...' % Path(h[0]).stem, lambda k=k: self.replace_files(1, k)))
        old = self.lib.originals(s) if self.cur[0] == 'sec' else []
        if old:
            items.append(('Undo: go back to the original files', self.bring_back))
        lines = [self.title(), 'What do you want to swap? The name, the Alpha look and the place in the list stay the same.' if self.cur[0] == 'sec' else "What do you want to swap? The game's own costume is not touched: you get a new costume."]
        self.modal = dict(kind='menu', title='REPLACE MODEL', lines=lines, items=items + [('Back', None)], sel=0)
        self.dirty = True

    def replace_files(self, part, head=None):
        if head is not None:
            self.hair_i = head
        names = filedialog.askopenfilenames(title='Choose the new %s (.tpr). The .cat with the same name is added for you' % ('head' if part else 'body'),
                                            filetypes=[('DOA4 models', '*.tpr *.cat *.zip *.7z *.rar'), ('All', '*.*')])
        if names:
            self.do_replace(part, names)

    def do_replace(self, part, names):
        def read():
            files = self.read_loose(names)
            for n in names:
                if Path(n).suffix.lower() in ('.zip', '.7z', '.rar'):
                    files.update(M.read_archive(n))
            ps = [x for x in M.pairs_of(files).values() if 'tpr' in x]
            fit = [x for x in ps if 'cat' in x and (0 in M.body_slots(x['cat'])) != bool(part)] or ps
            if not fit:
                raise ValueError('no .tpr model was found in it')
            if len(fit) > 1:
                raise ValueError('there are several models in it (%s). Choose just one .tpr' % ', '.join(x['stem'] for x in fit[:4]))
            return fit[0]['tpr'], fit[0].get('cat')
        pair = self.do(read)
        if pair:
            self.put_models({part: pair}, Path(names[0]).stem)

    def replace_from(self):
        now = self.cur
        items = []
        for r in self.costume_rows():
            if r[0] == 'row' and r[1] != now:
                items.append((r[1][1] + ('' if r[2] is not None else '   (game costume)'), lambda k=r[1]: self.copy_model(k)))
        self.modal = dict(kind='menu', title='REPLACE MODEL', lines=['Which body should %s use?' % self.title()], items=items + [('Back', self.ask_replace)], sel=0)
        self.dirty = True

    def copy_model(self, key):
        now = self.cur
        self.cur = key
        f = self.lib.files(self.section(), 0)
        self.cur = now
        if not f['tpr'][0] or not f['cat'][0]:
            return self.say('The files of %s were not found' % key[1], RED, 8)
        self.put_models({0: (f['tpr'][0].read_bytes(), f['cat'][0].read_bytes())}, key[1])

    def put_models(self, data, what):
        """into the chosen costume; one of the game becomes a new one"""
        s, hair, key = self.section(), self.hair_i, self.cur

        def go(want=None):
            r = self.do(lambda: self.lib.replace_model(s, data, hair, want))
            if r:
                self.mat_edit.pop(key, None)
                self.me_forget(key[1])
                self.show_saved(r)
        if key[0] == 'sec':
            return go()
        self.ask_text('NEW COSTUME', 'Type a name for the new costume. Use letters, numbers, _ and - only', self.lib.ini.free_name(key[1] + '_' + M.slug(what, 12)), go)

    def show_saved(self, r):
        self.cur = ('sec', r[0])
        self.hair_i = min(self.hair_i, max(0, len(self.lib.hair_items(self.section())) - 1))
        self.model, self.tx_memo, self.tx_stale = None, (None,), True
        self.dirty = True
        self.say(r[1], GREEN, 9)

    def bring_back(self):
        s = self.section()
        r = self.do(lambda: self.lib.bring_back(s))
        if r:
            self.show_saved((s.name, 'Original files are back: %s. The replaced ones are in the _removed folder' % r))

    def add_files(self):
        if self.tab == STAGES:
            title, kinds = 'Choose the stage: its .tpr or s.._dat.bin file, or a .zip / .7z / .rar', ('DOA4 stages', '*.tpr *.bin *.ini *.zip *.7z *.rar')
        else:
            title, kinds = 'Choose the costume: its .tpr or .cat file, or a .zip / .7z / .rar', ('DOA4 costumes and stages', '*.tpr *.cat *.bin *.ini *.zip *.7z *.rar')
        names = filedialog.askopenfilenames(title=title, filetypes=[kinds, ('All', '*.*')])
        if names:
            self.add_paths(names)

    read_loose = staticmethod(M.loose_files)

    def add_paths(self, names):
        loose = self.read_loose(names)
        sets = [(None, loose)] if loose else []
        for n in names:
            if Path(n).suffix.lower() in ('.zip', '.7z', '.rar'):
                try:
                    sets.append((Path(n).stem, M.read_archive(n)))
                except Exception as e:
                    self.say('%s: %s' % (Path(n).name, e), RED, 8)
        done, ask, notes = [], [], []
        for title, files in sets:
            cs, st, _ = M.plan(files, title)
            if self.only_heads(files):
                got = self.do(lambda: self.lib.import_heads(files))   # only heads: into the folder, HEADS offers them
                if got and got is not True:
                    self.say('Head added: %s. To use it, choose a costume and press HEADS' % ', '.join(self.head_label(h).split('  ')[0] for h, _ in got), GREEN, 10)
                continue
            if any(c['char'] is None for c in cs) and self.char is None:
                self.say('Whose costume is %s? Click the fighter on the left, then add it again' % cs[0]['stem'], RED, 8)
                continue
            r = self.do(lambda: M.install(self.lib, files, title, None, self.char, ask))
            if r and r is not True:
                done += r[0]
                notes += r[1]
        if done:
            notes += [t[0].upper() + t[1:] for level, n, t in self.lib.check() if n in done and self.lib.is_stage(self.lib.ini.find(n))]
            self.show_added(done)
            self.say('Added: %s%s' % (', '.join(done), ''.join('. ' + n for n in notes[:2])), YELLOW if notes else GREEN, 12 if notes else 5)
        if ask:
            self.ask_heads(ask)

    def show_added(self, names):
        s = self.lib.ini.find(names[0])
        if s and self.lib.is_stage(s):
            self.tab, self.st_page, self.stage_sel = STAGES, 0, s.name
        elif s:
            self.char, self.cur, self.game_tab = int(s.get('char')), ('sec', s.name), 0

    # -- the editors
    def editor_frame(self, im):
        s = self.skin
        self.ensure_cur()
        self.draw_view(im, BIG_VIEW)
        box = (800, TOP, 1240, BOTTOM)
        self.panel(im, box)
        im.paste((32, 48, 72), (801, TOP + 1, 1239, TOP + 36))
        s.text(im, 814, TOP + 7, self.title() + (' *' if self.cur and self.unsaved(self.cur) else ''), 20, YELLOW, width=330)
        self.btn(im, (1150, TOP + 5, 1232, TOP + 31), 'CHOOSE', self.choose_costume, 'Choose a different costume or stage' if self.tab == SPECULAR else 'Choose a different costume')
        return box

    def choose_costume(self):
        if self.cur_stage():
            return self.choose_stage()
        self.choose_model()

    def choose_stage(self):
        keys = [('sec', s.name) for s in self.lib.stages()] + [('stage', c) for c in G.STAGE_NUMBER]
        items = [('A costume...', self.choose_model)] + [(self.title(k) + ('   (original stage)' if k[0] == 'stage' else ''), lambda k=k: self.select(k)) for k in keys]
        self.modal = dict(kind='menu', title='STAGE', lines=[], items=items, sel=keys.index(self.cur) + 1 if self.cur in keys else 0)
        self.dirty = True

    def choose_model(self):
        rows = [r for r in self.costume_rows() if r[0] == 'row']
        items = [('All fighters...' if self.char is not None else 'One fighter...', self.choose_fighter)]
        if self.tab != ALPHA:
            items.append(('A stage...', self.choose_stage))
        first = len(items)
        for _, key, c in rows:
            items.append((key[1] + ('' if c is not None else '   (game costume)'), lambda key=key: self.select(key)))
        sel = next((i + first for i, r in enumerate(rows) if r[1] == self.cur), 0)
        who = 'ALL FIGHTERS' if self.char is None else G.CHARS[self.char][0].upper().replace('-', ' ')
        self.modal = dict(kind='menu', title='COSTUME', lines=[who.title()], items=items, sel=sel)
        self.dirty = True

    def choose_fighter(self):
        ids = sorted(G.CHARS, key=lambda k: G.CHARS[k][0])

        def pick(c):
            self.pick_char(c)
            self.choose_costume()
        self.modal = dict(kind='menu', title='FIGHTER', lines=[], items=[('All', lambda: pick(None))] +
                          [(G.CHARS[c][0], lambda c=c: pick(c)) for c in ids], sel=ids.index(self.char) + 1 if self.char in ids else 0)
        self.dirty = True

    def editor_rows(self):
        """(label, value text, 0-1, change(step), set(0-1), press) of the open editor"""
        self.load_model()
        if self.tab in (SPECULAR, EFFECTS) and not self.cur_stage():
            return self.me_rows() if self.tab == SPECULAR else self.fx_rows()
        if self.tab == EFFECTS:
            return []
        if self.tab == ALPHA:
            t, a = self.look_of()
            vals, names = list(t) + list(a), ['Tint red', 'Tint green', 'Tint blue', 'Aura red', 'Aura green', 'Aura blue', 'Aura strength']
            out = []
            for i, n in enumerate(names):
                top = 40.0 if i == 6 else 2.0
                out.append((n, '%.1f' % vals[i] if i == 6 else '%.2f' % vals[i], vals[i] / top,
                            lambda d, i=i, top=top: self.set_look(i, vals[i] + d * (.5 if i == 6 else .01)),
                            lambda f, i=i, top=top: self.set_look(i, round(f * top, 1 if i == 6 else 2)), None))
            out.append(("Go back to Alpha-152's own colors", None, None, None, None, lambda: self.put_look(list(G.TINT), list(G.AURA))))
        else:
            mats = self.model['mats'] if self.model else []
            if not mats:
                return []
            self.part_i %= len(mats)
            k, base = mats[self.part_i]
            v = self.mats_of().get(k, base[:4])
            stage = self.cur_stage()
            out = [('Part', '%s %d.%d  (%d / %d)' % ('stage' if stage else 'head' if k[0] else 'body', k[1], k[2], self.part_i + 1, len(mats)), None,
                    lambda d: self.set_part(self.part_i + (1 if d > 0 else -1)), None, None)]
            for i, n in enumerate(['Specular red', 'Specular green', 'Specular blue', 'Specular power']):
                top = 100.0 if i == 3 else 4.0
                out.append((n, '%.1f' % v[i] if i == 3 else '%.2f' % v[i], (v[i] / top if i == 3 else max(0, v[i] / top) ** .5),
                            lambda d, i=i: self.set_mat(i, v[i] + d * (1 if i == 3 else .01)),
                            lambda f, i=i, top=top: self.set_mat(i, round(f * top) if i == 3 else round(f * f * top, 2)), None))
            if stage:
                same = sum(1 for _, b in mats if b[:4] == base[:4])
                if same > 1:
                    out.append(('Use for all %d parts with this specular' % same, None, None, None, None, self.same_parts))
            out.append(('Undo the changes to this part', None, None, None, None, self.reset_part))
        real = self.cur and self.cur[0] == 'sec'
        c = self.section()
        if real and (self.tab == SPECULAR or self.lib.is_alpha(c)):
            out.append(('Save', None, None, None, None, self.save_edit))
        out.append(('Save as new stage' if self.cur_stage() else 'Save as new costume', None, None, None, None, self.save_as))
        return out

    def draw_editor(self, im, hint):
        s = self.skin
        box = self.editor_frame(im)
        rows = self.editor_rows()
        if not rows:
            s.text(im, 814, TOP + 60, 'Loading the model...' if not self.model else 'No part of this stage has a specular' if self.model.get('stage') and self.model['paths'][0]
                   else 'This model could not be read', 18, DIM)
            return
        self.row[self.tab] %= len(rows)
        y = TOP + 46
        for i, (label, value, frac, change, put, press) in enumerate(rows):
            h = 44 if frac is not None else 32
            b = (box[0] + 6, y, box[2] - 6, y + h)

            def click(i=i, press=press):
                self.row[self.tab] = i
                if press:
                    press()
            hot = self.hit(b, click, '', ('erow', i))
            on = i == self.row[self.tab]
            if on:
                s.glow(im, (b[0], b[1], b[2], b[1] + 28 if frac is not None else b[3]))
            s.text(im, b[0] + 12, y + 5, label, 19, YELLOW if on else WHITE if not hot else BLUE)
            if value is not None:
                s.text(im, b[2] - 40, y + 5, value, 19, YELLOW if on else WHITE, 'r')
                for d, x in (('left', b[2] - 38 - s.width(value, 19) - 26), ('right', b[2] - 32)):
                    s.put(im, s.arrow(d, 20), x, y + 4)
                    self.hit((x - 4, y, x + 26, y + 28), lambda i=i, c=change, k=1 if d == 'right' else -1: (self.row.__setitem__(self.tab, i), c(k)),
                             '', ('arr', i, d))
            if frac is not None:
                s.slider(im, b[0] + 12, y + 24, b[2] - b[0] - 24, frac, on)
                self.hits.append(((b[0] + 12, y + 22, b[2] - 12, y + 46), ('slide', i, b[0] + 22, b[2] - 22, put), '', ('slide', i)))
            y += h + 2
        self.tip = hint
        return y

    def draw_alpha(self, im):
        y = self.draw_editor(im, 'Drag to turn, right-drag to move, wheel to zoom. The glow looks a bit different in the game')
        if y and y + 24 < BOTTOM:
            t, a = self.look_of()
            for k, (n, c) in enumerate((('Tint', t), ('Aura', a[:3]))):
                x = 814 + k * 212
                self.skin.text(im, x, y + 5, n, 17, DIM)
                im.paste(tuple(int(min(1, max(0, v)) * 255) for v in c), (x + 50, int(y) + 4, x + 196, int(y) + 26))

    def draw_specular(self, im):
        s = self.skin
        if not self.cur_stage():
            return self.draw_parts(im)
        self.load_model()
        y = self.draw_editor(im, 'Drag to turn, right-drag to move, wheel to zoom. Press F to flash the chosen part')
        if not y or not self.model['mats']:
            return
        mine, base = self.mats_of(), self.model['mats']
        k, v = base[self.part_i]
        v = mine.get(k, v[:4])
        im.paste(tuple(int(min(1, max(0, x)) * 255) for x in v[:3]), (814, int(y) + 2, 886, int(y) + 20))
        n = sum(1 for q in mine if q in self.model['base'])
        s.text(im, 896, y + 2, '%d of %d parts changed' % (n, len(base)), 16, DIM)
        # every part as a small square: changed ones yellow; click = choose
        d = 11 if len(base) <= 304 else 6
        cols, x0, y0 = 418 // d, 814, int(y) + 26
        for i, (q, _) in enumerate(base):
            x, yy = x0 + i % cols * d, y0 + i // cols * d
            if yy + d - 2 > BOTTOM - 4:
                break
            col = WHITE if i == self.part_i else YELLOW if q in mine else (96, 112, 150) if q[0] else (84, 98, 102)
            im.paste(col, (x, yy, x + d - (2 if d > 6 else 1), yy + d - (2 if d > 6 else 1)))
            self.hit((x, yy, x + d, yy + d), lambda i=i: self.set_part(i), '%s %d.%d%s' % ('stage' if self.model.get('stage') else 'head' if q[0] else 'body', q[1], q[2], '  (changed)' if q in mine else ''), ('dot', i))

    def set_look(self, i, value):
        t, a = [list(x) for x in self.look_of()]
        value = max(0.0, min(40.0 if i == 6 else 2.0, value))
        (t if i < 3 else a)[i if i < 3 else i - 3] = value
        self.put_look(t, a)

    def put_look(self, t, a):
        self.look_edit[self.cur] = (t, a)
        self.dirty = True

    def set_part(self, i):
        self.load_model()
        self.part_i = i % max(1, len(self.model['mats']))
        self.flash()
        self.dirty = True

    def flash(self):
        if self.model and self.model['mats']:
            k = self.model['mats'][self.part_i][0]
            if self.model.get('stage'):
                self.preview.send('aim %d' % k[1])      # it can be anywhere
            self.preview.send('flash %d %d %d' % k)

    def set_mat(self, i, value):
        self.load_model()
        k, base = self.model['mats'][self.part_i]
        mats = {a: list(b) for a, b in self.mats_of().items()}
        v = mats.get(k, list(base[:4]))
        v[i] = max(0.0, min(100.0 if i == 3 else 4.0, value))
        mats[k] = v
        self.mat_edit[self.cur] = mats
        self.dirty = True

    def same_parts(self):
        """a stage has hundreds of parts: the same change for all that had the same shine"""
        k, base = self.model['mats'][self.part_i]
        mats = {a: list(b) for a, b in self.mats_of().items()}
        now, n = mats.get(k), 0
        for q, b in self.model['mats']:
            if b[:4] == base[:4]:
                n += 1
                if now:
                    mats[q] = list(now)
                else:
                    mats.pop(q, None)
        self.mat_edit[self.cur] = mats
        self.say('%d parts changed' % n)

    def reset_part(self):
        mats = {a: list(b) for a, b in self.mats_of().items()}
        mats.pop(self.model['mats'][self.part_i][0], None)
        self.mat_edit[self.cur] = mats
        self.dirty = True

    def save_shine(self, want=None):
        """a stage's shine goes into its .tpr"""
        key, s, mats = self.cur, self.section(), self.mats_of()
        if not mats:
            return self.say('You have not changed any part yet', RED)
        path = self.model['paths'][0]
        r = self.do(lambda: self.lib.save_stage(s, M.set_shine(Path(path).read_bytes(), mats), want))
        if r:
            self.mat_edit.pop(key, None)
            self.model, self.cur = None, ('sec', r[0])
            self.say(r[1], GREEN, 9)

    def save_edit(self):
        if self.cur_stage():
            return self.save_shine()
        name = self.cur[1]
        if self.tab == ALPHA:
            t, a = self.look_of()
            if self.do(lambda: self.lib.save_look(name, t, a), 'Saved to your mod list (doa4lr.ini)'):
                self.look_edit.pop(self.cur, None)
        else:
            mats = self.mats_of()
            if self.do(lambda: self.lib.save_materials(name, mats), 'Saved to your mod list (doa4lr.ini)'):
                self.mat_edit.pop(self.cur, None)

    def save_as(self):
        key, tab, c = self.cur, self.tab, self.section()
        real = key[0] == 'sec'
        if self.lib.is_stage(c):
            return self.ask_text('NEW STAGE', 'Type a name for the new stage. Use letters, numbers, _ and - only',
                                 self.lib.ini.free_name(key[1].lower() + '_specular'), self.save_shine)

        def ok(text):
            a = dict(source=key[1] if real else None, want=text, char=c.get('char'), model=c.get('model'), hair=c.get('hair'))
            if tab == ALPHA:
                t, u = self.look_of(key)
                new = self.do(lambda: self.lib.save_new(tint=t, aura=u, **a), 'New costume added: %s')
                edits = self.look_edit
            else:
                mats = self.mats_of(key)
                if not mats:
                    return self.say('You have not changed any part yet', RED)
                new = self.do(lambda: self.lib.save_new(mats=mats, **a), 'New costume added: %s')
                edits = self.mat_edit
            if new:
                edits.pop(key, None)
                self.cur = ('sec', new)
        self.ask_text('NEW COSTUME', 'Type a name for the new costume. Use letters, numbers, _ and - only',
                      self.lib.ini.free_name(key[1] + ('_alpha' if tab == ALPHA else '_mat')), ok)

    # -- STAGES
    def stage(self):
        return next((x for x in self.lib.stages() if x.name == self.stage_sel), None)

    def draw_stages(self, im):
        s, page = self.skin, self.st_page
        st = self.lib.stages()
        if not self.stage():
            self.stage_sel = st[0].name if st else None
        box = (40, TOP, 784, BOTTOM)
        self.panel(im, box)
        for k, (label, tip) in enumerate((('MY STAGES', 'The stages you added to the game'),
                                          ('ORIGINAL STAGES', "The game's own stages: export them, or change their textures and specular"))):
            self.btn(im, (52 + k * 172, TOP + 8, 214 + k * 172, TOP + 36), label, lambda k=k: self.stage_page(k), tip, on=page == k)
        cells = list(G.STAGE_NUMBER) if page else st
        cells = G.SELECTABLE + [x for x in cells if x not in G.SELECTABLE] if page else cells
        sel = cells.index(self.st_game) if page else next((i for i, x in enumerate(st) if x.name == self.stage_sel), None)

        def pick(c):
            if page:
                self.st_game = c
            else:
                self.stage_sel = c.name

        def draw(r, b):
            for i in range(r * 4, min(len(cells), r * 4 + 4)):
                c = cells[i]
                x, y = b[0] + 6 + i % 4 * 181, b[1] + 4
                hot = self.hit((x, y, x + 174, y + 128), lambda c=c: pick(c), '', ('stage', c if page else c.name))
                im.paste(s.stage(self.game_pic(c), 170, 102) if page else self.stage_image(c, 170, 102), (x + 2, y + 2))
                on = i == sel
                if on or hot:
                    for e in range(3):
                            ImageDraw.Draw(im).rectangle((x - e + 1, y - e + 1, x + 172 + e, y + 104 + e), outline=(255, 214, 60) if on else (120, 140, 150))
                if page:
                    self.small_name(im, x + 88, y + 107, G.STAGES[c][0], YELLOW if on else WHITE)
                    continue
                if c.off:
                    s.text(im, x + 88, y + 40, 'OFF', 24, RED, 'c')
                elif self.problem(c.name):
                    s.text(im, x + 88, y + 40, 'PROBLEM', 22, RED, 'c')
                if c.get('select') == '0':
                    s.text(im, x + 8, y + 82, 'BELOW', 15, GREEN)
                elif c.get('tag') == '1':
                    s.text(im, x + 166, y + 82, 'TAG', 15, GREEN, 'r')
                self.small_name(im, x + 88, y + 107, c.get('name') or c.name, YELLOW if on else WHITE)
        self.rows_view(im, 'stages', (44, TOP + 42, 780, BOTTOM - 26), (len(cells) + 3) // 4, 130, None if sel is None else sel // 4, draw)
        if page:
            self.btn(im, (636, TOP + 8, 772, TOP + 36), 'EXPORT ALL', lambda: self.export_stages(cells), 'Copy the files of all original stages to a folder')
            return self.draw_original(im)
        if not st:
            s.text(im, 412, 300, 'You have not added any stages yet', 22, DIM, 'c')
        self.btn(im, (396, TOP + 8, 508, TOP + 36), 'DOA1U...', self.old_stages, 'Add the stages of DOA1 Ultimate')
        self.btn(im, (518, TOP + 8, 636, TOP + 36), 'IMPORT', self.add_files, 'Add a stage from this PC: its .tpr or s.._dat.bin file, or a .zip / .7z / .rar')
        self.btn(im, (646, TOP + 8, 772, TOP + 36), 'HIDDEN', self.add_stage, 'Add a stage that is on the game disc but cannot be picked in the game')
        box = (800, TOP, 1240, BOTTOM)
        self.panel(im, box)
        c = self.stage()
        if not c:
            return
        code = c.get('stage', '').upper()
        im.paste(self.stage_image(c, 420, 226), (810, TOP + 10))
        y = TOP + 244
        s.text(im, 814, y, c.name, 22, YELLOW, width=412)
        own = self.lib.is_own_stage(c)
        s.text(im, 814, y + 28, (c.get('name') or 'New stage without a name') if own else c.get('name') or G.STAGES.get(code, ('New stage ' + code,))[0], 18, WHITE, width=412)
        bad = self.problem(c.name)
        info = []
        for k, v, _ in c.keys:
            if k in ('picture', 'variant', 'story', 'tpr'):
                info.append('%s %s' % (k, v))
        if own:
            info = ['Reached by falling from another stage'] if c.get('select') == '0' else []
            if c.get('below'):
                info.append('Stage below: %s' % c.get('below'))
            try:
                v = c.get('collision').split()
                info.append('floor %d triangles, %d walls' % (int(v[2], 0), int(v[3], 0)))
            except (AttributeError, IndexError, ValueError):
                info.append('endless flat floor')
        many = {k: len(c.all(k)) for k in ('count', 'grid', 'fence', 'move', 'debris') if c.all(k)}
        info += ['%d %s lines' % (n, k) for k, n in many.items()]
        self.small_lines(im, y + 51, bad or ', '.join(info), RED if bad else DIM)
        for i, (label, fn, tip, ok) in enumerate(self.stage_actions()):
            x, yy = 814 + i % 4 * 104, y + 92 + i // 4 * 36
            self.btn(im, (x, yy, x + 98, yy + 29), label.upper(), fn, tip, enabled=ok, size=13 if len(label) > 8 else 16)

    def small_lines(self, im, y, text, color):
        for k, line in enumerate(self.skin.wrap(text, 15, 412, 2)):
            self.skin.text(im, 814, y + k * 18, line, 15, color, width=416)

    def small_name(self, im, x, y, text, color):
        """under a stage's picture: a long name gets smaller letters"""
        size = 17
        while size > 11 and self.skin.width(text, size) > 174:
            size -= 1
        self.skin.text(im, x, y + (17 - size) // 2, text, size, color, 'c', width=176)

    def stage_page(self, k):
        self.st_page, self.scroll['stages'], self.dirty = k, 0, True

    @staticmethod
    def game_pic(code):
        return G.STAGES[code][1] or G.STAGES[G.STAGE_PICTURE[code]][1]

    def draw_original(self, im):
        s, code = self.skin, self.st_game
        self.panel(im, (800, TOP, 1240, BOTTOM))
        im.paste(s.stage(self.game_pic(code), 420, 226), (810, TOP + 10))
        y = TOP + 244
        s.text(im, 814, y, G.STAGES[code][0], 22, YELLOW, width=412)
        s.text(im, 814, y + 28, 'stage_%s.tpr   s%s_dat.bin' % (code, code), 18, WHITE, width=412)
        n = [x.name for x in self.lib.stages() if x.get('stage', '').upper() == code]
        self.small_lines(im, y + 51, 'You have added: ' + ', '.join(n) if n else 'The game itself is never changed. Your version is saved as a new stage', DIM)
        for i, (label, fn, tip, ok) in enumerate(self.stage_actions()):
            self.btn(im, (814 + i * 138, y + 92, 946 + i * 138, y + 121), label.upper(), fn, tip, enabled=ok)

    def edit_stage(self, tab):
        key = ('stage', self.st_game) if self.st_page else ('sec', self.stage_sel)
        if not self.lib.files(self.section(key))['tpr'][0]:
            return self.say('Its model was not found. The original stages are read from stg.afs in your game folder' if self.st_page or not self.stage().get('tpr')
                            else 'Its .tpr file is missing from your mods folder', RED, 8)
        self.select(key)
        self.go(tab)

    def stage_tools(self):
        return [('Model', lambda: self.edit_stage(TEXTURES), 'Open this stage in the model editor: its textures and its specular', True),
                ('Export', self.export_stage, 'Copy the stage files to a folder, so you can open them in Blender', True)]

    def export_stage(self):
        if self.st_page:
            return self.export_stages([self.st_game])
        c = self.stage()
        files = [p for p, _ in self.lib.files(c).values() if p]
        if len(files) < 2:
            return self.say('Its files were not found', RED)
        d = filedialog.askdirectory(title='Choose a folder for the stage')
        if d:
            to = Path(d) / c.name
            self.later(lambda: afs.copy(files, to), lambda r, e: self.exported(r, e, to))

    def export_stages(self, codes):
        d = filedialog.askdirectory(title='Choose a folder for the stage%s' % ('' if len(codes) == 1 else 's. All of them need about 600 MB'))
        if not d:
            return
        self.say('Exporting %s...' % (G.STAGES[codes[0]][0] if len(codes) == 1 else '%d stages' % len(codes)), WHITE, 600)

        def job():
            done, kept = 0, []
            for c in codes:
                files = [self.lib.game_stage(c), self.lib.game_stage(c, True)]
                if not all(files):
                    raise ValueError('%s was not found. The original stages are read from stg.afs in your game folder' % G.STAGES[c][0])
                n, k = afs.copy(files, Path(d) / ('stage_' + c))
                done, kept = done + n, kept + k
            return done, kept
        self.later(job, lambda r, e: self.exported(r, e, d))

    def stage_image(self, c, w, h):
        """the picture of the stage select: a new stage has its own"""
        card = self.lib.card(c)
        if not card:
            return self.skin.stage(self.stage_pic(c), w, h, not c.off)
        im = Image.fromarray(card[0][..., :3].copy()).resize((w, h), Image.LANCZOS)
        return Image.blend(im.convert('L').convert('RGB'), Image.new('RGB', im.size), .55) if c.off else im

    def stage_pic(self, c):
        for k in ('picture', 'stage'):
            v = G.STAGES.get((c.get(k) or '').upper())
            if v and v[1]:
                return v[1]

    def stage_actions(self):
        if self.st_page:
            return self.stage_tools()
        c = self.stage()
        if not c:
            return []
        names = [x.name for x in self.lib.stages()]
        i = names.index(c.name)
        if self.lib.is_own_stage(c):
            return [('Turn on' if c.off else 'Turn off', self.toggle, 'Hide this stage in the game, or show it again. Nothing is deleted', True),
                    ('Name', self.stage_name, 'Change the name that the stage select screen shows', True),
                    ('Picture', self.stage_picture, 'Choose a picture from this PC for the stage select screen', True),
                    ('Tag: %s' % ('yes' if c.get('tag') == '1' else 'no'), self.stage_tag, 'Choose if you can also pick it in tag and team battles', c.get('select') != '0'),
                    ('Below', self.stage_below, 'Choose the stage where fighters land when they fall from this one', True),
                    ('Remove', self.ask_remove, 'Remove this stage and move its files to the Recycle Bin', True),
                    ('Move Up', lambda: self.move(-1), 'Show this stage earlier in the stage list of the game', i > 0),
                    ('Move Down', lambda: self.move(1), 'Show this stage later in the stage list of the game', i < len(names) - 1)] + self.stage_tools()
        return [('Turn on' if c.off else 'Turn off', self.toggle, 'Hide this stage in the game, or show it again. Nothing is deleted', True),
                ('Name', self.stage_name, 'Change the name that the stage select screen shows. The game needs doa4mods 1.12 or newer for this', True),
                ('Picture', self.choose_picture, "Use a picture from this PC, or one of the game's own, for the stage select screen", True),
                ('Tag: %s' % ('yes' if c.get('tag') == '1' else 'no'), self.stage_tag, 'Choose if you can also pick it in tag and team battles', True),
                ('Remove', self.ask_remove, 'Remove this stage and move its files to the Recycle Bin', True), ('List name', self.rename, 'Change the name used in doa4lr.ini. The game does not show this name', True),
                ('Move Up', lambda: self.move(-1), 'Show this stage earlier in the stage list of the game', i > 0),
                ('Move Down', lambda: self.move(1), 'Show this stage later in the stage list of the game', i < len(names) - 1)] + self.stage_tools()

    def stage_tag(self):
        c = self.stage()
        self.do(lambda: self.lib.edit(lambda i: i.set(c.name, 'tag', '0' if c.get('tag') == '1' else '1')))

    def card_base(self, c):
        """a first own name keeps the picture of the game that the stage has now"""
        return None if self.lib.is_own_stage(c) or self.lib.card(c) else self.skin.stage(self.stage_pic(c), 160, 96)

    def game_name(self, c):
        """the name the game shows for a stage without its own"""
        for k in ('picture', 'stage'):
            code = (c.get(k) or '').upper()
            if code in G.SELECTABLE:
                return G.STAGES[code][0]
        return G.STAGES.get(c.get('stage', '').upper(), (c.name.replace('_', ' '),))[0]

    def stage_name(self):
        c = self.stage()
        self.ask_text('STAGE NAME', 'Type the name for the stage select screen. The game shows it in capital letters',
                      c.get('name') or (c.name.replace('_', ' ') if self.lib.is_own_stage(c) else self.game_name(c)),
                      lambda t: self.do(lambda: self.lib.set_card(c, name=t, picture=self.card_base(c)), 'The name is %s now'), True)

    def stage_picture(self):
        c = self.stage()
        n = filedialog.askopenfilename(title='Choose a picture. The game shows it small, 160 x 96, so a wide picture is best',
                                       filetypes=[('Pictures', '*.png *.jpg *.jpeg *.bmp'), ('All', '*.*')])
        if n:
            name = c.get('name') or (None if self.lib.is_own_stage(c) else self.game_name(c))
            self.do(lambda: self.lib.set_card(c, name=name, picture=n) and None, 'Picture saved')

    def stage_below(self):
        c, now = self.stage(), (self.stage().get('below') or '').lower()
        rest = [x for x in self.lib.stages() if self.lib.is_own_stage(x) and x.name != c.name]

        def pick(x):
            def go(ini):
                ini.set(c.name, 'below', x.name if x else '')
                if x and not c.get('fall'):
                    ini.set(c.name, 'fall', '0 -32 26 0')
            self.do(lambda: self.lib.edit(go), 'Saved')
        self.modal = dict(kind='menu', title='STAGE BELOW', lines=['Where do fighters land when they are knocked over the edge?', 'Only new stages with their own files can be used.'],
                          items=[('None: nobody can fall', lambda: pick(None))] + [(x.get('name') or x.name, lambda x=x: pick(x)) for x in rest],
                          sel=next((i + 1 for i, x in enumerate(rest) if x.name.lower() == now), 0))
        self.dirty = True

    def choose_picture(self):
        c = self.stage()
        now = (c.get('picture') or '').upper()

        def pick(k):
            def go():
                self.lib.edit(lambda i: i.set(c.name, 'picture', k))
                if c.get('name'):           # its own name stays, on the picture of the game
                    self.lib.set_card(c, picture=self.skin.stage(G.STAGES[k][1], 160, 96))
                elif c.get('card'):
                    self.lib.drop_card(c)
            self.do(go, 'Picture saved')
        items = [('A picture from this PC...', self.stage_picture)]
        if c.get('card') or c.get('name'):
            items.append(("Back to the game's name and picture", lambda: self.do(lambda: self.lib.drop_card(c), "The game's name and picture are back")))
        first = len(items)
        items += [(G.STAGES[k][0], lambda k=k: pick(k)) for k in G.SELECTABLE]
        self.modal = dict(kind='menu', title='PICTURE', lines=[], items=items,
                          sel=first + G.SELECTABLE.index(now) if now in G.SELECTABLE and not c.get('card') else 0)
        self.dirty = True

    def add_stage(self):
        have = [{(k, v.lower()) for k, v, _ in s.keys if k in ('stage', 'story', 'variant')} for s in self.lib.stages()]
        items = []
        for name, keys in G.STAGE_PRESETS:
            if {(k, v.lower()) for k, v in keys if k in ('stage', 'story', 'variant')} not in have:
                d = dict(keys)
                text = G.STAGES[d['stage']][0] + (', story version (%s)' % name if 'story' in d or 'variant' in d else '')
                items.append((text, lambda name=name, keys=keys: self.new_stage(name, keys)))
        if not items:
            return self.say('You already have all the hidden stages of the game')
        self.modal = dict(kind='menu', title='ADD STAGE', lines=['These stages are on the game disc, but the game never lets you pick them.'], items=items, sel=0)
        self.dirty = True

    def new_stage(self, name, keys):
        last = self.lib.stages()
        group = last[-1].group if last else '; Stages the select screen never offers'
        new = self.do(lambda: self.lib.edit(lambda i: i.add(name, keys)), '%s added')
        if new:
            self.stage_sel = new

    # -- GAMEBANANA
    def refresh(self):
        if self.gb['busy']:
            return
        self.gb.update(error=None, busy=('list', 0))
        self.dirty = True

        def done(v, e):
            self.gb['busy'] = None
            if e:
                self.gb['error'] = 'Could not reach GameBanana: %s' % e
            else:
                self.gb.update(mods=v, info={}, sel=min(self.gb['sel'], max(0, len(v) - 1)))
        self.later(GB.mods, done)

    def want(self, what, key, job):
        """something of GameBanana that is fetched the first time it is needed"""
        store = self.gb[what]
        if key in store:
            return store[key]
        if (what, key) not in self.gb['wanted']:
            self.gb['wanted'].add((what, key))
            self.later(job, lambda v, e: (store.__setitem__(key, v if not e else dict(error=str(e)) if what == 'info' else None),
                                          self.gb['wanted'].discard((what, key))))

    def gb_pic(self, m, w, h):
        if not m.get('picture'):
            return None

        def job():
            im = Image.open(GB.picture(m['picture'], self.cache / 'pictures')).convert('RGB')
            im.thumbnail((530, 530))
            return im
        im = self.want('pics', m['picture'], job)
        if im is None:
            return None

        def cut():
            k = max(w / im.width, h / im.height)
            b = im.resize((max(w, round(im.width * k)), max(h, round(im.height * k))), Image.LANCZOS)
            x, y = (b.width - w) // 2, (b.height - h) // 3
            return b.crop((x, y, x + w, y + h))
        return self.skin._once(('gb', m['picture'], w, h), cut)

    def gb_state(self, m):
        """(record, its sections still there, an update is there)"""
        r = self.lib.record().get(str(m['id']))
        if not r:
            return None, [], False
        left = [x for x in r.get('sections', []) if self.lib.ini.find(x)]
        info = self.gb['info'].get(m['id']) or {}
        files = info.get('files') or []
        return r, left, bool(files and max(files, key=lambda f: f['added'])['added'] > r.get('file_added', 0))

    def draw_banana(self, im):
        s, gb = self.skin, self.gb
        box = (40, TOP, 600, BOTTOM)
        self.panel(im, box)
        right = (616, TOP, 1240, BOTTOM)
        self.panel(im, right)
        if gb['mods'] is None:
            if gb['error']:
                s.text(im, 320, 320, gb['error'], 18, RED, 'c', width=530)
                self.btn(im, (250, 360, 390, 390), 'TRY AGAIN', self.refresh)
            else:
                s.text(im, 320, 330, 'Loading mods from GameBanana...', 20, DIM, 'c')
                if not gb['busy']:
                    self.refresh()
            return

        def draw(i, b):
            m = gb['mods'][i]
            on = i == gb['sel']
            hot = self.hit(b, lambda: gb.update(sel=i), '', ('gb', i))
            if on or hot:
                s.glow(im, (b[0], b[1] + 2, b[2], b[3] - 2), (40, 96, 190) if on else (60, 70, 76), 1 if on else .6)
            p = self.gb_pic(m, 152, 86)
            if p:
                im.paste(p, (b[0] + 8, b[1] + 6))
            x = b[0] + 172
            s.text(im, x, b[1] + 8, m['name'], 20, YELLOW if on else WHITE, width=b[2] - x - 10)
            s.text(im, x, b[1] + 34, 'by %s' % m['author'], 17, DIM, width=b[2] - x - 10)
            s.text(im, x, b[1] + 60, '%d likes   %d views   %s' % (m['likes'], m['views'], date.fromtimestamp(m['added'])), 16, DIM)
            if self.gb_state(m)[1]:
                s.text(im, b[2] - 10, b[1] + 60, 'INSTALLED', 16, GREEN, 'r')
        self.rows_view(im, 'gb', (box[0] + 4, box[1] + 6, box[2] - 4, box[3] - 44), len(gb['mods']), 100, gb['sel'], draw)
        self.btn(im, (52, BOTTOM - 36, 192, BOTTOM - 8), 'REFRESH', self.refresh, 'Load the list again')
        self.btn(im, (202, BOTTOM - 36, 342, BOTTOM - 8), 'GAME PAGE', lambda: webbrowser.open(GB.PAGE), 'Open the Dead or Alive 4 page of GameBanana in your browser')
        if not gb['mods']:
            return
        m = gb['mods'][gb['sel']]
        info = self.want('info', m['id'], lambda: GB.details(m['id'])) or {}
        p = self.gb_pic(m, 300, 180)
        if p:
            im.paste(p, (right[0] + 12, TOP + 12))
        x = right[0] + 326
        s.text(im, x, TOP + 12, m['name'], 22, YELLOW, width=288)
        s.text(im, x, TOP + 42, 'by %s' % m['author'], 18, WHITE, width=288)
        s.text(im, x, TOP + 68, 'version %s   %s' % (m['version'] or '1.0', date.fromtimestamp(m['updated'] or m['added'])), 16, DIM, width=288)
        s.text(im, x, TOP + 90, '%d downloads' % info.get('downloads', 0) if 'files' in info else '', 16, DIM)
        self.btn(im, (x, TOP + 162, x + 138, TOP + 191), 'OPEN PAGE', self.open_page, 'Open this in your browser')
        rec, left, newer = self.gb_state(m)
        if left:
            self.btn(im, (x + 148, TOP + 162, x + 286, TOP + 191), 'REMOVE', lambda: self.gb_remove(m), 'Remove its costumes from doa4lr.ini and delete its files from the mods folder')
            s.text(im, x, TOP + 118, 'Installed: ' + ', '.join(left), 16, GREEN, width=288)
        if info.get('error'):
            s.text(im, right[0] + 12, TOP + 206, info['error'], 17, RED, width=600)
            return
        if 'files' not in info:
            s.text(im, right[0] + 12, TOP + 206, 'Loading...', 17, DIM)
            return
        files = info['files'][:3]
        room = int((BOTTOM - 14 - 40 * len(files) - (TOP + 204)) // 21)
        y = TOP + 204
        for line in s.wrap((info['summary'] + '\n' + info['text']).strip(), 17, 596, room):
            s.text(im, right[0] + 12, y, line, 17, WHITE)
            y += 21
        y = BOTTOM - 8 - 40 * len(files)
        for f in files:
            b = (right[0] + 12, y, right[2] - 12, y + 34)
            s.dark(im, b, .5, (20, 34, 40))
            have = rec and left and rec.get('file') == f['id']
            s.text(im, b[0] + 10, y + 8, f['name'], 17, WHITE, width=300)
            s.text(im, b[0] + 420, y + 8, '%.1f MB' % (f['size'] / 1048576), 17, DIM, 'r')
            bb = (b[2] - 160, y + 3, b[2] - 6, y + 31)
            if gb['busy'] and gb['busy'][0] == f['id']:
                im.paste((30, 60, 110), (bb[0], bb[1], bb[0] + int((bb[2] - bb[0]) * gb['busy'][1]), bb[3]))
                s.text(im, (bb[0] + bb[2]) / 2, y + 8, '%d %%' % (gb['busy'][1] * 100), 17, WHITE, 'c')
            elif f['bad']:
                s.text(im, bb[2], y + 8, 'GameBanana says this file is unsafe', 17, RED, 'r')
            else:
                self.btn(im, bb, 'INSTALL AGAIN' if have else 'UPDATE' if left and newer else 'INSTALL', lambda f=f: self.gb_install(m, f),
                         'Download %s and add its costumes to your list' % f['name'], on=not have, enabled=not gb['busy'])
            y += 40

    def open_page(self):
        if self.gb['mods']:
            url = self.gb['mods'][self.gb['sel']]['url']
            if url.startswith('https://gamebanana.com/'):
                webbrowser.open(url)

    def gb_install(self, m, f):
        if self.gb['busy']:
            return
        self.gb['busy'] = (f['id'], 0)
        self.dirty = True

        def progress(done, total):
            self.gb['busy'] = (f['id'], done / max(1, total))
            self.dirty = True

        def job():
            return M.read_archive(GB.download(f, self.cache / 'downloads', progress, lambda: self.closed))

        def done(files, e):
            self.gb['busy'] = None
            if e:
                return self.say('%s: %s' % (m['name'], e), RED, 10)
            rec, left, _ = self.gb_state(m)
            ask = []

            def put():
                if self.only_heads(files):
                    return self.lib.import_heads(files)
                if left:    # a new version: the old one goes first
                    self.gb_take_out(rec, left)
                return M.install(self.lib, files, m['name'], dict(id=m['id'], file=f['id'], file_added=f['added'], name=m['name'], url=m['url']), ask=ask)
            r = self.do(put)
            if r and r is not True and self.only_heads(files):
                self.say('Head added: %s. To use it, choose a costume and press HEADS' % ', '.join(self.head_label(h).split('  ')[0] for h, _ in r), GREEN, 10)
            elif r and r is not True:
                self.show_added(r[0])
                self.say('%s installed: %s' % (m['name'], ', '.join(r[0])) + ('   (%s)' % r[1][0] if r[1] else ''), GREEN, 10)
                if ask and not self.modal:
                    self.ask_heads(ask)
        self.later(job, done)

    # 1-click links of the website
    def link_tick(self):
        if not self.inbox or not self.lib or self.modal or self.gb['busy'] or time.time() < self.link_next:
            return
        self.link_next = time.time() + .3
        if self.link_go:            # Install was chosen
            (m, f), self.link_go = self.link_go, None
            self.gb['sel'] = next((i for i, x in enumerate(self.gb['mods'] or []) if x['id'] == m['id']), self.gb['sel'])
            return self.gb_install(m, f)
        link = self.inbox.take()
        if link is None:
            return
        self.deaf = time.time() + 1
        self.root.deiconify()
        self.root.lift()
        self.root.focus_force()
        try:
            file, mod = oneclick.parse(link)
        except ValueError as e:
            return self.say('Nothing was installed: %s' % e, RED, 10)
        self.say('Looking up the mod on GameBanana...', WHITE, 30)
        self.link_next = self.deaf = time.time() + 60     # one link at a time

        def done(v, e):
            self.link_next, self.toast, self.deaf = 0, None, time.time() + 1
            if e:
                return self.say('Nothing was installed: %s' % e, RED, 10)
            self.link_ask(*v)
        self.later(lambda: GB.linked(file, mod), done)

    def link_ask(self, m, f):
        if self.modal:      # something else was opened in the meantime: asked when it is closed
            return self.root.after(300, lambda: None if self.closed else self.link_ask(m, f))

        def go():
            self.go(BANANA)
            self.link_go = (m, f)
        left = self.gb_state(m)[1]
        self.deaf = time.time() + 1
        self.modal = dict(kind='menu', title='INSTALL MOD', lines=[
            '%s by %s' % (m['name'], m['author']), 'File: %s (%.1f MB)' % (f['name'], f['size'] / 1048576), 'Mods folder: %s' % self.lib.folder] +
            (['This mod is already installed. Installing it again replaces it.'] if left else []),
            items=[('Install', go), ('Cancel', None)], sel=1)
        self.dirty = True

    def change_oneclick(self):
        try:
            on = oneclick.registered()
            (oneclick.unregister if on else oneclick.register)()
            self.say('1-click install is off' if on else "1-click install is on. GameBanana's 1-click buttons for Dead or Alive 4 now open this program")
        except OSError as e:
            self.say('Windows did not allow this change: %s' % e, RED, 8)

    def gb_take_out(self, rec, left):
        for n in left:
            s = self.lib.ini.find(n)
            self.lib.remove(n, self.lib.own_files(s))
        used = self.lib.used_files()
        self.lib.discard([x for x in rec.get('files', []) if x.lower() not in used and self.lib.mod_file(x)])

    def gb_remove(self, m):
        rec, left, _ = self.gb_state(m)

        def go():
            self.gb_take_out(rec, left)
            r = self.lib.record()
            r.pop(str(m['id']), None)
            self.lib.write_record(r)
        self.modal = dict(kind='menu', title='REMOVE', lines=[m['name'], 'This removes: ' + ', '.join(left)], items=[
            ('Remove it', lambda: self.do(go, '%s removed. Its files are in the Recycle Bin' % m['name'])), ('Keep it', None)], sel=0)
        self.dirty = True

    # -- OPTIONS
    def option(self, key):
        s = self.lib.ini.find('options')
        return (s.get(key) if s else None) or {'costume_rows': '10', 'costume_tabs': '1', 'versus_music': 'playlist'}.get(key, '0')

    def change_option(self, key, values, d=1):
        now = self.option(key).lower()
        values = list(values)
        new = values[(values.index(now) + d) % len(values)] if now in values else values[0]
        self.do(lambda: self.lib.edit(lambda i: i.set('options', key, new)))

    def organize(self):
        def go(ini):
            old = ini.text
            ini.order()
            return ini.text != old
        r = self.do(lambda: (self.lib.edit(go),))
        if r:
            self.say('Your mod list is sorted now. Press UNDO to go back' if r[0] else 'Your mod list is already sorted')

    def new_ini(self):
        def make(scan, keep):
            r = self.do(lambda: newini.generate(self.lib, scan, keep))
            if r:
                self.look_edit, self.mat_edit, self.me_all, self.cur, self.stage_sel = {}, {}, {}, None, None
                self.modal = dict(kind='menu', title='NEW LIST', lines=['Your list has %d costumes and stages now.' % len(r[0])] + r[1][:9],
                                  items=[('OK', None)], sel=0)
        self.modal = dict(kind='menu', title='NEW LIST', sel=0, lines=[
            'The old list is kept as doa4lr_old.ini, and UNDO brings it back. Your options and songs do not change.'], items=[
            ('New list with every costume in the mods folder', lambda: make(True, False)),
            ("Same, and keep my entries that use the game's own costumes", lambda: make(True, True)),
            ('Empty list', lambda: make(False, False))])
        self.dirty = True

    def option_rows(self):
        out = []
        for key, label, tip, values in G.OPTIONS:
            v = self.option(key)
            out.append((label, {'0': 'Off', '1': 'On'}.get(v, v) if values == '01' else v, tip,
                        lambda d, key=key, values=values: self.change_option(key, values, d)))
        out.append(('1-click install', 'On' if oneclick.registered() else 'Off', "Lets the 1-click buttons on GameBanana's website open this program. It asks before it installs anything", lambda d: self.change_oneclick()))
        out.append(('Mods folder', str(self.lib.folder), 'The folder with your mods. Click to choose a different one', lambda d: self.ask_mods()))
        out.append(('Game folder', self.conf.get('game', ''), "Your copy of the game, used for the menus and for previews of the game's costumes", lambda d: self.ask_game()))
        have = [g for g in self.old_places()]
        out.append(('Old game folders', '%d of 4 set' % len(have) if have else 'Not set', 'Where you have DOA1 Ultimate, DOA2 Ultimate, DOA3 and DOA2 Hard*Core, so the import does not ask every time', lambda d: self.old_places_menu()))
        pc = self.conf.get('recomp')
        out.append(('PC Recomp', pc if pc and recomp.is_recomp(pc) else 'Not set', 'Use your mods in Dead or Alive 4 Online, the PC version of the game', lambda d: self.recomp_menu()))
        return out

    # -- the PC version of the game (recomp.py)
    def recomp_menu(self):
        pc = self.conf.get('recomp')
        if not pc or not recomp.is_recomp(pc):
            return self.ask_recomp()
        have, state = recomp.ours(recomp.place(pc)), recomp.mod_state(pc)
        self.modal = dict(kind='menu', title='PC RECOMP', sel=0, lines=[
            'doa4mods brings your costumes, stages, music, Alpha looks and all of its menus to Dead or Alive 4 Online.',
            "The Recomp's own extra costumes and stages are off while it is installed. Remove it before you play online.",
            'You can also add only your costumes, without doa4mods. They are in the CUSTOM list on character select.'],
            items=[({'': 'Install doa4mods', 'old': 'Update doa4mods', 'new': 'Install doa4mods again'}[state], self.recomp_install)] +
                  [('Remove doa4mods', self.recomp_uninstall)] * bool(state) +
                  [('Update the costumes' if have else 'Add only my costumes', self.recomp_write)] +
                  [('Remove my costumes from it', self.recomp_remove)] * have + [('Choose another folder...', self.ask_recomp), ('Close', None)])
        self.dirty = True

    def ask_recomp(self):
        d = filedialog.askdirectory(title='Folder of Dead or Alive 4 Online (the PC Recomp)', initialdir=self.conf.get('recomp') or None)
        if not d:
            return
        if not recomp.is_recomp(d):
            return self.say('%s was not found in this folder' % recomp.EXE, RED, 8)
        self.conf['recomp'] = d
        self.save_conf()
        self.recomp_menu()

    def recomp_install(self):
        try:
            used = recomp.mod_install(self.conf['recomp'], self.lib.folder)
        except (OSError, ValueError) as e:
            return self.say(str(e)[:1].upper() + str(e)[1:], RED, 10)
        if used != self.lib.folder and not recomp.same(used, self.lib.folder):
            self.modal = dict(kind='menu', title='PC RECOMP', sel=0, lines=[
                'doa4mods is installed. The Recomp already has its own folder %s\\DOA4Mods, so it uses the mods in there.' % used.parent.name,
                'To use the mods of this list, rename that folder and install doa4mods again.'], items=[('OK', None)])
            self.dirty = True
        else:
            self.say('doa4mods is installed in the PC Recomp. It uses the mods of this list', GREEN, 10)

    def recomp_uninstall(self):
        try:
            recomp.mod_remove(self.conf['recomp'])
            self.say('doa4mods was removed from the PC Recomp. Your mods folder did not change')
        except OSError:
            self.say('Close the PC Recomp first, then try again', RED, 8)

    def recomp_write(self):
        if self.recomp_busy:
            return
        self.recomp_busy, pc, folder, game = True, self.conf['recomp'], self.lib.folder, self.lib.game
        self.say('Adding your costumes to the PC Recomp...', WHITE, 600)

        def progress(k, n):
            self.say('Adding your costumes to the PC Recomp: %d of %d' % (k + 1, n), WHITE, 600)

        def job():
            return recomp.write(M.Library(folder, game), pc, progress, lambda: self.closed)

        def done(r, e):
            self.recomp_busy = False
            if e:
                return self.say('That did not work: %s' % e, RED, 10)
            n, left = r
            self.say('%d costumes added to the PC Recomp' % n, GREEN, 8)
            if left:
                why = {}
                for name, text in left:
                    why.setdefault(text, []).append(name)
                rows = ['%s: %s' % (', '.join(v[:6]) + (' and %d more' % (len(v) - 6) if len(v) > 6 else ''), t) for t, v in why.items()]
                self.modal = dict(kind='menu', title='PC RECOMP', sel=0, lines=['%d costumes were added. %d could not be added:' % (n, len(left))] + rows[:5] +
                                  ['...'] * (len(rows) > 5), items=[('OK', None)])
            self.dirty = True
        self.later(job, done)

    def recomp_remove(self):
        try:
            recomp.remove(self.conf['recomp'])
            self.say('Your costumes were removed from the PC Recomp. Your mods folder did not change')
        except (OSError, ValueError) as e:
            self.say('Close the PC Recomp first, then try again' if isinstance(e, OSError) else str(e), RED, 8)

    recomp_busy = False

    def draw_options(self, im):
        s = self.skin
        box = (40, TOP, 700, BOTTOM)
        self.panel(im, box)
        rows = self.option_rows()
        self.row[OPTIONS] %= len(rows)
        y = TOP + 8
        for i, (label, value, tip, change) in enumerate(rows):
            if i == len(G.OPTIONS):
                y += 6
            b = (46, y, 694, y + 23)
            hot = self.hit(b, lambda i=i, c=change: (self.row.__setitem__(OPTIONS, i), c(1)), tip, ('opt', i))
            on = i == self.row[OPTIONS]
            if on or hot:
                s.glow(im, b, (40, 96, 190) if on else (60, 70, 76))
            if on:
                self.tip = self.tip or tip
            s.text(im, 62, y + 4, label, 20, YELLOW if on else WHITE)
            if i < len(G.OPTIONS):
                s.text(im, 600, y + 4, value, 20, YELLOW if on else GREEN if value == 'On' else WHITE, 'c')
                s.put(im, s.arrow('left', 20), 530, y + 4)
                s.put(im, s.arrow('right', 20), 652, y + 4)
                self.hit((524, y, 556, y + 24), lambda i=i, c=change: (self.row.__setitem__(OPTIONS, i), c(-1)), tip, ('optl', i))
            else:
                t = value if s.width(value, 16) < 440 else '..' + value[-1 * max(1, int(len(value) * 420 / s.width(value, 16))):]
                s.text(im, 680, y + 6, t, 16, DIM, 'r')
            y += 23
        self.btn(im, (52, BOTTOM - 72, 342, BOTTOM - 44), 'EXPORT MODELS FROM .AFS...', self.export_afs, "Copy models out of the game's .afs files (chrone.afs, stg.afs ...), so you can open them in Blender")
        self.btn(im, (352, BOTTOM - 72, 682, BOTTOM - 44), 'UPDATES...', self.up_open, 'See what changed in each version, and get the newest one')
        self.btn(im, (52, BOTTOM - 36, 192, BOTTOM - 8), 'UNDO', self.undo, 'Undo the last change to your mod list', enabled=bool(self.lib.undo))
        self.btn(im, (202, BOTTOM - 36, 342, BOTTOM - 8), 'OPEN FOLDER', self.open_folder, 'Open the mods folder in Windows')
        self.btn(im, (352, BOTTOM - 36, 522, BOTTOM - 8), 'NEW DOA4LR.INI...', self.new_ini, 'Start over: make a new mod list from the files in your mods folder')
        self.btn(im, (532, BOTTOM - 36, 682, BOTTOM - 8), 'ORGANIZE', self.organize,
                 'Tidy up your mod list: sorted by character, then new costumes, recolors and Alpha looks')
        box = (716, TOP, 1240, BOTTOM)
        self.panel(im, box, 'RESULT')
        n = [p for p in self.problems if p[0] != 'warn']
        on = [x for x in self.lib.costumes() if not x.off]
        y = TOP + 42
        s.text(im, 730, y, '%d costumes and %d stages are turned on' % (len(on), len([x for x in self.lib.stages() if not x.off])), 19)
        y += 30
        s.text(im, 730, y, 'No problems found' if not self.problems else '%d problem(s) found' % len(self.problems), 19, GREEN if not n else RED)
        y += 34
        for level, sec, text in self.problems:
            lines = s.wrap('[%s] %s%s' % (sec, text, {'stop': ' - the game cannot read the list until this is fixed', 'out': ' - it will not show in the game', 'warn': ''}[level]), 17, 490, 2)
            if y + 21 * len(lines) > BOTTOM - 10:
                s.text(im, 730, BOTTOM - 26, '...', 17, DIM)
                break
            for line in lines:
                s.text(im, 730, y, line, 17, {'stop': RED, 'out': YELLOW, 'warn': DIM}[level])
                y += 21
            y += 5

    # -- models out of the game's archives, for Blender
    def export_afs(self):
        start = self.conf.get('game', '')
        n = filedialog.askopenfilename(title='Choose one of the .afs files of the game', initialdir=start, filetypes=[('AFS archives', '*.afs'), ('All', '*.*')])
        if n:
            self.say('Reading %s...' % Path(n).name, WHITE, 60)
            self.later(lambda: afs.models(n), lambda r, e: self.say('%s: %s' % (Path(n).name, e), RED, 8) if e else self.afs_groups(n, r))

    def afs_groups(self, path, groups):
        self.toast = None
        every = [m for v in groups.values() for m in v]
        items = [('Everything   (%d models, %.0f MB)' % (len(every), sum(m['size'] for m in every) / 1048576), lambda: self.afs_out(path, every))]
        items += [('%s   (%d)' % (g, len(v)), lambda g=g: self.afs_models(path, groups, g)) for g, v in groups.items()]
        self.modal = dict(kind='menu', title='EXPORT MODELS', lines=['Which models of %s do you want? You choose the folder next.' % Path(path).name],
                          items=items, sel=0)
        self.dirty = True

    def afs_models(self, path, groups, g):
        ms = groups[g]
        items = [('All of them   (%.0f MB)' % (sum(m['size'] for m in ms) / 1048576), lambda: self.afs_out(path, ms))]
        items += [('%s   (%s, %.1f MB)' % (m['name'], ' + '.join(x[0].rsplit('.', 1)[-1] if x[0].lower().endswith(('.tpr', '.cat')) else x[0] for x in m['files']),
                                          m['size'] / 1048576), lambda m=m: self.afs_out(path, [m])) for m in ms]
        items.append(('Back', lambda: self.afs_groups(path, groups)))
        self.modal = dict(kind='menu', title='EXPORT MODELS', lines=[g], items=items, sel=0)
        self.dirty = True

    def afs_out(self, path, ms):
        d = filedialog.askdirectory(title='Choose a folder for the models')
        if not d:
            return
        self.say('Exporting %d model%s...' % (len(ms), '' if len(ms) == 1 else 's'), WHITE, 600)
        self.later(lambda: afs.export(path, ms, d), lambda r, e: self.exported(r, e, d))

    def exported(self, r, e, d):
        if e:
            return self.say('That did not work: %s' % e, RED, 9)
        done, kept = r
        if kept:
            return self.say('%d files saved. These were skipped, because a different file with the same name is already there: %s' % (done, ', '.join(kept[:4]) + ('...' if len(kept) > 4 else '')), YELLOW, 12)
        self.say('%d files saved in %s' % (done, d) if done else 'Nothing to do: the files are already in %s' % d, GREEN, 9)

    def export_costume(self):
        s = self.section()
        if not s:
            return
        heads = self.lib.hair_items(s)
        if not heads:
            return self.export_parts(s, True, ())
        every = range(len(heads))
        items = [('The body and its heads', lambda: self.export_parts(s, True, every)), ('Only the body', lambda: self.export_parts(s, True, ()))]
        items += [('Only the head %s' % Path(h[0]).stem, lambda k=k: self.export_parts(s, False, (k,))) for k, h in enumerate(heads)]
        self.modal = dict(kind='menu', title='EXPORT', lines=['What do you want to copy out of %s?' % self.title()], items=items + [('Back', None)], sel=0)
        self.dirty = True

    def export_parts(self, s, body, heads):
        files = {}
        for k in heads or (0,):
            for side, (p, _) in self.lib.files(s, k).items():
                if p and (len(heads) if side.endswith('2') else body):
                    files[str(p).lower()] = p
        if not files:
            return self.say('Its files were not found', RED)
        d = filedialog.askdirectory(title='Choose a folder for the model')
        if d:
            to = Path(d) / self.title()
            self.later(lambda: afs.copy(files.values(), to), lambda r, e: self.exported(r, e, to))

    def undo(self):
        self.look_edit, self.mat_edit, self.me_all = {}, {}, {}
        if self.lib.undo_last():
            self.changed()
            self.say('Last change undone')
        else:
            self.say('Nothing to undo', DIM)

    def open_folder(self):
        if sys.platform == 'win32':
            __import__('os').startfile(str(self.lib.folder))

    # ------------------------------------------------------------ boxes over the page

    def ask_text(self, title, line, text, ok, accents=False):
        self.modal = dict(kind='text', title=title, lines=[line], text=text, ok=ok, items=[], sel=0, accents=accents)
        self.modal.update({'from': 0, 'at': len(text)})     # all of it is selected: typing replaces it
        self.dirty = True

    # -- new versions of this program
    def up_check(self, show):
        """asks GitHub, on its own thread; show: the window is open and waits for it"""
        if self.up['state']:
            return
        self.up.update(state='check', error=None)
        self.dirty = True

        def job():
            if os.environ.get('DOA4MM_EXE'):
                updater.clean(os.environ['DOA4MM_EXE'])
            try:
                r = (updater.check(), None)
            except Exception as e:
                r = (None, e)
            self.results.put((done, r))

        def done(info, e):
            self.up.update(state=None, info=info or self.up['info'], error=str(e) or type(e).__name__ if e else None)
            if show or not info:
                return
            if self.conf.get('update_skip') != info['version'] if info['new'] else self.conf.get('update_seen') != updater.VERSION:
                self.up_show()
        threading.Thread(target=job, daemon=True).start()

    def up_show(self):
        if self.closed or self.up['state'] == 'get':
            return
        if self.modal:      # when nothing else is open
            return self.root.after(500, self.up_show)
        self.modal = dict(kind='news', title='UPDATES', lines=[], items=[], sel=0)
        self.scroll['modal'], self.dirty = 0, True

    def up_open(self):
        self.up_show()
        if not self.up['info'] or self.up['error']:
            self.up_check(True)

    def up_close(self, skip=False):
        if self.up['state'] == 'get':       # the download stops first, the window stays
            self.up['stop'] = True
            return
        if skip:
            self.conf['update_skip'] = self.up['info']['version']
        if self.up['info']:
            self.conf['update_seen'] = updater.VERSION
        self.save_conf()
        self.modal, self.dirty = None, True
        self.scroll['modal'] = 0

    def up_get(self):
        exe, info = os.environ.get('DOA4MM_EXE'), self.up['info']
        if not exe:     # started from the source code
            return webbrowser.open(updater.PAGE)
        if any(self.unsaved(k) for k in set(self.look_edit) | set(self.mat_edit) | self.me_keys()):
            return self.say('Save your changes to the costumes first, then update', RED, 8)
        if self.gb['busy']:
            return self.say('A mod is being installed. Try again when it is done', RED, 8)
        self.up.update(state='get', part=0, stop=False, error=None)
        self.dirty = True

        def progress(done, total):
            self.up['part'], self.dirty = done / max(1, total), True

        def job():
            try:
                z = updater.download(info['file'], self.cache / 'downloads', progress, lambda: self.closed or self.up['stop'])
                try:
                    self.up['part'], self.dirty = 1, True
                    updater.put(z, exe)
                finally:
                    z.unlink(missing_ok=True)
                r = (exe, None)
            except Exception as e:
                r = (None, e)
            self.results.put((done, r))

        def done(exe, e):
            self.up['state'] = None
            if e:
                if not self.up['stop']:
                    self.up['error'] = str(e) or type(e).__name__
                return
            self.restart = exe
            self.close()
        threading.Thread(target=job, daemon=True).start()

    def draw_news(self, im):
        s, u, info = self.skin, self.up, self.up['info']
        x0, y0, x1, y1 = 180, 70, 1100, 640
        s.dark(im, (x0, y0, x1, y1), .95, (8, 16, 22), (130, 150, 158))
        im.paste((32, 48, 72), (x0 + 1, y0 + 1, x1 - 1, y0 + 42))
        s.put(im, s.chrome('UPDATES', 'small', 28), x0 + 14, y0 + 8)
        self.way_out(im, (x0, y0, x1, y1), self.up_close)
        new = info and info['new']
        if info and not u['error']:
            s.text(im, x1 - 52, y0 + 12, 'Version %s is out. You have %s' % (info['version'], updater.VERSION) if new else 'You have the newest version (%s)' % updater.VERSION, 19, YELLOW if new else GREEN, 'r')
        if u['state'] == 'get':
            s.text(im, 640, 280, 'Installing...' if u['part'] >= 1 else 'Downloading version %s...' % info['version'], 24, WHITE, 'c')
            im.paste((30, 40, 44), (340, 330, 940, 346))
            im.paste((60, 150, 70), (340, 330, 340 + max(1, int(600 * min(1, u['part']))), 346))
            s.text(im, 640, 366, 'The program restarts by itself when it is done', 18, DIM, 'c')
            self.btn(im, (x1 - 150, y1 - 42, x1 - 14, y1 - 12), 'CANCEL', self.up_close)
            return
        if u['error']:
            s.text(im, 640, 280, 'The update did not work' if info else 'Could not look for updates', 24, RED, 'c')
            e = u['error'][:1].upper() + u['error'][1:]
            for i, t in enumerate(s.wrap(e, 19, x1 - x0 - 120, 4)):
                s.text(im, 640, 320 + 26 * i, t, 19, WHITE, 'c')
        elif not info:
            s.text(im, 640, 290, 'Looking for updates...', 24, WHITE, 'c')
        else:
            rows = [(k if not i else 3 if k == 2 else k, t) for k, x in updater.lines(info['text'])
                    for i, t in enumerate(s.wrap(x, 23 if k == 1 else 19, x1 - x0 - 90))]

            def draw(i, b):
                k, t = rows[i]
                if k == 2:
                    im.paste(YELLOW, (x0 + 30, b[1] + 10, x0 + 36, b[1] + 16))
                s.text(im, x0 + (46 if k > 1 else 26), b[1] + (2 if k == 1 else 4), t, 23 if k == 1 else 19, YELLOW if k == 1 else WHITE)
            self.rows_view(im, 'modal', (x0 + 10, y0 + 56, x1 - 10, y1 - 58), len(rows), 27, None, draw)
        on = self.conf.get('update_check', True)
        self.btn(im, (x0 + 14, y1 - 42, x0 + 264, y1 - 12), 'CHECK AT START: %s' % ('ON' if on else 'OFF'), self.up_auto, 'Look for a new version every time this program starts', on)
        self.btn(im, (x1 - 150, y1 - 42, x1 - 14, y1 - 12), 'CLOSE', self.up_close)
        if new:
            exe = os.environ.get('DOA4MM_EXE')
            self.btn(im, (x1 - 330, y1 - 42, x1 - 160, y1 - 12), 'SKIP THIS VERSION', lambda: self.up_close(True), 'You are not asked about this version again')
            self.btn(im, (x1 - 510, y1 - 42, x1 - 340, y1 - 12), 'UPDATE NOW' if exe else 'OPEN PAGE', self.up_get,
                     'Downloads the new version, installs it and restarts this program' if exe else 'Opens the download page', True)
        elif u['error']:
            self.btn(im, (x1 - 330, y1 - 42, x1 - 160, y1 - 12), 'TRY AGAIN', lambda: self.up_check(True), on=True)

    def up_auto(self):
        self.conf['update_check'], self.dirty = not self.conf.get('update_check', True), True
        self.save_conf()

    def way_out(self, im, box, close):
        """a popup closes with the X in its corner, or with a click anywhere outside of it"""
        x0, y0, x1, y1 = box
        m = self.modal
        m.setdefault('since', time.time())
        b = (x1 - 40, y0 + 2, x1 - 2, y0 + 41)
        c = ((255, 255, 255) if self.hit(b, close, 'Close', ('x',)) else (150, 168, 178))
        big = Image.new('L', (64, 64))
        for q in ((10, 10, 54, 54), (54, 10, 10, 54)):
            ImageDraw.Draw(big).line(q, 255, 9)
        im.paste(c, (x1 - 29, y0 + 13), big.resize((16, 16), Image.LANCZOS))

        def out():
            if time.time() - m['since'] > .5:       # not the second half of the double click that opened it
                self.shut = time.time()
                close()
        around = [(0, 0, W, H)]
        if m['kind'] in ('heads', 'old'):           # the model beside the list can still be turned
            a = SMALL_VIEW
            around = [(0, 0, a[0], H), (a[0], 0, W, a[1]), (a[0], a[3], W, H), (a[2], a[1], W, a[3])]
        if self.up['state'] == 'get' and m['kind'] == 'news':
            around = []                             # a download is only stopped with X or Cancel
        self.hits[:0] = [(r, out, '', ('out', i)) for i, r in enumerate(around)] + [(box, lambda: None, '', ('in',))]

    def draw_modal(self, im):
        if self.modal['kind'] == 'news':
            return self.draw_news(im)
        s, m = self.skin, self.modal
        side = m['kind'] in ('heads', 'old')     # the model is beside it
        if m['kind'] == 'pics':
            return self.draw_pics(im)
        w = 700 if side else 720
        lines = [x for t in m['lines'] for x in s.wrap(t, 18, w - 60, 4)]
        n = min(len(m['items']), 11)
        h = 64 + 24 * len(lines) + (34 * n + 16 if n else 64)
        x0, y0 = 60 if side else (W - w) // 2, (H - h) // 2 - 10
        s.dark(im, (x0, y0, x0 + w, y0 + h), .93, (8, 16, 22), (130, 150, 158))
        im.paste((32, 48, 72), (x0 + 1, y0 + 1, x0 + w - 1, y0 + 42))
        s.put(im, s.chrome(m['title'], 'small', 28), x0 + 14, y0 + 8)
        if not m.get('must'):
            self.way_out(im, (x0, y0, x0 + w, y0 + h), self.back)
        y = y0 + 52
        for t in lines:
            s.text(im, x0 + 28, y, t, 18, DIM)
            y += 24
        if m['kind'] == 'text':
            self.draw_field(im, (x0 + 28, y + 8, x0 + w - 28, y + 46))
            return

        def draw(i, b):
            hot = self.hit(b, lambda: self.modal_pick(i), '', ('mi', i))
            if i == m['sel'] or hot:
                s.glow(im, b, (40, 96, 190) if i == m['sel'] else (60, 70, 76))
            x = b[0] + 18
            if m['kind'] == 'heads' and i < len(m['heads']):    # its place in the costume's list, empty: not in it
                h = m['heads'][i]
                n = m['on'].index(h) + 1 if h in m['on'] else int(not h and not m['on'])
                im.paste((110, 128, 136), (x, b[1] + 6, x + 22, b[1] + 28))
                im.paste((40, 150, 60) if n else (14, 22, 28), (x + 2, b[1] + 8, x + 20, b[1] + 26))
                if n and h:
                    s.text(im, x + 11, b[1] + 8, str(n), 17, WHITE, 'c')
                x += 36
            if m['kind'] == 'old' and i < len(m['costumes']):
                im.paste((110, 128, 136), (x, b[1] + 6, x + 22, b[1] + 28))
                im.paste((40, 150, 60) if m['costumes'][i].key in self.old['on'] else (14, 22, 28), (x + 2, b[1] + 8, x + 20, b[1] + 26))
                x += 36
            s.text(im, x, b[1] + 6, m['items'][i][0], 20, YELLOW if i == m['sel'] else WHITE, width=b[2] - x - 12)
        self.rows_view(im, 'modal', (x0 + 10, y + 4, x0 + w - 10, y + 4 + 34 * n), len(m['items']), 34, m['sel'], draw)

    def modal_pick(self, i):
        fn = self.modal['items'][i][1]
        if self.modal['kind'] in ('heads', 'old'):
            self.modal['sel'], self.dirty = i, True
            return fn()    # it closes itself
        self.modal, self.dirty = None, True
        self.scroll.pop(('modal', 'sel'), None)
        self.scroll['modal'] = 0
        if fn:
            fn()

    def draw_field(self, im, box):
        """the text being typed, with its cursor and what is selected"""
        s, m = self.skin, self.modal
        x0, y0, x1, y1 = box
        im.paste((20, 30, 40), box)
        room, wide = x1 - x0 - 24, [s.width(m['text'][:i], 22) if i else 0 for i in range(len(m['text']) + 1)]
        at, a, b = wide[m['at']], *sorted((wide[m['at']], wide[m['from']]))
        off = max(0, min(m.get('off', 0), at, wide[-1] - room))         # a long text slides along with the cursor
        off = m['off'] = max(off, at - room)
        part = im.crop((x0 + 4, y0, x1 - 4, y1))
        if a != b:
            part.paste((40, 96, 190), (int(6 + a - off), 4, int(10 + b - off), y1 - y0 - 4))
        s.text(part, 8 - off, 8, m['text'], 22, WHITE)
        c = int(at - off) + (9 if m['at'] == len(m['text']) else 7)       # between two letters, not on the next one
        part.paste(YELLOW, (c, 6, c + 2, y1 - y0 - 6))
        im.paste(part, (x0 + 4, y0))
        m['field'], m['box'] = (x0 + 12 - off, wide), tuple(int(v) for v in box)
        self.hits.append((box, self.text_click, '', ('field',)))

    def text_place(self, x):
        left, wide = self.modal['field']
        return min(range(len(wide)), key=lambda i: abs(left + wide[i] - x))

    def text_click(self):
        self.modal['at'] = self.modal['from'] = self.text_place(self.at_down[0])
        self.drag = 'text'

    def text_word(self):
        """a double click selects the word"""
        m = self.modal
        a = b = m['at']
        while a and m['text'][a - 1].isalnum():
            a -= 1
        while b < len(m['text']) and m['text'][b].isalnum():
            b += 1
        m['from'], m['at'], self.drag, self.field_dirty = a, b, None, True

    def edit_text(self, k, new, shift, ctrl):
        """one key in the text window. new: what it types"""
        m = self.modal
        s, at = m['text'], m['at']
        a, b = sorted((at, m['from']))
        low = k.lower()
        if ctrl and low == 'a':
            m['from'], m['at'] = 0, len(s)
        elif ctrl and low in ('c', 'x', 'insert'):
            if a == b:
                return
            self.root.clipboard_clear()
            self.root.clipboard_append(s[a:b])
            if low == 'x':
                m['text'] = s[:a] + s[b:]
                m['at'] = m['from'] = a
        elif k in ('Left', 'Right', 'Home', 'End', 'Up', 'Down'):
            step = -1 if k == 'Left' else 1
            if k in ('Home', 'Up'):
                to = 0
            elif k in ('End', 'Down'):
                to = len(s)
            elif a != b and not shift and not ctrl:
                to = a if k == 'Left' else b            # out of the selection, at that side of it
            else:
                to = max(0, min(len(s), at + step))
                if ctrl:                                # to the next word
                    def inside(i):
                        return 0 < i < len(s) and not (s[i].isalnum() and not s[i - 1].isalnum())
                    while inside(to):
                        to += step
            m['at'] = to
            if not shift:
                m['from'] = to
        elif k in ('BackSpace', 'Delete'):
            if a == b:
                a, b = (max(0, a - 1), b) if k == 'BackSpace' else (a, min(len(s), b + 1))
            m['text'] = s[:a] + s[b:]
            m['at'] = m['from'] = a
        elif new:
            new = new[:max(0, 40 - len(s) + b - a)]
            if new:
                m['text'] = s[:a] + new + s[b:]
                m['at'] = m['from'] = a + len(new)

    def modal_key(self, k, ch, shift=False, ctrl=False):
        m = self.modal
        if m['kind'] == 'text':
            most = 255 if m.get('accents') else 126

            def fits(c):
                return 32 <= ord(c) < 127 or 192 <= ord(c) <= most
            typed = bool(ch) and k != 'paste' and len(ch) == 1 and ch.isprintable()     # a capital A or B is a letter here, not a button
            if k in ('Return', 'KP_Enter') or k == 'A' and not typed and not ctrl:
                text = m['text'].strip()
                if text:
                    self.modal = None
                    m['ok'](text)
            elif k == 'Escape' or k == 'B' and not typed and not ctrl:
                self.modal = None
            else:
                self.edit_text(k, ''.join(c for c in ch if fits(c)) if typed or k == 'paste' else '', shift, ctrl)
                self.field_dirty = True
                return
        elif m['kind'] == 'news':
            new = self.up['info'] and self.up['info']['new']
            if k in ('Up', 'Down', 'Prior', 'Next'):
                self.scroll['modal'] = max(0, self.scroll.get('modal', 0) + {'Up': -1, 'Down': 1, 'Prior': -12, 'Next': 12}[k])
            elif k in ('Escape', 'B'):
                self.up_close()
            elif k in ('Return', 'A') and self.up['state'] is None and (new or self.up['error']):
                self.up_get() if new else self.up_check(True)
            elif k in ('f', 'F', 'X') and self.up['state'] is None and new:
                self.up_close(True)
        elif m['kind'] == 'pics' and k in ('Left', 'Right', 'Up', 'Down', 'Prior', 'Next'):
            m['sel'] = max(0, min(len(m['items']) - 1, m['sel'] + {'Left': -1, 'Right': 1, 'Up': -6, 'Down': 6, 'Prior': -18, 'Next': 18}[k]))
        elif k in ('Up', 'Down', 'Prior', 'Next'):
            m['sel'] = (m['sel'] + {'Up': -1, 'Down': 1, 'Prior': -10, 'Next': 10}[k]) % len(m['items']) if k in ('Up', 'Down') else \
                max(0, min(len(m['items']) - 1, m['sel'] + (10 if k == 'Next' else -10)))
            if m['kind'] == 'heads':
                self.heads_rows()
            elif m['kind'] == 'old':
                self.old_rows()
        elif k in ('Return', 'A', 'space'):
            self.modal_pick(m['sel'])
        elif m['kind'] == 'heads' and k in ('f', 'F', 'X'):
            self.heads_done()
        elif m['kind'] == 'old' and k in ('f', 'F', 'X'):
            self.old_import()
        elif m['kind'] == 'old' and k in ('h', 'H'):
            self.old['hair'] += 1
            self.old_rows()
        elif k in ('Escape', 'B'):
            self.back()
        self.dirty = True

    def back(self):
        if self.modal and self.modal['kind'] == 'heads':
            return self.heads_next()
        if self.modal and self.modal.get('back'):
            again, self.modal = self.modal['back'], None
            return again()
        if self.modal and self.modal['kind'] == 'old':
            return self.old_back()
        if self.modal and not self.modal.get('must'):
            self.modal, self.dirty = None, True
            self.scroll.pop(('modal', 'sel'), None)

    # ------------------------------------------------------------ input

    SPEC = SPECULAR
    me_page = SPECULAR          # the page of the model editor that was open last

    def go(self, tab):
        self.tab, self.dirty, self.hover = tab, True, None
        if tab in MODEL:
            self.me_page = tab

    def me_go(self, i):
        self.go(MODEL[i])

    def bar(self):
        return BAR.index(SPECULAR if self.tab in MODEL else self.tab)

    def go_bar(self, i):
        tab = BAR[i % len(BAR)]
        self.go(self.me_page if tab == SPECULAR else tab)

    def at(self, e):
        return (e.x - self.off[0]) / self.scale, (e.y - self.off[1]) / self.scale

    def find(self, x, y):
        for h in reversed(self.hits):
            b = h[0]
            if b[0] <= x < b[2] and b[1] <= y < b[3]:
                return h

    def in_view(self, x, y):
        b = self.view_box()
        return b and b[0] <= x < b[2] and b[1] <= y < b[3]

    def on_move(self, e):
        h = self.find(*self.at(e))
        name = h[3] if h else None
        if name != self.hover:
            plain = [n is None or n[0] in ('in', 'out', 'field') for n in (name, self.hover)]     # nothing lights up there
            self.hover, self.dirty = name, self.dirty or not (self.modal and all(plain))
            self.canvas.configure(cursor='hand2' if h else '')

    shut, with_ctrl = 0, False

    def on_down(self, e):
        self.canvas.focus_set()
        if time.time() - self.shut < .35:           # the second half of a double click that closed a popup
            return
        x, y = self.at(e)
        h = self.find(x, y)
        self.mouse, self.at_down, self.with_ctrl = (e.x, e.y), (x, y), bool(getattr(e, 'state', 0) & 4)
        if h and isinstance(h[1], tuple):
            self.drag = h[1]
            self.row[self.tab] = h[1][1]
            self.slide(x)
        elif h:
            self.toast = None
            h[1]()
            if h[3] and h[3][0] == 'step':
                self.held = h[3], time.time() + .4
            if h[3] == ('field',):
                self.field_dirty = True
            else:
                self.dirty = True
        elif self.in_canvas(x, y):
            self.drag = self.tx_down(x, y)
        elif self.in_view(x, y):
            self.drag = 'turn'

    def slide(self, x):
        _, i, x0, x1, put = self.drag
        if self.tab == TEXTURES:
            return put(max(0.0, min(1.0, (x - x0) / (x1 - x0))))
        rows = self.editor_rows()
        if i < len(rows) and rows[i][4]:
            rows[i][4](max(0.0, min(1.0, (x - x0) / (x1 - x0))))

    def on_drag(self, e):
        if isinstance(self.drag, tuple):
            self.slide(self.at(e)[0])
        elif self.drag == 'text' and self.modal and self.modal['kind'] == 'text':
            to = self.text_place(self.at(e)[0])
            self.field_dirty |= to != self.modal['at']
            self.modal['at'] = to
        elif self.drag in ('tx-paint', 'tx-select'):
            self.tx_move(*self.at(e))
        elif self.drag == 'turn':
            self.preview.send('turn %g %g' % ((e.x - self.mouse[0]) * .5, (e.y - self.mouse[1]) * .3))
            self.mouse = (e.x, e.y)

    held = None         # the arrow of a slider that is held down: (its name, when it acts again)

    def hold(self):
        if self.held and time.time() > self.held[1]:
            h = next((h for h in self.hits if h[3] == self.held[0]), None)
            self.held = h and (self.held[0], time.time() + .06)
            if h:
                h[1]()
                self.dirty = True

    def on_up(self, e):
        self.held = None
        self.tx_up()
        self.drag = None

    def on_down3(self, e):
        self.mouse = (e.x, e.y)
        self.drag = 'move' if self.in_view(*self.at(e)) else 'pan' if self.in_canvas(*self.at(e)) else None

    def on_drag3(self, e):
        if self.drag == 'move':
            self.preview.send('move %g %g' % (e.x - self.mouse[0], e.y - self.mouse[1]))
            self.mouse = (e.x, e.y)
        elif self.drag == 'pan' and self.tx_zoom:
            z = self.tx_zoom * self.scale
            self.tx_at = (self.tx_at[0] - (e.x - self.mouse[0]) / z, self.tx_at[1] - (e.y - self.mouse[1]) / z)
            self.mouse, self.tx_stale = (e.x, e.y), True

    def on_double(self, e):
        if self.in_view(*self.at(e)):
            self.face_body()
        else:
            self.on_down(e)
            if self.drag == 'text' and self.modal and self.modal['kind'] == 'text':
                self.text_word()

    face = 0

    def face_body(self):
        self.face ^= 1
        self.preview.send('view %d' % self.face)

    def on_wheel(self, e):
        x, y = self.at(e)
        up = e.delta > 0
        if self.in_view(x, y):
            return self.preview.send('zoom %g' % (.9 if up else 1 / .9))
        if self.in_canvas(x, y):
            return self.tx_wheel(x, y, up)
        for name in (['modal'] if self.modal else ['list', 'stages', 'gb', 'songs', 'who', 'tex']):
            b = self.scroll.get((name, 'box'))
            if b and b[0] <= x < b[2] and b[1] <= y < b[3] and (self.modal or name == {COSTUMES: 'list', TEXTURES: 'tex', STAGES: 'stages', BANANA: 'gb', MUSIC: ('songs', 'who')[self.mu_page]}.get(self.tab)):
                self.scroll[name] = self.scroll.get(name, 0) + (-1 if up else 1) * (1 if name in ('stages', 'gb', 'tex') or self.modal and self.modal['kind'] == 'pics' else 3)
                self.dirty = True
                return
        if self.tab in (ALPHA, SPECULAR, EFFECTS):
            h = self.find(x, y)
            rows = self.editor_rows()
            if h and h[3][0] in ('erow', 'arr', 'slide', 'step') and h[3][1] < len(rows) and rows[h[3][1]][3]:
                self.row[self.tab] = h[3][1]
                rows[h[3][1]][3](1 if up else -1)

    def on_key(self, e):
        if time.time() < self.deaf:
            return
        ctrl, shift = e.state & 4 and not e.state & 0x20000, bool(e.state & 1)       # both together: AltGr, which types
        if (ctrl and e.keysym.lower() == 'v' or shift and e.keysym == 'Insert') and self.modal and self.modal['kind'] == 'text':
            try:
                return self.modal_key('paste', self.root.clipboard_get())
            except tk.TclError:
                return
        if self.modal and self.modal['kind'] == 'text':
            return self.modal_key(e.keysym, '' if ctrl else e.char, shift, ctrl)
        if self.modal:
            return self.modal_key(e.keysym, '' if ctrl else e.char)
        k = e.keysym
        if ctrl and k.lower() == 'z':
            return self.tx_undo() if self.tab == TEXTURES else self.me_undo() if self.tab in MODEL and not self.cur_stage() else self.undo()
        if ctrl and k.lower() == 's' and self.tab in MODEL and not (self.tab == SPECULAR and self.cur_stage()):
            return self.tx_save() if self.cur and self.cur[0] == 'sec' else self.tx_save_as()
        if ctrl and k.lower() in ('c', 'v') and self.tab == SPECULAR and not self.cur_stage():
            return self.me_copy() if k.lower() == 'c' else self.me_paste()
        if self.tab == TEXTURES and k in ('bracketleft', 'bracketright'):
            return self.tx_brush(1 if k == 'bracketright' else -1)
        if ctrl and k.lower() == 's' and self.tab in (ALPHA, SPECULAR):
            return self.press_row('Save')
        if k == 'Tab':
            return self.go_bar(self.bar() + (-1 if e.state & 1 else 1))
        if k in ('F1', 'F2', 'F3', 'F4', 'F5', 'F6', 'F7') and not (k == 'F5' and self.tab == BANANA):
            return self.go_bar(int(k[1]) - 1)
        # the keys the footer shows for this tab
        now = {{'Enter': 'return', 'Ins': 'insert', 'Del': 'delete'}.get(key, key.lower()): cmd for key, _, cmd in self.keys_help()}
        cmd = now.get(k.lower()) or {'Escape': 'B', 'Prior': 'PageUp', 'Next': 'PageDown', 'Up': k, 'Down': k, 'Left': k, 'Right': k}.get(k)
        if cmd:
            self.command(cmd, bool(e.state & 1))

    def press_row(self, label):
        for r in self.editor_rows():
            if r[0] == label:
                r[5]()

    def command(self, k, fast=False):
        """one key or pad button"""
        if not self.lib:
            return
        self.dirty = True
        if k in ('LB', 'RB'):
            return self.go_bar(self.bar() + (1 if k == 'RB' else -1))
        step = {'Up': -1, 'Down': 1, 'PageUp': -10, 'PageDown': 10}.get(k)
        side = {'Left': -1, 'Right': 1}.get(k)
        if self.tab == COSTUMES:
            ids = [None] + sorted(G.CHARS, key=lambda c: G.CHARS[c][0])
            if self.col == 0 and (step or side):
                i = ids.index(self.char) + (step * 3 if step else side)
                if side == 1 and ids.index(self.char) % 3 == 2:
                    self.col = 1
                elif 0 <= i < len(ids):
                    self.pick_char(ids[i])
            elif side == -1:
                self.col = 0
            elif step:
                keys = self.keys_shown()
                if keys:
                    i = keys.index(self.cur) + step if self.cur in keys else 0
                    self.select(keys[i % len(keys) if abs(step) == 1 else max(0, min(len(keys) - 1, i))])
            elif k == 'page':
                self.next_game()
            elif k == 'A' and self.col == 0:
                self.col = 1
            elif k == 'A':
                self.action_menu(self.ticked_actions() if self.ticked else self.costume_actions())
            elif k == 'tick':
                self.tick_row()
            elif k == 'B' and self.ticked:
                self.tick_none()
            elif k == 'X':
                self.toggle()
            elif k == 'Y':
                self.add_files()
            elif k == 'Del' and (self.ticked or self.cur and self.cur[0] == 'sec'):
                self.ask_remove()
        elif self.tab in (ALPHA, SPECULAR, EFFECTS):
            rows = self.editor_rows()
            if not rows:
                return
            i = self.row[self.tab] % len(rows)
            if step:
                self.row[self.tab] = (i + (1 if step > 0 else -1)) % len(rows)
            elif side and rows[i][3]:
                rows[i][3](side * (5 if fast else 1))
            elif k == 'A' and rows[i][5]:
                rows[i][5]()
            elif k == 'X':
                self.flash() if self.tab == SPECULAR else self.face_body()
            elif k == 'undo':
                self.me_undo()
            elif k == 'Y':
                self.choose_costume()
            elif k == 'B':
                self.go(COSTUMES)
        elif self.tab == TEXTURES:
            if step or side:
                self.tx_step((4 * (1 if step > 0 else -1) * (3 if abs(step) > 1 else 1)) if step else side)
            elif k == 'X':
                self.tx_find()
            elif k == 'Y':
                self.choose_costume()
            elif k == 'undo':
                self.tx_undo()
            elif k == 'B':
                self.go(COSTUMES)
        elif self.tab == STAGES:
            names = G.SELECTABLE + [c for c in G.STAGE_NUMBER if c not in G.SELECTABLE] if self.st_page else [x.name for x in self.lib.stages()]
            now = self.st_game if self.st_page else self.stage_sel
            i = names.index(now) if now in names else 0
            if step or side:
                i += step * 4 if step and abs(step) == 1 else side or 0
                now = names[max(0, min(len(names) - 1, i))] if names else None
                if self.st_page:
                    self.st_game = now
                else:
                    self.stage_sel = now
            elif k == 'page':
                self.stage_page(1 - self.st_page)
            elif self.st_page and k != 'A':
                pass
            elif k == 'A':
                self.action_menu(self.stage_actions())
            elif k == 'X':
                self.toggle()
            elif k == 'Y':
                self.add_files()
            elif k == 'Del' and names:
                self.ask_remove()
        elif self.tab == MUSIC:
            self.mu_command(k)
        elif self.tab == BANANA:
            ms = self.gb['mods'] or []
            if step and ms:
                self.gb['sel'] = max(0, min(len(ms) - 1, self.gb['sel'] + step))
            elif k == 'A' and ms:
                fs = (self.gb['info'].get(ms[self.gb['sel']]['id']) or {}).get('files') or []
                if fs and not fs[0]['bad']:
                    self.gb_install(ms[self.gb['sel']], fs[0])
            elif k == 'X':
                self.open_page()
            elif k == 'Y':
                self.refresh()
        else:
            rows = self.option_rows()
            if step:
                self.row[OPTIONS] = (self.row[OPTIONS] + (1 if step > 0 else -1)) % len(rows)
            elif side or k == 'A':
                if not side or self.row[OPTIONS] < len(G.OPTIONS):
                    rows[self.row[OPTIONS]][3](side or 1)
            elif k == 'X':
                self.undo()

    def action_menu(self, actions):
        items = [(a[0], a[1]) for a in actions if a[3]]
        if items:
            self.modal = dict(kind='menu', title='OPTIONS', lines=['%d costume%s selected' % (len(self.ticked), 's' * (len(self.ticked) > 1)) if self.tab == COSTUMES and self.ticked else self.title() if self.tab == COSTUMES else G.STAGES[self.st_game][0] if self.st_page else self.stage_sel], items=items, sel=0)
            self.dirty = True

    # an Xbox pad on the PC
    PAD = ((1, 'Up'), (2, 'Down'), (4, 'Left'), (8, 'Right'), (0x100, 'LB'), (0x200, 'RB'), (0x1000, 'A'), (0x2000, 'B'), (0x4000, 'X'), (0x8000, 'Y'))

    def pad(self):
        if not hasattr(self, 'xinput'):
            try:
                self.xinput = ctypes.WinDLL('xinput1_4.dll').XInputGetState
            except (OSError, AttributeError):
                self.xinput = None
            self.pad_retry = 0
        now = time.time()
        if not self.xinput or now < self.pad_retry:
            return
        buf = (ctypes.c_ubyte * 16)()
        if self.xinput(0, ctypes.byref(buf)):
            self.pad_retry = now + 3   # none: asking often is slow
            return
        if self.root.focus_displayof() is None:
            return
        b = buf[4] | buf[5] << 8
        lt, rt = buf[6], buf[7]
        rx, ry = [ctypes.c_short(buf[i] | buf[i + 1] << 8).value for i in (12, 14)]
        if abs(rx) > 8000 or abs(ry) > 8000:
            self.preview.send('turn %g %g' % (rx / 8000 if abs(rx) > 8000 else 0, -ry / 12000 if abs(ry) > 8000 else 0))
        if lt > 30 or rt > 30:
            self.preview.send('zoom %g' % (1 + (lt - rt) / 255 * .03))
        new = b & ~self.pad_last
        if b != self.pad_last:
            self.pad_next = now + .35
        elif b & 15 and now > self.pad_next:
            new, self.pad_next = b & 15, now + .05
        fast = b == self.pad_last and now > self.pad_next - .01
        self.pad_last = b
        for bit, name in self.PAD:
            if new & bit:
                if self.modal:
                    self.modal_key(name, '')
                else:
                    self.command(name, fast)


def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(description='DOA4 Mod Manager')
    ap.add_argument('--mods', help='the DOA4Mods folder')
    ap.add_argument('--game', help='the game folder (.afs files or extracted dat)')
    ap.add_argument('--exe', help='doa4pc.exe, for the preview')
    ap.add_argument('--settings', default=str(HERE.parent / 'doa4_mod_manager.json'))
    ap.add_argument('--link', help="a 1-click link of GameBanana's website")
    a = ap.parse_args(oneclick.cut(sys.argv[1:] if argv is None else argv))
    inbox = oneclick.Inbox(Path(a.settings).parent) if sys.platform == 'win32' else None
    if a.link and inbox:
        inbox.put(a.link)
        if not inbox.first:     # the manager that is open takes it
            return None
    if sys.platform == 'win32':
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except (AttributeError, OSError):
            pass
    if sys.platform == 'win32':
        try:    # the taskbar shows the window's picture, not Python's
            ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID('doa4mods.ModManager')
        except (AttributeError, OSError):
            pass
    root = tk.Tk()
    if os.environ.get('DOA4MM_EXE'):
        try:    # the windows use the picture of DOA4ModManager.exe
            root.iconbitmap(default=os.environ['DOA4MM_EXE'])
        except tk.TclError:
            pass
    app = App(root, a.settings, a.mods, a.game, a.exe)
    app.inbox = inbox
    try:
        if inbox and oneclick.registered() not in (None, oneclick.command()):
            oneclick.register()     # turned on before, and the program was moved since
    except OSError:
        pass
    if app.start():
        root.mainloop()
    if app.restart:
        subprocess.Popen([app.restart], cwd=str(Path(app.restart).parent))
    return app


if __name__ == '__main__':
    main()
