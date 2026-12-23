"""GameBanana's 1-click links (doa4mm:https://gamebanana.com/mmdl/<file>,Mod,<mod>): the link type in Windows, and
the way from a click in the browser to the manager that is already open."""
import ctypes
import hashlib
import os
import re
import sys
import time
from pathlib import Path

SCHEME = 'doa4mm'
KEY = 'Software\\Classes\\' + SCHEME
AGE = 600      # seconds a link waits for the manager (the first start asks for the folders)


def parse(link):
    """(file number, mod number). Only these two numbers are used: what is downloaded is looked up on GameBanana"""
    m = re.fullmatch(SCHEME + r':(?://)?https?(?::|%3A)?//(?:www\.)?gamebanana\.com/(?:mmdl|dl)/(\d{1,10}),([A-Za-z]+),(\d{1,10})/?',
                     (link or '').strip().replace('%2C', ',').replace('%2c', ','), re.I | re.A)
    if not m or m.group(2).lower() != 'mod':
        raise ValueError('this 1-click link is not for a Dead or Alive 4 mod')
    return int(m.group(1)), int(m.group(3))


def cut(args):
    """a link comes from a web page: nothing after it is taken as an option of the program"""
    args = list(args)
    return args[:args.index('--link') + 2] if '--link' in args else args


# -- Windows
def command():
    exe = os.environ.get('DOA4MM_EXE')
    if exe:
        return '"%s" --link "%%1"' % exe
    py = Path(sys.executable).with_name('pythonw.exe')
    return '"%s" "%s" --link "%%1"' % (py if py.is_file() else sys.executable, Path(__file__).resolve().parents[1] / 'doa4_mod_manager.py')


def registered():
    """the command Windows starts for the links, None: not turned on"""
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, KEY + r'\shell\open\command') as k:
            return winreg.QueryValueEx(k, None)[0]
    except OSError:
        return None


def register():
    import winreg
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, KEY) as k:
        winreg.SetValueEx(k, None, 0, winreg.REG_SZ, 'URL:DOA4 Mod Manager')
        winreg.SetValueEx(k, 'URL Protocol', 0, winreg.REG_SZ, '')
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, KEY + r'\shell\open\command') as k:
        winreg.SetValueEx(k, None, 0, winreg.REG_SZ, command())


def unregister():
    import winreg
    for sub in (r'\shell\open\command', r'\shell\open', r'\shell', ''):
        try:
            winreg.DeleteKey(winreg.HKEY_CURRENT_USER, KEY + sub)
        except FileNotFoundError:
            pass


# -- one manager for all links
class Inbox:
    def __init__(self, folder):
        self.folder = Path(folder)
        name = 'DOA4ModManager_' + hashlib.md5(str(self.folder.resolve()).lower().encode()).hexdigest()
        k = ctypes.WinDLL('kernel32', use_last_error=True)
        k.CreateMutexW.restype = ctypes.c_void_p
        self.mutex = k.CreateMutexW(None, False, name)    # Windows drops it when the program ends
        self.first = ctypes.get_last_error() != 183       # ERROR_ALREADY_EXISTS

    def put(self, link):
        self.folder.mkdir(parents=True, exist_ok=True)
        p = self.folder / ('link_%d_%d.txt' % (time.time_ns(), os.getpid()))
        p.with_suffix('.tmp').write_text(link[:500], 'utf-8')
        p.with_suffix('.tmp').replace(p)
        ctypes.windll.user32.AllowSetForegroundWindow(-1)   # the open manager may come to the front

    def take(self):
        """the oldest link that waits, or None"""
        for p in sorted(self.folder.glob('link_*.txt')):
            try:
                old, text = time.time() - p.stat().st_mtime > AGE, p.read_text('utf-8')
                p.unlink()
            except (OSError, ValueError):
                continue
            if not old:
                return text
