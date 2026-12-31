"""Builds DOA4ModManager.exe, one file with everything (this PC's Python 3 with tkinter, Pillow and numpy, the
mod manager, doa4pc.exe for the preview), and DOA4ModManager.zip with it. Nothing is downloaded.

    python manager/build_exe.py       (Windows, Visual Studio; doa4pc.exe must be in manager/modmanager)
"""
import ctypes
import os
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
OUT = ROOT / 'build' / 'manager'
PY = Path(sys.base_prefix)
SKIP_DIRS = {'__pycache__', 'test', 'tests', 'idlelib', 'ensurepip', 'turtledemo', 'site-packages', 'lib2to3', 'venv',
             'demos', 'tzdata', 'msgs', 'pydoc_data', '_pyrepl', 'f2py', 'include', 'images'}
SKIP_DLLS = ('_test', '_ctypes_test', 'sqlite3', '_sqlite3', 'xxlimited')


def files():
    """(path in the package, file or bytes)"""
    for n in ('python3.dll', 'python%d%d.dll' % sys.version_info[:2], 'pythonw.exe', 'vcruntime140.dll', 'vcruntime140_1.dll', 'LICENSE.txt'):
        yield 'python/' + n, PY / n
    # only the folders in here are looked in: a Python or its settings on the PC do not matter
    yield 'python/python%d%d._pth' % sys.version_info[:2], b'Lib\r\nDLLs\r\nLib\\site-packages\r\n'
    for p in sorted((PY / 'DLLs').iterdir()):
        if p.suffix.lower() in ('.dll', '.pyd') and not p.name.startswith(SKIP_DLLS):
            yield 'python/DLLs/' + p.name, p
    import numpy
    import PIL
    site = Path(PIL.__file__).parents[1]
    roots = [(PY / 'Lib', 'python/Lib', ('.py',)), (PY / 'tcl', 'python/tcl', None)]
    for mod in (PIL, numpy):
        d = Path(mod.__file__).parent
        roots.append((d, 'python/Lib/site-packages/' + d.name, ('.py', '.pyd', '.dll')))
        if (site / (d.name + '.libs')).is_dir():
            roots.append((site / (d.name + '.libs'), 'python/Lib/site-packages/' + d.name + '.libs', None))
        for i in site.glob(('pillow' if mod is PIL else 'numpy') + '-*.dist-info'):   # their licences
            roots.append((i, 'python/licenses/' + d.name, None))
    for root, to, want in roots:
        for d, dirs, names in os.walk(root):
            dirs[:] = sorted(x for x in dirs if x.lower() not in SKIP_DIRS or (x == 'tests' and False))
            for n in sorted(names):
                if (want is None or n.lower().endswith(want)) and not n.lower().endswith(('.lib', '.sh')):
                    yield to + '/' + (Path(d) / n).relative_to(root).as_posix(), Path(d) / n
    yield 'app/start.py', TOOLS / 'exe' / 'start.py'
    yield 'app/doa4_music.py', TOOLS / 'doa4_music.py'
    for p in sorted((TOOLS / 'modmanager').glob('*.py')):
        if not p.name.startswith('test_'):
            yield 'app/modmanager/' + p.name, p
    yield 'app/modmanager/doa4pc.exe', TOOLS / 'modmanager' / 'doa4pc.exe'
    for n in ('winmm.dll', 'doa4mods.bin'):         # doa4mods for the PC Recomp (tools/make_recomp.py)
        yield 'app/modmanager/recomp/' + n, TOOLS / 'modmanager' / 'recomp' / n


def pack(data):
    cab = ctypes.WinDLL('cabinet', use_last_error=True)
    h, n = ctypes.c_void_p(), ctypes.c_size_t()
    if not cab.CreateCompressor(5, None, ctypes.byref(h)):   # 5: LZMS
        raise ctypes.WinError(ctypes.get_last_error())
    out = ctypes.create_string_buffer(len(data) + 4096)
    if not cab.Compress(h, data, ctypes.c_size_t(len(data)), out, ctypes.c_size_t(len(out)), ctypes.byref(n)):
        raise ctypes.WinError(ctypes.get_last_error())
    cab.CloseCompressor(h)
    return out.raw[:n.value]


def compile_c(cmd, name):
    vs = subprocess.run([r'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe', '-latest', '-property',
                         'installationPath'], capture_output=True, text=True).stdout.strip()
    bat = OUT / (name + '.bat')
    bat.write_text('@call "%s\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n%s' % (vs, cmd), 'mbcs')
    r = subprocess.run(['cmd', '/c', str(bat)], cwd=OUT, capture_output=True, text=True, errors='replace')
    if r.returncode:
        raise SystemExit(r.stdout + r.stderr)


def fnv(b):
    """the launcher's checksum. In C: Python needs over a minute for it"""
    (OUT / 'sum.c').write_text('__declspec(dllexport) unsigned __int64 fnv(const unsigned char *b, unsigned __int64 n)\n'
                               '{\n    unsigned __int64 h = 14695981039346656037ull, i;\n'
                               '    for (i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;\n    return h;\n}\n')
    compile_c('@cl /nologo /O2 /LD sum.c /Fe:sum.dll\n', 'sum')
    f = ctypes.CDLL(str(OUT / 'sum.dll')).fnv
    f.argtypes, f.restype = [ctypes.c_char_p, ctypes.c_uint64], ctypes.c_uint64
    return f(b, len(b))


def launcher():
    src, icon = TOOLS / 'exe' / 'launcher.c', TOOLS / 'exe' / 'icon.ico'
    rc = res = ''
    if icon.is_file():      # the picture of the .exe (it is not in the source code: without it, no picture)
        (OUT / 'icon.rc').write_text('1 ICON "%s"\n' % icon.as_posix(), 'mbcs')
        rc, res = '@rc /nologo /fo icon.res icon.rc || exit /b 1\n', 'icon.res'
    compile_c(rc + '@cl /nologo /W3 /O2 /MT "%s" /Fo:launcher.obj /Fe:launcher.exe %s '
              'user32.lib gdi32.lib cabinet.lib /link /SUBSYSTEM:WINDOWS\n' % (src, res), 'cc')
    return (OUT / 'launcher.exe').read_bytes()


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    exe = launcher()
    table, body, n = [], [], 0
    for name, f in files():
        b = f if isinstance(f, bytes) else f.read_bytes()
        s = name.replace('/', '\\').encode()
        table.append(struct.pack('<IH', len(b), len(s)) + s)
        body.append(b)
        n += 1
    lst = struct.pack('<I', n) + b''.join(table)
    plain = struct.pack('<I', len(lst)) + lst + b''.join(body)
    del body
    print('%d files, %.1f MB' % (n, len(plain) / 1e6), flush=True)
    packed = pack(plain)
    out = OUT / 'DOA4ModManager.exe'
    out.write_bytes(exe + packed + struct.pack('<8s3Q', b'D4MMPACK', len(packed), len(plain), fnv(packed)))
    print('%s: %.1f MB' % (out, out.stat().st_size / 1e6))
    tmp = OUT / 'DOA4ModManager.zip'
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED) as f:
        f.write(out, 'DOA4ModManager.exe')
        f.write(ROOT / 'docs' / 'manager.txt', 'README.txt')
    print(tmp)


if __name__ == '__main__':
    main()
