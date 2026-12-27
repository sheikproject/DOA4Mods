"""doa4lr.ini editing. The same rules as the plugin's own editor (plugin/doa4mods/ini_edit.h):
comments, groups and lines it does not know stay exactly as they are."""
import re

import gamedata as G

OFF = ';off '   # a switched-off section: every line of it is a comment for the plugin

# the order of the file (the same as in ini_edit.h: IniHead, IniRank, IniOrder, IniPlace): a part for each
# character, in it these kinds, then stages and music
KIND = ('', 'New Costumes', 'Recolors / Upscales', 'Alpha Looks')
PARTS = [G.CHARS[c][0] if c in G.CHARS else '' for c in range(25)] + ['Other', 'Stages', 'Music']
OTHER, STAGES, MUSIC, FIRST = 25 * 4, 26 * 4, 27 * 4, 255
OLD_HEADS = {x.lower() for x in ('New Costumes', 'Normal Fighters with Alpha Shader', 'Material Editor Recolors', 'GameBanana Mods',
                                 'New Stages', 'Retextures Costumes', 'NPCs', 'Ryu')}


def head(line):
    """a comment line that is a heading: part * 4 + kind; -2 an older heading; -1 none"""
    s = line.strip(' \t\r\n')
    if not s.startswith(';'):
        return -1
    bar = s.startswith('; =====')
    s = s.lstrip('; \t=-').rstrip(' \t=-').lower()
    if not s:
        return -2 if bar else -1
    for n, name in enumerate(PARTS):
        name = name.lower()
        if name and s == name:
            return n * 4 if bar else -2 if n < 25 else -1
        for k in (1, 2, 3):
            if name and s == name + ' - ' + KIND[k].lower():
                return n * 4 + k
    return -2 if s in OLD_HEADS else -1


def headings(rank, part=True, kind=True):
    out = ['', '; ===== %s =====' % PARTS[rank >> 2]] if part else []
    return out + (['', '; %s - %s' % (PARTS[rank >> 2], KIND[rank & 3])] if kind and rank & 3 else [])


def rank_of(name, keys):
    """where a section belongs"""
    name, k = name.lower(), dict(keys)
    if name == 'options':
        return FIRST
    if name in ('bgm', 'song_names'):
        return MUSIC
    if 'stage' in k:
        return STAGES
    m = re.match(r'\d+', k.get('char', ''))
    char = int(m.group()) if m else -1
    if not 0 <= char < 25 or not PARTS[char]:
        return OTHER
    if any(x in k for x in ('alpha_tint', 'alpha_aura', 'alpha_refract')) or k.get('alpha_look') == '1':
        return char * 4 + 3
    model = k.get('model') or k.get('tpr', '')[:-4]   # cri01.tpr is an upscale too
    return char * 4 + (2 if model.lower() in G.DISC and model[:3].lower() != 'rtm' else 1)


class Section:
    """a [section]: lines first..last of the file (the last setting; what follows is spacing)"""

    def __init__(self, name, first, off, group):
        self.name, self.first, self.last, self.off, self.group = name, first, first, off, group
        self.keys = []   # (key, value, line number)

    def get(self, key, default=None):
        for k, v, _ in self.keys:
            if k == key:
                return v
        return default

    def all(self, key):
        return [v for k, v, _ in self.keys if k == key]


def _strip(line):
    return line.strip(' \t\r\n')


