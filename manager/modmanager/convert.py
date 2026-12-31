"""Converts the costumes of the older games in programs of their own, so that the window never has to wait for it."""
import json
import os
import queue
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


class Converter:
    """some helpers that have read the same discs or files"""

    def __init__(self, paths, count=None):
        self.paths, self.stopped, self.all = [str(p) for p in paths], False, []
        self.count = count or max(1, min(3, (os.cpu_count() or 2) // 2))
        self.free = queue.LifoQueue()
        for _ in range(self.count):
            self.free.put(None)         # a helper starts when it is needed

    def _start(self):
        p = subprocess.Popen([sys.executable, '-B', str(HERE / 'convert.py')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                             creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
        self.all.append(p)
        if self.stopped:
            p.kill()
        self._say(p, self.paths)
        return p

    @staticmethod
    def _say(p, x):
        p.stdin.write(json.dumps(x).encode() + b'\n')
        p.stdin.flush()

    def convert(self, c, folder, still=lambda: True):
        """-> ([(name, tpr path, cat path)], names of the costumes that are its hairstyles). None: not wanted any more"""
        p = self.free.get()
        try:
            if self.stopped or not still():
                return None
            p = p or self._start()
            self._say(p, dict(key=c.key, char=c.char, others=[x.name for x in c.others], folder=str(folder)))
            r = p.stdout.readline()
            if not r:
                p = None
                raise OSError('the converter stopped')
            r = json.loads(r)
        except OSError:
            p = None
            raise
        finally:
            self.free.put(p)
        if 'error' in r:
            raise ValueError(r['error'])
        return [(n, Path(a), Path(b)) for n, a, b in r['files']], r['others']

    def stop(self):
        self.stopped = True
        for p in self.all:
            if p.poll() is None:
                p.kill()
                p.wait()


def main():
    sys.path.insert(0, str(HERE))
    import olddisc
    have = None
    for line in sys.stdin.buffer:       # it ends when the mod manager does
        x = json.loads(line)
        if have is None:
            have = {c.key: c for c in olddisc.costumes(x)}
            by = {c.key: c for c in have.values()}
            for c in have.values():
                by.update({o.key: o for o in c.others})
            by.update({s.key: s for s in olddisc.stages(x)})
            continue
        try:
            c = by[tuple(x['key'])]
            if x['key'][0] == 'stage':
                r = dict(files=[(c.stem, *map(str, c.write(x['folder'])))], others=None)
                x['done'] = True
            else:
                c.char, c.others = x['char'], [by[c.game, n] for n in x['others']]
            files = []
            for i, (stem, tpr, cat) in enumerate([] if 'done' in x else c.files()):        # two costumes can have a hairstyle with the same name
                a, b = (Path(x['folder']) / ('%s_%d%s' % (c.stem, i, e)) for e in ('.tpr', '.cat'))
                a.write_bytes(tpr)
                b.write_bytes(cat)
                files.append((stem, str(a), str(b)))
            if 'done' not in x:
                r = dict(files=files, others=[o.name for o in c.others])
        except Exception as e:          # shown in the list
            r = dict(error=str(e) or type(e).__name__)
        sys.stdout.buffer.write(json.dumps(r).encode() + b'\n')
        sys.stdout.buffer.flush()


if __name__ == '__main__':
    main()
