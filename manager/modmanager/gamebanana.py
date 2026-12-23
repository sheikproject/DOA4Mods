"""GameBanana's public API: the Dead or Alive 4 section."""
import hashlib
import html
import json
import re
import time
import urllib.request
from pathlib import Path

GAME = 26510
PAGE = 'https://gamebanana.com/games/%d' % GAME
API = 'https://gamebanana.com/apiv11/'
AGENT = {'User-Agent': 'Mozilla/5.0'}


def _open(url, timeout=20):
    if not url.startswith('https://'):
        raise ValueError('the download link is not secure')
    r = urllib.request.urlopen(urllib.request.Request(url, headers=AGENT), timeout=timeout)
    if not re.search(r'^https://([a-z0-9\-]+\.)*gamebanana\.com(:443)?/', r.geturl(), re.I):
        r.close()
        raise ValueError('the download link does not go to GameBanana')
    return r


def get(path):
    # copies of the answer that are kept on the way are not wanted: a new address each time
    path += '%s_t=%d' % ('&' if '?' in path else '?', time.time_ns() // 10 ** 6)
    for last in (False, True):      # the site sometimes drops a connection: one more try
        try:
            with _open(API + path) as r:
                return json.load(r)
        except OSError:
            if last:
                raise
            time.sleep(1)


def clean(text):
    text = re.sub(r'<br\s*/?>|</p>|</li>|</h\d>', '\n', text or '')
    text = html.unescape(re.sub(r'<[^>]+>', '', text)).replace('\xa0', ' ')
    return re.sub(r'\s*\n\s*', '\n', text).strip()


def _picture(media):
    for im in (media or {}).get('_aImages') or []:
        f = im.get('_sFile530') or im.get('_sFile220') or im.get('_sFile')
        if f:
            return im['_sBaseUrl'].rstrip('/') + '/' + f


def mods():
    """every mod of the game, newest first. The site keeps an old list for some page sizes (its count of the mods
    is right): with mods missing, other sizes are asked too"""
    best = []
    for size in (50, 30, 25, 40, 20):
        out, count = _mods(size)
        if len(out) > len(best):
            best = out
        if len(best) >= count:
            break
    return best


def _mods(size):
    out, count = [], 0
    for page in range(1, 20):
        d = get('Mod/Index?_nPerpage=%d&_nPage=%d&_aFilters%%5BGeneric_Game%%5D=%d' % (size, page, GAME))
        count = d['_aMetadata'].get('_nRecordCount') or 0
        for r in d['_aRecords']:
            out.append(dict(id=r['_idRow'], name=r['_sName'], author=(r.get('_aSubmitter') or {}).get('_sName', ''),
                            likes=r.get('_nLikeCount', 0), views=r.get('_nViewCount', 0), version=r.get('_sVersion', ''),
                            added=r.get('_tsDateAdded', 0), updated=r.get('_tsDateUpdated') or r.get('_tsDateModified', 0),
                            url=r.get('_sProfileUrl') or 'https://gamebanana.com/mods/%d' % r['_idRow'],
                            category=(r.get('_aRootCategory') or {}).get('_sName', ''), picture=_picture(r.get('_aPreviewMedia'))))
        if d['_aMetadata'].get('_bIsComplete') or not d['_aRecords']:
            break
    return out, count


def details(mod_id, d=None):
    d = d or get('Mod/%d/ProfilePage' % mod_id)
    files = [dict(id=f['_idRow'], name=f['_sFile'], size=f['_nFilesize'], url=f['_sDownloadUrl'], md5=f.get('_sMd5Checksum', ''),
                  note=clean(f.get('_sDescription', '')), downloads=f.get('_nDownloadCount', 0),
                  bad=f.get('_sAnalysisResult') not in ('ok', 'clean', '', None), added=f.get('_tsDateAdded', 0))
             for f in d.get('_aFiles') or []]
    return dict(text=clean(d.get('_sText')), summary=clean(d.get('_sDescription')), downloads=d.get('_nDownloadCount', 0), files=files)


def linked(file_id, mod_id):
    """(mod, file) of a 1-click link, looked up on GameBanana"""
    d = get('Mod/%d/ProfilePage' % mod_id)
    if (d.get('_aGame') or {}).get('_idRow') != GAME:
        raise ValueError('this mod is not for Dead or Alive 4')
    f = next((f for f in details(mod_id, d)['files'] if f['id'] == file_id), None)
    if not f:
        raise ValueError('this file is not on the mod page any more')
    if f['bad']:
        raise ValueError('GameBanana says this file is unsafe')
    return dict(id=mod_id, name=d['_sName'], author=(d.get('_aSubmitter') or {}).get('_sName', ''),
                url='https://gamebanana.com/mods/%d' % mod_id), f


def picture(url, cache):
    cache = Path(cache)
    p = cache / re.sub(r'[^A-Za-z0-9.]+', '_', url.split('//')[-1])[-100:]
    if not p.is_file():
        cache.mkdir(parents=True, exist_ok=True)
        with _open(url) as r:
            p.write_bytes(r.read(8 << 20))
    return p


def download(f, folder, progress=lambda done, total: None, stop=lambda: False):
    """one file of a mod, checked against GameBanana's md5"""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    to = folder / ('%d_%s' % (f['id'], re.sub(r'[^A-Za-z0-9._\-]+', '_', f['name'])))
    h, done, last = hashlib.md5(), 0, 0
    tmp = to.with_name(to.name + '.part')
    try:
        with _open(f['url'], 60) as r, open(tmp, 'wb') as out:
            while True:
                if stop():
                    raise ValueError('stopped')
                b = r.read(1 << 16)
                if not b:
                    break
                out.write(b)
                h.update(b)
                done += len(b)
                if time.time() - last > .1:
                    last = time.time()
                    progress(done, f['size'])
        if f['md5'] and h.hexdigest() != f['md5']:
            raise ValueError('the download is damaged, try again')
        tmp.replace(to)
    finally:
        tmp.unlink(missing_ok=True)
    return to