class Ini:
    def __init__(self, text=''):
        self.text = text

    @property
    def eol(self):
        return '\r\n' if '\r\n' in self.text or not self.text else '\n'

    def lines(self):
        return self.text.splitlines(True)

    read = None, ()      # the text the sections below are from

    def sections(self):
        text, out = self.read
        if text is not self.text:
            text = self.text
            out = self.parse()
            self.read = text, out
        return list(out)

    def parse(self):
        out, cur, group, blank = [], None, '', True
        for n, raw in enumerate(self.lines()):
            s = _strip(raw)
            off = s.startswith(OFF.strip() + ' ') or s == OFF.strip()
            if off:
                s = s[len(OFF.strip()):].strip()
            if not s:
                blank = True
                continue
            if s[0] == ';':
                if blank:
                    group, cur = s, None
                blank = False
                continue
            blank = False
            s = s.split(';')[0].strip()
            if s.startswith('['):
                cur = Section(s[1:].split(']')[0].strip()[:47], n, off, group)
                out.append(cur)
            elif cur and '=' in s and cur.off == off:
                k, v = s.split('=', 1)
                cur.keys.append((k.strip().lower(), v.strip(), n))
                cur.last = n
        return out

    def find(self, name, off=None):
        for s in self.sections():
            if s.name.lower() == name.lower() and (off is None or s.off == off):
                return s

    def free_name(self, want):
        base = re.sub(r'[^A-Za-z0-9_\-]+', '_', want.strip()).strip('_')[:40] or 'costume'
        taken = {s.name.lower() for s in self.sections()}
        if base.lower() not in taken:
            return base
        k = 2
        while ('%s_%d' % (base, k)).lower() in taken:
            k += 1
        return '%s_%d' % (base, k)

    # -- one value
    def set(self, section, key, value, alt=None):
        lines, s, eol = self.lines(), self.find(section), self.eol
        pre = ''
        if not s:
            if lines and not lines[-1].endswith('\n'):
                lines[-1] += eol
            lines += [eol, '[%s]%s' % (section, eol), '%s = %s%s' % (key, value, eol)]
            self.text = ''.join(lines)
            return
        if s.off:
            pre = OFF
        for k, v, n in s.keys:
            if k in (key, alt):
                m = re.match(r'^(.*?=[ \t]*)([^;\r\n]*?)([ \t]*)(;[^\r\n]*)?(\r?\n)?$', lines[n][len(pre):], re.S)
                tail = ('  ' + m.group(4)) if m.group(4) else ''
                head = m.group(1) if k == key else re.sub(re.escape(k), key, m.group(1), 1, re.I)
                lines[n] = pre + head + value + tail + (m.group(5) or '')
                break
        else:
            if not lines[s.last].endswith('\n'):
                lines[s.last] += eol
            lines.insert(s.last + 1, '%s%s = %s%s' % (pre, key, value, eol))
        self.text = ''.join(lines)

    def set_lines(self, section, key, values):
        """every `key = ...` line of the section replaced by these"""
        s = self.find(section)
        if not s:
            raise KeyError(section)
        pre, lines, eol = OFF if s.off else '', self.lines(), self.eol
        drop = {n for k, _, n in s.keys if k == key}
        last = max([s.first] + [n for k, _, n in s.keys if k != key])
        if not lines[s.last].endswith('\n'):
            lines[s.last] += eol
        new = ['%s%s = %s%s' % (pre, key, v, eol) for v in values]
        self.text = ''.join([x for n, x in enumerate(lines[:last + 1]) if n not in drop] + new +
                            [x for n, x in enumerate(lines) if n > last and n not in drop])

    # -- whole sections
    def block(self, name):
        s = self.find(name)
        return [x for x in self.lines()[s.first:s.last + 1]]

    def enable(self, name, on):
        s = self.find(name)
        if not s or s.off != on:
            return
        lines = self.lines()
        for n in range(s.first, s.last + 1):
            if on and lines[n].lstrip().startswith(OFF.strip()):
                lines[n] = lines[n].lstrip()[len(OFF):] if lines[n].lstrip().startswith(OFF) else lines[n].lstrip()[4:]
            elif not on:
                lines[n] = OFF + lines[n]
        self.text = ''.join(lines)

    def rename(self, name, want):
        s = self.find(name)
        if want.strip().lower() == name.lower():
            new = re.sub(r'[^A-Za-z0-9_\-]+', '_', want.strip())[:47]
        else:
            new = self.free_name(want)
        lines = self.lines()
        lines[s.first] = re.sub(r'\[[^\]]*\]', lambda m: '[%s]' % new, lines[s.first], 1)
        self.text = ''.join(lines)
        return new

    def remove(self, name):
        s, lines = self.find(name), self.lines()
        a, b = s.first, s.last + 1
        if b < len(lines) and not _strip(lines[b]):   # one of the blank lines around it
            b += 1
        self.text = ''.join(lines[:a] + lines[b:])

    def move(self, name):
        """a section whose char was changed goes to the part of that character, with the comments right above it"""
        s, lines, eol = self.find(name), self.lines(), self.eol
        a = s.first
        while a and _strip(lines[a - 1]).startswith(';') and not lines[a - 1].startswith(OFF) and head(lines[a - 1]) == -1:
            a -= 1
        block = [x if x.endswith('\n') else x + eol for x in lines[a:s.last + 1]]
        self.remove(name)
        if a < s.first:
            lines = self.lines()
            self.text = ''.join(lines[:a] + lines[s.first:])
        self.place([eol] + block, rank_of(name, [(k, v) for k, v, _ in s.keys]))

    def swap(self, name, other):
        """two sections trade places (their order in the file is their order in the game)"""
        a, b = sorted((self.find(name), self.find(other)), key=lambda s: s.first)
        x = self.lines()
        if not x[b.last].endswith('\n'):
            x[b.last] += self.eol
        self.text = ''.join(x[:a.first] + x[b.first:b.last + 1] + x[a.last + 1:b.first] + x[a.first:a.last + 1] + x[b.last + 1:])

    def add(self, name, keys):
        """a new section, to its character and kind; returns its name"""
        eol, name = self.eol, self.free_name(name)
        block = [eol, '[%s]%s' % (name, eol)] + ['%s = %s%s' % (k, v, eol) for k, v in keys]
        self.place(block, rank_of(name, keys))
        return name

    def place(self, block, rank):
        """a file without the parts gets them"""
        eol, lines = self.eol, self.lines()
        if lines and not lines[-1].endswith('\n'):
            lines[-1] += eol
        heads = [(n, head(x)) for n, x in enumerate(lines)]
        heads = [(n, h) for n, h in heads if h >= 0]
        if not heads or rank == FIRST:
            self.text = ''.join(lines + block)
            self.order()
            return
        at = next((n for n, h in heads if h > rank), len(lines))
        while at and not _strip(lines[at - 1]):
            at -= 1
        have = {h for _, h in heads}
        new = headings(rank, rank & ~3 not in have, rank not in have)
        new = [x + eol for x in new] + block
        if not at:   # the blank line goes under it
            new = new[1:] + [eol]
        self.text = ''.join(lines[:at] + new + lines[at:])

    @property
    def ordered(self):
        return not self.sections() or any(head(x) >= 0 for x in self.lines())

    def order(self):
        """the whole file by character and kind; the order inside a kind and all other comments stay"""
        eol, lines = self.eol, self.lines()
        secs = []          # [first comment line, header line, end, off]
        broken, note = False, None
        for n, raw in enumerate(lines):
            s = _strip(raw)
            off = s.startswith(OFF)
            if off:
                s = s[len(OFF):].strip()
            if s.startswith('['):
                secs.append([secs[-1][2] if secs else 0, n, n + 1, off])
                broken, note = False, None
            elif not secs:
                continue
            elif s and s[0] != ';' and (not off or secs[-1][3]):
                secs[-1][2], broken, note = n + 1, False, None
            elif s and not broken and head(raw) == -1:
                note = n + 1
            else:
                if note:
                    secs[-1][2] = note
                broken, note = True, None
        if note:
            secs[-1][2] = note

        def notes(a, b):
            return [x.rstrip('\r\n') + eol for x in lines[a:b] if _strip(x) and head(x) == -1]
        out = [x for x in lines[:secs[0][1] if secs else len(lines)] if head(x) == -1]
        top = ''.join(out).rstrip(' \t\r\n')
        out = [top + eol] if top else []
        ranks = []
        for c, s, e, off in secs:
            keys = []
            for x in lines[s:e]:
                x = _strip(x)
                x = (x[len(OFF):] if x.startswith(OFF) else x).split(';')[0].strip()
                if x.startswith('['):
                    name = x[1:].split(']')[0]
                elif '=' in x:
                    k, v = x.split('=', 1)
                    keys.append((k.strip().lower(), v.strip()))
            ranks.append(rank_of(name, keys))
        last = None
        for i in sorted(range(len(secs)), key=lambda i: (ranks[i] != FIRST, ranks[i])):
            (c, s, e, _), r = secs[i], ranks[i]
            if r != FIRST and r != last:
                new = headings(r, last is None or last >> 2 != r >> 2)
                out += [x + eol for x in (new if out else new[1:])]
                last = r
            out += [eol] if out else []
            said = notes(c, s) if i else []
            out += said + ([eol] if said and r == FIRST else [])   # (the next time they are the top of the file)
            out += [x for x in lines[s:e] if head(x) < 0]
            if not out[-1].endswith('\n'):
                out[-1] += eol
        tail = notes(secs[-1][2], len(lines)) if secs else []
        self.text = ''.join(out + ([eol] if tail else []) + tail)

    def copy(self, source, want, drop, keys):
        """a new section like `source` without the keys in `drop`, plus `keys`"""
        s = self.find(source)
        old = [(k, v) for k, v, _ in s.keys if k not in drop]
        return self.add(want, old + keys)


def parse_floats(text, lo, hi):
    p = [x for x in re.split(r'[ \t,]+', text.strip()) if x]
    v = [float(x) for x in p]
    if not lo <= len(v) <= hi:
        raise ValueError
    return v
