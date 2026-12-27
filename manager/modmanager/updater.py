"""New versions of the mod manager: the releases on GitHub, and the list of changes."""
import hashlib
import json
import os
import re
import time
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

VERSION = '1.29'
REPO = 'sheikproject/DOA4Mods'
API = 'https://api.github.com/repos/%s/releases/latest' % REPO
CHANGES = 'https://raw.githubusercontent.com/%s/main/CHANGELOG.md' % REPO
PAGE = 'https://github.com/%s/releases' % REPO
ZIP, EXE = 'DOA4ModManager.zip', 'DOA4ModManager.exe'
LIMIT = 200 << 20


def _open(url, timeout=20):
    ok = r'^https://(api\.github\.com|github\.com|([a-z0-9\-]+\.)*githubusercontent\.com)(:443)?/'
    if not re.search(ok, url):
        raise ValueError('the download link does not go to GitHub')
    r = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'}), timeout=timeout)
    if not re.search(ok, r.geturl()):
        r.close()
        raise ValueError('the download link does not go to GitHub')
    return r


def number(v):
    """'v1.8.6' as (1, 8, 6), () when it is no version"""
    m = re.fullmatch(r'v?(\d+)(?:\.(\d+))?(?:\.(\d+))?', (v or '').strip())
    return tuple(int(x or 0) for x in m.groups()) if m else ()


def check():
    """the newest release: its version, whether it is newer than this one, its file, the list of changes"""
    try:
        with _open(API) as r:
            d = json.load(r)
    except urllib.error.HTTPError as e:
        raise ValueError('GitHub is busy. Try again later' if e.code in (403, 429) else 'GitHub has no release to download' if e.code == 404 else 'GitHub has a problem (%d)' % e.code)
    except urllib.error.URLError:
        raise ValueError('GitHub could not be reached. Check your internet connection')
    f = next((a for a in d.get('assets') or [] if a.get('name') == ZIP), None)
    ver = (d.get('tag_name') or '').lstrip('v')
    try:
        with _open(CHANGES) as r:
            text = r.read(1 << 18).decode('utf-8', 'replace')
    except OSError:
        text = d.get('body') or ''
    new = bool(f) and number(ver) > number(VERSION)
    return dict(version=ver, new=new, text=text, file=f and dict(url=f['browser_download_url'], size=f['size'], digest=f.get('digest') or ''))


def lines(text):
    """(kind, text) for the window: 1 a version, 2 a point, 0 other text"""
    out = []
    for x in text.splitlines():
        x = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', x).replace('**', '').replace('`', '').strip()
        if x.startswith('##'):
            out.append((1, x.lstrip('# ')))
        elif x[:2] in ('- ', '* '):
            out.append((2, x[2:].strip()))
        elif x and not x.startswith('#'):
            out.append((0, x))
    return out


def download(f, folder, progress=lambda done, total: None, stop=lambda: False):
    """the release's .zip, compared with the SHA-256 GitHub gives for it"""
    if not re.fullmatch(r'sha256:[0-9a-f]{64}', f['digest']) or f['size'] > LIMIT:
        raise ValueError('GitHub does not say how to check this file')
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    to, h, done, last = folder / 'update.zip', hashlib.sha256(), 0, 0
    try:
        with _open(f['url'], 60) as r, open(to, 'wb') as out:
            while True:
                if stop():
                    raise ValueError('stopped')
                b = r.read(1 << 16)
                if not b:
                    break
                done += len(b)
                if done > f['size']:
                    break
                out.write(b)
                h.update(b)
                if time.time() - last > .1:
                    last = time.time()
                    progress(done, f['size'])
        if done != f['size'] or h.hexdigest() != f['digest'][7:]:
            raise ValueError('the download is damaged. Try again')
        return to
    except BaseException:
        to.unlink(missing_ok=True)
        raise


def put(archive, exe):
    """the new program in place of this one. Windows lets a running program be renamed: it is deleted at the next start"""
    exe = Path(exe)
    new, old = exe.with_name(exe.name + '.new'), exe.with_name(exe.name + '.old')
    try:
        with zipfile.ZipFile(archive) as z:
            b = z.read(EXE)
            if b[:2] != b'MZ' or b[-32:-24] != b'D4MMPACK':
                raise ValueError('the download has no working program in it')
            new.write_bytes(b)
            tool = exe.with_name('xma2encode.exe')      # the Music tab needs it next to the program
            if tool.name in z.namelist() and not tool.exists():
                tool.write_bytes(z.read(tool.name))
        old.unlink(missing_ok=True)
        os.rename(exe, old)
        try:
            os.rename(new, exe)
        except OSError:
            os.rename(old, exe)
            raise
    except PermissionError:
        raise ValueError('Windows does not let this program change files in its own folder. Move it to another folder, for example Documents')
    finally:
        new.unlink(missing_ok=True)


def clean(exe):
    """the version before the update"""
    old = Path(str(exe) + '.old')
    for _ in range(10):
        try:
            old.unlink(missing_ok=True)
            return
        except OSError:     # it is still closing
            time.sleep(1)
