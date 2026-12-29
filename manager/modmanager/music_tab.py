"""The MUSIC tab of the mod manager's window: the songs of the bank (doa4_music.py) and whose fights they
play in ([bgm] of doa4lr.ini)."""
import threading
from pathlib import Path
from tkinter import filedialog

import gamedata as G

WHITE, DIM, YELLOW, BLUE, GREEN, RED = (240, 244, 244), (150, 164, 168), (255, 214, 90), (130, 190, 255), (124, 252, 124), (255, 112, 112)
TOP, BOTTOM = 132, 596


class MusicTab:
    mu, mu_page, mu_cue, mu_who, mu_busy, mu_log, mu_last = None, 0, None, 0, False, (), None

    def music(self):
        if self.mu is None:
            from music import Music
            self.mu = Music(self.conf.get('game'), self.conf.get('music'))
            self.mu_asked = set()
        return self.mu

    def mu_probe(self, cue):
        s = self.mu.song(cue)
        if s and s['path'] not in self.mu.info and s['path'] not in self.mu_asked:
            self.mu_asked.add(s['path'])
            self.later(lambda p=s['path']: self.mu.probe(p), lambda v, e: None)

    def mu_bgm(self, key):
        s = self.lib.ini.find('bgm', False)
        v = (s.get(key) if s else None) or 'default'
        return '' if v.lower() == 'default' else v

    # ------------------------------------------------------------ drawing

    def draw_music(self, im):
        s, m = self.skin, self.music()
        box = (40, TOP, 784, BOTTOM)
        self.panel(im, box)
        self.btn(im, (52, BOTTOM - 36, 222, BOTTOM - 8), 'SONGS', lambda: self.mu_go(0), "All songs: the game's and the ones you added", self.mu_page == 0)
        self.btn(im, (232, BOTTOM - 36, 402, BOTTOM - 8), 'WHO PLAYS WHAT', lambda: self.mu_go(1), 'Choose which song plays for each fighter. The remixes only play in The Crash Club', self.mu_page == 1)
        if self.mu_page:
            self.btn(im, (412, BOTTOM - 36, 582, BOTTOM - 8), 'STOP MUSIC', lambda: self.mu_do(lambda: m.play(None)), '')
        if self.mu_page == 0:
            self.btn(im, (412, BOTTOM - 36, 582, BOTTOM - 8), 'ADD NEW SONG...', self.mu_add, "Add a new song. The game's own songs stay")
        (self.mu_draw_who if self.mu_page else self.mu_draw_songs)(im, s, m, (44, TOP + 6, 780, BOTTOM - 44))
        box = (800, TOP, 1240, BOTTOM)
        self.panel(im, box, 'MUSIC BANK')
        c = m.conf
        y = TOP + 44
        n = len(c['songs'])
        for text, color in ((m.error or '%d songs, %d of them yours' % (len(m.cues()), n), RED if m.error else WHITE),
                            ('Format: %s   Volume: %s' % ({'PCM': 'PCM (large)', 'XMA': 'XMA (small)'}[c['format']],
                                                             {'match': 'like the game', 'peak': 'as loud as possible', 'off': 'unchanged'}[c['volume']]), DIM)):
            s.text(im, 814, y, text, 17, color, width=412)
            y += 24
        x = 814
        for label, fn, tip, ok in self.mu_bank_actions():
            self.btn(im, (x, y + 4, x + 98, y + 33), label, fn, tip, enabled=ok)
            x += 104
        y += 46
        s.text(im, 814, y, 'BUILD puts your songs into new music files', 16, DIM, width=412)
        s.text(im, 814, y + 20, 'in the mods folder. The game disc is not changed.', 16, DIM, width=412)
        y += 48
        lines = [w for t in self.mu_log for w in s.wrap(t, 15, 410, 2)]
        for t in lines[-int((BOTTOM - 8 - y) // 19):]:
            s.text(im, 814, y, t, 15, RED if t.startswith('Not') else DIM, width=412)
            y += 19

    def mu_draw_songs(self, im, s, m, b0):
        cues = m.cues()
        if self.mu_cue not in cues:
            self.mu_cue = cues[0] if cues else None

        def draw(i, b):
            cue = cues[i]
            hot = self.hit(b, lambda: setattr(self, 'mu_cue', cue), '', ('song', cue))
            on = cue == self.mu_cue
            if on or hot:
                s.glow(im, b, (40, 96, 190) if on else (60, 70, 76), 1 if on else .7)
            song, off = m.song(cue), m.hidden(cue)
            s.text(im, b[0] + 12, b[1] + 4, m.name(cue), 19, DIM if off else YELLOW if on else WHITE, width=300)
            tag = 'HIDDEN' if off else 'NEW' if m.is_new(cue) else ''
            s.text(im, b[0] + 388, b[1] + 6, tag, 15, RED if off else GREEN, 'r')
            s.text(im, b[0] + 400, b[1] + 6, Path(song['path']).name if song else cue, 16, BLUE if song else DIM, width=310)
        c = self.mu_cue
        self.rows_view(im, 'songs', (b0[0], b0[1], b0[2], b0[3] - 104), len(cues), 29, cues.index(c) if c in cues else None, draw)
        if not c:
            return
        y = b0[3] - 96
        im.paste((80, 100, 108), (b0[0] + 10, y - 4, b0[2] - 10, y - 3))
        song = m.song(c)
        text = "%s: the game's own song%s" % (c, ', does not repeat' if c in m.once else '')
        if song:
            self.mu_probe(c)
            lo, bad = m.loop(c), m.info.get(song['path'])
            text = '%s: ' % c + (bad if isinstance(bad, str) else 'Reading the file...' if not lo else
                                 'Repeats from %.2f to %.2f s of %.2f (%s)' % lo if c not in m.once else 'Does not repeat, %.1f s long' % lo[2])
        s.text(im, b0[0] + 12, y, text, 17, DIM, width=710)
        for i, (label, fn, tip, ok) in enumerate(self.mu_actions()):
            x, yy = b0[0] + 8 + i % 5 * 146, y + 24 + i // 5 * 36
            self.btn(im, (x, yy, x + 138, yy + 29), label.upper(), fn, tip, enabled=ok)

    def mu_draw_who(self, im, s, m, b0):
        def draw(i, b):
            key, name, char = G.BGM[i]
            hot = self.hit(b, lambda: (setattr(self, 'mu_who', i), self.mu_pick()), 'Choose the song', ('who', i))
            on = i == self.mu_who
            if on or hot:
                s.glow(im, b, (40, 96, 190) if on else (60, 70, 76), 1 if on else .7)
            if char is not None:
                im.paste(s.face(char, 42, 24, True), (int(b[0]) + 12, int(b[1]) + 3))
            s.text(im, b[0] + 66, b[1] + 5, name, 19, YELLOW if on else WHITE)
            v, own = self.mu_bgm(key), m.default(key)
            s.text(im, b[0] + 270, b[1] + 6, m.label(v) if v else '%s (default)' % m.title(own), 18, GREEN if v else DIM, width=350)
            self.btn(im, (b[2] - 88, b[1] + 3, b[2] - 6, b[3] - 3), 'LISTEN', lambda: (setattr(self, 'mu_who', i), self.mu_listen(m.cue(v) if v else own)), 'Hear the start of this song', size=15)
        self.rows_view(im, 'who', b0, len(G.BGM), 30, self.mu_who, draw)

    # ------------------------------------------------------------ actions

    def mu_go(self, page):
        self.mu_page, self.dirty = page, True

    def mu_do(self, fn, text=None):
        try:
            r = fn()
        except Exception as e:
            self.say('That did not work: %s' % (e or type(e).__name__), RED, 8)
            return None
        self.dirty = True
        if text:
            self.say(text)
        return r if r is not None else True

    def mu_actions(self):
        m, c = self.mu, self.mu_cue
        song = m.song(c) if c else None
        lo = song and m.loop(c)
        return [('Choose file...', self.mu_file, 'Use a song from this PC instead (.adx, .wav, .xma ...)', bool(c)),
                ('Name...', self.mu_name, "Change the name shown in the game's music menu", bool(c)),
                ('Show' if c and m.hidden(c) else 'Hide', lambda: self.mu_do(lambda: (m.hide(c), self.mu_names())),
                 "Hide this song in the game's music menu, or show it again", bool(c)),
                ('Listen', lambda: self.mu_listen(self.mu_cue), 'Hear the first two minutes of the song', bool(c)),
                ('Play loop', self.mu_seam, 'Listen to the point where the song starts over', bool(lo) and c not in m.once),
                ('Stop', lambda: self.mu_do(lambda: m.play(None)), '', True),
                ('Loop...', self.mu_loop, 'Type where the repeating part starts and ends, in seconds', bool(lo) and c not in m.once),
                ('File loop', lambda: self.mu_do(lambda: m.set_loop(c, ''), 'Now using the repeating part from the file'), 'Use the repeating part saved in the file, or the whole song if it has none', bool(song and song.get('loop'))),
                ('Take out', lambda: self.mu_do(lambda: m.drop(c), 'Removed from the list'), "Go back to the game's own song. A song you added is removed", bool(song))]

    def mu_bank_actions(self):
        m = self.mu

        def flip(key, values):
            m.conf[key] = values[(values.index(m.conf[key]) + 1) % len(values)]
            m.save()
        return [('BUILD', self.mu_build, 'Make the new music files for the game and save them in the mods folder', not self.mu_busy and bool(m.conf['songs']) and not m.error),
                ('FORMAT', lambda: self.mu_do(lambda: flip('format', ['PCM', 'XMA'])), 'PCM always works. XMA makes smaller files, but needs the program xma2encode.exe', not self.mu_busy),
                ('VOLUME', lambda: self.mu_do(lambda: flip('volume', ['match', 'peak', 'off'])), 'Choose how loud your songs are', not self.mu_busy),
                ('FILES...', self.mu_files, "Choose where the game's music files and xma2encode.exe are", not self.mu_busy)]

    def mu_names(self):
        if (self.lib.folder / 'bgm_stream.xsb').is_file():
            self.mu.write_names(self.lib.folder)

    def mu_file(self):
        from music import SONG_TYPES
        c = self.mu_cue
        p = filedialog.askopenfilename(title='Song for %s' % c, filetypes=SONG_TYPES)
        if p:
            self.mu_do(lambda: self.mu.set_song(c, p), 'Song saved. Press BUILD to hear it in the game')

    def mu_add(self):
        from music import SONG_TYPES
        p = filedialog.askopenfilename(title='New song', filetypes=SONG_TYPES)
        if not p:
            return
        stem = ''.join(ch if ch.isascii() and ch.isalnum() else '_' for ch in Path(p).stem).strip('_').lower()[:30] or 'song'

        def ok(text):
            if self.mu_do(lambda: self.mu.add(text, p)):
                self.mu_cue = text.strip()
                self.mu_name()
        self.ask_text('NEW SONG', 'Type a short name for the song. Use letters, numbers and _ only', stem, ok)

    def mu_name(self):
        c = self.mu_cue
        self.ask_text('NAME IN THE GAME', 'Which name should the game show for %s?' % c, self.mu.name(c)[:40],
                      lambda t: self.mu_do(lambda: (self.mu.rename(c, t), self.mu_names()), 'Renamed to ' + t))

    def mu_loop(self):
        c = self.mu_cue
        self.ask_text('LOOP', 'Type the start and the end in seconds, for example: 12.5 - 98.25', '%.3f - %.3f' % self.mu.loop(c)[:2],
                      lambda t: self.mu_do(lambda: self.mu.set_loop(c, t), 'Loop set'))

    def mu_listen(self, c):
        def done(path, error):
            if error:
                return self.say('Could not play it: %s' % error, RED, 8)
            if self.mu_last == c:       # no other song was chosen in the meantime
                self.mu.play(path)
                self.say('Playing ' + self.mu.title(c))
        self.mu_last = c
        self.say('Reading the song...', DIM, 30)
        self.later(lambda: self.mu.sample(c), done)

    def mu_seam(self):
        c = self.mu_last = self.mu_cue

        def done(path, error):
            if error:
                return self.say('Could not play it: %s' % error, RED, 8)
            self.mu.play(path)
            self.say('Playing the end of the repeating part, then its start')
        self.say('Reading the song...', DIM, 30)
        self.later(lambda: self.mu.seam(c), done)

    def mu_files(self):
        c = self.mu.conf

        def pick(key, name, kind):
            p = filedialog.askopenfilename(title=name, filetypes=[(name, kind), ('All files', '*.*')])
            if p:
                c[key] = str(Path(p))
                if key == 'xsb' and (Path(p).parent / 'bgm_stream.xwb').is_file():
                    c['xwb'] = str(Path(p).parent / 'bgm_stream.xwb')
                self.mu.save()
                self.mu.load()
                self.dirty = True
        self.modal = dict(kind='menu', title='MUSIC FILES', lines=['Choose the files of the original game, not the ones in your mods folder.'], sel=0, items=[
            ('bgm_stream.xsb:  ' + (c.get('xsb') or '?')[-60:], lambda: pick('xsb', 'bgm_stream.xsb', '*.xsb')),
            ('bgm_stream.xwb:  ' + (c.get('xwb') or '?')[-60:], lambda: pick('xwb', 'bgm_stream.xwb', '*.xwb')),
            ('xma2encode.exe:  ' + (c.get('xma2encode') or 'none')[-60:], lambda: pick('xma2encode', 'xma2encode.exe', '*.exe'))])
        self.dirty = True

    def mu_build(self):
        if self.mu_busy:
            return
        self.mu_busy, log, folder = True, [], self.lib.folder
        self.mu_log = log

        def say(text):
            log.append(text)
            self.results.put((lambda v, e: None, (None, None)))   # a redraw

        def run():
            try:
                self.mu.build(folder, say)
                r = (True, None)
            except Exception as e:
                r = (None, e)
            self.results.put((done, r))

        def done(value, error):
            self.mu_busy = False
            log.append('The music files were not made: %s' % error if error else 'Done. Copy bgm_stream.xsb, bgm_stream.xwb and bgm_names.ini to your console')
            self.say('The music files were not made: %s' % error if error else 'The music files are ready', RED if error else GREEN, 8)
        threading.Thread(target=run, daemon=True).start()
        self.dirty = True

    def mu_pick(self):
        key, name, _ = G.BGM[self.mu_who]
        now = self.mu_bgm(key)
        opts = [('%s (default)' % self.mu.title(self.mu.default(key)), 'default')] + [(n, c) for c, n in self.mu.choices()]
        self.modal = dict(kind='menu', title='SONG FOR ' + name.upper(), lines=[], items=[
            (t, lambda v=v: self.do(lambda: self.lib.edit(lambda i: i.set('bgm', key, v)), 'Song saved')) for t, v in opts],
            sel=next((i for i, o in enumerate(opts) if o[1] == now), 0))
        self.dirty = True

    def mu_command(self, k):
        """the keys of the tab"""
        step = {'Up': -1, 'Down': 1, 'PageUp': -10, 'PageDown': 10}.get(k)
        cues = self.mu.cues()
        if k in ('Left', 'Right'):
            self.mu_go(int(k == 'Right'))
        elif step and self.mu_page:
            self.mu_who = max(0, min(len(G.BGM) - 1, self.mu_who + step))
        elif step and cues:
            i = cues.index(self.mu_cue) if self.mu_cue in cues else 0
            self.mu_cue = cues[max(0, min(len(cues) - 1, i + step))]
        elif k == 'A':
            self.mu_pick() if self.mu_page else self.action_menu(self.mu_actions())
        elif k == 'X' and self.mu_page:
            key = G.BGM[self.mu_who][0]
            v = self.mu_bgm(key)
            self.mu_listen(self.mu.cue(v) if v else self.mu.default(key))
        elif k == 'X' and self.mu_cue:
            self.mu_listen(self.mu_cue)
        elif k == 'Y' and not self.mu_page:
            self.mu_add()
