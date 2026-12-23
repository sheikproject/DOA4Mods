"""DOA4 Music Studio: a window for doa4_music.py.

Pick the game's bgm_stream.xsb / bgm_stream.xwb, give songs (.adx, .xma, .wav ...) to cues,
check each loop seam, build the new bank into an output folder.

    python doa4_music_gui.py
"""
import json
import os
import queue
import tempfile
import threading
import tkinter as tk
import wave
from tkinter import filedialog, messagebox, simpledialog, ttk

import doa4_music as dm

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SETTINGS = os.path.join(HERE, 'doa4_music_gui.json')
SONG_TYPES = [('Songs', '*.adx *.xma *.wav *.ogg *.mp3 *.flac *.at3 *.hca *.dsp *.brstm'), ('All files', '*.*')]


class App:
    def __init__(self, root):
        self.root = root
        root.title('DOA4 Music Studio')
        root.geometry('980x640')
        self.q = queue.Queue()
        self.cache = {}       # path -> (rate, samples, channels, loop found in the file): no audio kept
        self.held = None      # (path, (rate, pcm, loop)): the one decoded song kept, for the seam preview
        self.jobs = queue.Queue()  # one worker reads songs, one at a time (RAM: never two decodes at once)
        threading.Thread(target=self.worker, daemon=True).start()
        self.songs = {}       # cue -> {'path', 'loop': (ls, le) or None (the file's)}
        self.xsb = None
        self.busy = False
        s = self.load_settings()
        self.v_xsb = tk.StringVar(value=s.get('xsb', os.path.join(ROOT, 'extracted', 'Sound', 'bgm_stream.xsb')))
        self.v_xwb = tk.StringVar(value=s.get('xwb', ''))
        self.v_out = tk.StringVar(value=s.get('out', os.path.join(ROOT, 'music_out')))
        self.v_enc = tk.StringVar(value=s.get('xma2encode', dm.find_xma2encode() or ''))
        self.v_fmt = tk.StringVar(value=s.get('format', 'PCM'))
        self.v_vol = tk.StringVar(value=s.get('volume', 'match'))
        self.names = dict(s.get('names', {}))   # bank cue -> name in the game's music page
        self.hidden = set(s.get('hidden', []))  # bank cues left out of the music page
        for cue, v in s.get('songs', {}).items():
            self.songs[cue] = {'path': v['path'], 'loop': tuple(v['loop']) if v.get('loop') else None}

        top = ttk.Frame(root, padding=6)
        top.pack(fill='x')
        self.path_row(top, 0, 'Sound bank (.xsb)', self.v_xsb, self.pick_xsb)
        self.path_row(top, 1, 'Wave bank (.xwb)', self.v_xwb, lambda: self.pick_file(self.v_xwb, [('Wave bank', '*.xwb')]))
        self.path_row(top, 2, 'Output folder', self.v_out, lambda: self.pick_dir(self.v_out))
        self.path_row(top, 3, 'xma2encode.exe', self.v_enc, lambda: self.pick_file(self.v_enc, [('xma2encode', '*.exe')]))
        f = ttk.Frame(top)
        f.grid(row=4, column=1, sticky='w', pady=2)
        ttk.Label(f, text='New songs stored as').pack(side='left')
        ttk.Radiobutton(f, text='PCM (safe, large)', value='PCM', variable=self.v_fmt).pack(side='left', padx=6)
        ttk.Radiobutton(f, text='XMA (small, like the game)', value='XMA', variable=self.v_fmt).pack(side='left')
        f = ttk.Frame(top)
        f.grid(row=5, column=1, sticky='w', pady=2)
        ttk.Label(f, text='Volume of new songs').pack(side='left')
        ttk.Radiobutton(f, text='Match the game songs', value='match', variable=self.v_vol).pack(side='left', padx=6)
        ttk.Radiobutton(f, text='Loudest point only', value='peak', variable=self.v_vol).pack(side='left')
        ttk.Radiobutton(f, text='Unchanged', value='off', variable=self.v_vol).pack(side='left', padx=6)
        top.columnconfigure(1, weight=1)

        mid = ttk.Frame(root, padding=(6, 0))
        mid.pack(fill='both', expand=True)
        cols = ('plays', 'song', 'loop', 'name')
        self.tree = ttk.Treeview(mid, columns=cols, show='tree headings', selectmode='browse',
                                 displaycolumns=('name', 'plays', 'song', 'loop'))
        self.tree.heading('#0', text='Cue')
        self.tree.heading('name', text='Name in game')
        self.tree.column('name', width=200)
        self.tree.heading('plays', text='In the game')
        self.tree.heading('song', text='New song')
        self.tree.heading('loop', text='Loop (seconds)')
        self.tree.column('#0', width=150)
        self.tree.column('plays', width=170)
        self.tree.column('song', width=330)
        self.tree.column('loop', width=220)
        sb = ttk.Scrollbar(mid, orient='vertical', command=self.tree.yview)
        self.tree.configure(yscrollcommand=sb.set)
        self.tree.pack(side='left', fill='both', expand=True)
        sb.pack(side='left', fill='y')
        self.tree.bind('<Double-1>', lambda e: self.choose_song())

        btn = ttk.Frame(root, padding=6)
        btn.pack(fill='x')
        for text, cmd in (('Add new song...', self.add_song), ('Choose song...', self.choose_song), ('Set loop...', self.set_loop),
                          ('Use file loop', self.file_loop), ('Remove song', self.remove_song),
                          ('Rename...', self.rename), ('Hide / show', self.toggle_hidden),
                          ('Play loop seam', self.play_seam), ('Stop', self.stop)):
            ttk.Button(btn, text=text, command=cmd).pack(side='left', padx=2)
        self.b_build = ttk.Button(btn, text='Build bank', command=self.build)
        self.b_build.pack(side='right', padx=2)

        self.log = tk.Text(root, height=9, state='disabled', wrap='word')
        self.log.pack(fill='x', padx=6, pady=(0, 6))
        self.load_cues()
        root.after(100, self.poll)
        root.protocol('WM_DELETE_WINDOW', self.close)

    # ---------------------------------------------------------------- ui helpers
    def path_row(self, parent, row, label, var, cmd):
        ttk.Label(parent, text=label).grid(row=row, column=0, sticky='w', padx=(0, 6), pady=2)
        ttk.Entry(parent, textvariable=var).grid(row=row, column=1, sticky='ew', pady=2)
        ttk.Button(parent, text='Browse...', command=cmd).grid(row=row, column=2, padx=(6, 0), pady=2)

    def pick_file(self, var, types):
        p = filedialog.askopenfilename(filetypes=types + [('All files', '*.*')])
        if p:
            var.set(os.path.normpath(p))

    def pick_dir(self, var):
        p = filedialog.askdirectory()
        if p:
            var.set(os.path.normpath(p))

    def pick_xsb(self):
        self.pick_file(self.v_xsb, [('Sound bank', '*.xsb')])
        self.load_cues()

    def say(self, msg):
        self.log.configure(state='normal')
        self.log.insert('end', msg + '\n')
        self.log.see('end')
        self.log.configure(state='disabled')

    def poll(self):
        try:
            while True:
                kind, val = self.q.get_nowait()
                if kind == 'log':
                    self.say(val)
                elif kind == 'refresh':
                    self.refresh(val)
                elif kind == 'call':
                    val()
                elif kind == 'done':
                    self.busy = False
                    self.b_build.state(['!disabled'])
                elif kind == 'error':
                    self.say('ERROR: ' + val)
                    messagebox.showerror('DOA4 Music Studio', val)
        except queue.Empty:
            pass
        self.root.after(100, self.poll)

    def worker(self):
        while True:
            kind, path, arg = self.jobs.get()
            name = os.path.basename(path)
            try:
                if kind == 'probe':
                    if path not in self.cache:
                        self.cache[path] = info = dm.probe(path)
                        rate, n, ch, loop = info
                        self.q.put(('log', '%s: %d Hz, %d ch, %.1f s, loop %s' % (
                            name, rate, ch, n / rate,
                            '%.2f - %.2f s' % (loop[0] / rate, loop[1] / rate) if loop else 'none in the file')))
                    self.q.put(('refresh', arg))
                elif kind == 'pcm':
                    if not self.held or self.held[0] != path:
                        self.held = None  # free the old song before reading the next
                        got = dm.decode(path)
                        self.held = (path, got)
                        self.cache[path] = (got[0], len(got[1]), got[1].shape[1], got[2])
                    self.q.put(('call', arg))
            except MemoryError:
                self.held = None
                self.q.put(('error', '%s: not enough memory to read it' % name))
            except Exception as e:
                self.q.put(('error', '%s: %s' % (name, e)))
                if kind == 'probe':
                    self.q.put(('refresh', arg))

    def with_pcm(self, path, fn):
        """run fn(rate, pcm, loop) on the UI thread once the song is decoded (only one kept)"""
        os.environ['XMA2ENCODE'] = self.v_enc.get()
        self.jobs.put(('pcm', path, lambda: self.held and self.held[0] == path and fn(*self.held[1])))

    def work(self, fn, *args):
        def run():
            try:
                fn(*args)
            except Exception as e:  # shown in the window
                self.q.put(('error', str(e)))
            self.q.put(('done', None))
        threading.Thread(target=run, daemon=True).start()

    def selected(self):
        sel = self.tree.selection()
        if not sel:
            messagebox.showinfo('DOA4 Music Studio', 'Select a cue first.')
            return None
        return sel[0]

    # ---------------------------------------------------------------- cues
    def load_cues(self):
        self.tree.delete(*self.tree.get_children())
        try:
            self.xsb = dm.Xsb(self.v_xsb.get())
        except Exception as e:
            self.xsb = None
            self.say('Sound bank: %s' % e)
            return
        for name, (i, snd) in self.xsb.cues.items():
            c = self.xsb.clips(snd)
            plays = 'once' if c[0][0] is None else 'intro + loop x %d' % (len(c) - 1)
            self.tree.insert('', 'end', iid=name, text=name, values=(plays, '', ''))
            self.tree.set(name, 'name', self.shown_name(name))
        for cue in list(self.songs):
            if cue not in self.xsb.cues:
                self.tree.insert('', 'end', iid=cue, text=cue, values=('NEW: intro + loop x 10', '', ''))
            self.refresh(cue)
            self.analyse(cue)
        self.say('%d cues in %s' % (len(self.xsb.cues), os.path.basename(self.v_xsb.get())))

    def key(self, cue):
        return dm.bank_cue(cue, self.xsb.cues if self.xsb else ())

    def shown_name(self, cue):
        k = self.key(cue)
        if k in self.hidden:
            return '(hidden)'
        return self.names.get(k) or dm.GAME_TITLES.get(cue) or (k[3:] if k.startswith('zz_') else k)

    def save_names(self):
        self.save_settings()
        try:
            path = dm.write_names(self.v_out.get(), self.names, self.hidden)
            self.say('Names saved to %s (copy it next to bgm_stream.xsb in DOA4Mods)' % path)
        except OSError as e:
            self.say('Names not saved: %s' % e)

    def rename(self):
        cue = self.selected()
        if not cue:
            return
        k = self.key(cue)
        cur = self.names.get(k) or self.shown_name(cue)
        v = simpledialog.askstring('Name in game', 'Name the music page shows for %s\n(empty = the default name):' % cue,
                                   initialvalue='' if cur == '(hidden)' else cur, parent=self.root)
        if v is None:
            return
        v = v.strip()
        if v and v != dm.GAME_TITLES.get(cue):
            self.names[k] = v
        else:
            self.names.pop(k, None)
        self.refresh(cue)
        self.save_names()

    def toggle_hidden(self):
        cue = self.selected()
        if not cue:
            return
        k = self.key(cue)
        if k in self.hidden:
            self.hidden.discard(k)
        else:
            self.hidden.add(k)
        self.refresh(cue)
        self.save_names()

    def refresh(self, cue):
        if not self.tree.exists(cue):
            return
        self.tree.set(cue, 'name', self.shown_name(cue))
        s = self.songs.get(cue)
        if not s:
            self.tree.set(cue, 'song', '')
            self.tree.set(cue, 'loop', '')
            return
        self.tree.set(cue, 'song', os.path.basename(s['path']))
        got = self.cache.get(s['path'])
        if not got:
            self.tree.set(cue, 'loop', 'reading...')
            return
        rate, n, ch, found = got
        ls, le = s['loop'] or found or (0, n)
        how = 'set by hand' if s['loop'] else 'from the file' if found else 'whole song'
        self.tree.set(cue, 'loop', '%.2f - %.2f  (%s)' % (ls / rate, le / rate, how))

    def analyse(self, cue):
        path = self.songs[cue]['path']
        if path in self.cache:
            self.q.put(('refresh', cue))
            return
        os.environ['XMA2ENCODE'] = self.v_enc.get()
        self.jobs.put(('probe', path, cue))

    def choose_song(self):
        cue = self.selected()
        if not cue:
            return
        p = filedialog.askopenfilename(title='Song for %s' % cue, filetypes=SONG_TYPES)
        if not p:
            return
        self.songs[cue] = {'path': os.path.normpath(p), 'loop': None}
        self.refresh(cue)
        self.analyse(cue)

    def add_song(self):
        if not self.xsb:
            return
        name = simpledialog.askstring('Add new song', 'Name of the new song (cue), e.g. doa3_kasumi:', parent=self.root)
        if not name:
            return
        name = name.strip()
        if name in self.xsb.cues or name in self.songs or not name.isascii() or not name.replace('_', '').isalnum():
            messagebox.showerror('DOA4 Music Studio', 'Use a new name of letters, digits and _.')
            return
        p = filedialog.askopenfilename(title='Song for %s' % name, filetypes=SONG_TYPES)
        if not p:
            return
        self.songs[name] = {'path': os.path.normpath(p), 'loop': None}
        title = simpledialog.askstring('Name in game', 'Name the music page shows for this song:',
                                       initialvalue=os.path.splitext(os.path.basename(p))[0], parent=self.root)
        if title and title.strip():
            self.names[dm.bank_cue(name)] = title.strip()
        self.tree.insert('', 'end', iid=name, text=name, values=('NEW: intro + loop x 10', '', ''))
        self.tree.selection_set(name)
        self.tree.see(name)
        self.refresh(name)
        self.analyse(name)

    def remove_song(self):
        cue = self.selected()
        if cue and cue in self.songs:
            del self.songs[cue]
            if self.xsb and cue not in self.xsb.cues:
                self.tree.delete(cue)
            else:
                self.refresh(cue)

    def file_loop(self):
        cue = self.selected()
        if cue in self.songs:
            self.songs[cue]['loop'] = None
            self.refresh(cue)

    def set_loop(self):
        cue = self.selected()
        if not cue or cue not in self.songs:
            return
        got = self.cache.get(self.songs[cue]['path'])
        if not got:
            messagebox.showinfo('DOA4 Music Studio', 'The song is still being read.')
            return
        rate, n, ch, found = got
        ls, le = self.songs[cue]['loop'] or found or (0, n)
        win = tk.Toplevel(self.root)
        win.title('Loop of %s' % cue)
        win.transient(self.root)
        v1, v2 = tk.StringVar(value='%.3f' % (ls / rate)), tk.StringVar(value='%.3f' % (le / rate))
        ttk.Label(win, text='Loop start (s)').grid(row=0, column=0, padx=6, pady=4, sticky='w')
        ttk.Entry(win, textvariable=v1, width=12).grid(row=0, column=1, padx=6)
        ttk.Label(win, text='Loop end (s)').grid(row=1, column=0, padx=6, pady=4, sticky='w')
        ttk.Entry(win, textvariable=v2, width=12).grid(row=1, column=1, padx=6)
        ttk.Label(win, text='Song length %.3f s' % (n / rate)).grid(row=2, column=0, columnspan=2, padx=6)

        def ok():
            try:
                a, b = int(round(float(v1.get()) * rate)), int(round(float(v2.get()) * rate))
            except ValueError:
                return
            if not 0 <= a < b <= n:
                messagebox.showerror('DOA4 Music Studio', 'Start must be before end, both inside the song.', parent=win)
                return
            self.songs[cue]['loop'] = (a, b)
            self.refresh(cue)
            win.destroy()
        ttk.Button(win, text='OK', command=ok).grid(row=3, column=0, columnspan=2, pady=6)

    # ---------------------------------------------------------------- preview
    def play_seam(self):
        cue = self.selected()
        if not cue or cue not in self.songs:
            return
        self.say('%s: reading the song for the preview...' % cue)
        self.with_pcm(self.songs[cue]['path'], lambda rate, pcm, found: self._play_seam(cue, rate, pcm, found))

    def _play_seam(self, cue, rate, pcm, found):
        import numpy as np
        import winsound
        ls, le = self.songs[cue]['loop'] or found or (0, len(pcm))
        n = 6 * rate
        clip = np.concatenate([pcm[max(ls, le - n):le], pcm[ls:min(le, ls + n)]])
        path = os.path.join(tempfile.gettempdir(), 'doa4_music_seam.wav')
        with wave.open(path, 'wb') as w:
            w.setnchannels(pcm.shape[1])
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(clip.astype('<i2').tobytes())
        winsound.PlaySound(path, winsound.SND_FILENAME | winsound.SND_ASYNC)
        self.say('%s: playing the last 6 s before the loop end, then the loop start' % cue)

    def stop(self):
        import winsound
        winsound.PlaySound(None, 0)

    # ---------------------------------------------------------------- build
    def build(self):
        if self.busy:
            return
        if not self.songs:
            messagebox.showinfo('DOA4 Music Studio', 'Give at least one cue a song.')
            return
        if not os.path.exists(self.v_xwb.get()):
            messagebox.showinfo('DOA4 Music Studio', "Choose the game's bgm_stream.xwb (Sound folder of the disc).")
            return
        songs = [(cue, s['path'], s['loop']) for cue, s in self.songs.items()]
        self.held = None  # the build reads each song itself, one at a time
        self.busy = True
        self.b_build.state(['disabled'])
        self.save_names()
        os.environ['XMA2ENCODE'] = self.v_enc.get()
        log = lambda m: self.q.put(('log', m))
        self.work(dm.build_bank, self.v_xsb.get(), self.v_xwb.get(), self.v_out.get(), songs,
                  self.v_fmt.get() == 'XMA', log, None, self.v_vol.get())

    # ---------------------------------------------------------------- settings
    def load_settings(self):
        try:
            return json.load(open(SETTINGS, encoding='utf-8'))
        except (OSError, ValueError):
            return {}

    def save_settings(self):
        s = {'xsb': self.v_xsb.get(), 'xwb': self.v_xwb.get(), 'out': self.v_out.get(),
             'xma2encode': self.v_enc.get(), 'format': self.v_fmt.get(), 'volume': self.v_vol.get(),
             'names': self.names, 'hidden': sorted(self.hidden),
             'songs': {c: {'path': v['path'], 'loop': list(v['loop']) if v['loop'] else None} for c, v in self.songs.items()}}
        json.dump(s, open(SETTINGS, 'w', encoding='utf-8'), indent=1)

    def close(self):
        self.save_settings()
        self.root.destroy()


if __name__ == '__main__':
    r = tk.Tk()
    App(r)
    r.mainloop()
