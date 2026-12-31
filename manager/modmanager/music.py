"""The songs of the game (doa4_music.py), without a window: the Music tab of the mod manager. It keeps
its songs and names in doa4_music_gui.json, the file of the DOA4 Music Studio window, so both tools
show the same list."""
import json
import os
import sys
import tempfile
import wave
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
SONG_TYPES = [('Songs', '*.adx *.xma *.wav *.ogg *.mp3 *.flac *.at3 *.hca *.dsp *.brstm'), ('All files', '*.*')]


class Music:
    # what the game plays when nothing is chosen (its table at 821E4388; The Crash Club: the remixes, bgm_ -> rmx_)
    OWN = dict(zack='bgm_zac', tina='bgm_tin', jannlee='bgm_jan', ein='bgm_ein', hayabusa='bgm_ryu', kasumi='bgm_kas', genfu='bgm_gen', helena='bgm_hel',
               leon='bgm_leo', bass='bgm_bas', kokoro='bgm_hak', hayate='bgm_hyt', leifang='bgm_lei', ayane='bgm_aya', eliot='bgm_boy', lamariposa='bgm_lis',
               alpha152='bgm_alp', tengu='bgm_tng', spartan458='bgm_spa', bradwong='bgm_bra', christie='bgm_cri', hitomi='bgm_kor', bayman='bgm_bay',
               main_menu='bgm_select', demo='bgm_eat', training='bgm_sparring', gallery='bgm_ups', mods='bgm_shop')

    def __init__(self, game=None, file=None):
        import doa4_music as dm     # numpy is loaded with the tab, not with the window
        self.dm = dm
        self.file = Path(file) if file else Path(os.environ.get('DOA4MM_HOME') or TOOLS) / 'doa4_music_gui.json'
        try:
            self.conf = json.loads(self.file.read_text('utf-8'))
        except (OSError, ValueError):
            self.conf = {}
        c = self.conf
        for k in ('names', 'songs'):
            c.setdefault(k, {})
        c.setdefault('hidden', [])
        c.setdefault('format', 'PCM')
        c.setdefault('volume', 'match')
        if not c.get('xma2encode'):
            c['xma2encode'] = dm.find_xma2encode() or ''
        root = Path(game) if game else TOOLS.parents[1]
        for k in ('xsb', 'xwb'):
            if not (c.get(k) and Path(c[k]).is_file()):
                got = [d / ('bgm_stream.' + k) for d in (root / 'Sound', root / 'extracted' / 'Sound', root / 'dat' / 'Sound')]
                c[k] = next((str(p) for p in got if p.is_file()), c.get(k) or '')
        self.info = {}      # path -> (rate, samples, channels, loop in the file) or the error
        self.log = []
        self.load()

    def load(self):
        try:
            self.xsb, self.error = self.dm.Xsb(self.conf['xsb']), None
        except Exception as e:
            self.xsb, self.error = None, 'no bgm_stream.xsb: %s' % e
        self.once = {n for n, (i, snd) in self.xsb.cues.items() if self.xsb.clips(snd)[0][0] is None} if self.xsb else set()

    def save(self):
        tmp = self.file.with_suffix('.tmp')
        tmp.write_text(json.dumps(self.conf, indent=1), 'utf-8')
        tmp.replace(self.file)

    # -- the list
    def default(self, key):
        """the cue the game itself plays for a line of WHO PLAYS WHAT"""
        own = self.OWN.get(key.replace('_remix', ''))
        return 'rmx' + own[3:] if own and key.endswith('_remix') and own != 'bgm_spa' else own

    def cues(self):
        own = list(self.xsb.cues) if self.xsb else []
        return own + sorted(c for c in self.conf['songs'] if c not in own)

    def is_new(self, cue):
        return not self.xsb or cue not in self.xsb.cues

    def key(self, cue):
        """the cue's name in the finished bank"""
        return self.dm.bank_cue(cue, self.xsb.cues if self.xsb else ())

    def hidden(self, cue):
        return self.key(cue) in self.conf['hidden']

    def name(self, cue):
        k = self.key(cue)
        return self.conf['names'].get(k) or self.dm.GAME_TITLES.get(cue) or (k[3:] if k.startswith('zz_') else k)

    def choices(self):
        """[(cue in the bank, its name)] for a fighter, by name"""
        return sorted(((self.key(c), self.name(c)) for c in self.cues() if not self.hidden(c)), key=lambda x: x[1].lower())

    def title(self, cue):
        """the name of a song, also when the player hid it from the list (its name is then just a line)"""
        n = self.name(cue)
        return self.dm.GAME_TITLES.get(cue, cue) if n.strip('- ') == '' else n

    def cue(self, value):
        """the song a [bgm] line means"""
        return next((c for c in self.cues() if self.key(c) == value), value)

    def label(self, value):
        """what a [bgm] line's cue is called"""
        for c in self.cues():
            if self.key(c) == value:
                return self.name(c)
        return value

    def song(self, cue):
        return self.conf['songs'].get(cue)

    def loop(self, cue):
        """(start, end, length in seconds, where it is from), None while it is not read yet"""
        s = self.song(cue)
        got = s and self.info.get(s['path'])
        if not got or isinstance(got, str):
            return None
        rate, n, ch, found = got
        a, b = s.get('loop') or found or (0, n)
        return a / rate, b / rate, n / rate, 'set by hand' if s.get('loop') else 'from the file' if found else 'the whole song'

    def probe(self, path):
        os.environ['XMA2ENCODE'] = self.conf.get('xma2encode') or ''
        try:
            self.info[path] = self.dm.probe(path)
        except Exception as e:
            self.info[path] = str(e) or type(e).__name__

    # -- changes
    def set_song(self, cue, path):
        self.conf['songs'][cue] = {'path': os.path.normpath(path), 'loop': None}
        self.save()

    def add(self, name, path):
        name = name.strip()
        if name in self.cues() or not name.isascii() or not name.replace('_', '').isalnum() or len(name) > 40:
            raise ValueError('choose a name that is not used yet, with letters, numbers and _ only')
        self.set_song(name, path)
        return name

    def drop(self, cue):
        self.conf['songs'].pop(cue, None)
        self.save()

    def rename(self, cue, text):
        k = self.key(cue)
        if text and text != self.dm.GAME_TITLES.get(cue):
            self.conf['names'][k] = text
        else:
            self.conf['names'].pop(k, None)
        self.save()

    def hide(self, cue):
        k, h = self.key(cue), self.conf['hidden']
        h.remove(k) if k in h else h.append(k)
        h.sort()
        self.save()

    def set_loop(self, cue, text):
        s = self.song(cue)
        if not text:
            s['loop'] = None
        else:
            rate, n = self.info[s['path']][:2]
            p = [float(x) for x in text.replace(',', ' ').replace(' - ', ' ').split()]
            a, b = [int(round(x * rate)) for x in p]
            b = min(b, n) if b <= n + rate // 100 else b
            if not 0 <= a < b <= n:
                raise ValueError('the start must be before the end, and both must be inside the song (%.2f s long)' % (n / rate))
            s['loop'] = [a, b]
        self.save()

    def write_names(self, folder):
        self.dm.write_names(str(folder), self.conf['names'], set(self.conf['hidden']))

    # -- slow work (not in the window's thread)
    def sample(self, cue):
        """a .wav of the first two minutes of a song, the player's own or one of the game"""
        s = self.song(cue)
        os.environ['XMA2ENCODE'] = self.conf.get('xma2encode') or ''
        if s:
            rate, pcm, _ = self.dm.decode(s['path'])
        elif not self.xsb or not self.conf.get('xwb') or not Path(self.conf['xwb']).is_file():
            raise ValueError("bgm_stream.xsb and bgm_stream.xwb of the original game are missing: press FILES")
        elif not self.dm.find_xma2encode():
            raise ValueError("the game's own songs need the program xma2encode.exe: press FILES")
        else:
            rate, pcm = self.dm.game_song(self.xsb, self.conf['xwb'], cue, 120)
        return self.wav('doa4_music_song.wav', rate, pcm[:rate * 120])

    @staticmethod
    def wav(name, rate, pcm):
        path = os.path.join(tempfile.gettempdir(), name)
        Music.play(None)        # a file that plays cannot be written again
        with wave.open(path, 'wb') as w:
            w.setnchannels(pcm.shape[1])
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(pcm.astype('<i2').tobytes())
        return path

    def seam(self, cue):
        """a .wav of the 6 s before the loop's end and the 6 s after its start"""
        import numpy as np
        s = self.song(cue)
        os.environ['XMA2ENCODE'] = self.conf.get('xma2encode') or ''
        rate, pcm, found = self.dm.decode(s['path'])
        a, b = s.get('loop') or found or (0, len(pcm))
        clip = np.concatenate([pcm[max(a, b - 6 * rate):b], pcm[a:min(b, a + 6 * rate)]])
        return self.wav('doa4_music_seam.wav', rate, clip)

    @staticmethod
    def play(path):
        if sys.platform == 'win32':
            import winsound
            winsound.PlaySound(path, winsound.SND_FILENAME | winsound.SND_ASYNC if path else 0)

    def build(self, folder, say):
        """the new bank, made next to the mods folder's old one and then put in its place"""
        c, folder = self.conf, Path(folder)
        for k in ('xsb', 'xwb'):
            if not (c.get(k) and Path(c[k]).is_file()):
                raise ValueError("the file bgm_stream.%s of the original game is not chosen yet: press FILES" % k)
            if Path(c[k]).resolve().parent == folder.resolve():
                raise ValueError("bgm_stream.%s from your mods folder is chosen: choose the one of the original game" % k)
        gone = [s['path'] for s in c['songs'].values() if not Path(s['path']).is_file()]
        if gone:
            raise ValueError('the file %s was moved or deleted' % gone[0])
        os.environ['XMA2ENCODE'] = c.get('xma2encode') or ''
        songs = [(cue, s['path'], tuple(s['loop']) if s.get('loop') else None) for cue, s in c['songs'].items()]
        work = folder / '_music_new'
        work.mkdir(exist_ok=True)
        try:
            self.dm.build_bank(c['xsb'], c['xwb'], str(work), songs, c['format'] == 'XMA', say, None, c['volume'])
            for n in ('bgm_stream.xwb', 'bgm_stream.xsb'):
                (work / n).replace(folder / n)
        finally:
            for n in ('bgm_stream.xwb', 'bgm_stream.xsb'):
                (work / n).unlink(missing_ok=True)
            work.rmdir()
        self.write_names(folder)
