"""Starts the mod manager inside DOA4ModManager.exe (launcher.c). Settings, downloads and the log are in
%LOCALAPPDATA%\\DOA4ModManager. With --check FILE it tests itself and writes what it found."""
import os
import re
import shutil
import sys
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
HOME = Path(os.environ.get('DOA4MM_HOME') or HERE.parent)
sys.path[:0] = [str(HERE), str(HERE / 'modmanager')]


def old_versions():
    for d in HOME.iterdir():
        if d.is_dir() and re.fullmatch(r'[0-9a-f]{16}(\.old)?', d.name) and d != HERE.parent:
            try:   # one that still runs cannot be renamed
                if d.suffix != '.old':
                    d = d.rename(d.with_name(d.name + '.old'))
                shutil.rmtree(d, ignore_errors=True)
            except OSError:
                pass


def check(out, model):
    """every part once: its modules, the window library, https, the preview with a model"""
    import time
    lines = ['python %s at %s' % (sys.version.split()[0], sys.prefix), 'outside paths: %s' % [
        p for p in sys.path if not str(Path(p)).lower().startswith(str(HERE.parent).lower())]]
    import ssl
    import app, doa4_music, music_tab  # noqa: F401,E401
    ctx = ssl.create_default_context()
    lines.append('modules ok, %d certificates' % len(ctx.get_ca_certs()))
    import tkinter
    root = tkinter.Tk()
    root.withdraw()
    lines.append('tk %s' % root.tk.call('info', 'patchlevel'))
    root.destroy()
    from preview import Preview
    p = Preview(HERE / 'modmanager' / 'doa4pc.exe')
    ok = False
    if model:
        p.load(*model)
        end = time.time() + 25
        while time.time() < end and p.state() == 'loading':
            time.sleep(0.1)
        im = None
        while time.time() < end and im is None and p.state() == 'shown':
            time.sleep(0.3)
            im = p.frame()
        lines.append('preview: %s' % p.state())
        if im:
            # the first pictures can be empty: the model must be in it (lighter than the background)
            while time.time() < end and max(e[1] for e in im.getextrema()) < 90:
                time.sleep(0.2)
                im = p.frame() or im
            time.sleep(1)
            im = p.frame() or im
            im.save(out + '.png')
            ok = max(e[1] for e in im.getextrema()) >= 90
        p.stop()
    lines.append('ALL OK' if ok or not model else 'PREVIEW FAILED')
    Path(out).write_text('\n'.join(lines), 'utf-8')


def main():
    if len(sys.argv) > 2 and sys.argv[1] == '--check':
        return check(sys.argv[2], sys.argv[3:7])
    if '--link' not in sys.argv:
        old_versions()
    from app import main as run
    run(['--settings', str(HOME / 'doa4_mod_manager.json')] + sys.argv[1:])


if __name__ == '__main__':
    try:
        main()
    except SystemExit:
        raise
    except BaseException:
        text = traceback.format_exc()
        try:
            (HOME / 'error.txt').write_text(text, 'utf-8')
        except OSError:
            pass
        if not os.environ.get('DOA4MM_QUIET'):
            import ctypes
            ctypes.windll.user32.MessageBoxW(None, 'The mod manager stopped:\n\n%s\nThis text is also in %s' % (
                text[-900:], HOME / 'error.txt'), 'DOA4 Mod Manager', 0x10)
        sys.exit(1)
