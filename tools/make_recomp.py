"""The plugin's build for the PC Recomp (bridge.c says how it works).
    python tools/make_recomp.py <doa4mods.xex> <out folder>      doa4mods.bin and winmm.dll
    python tools/make_recomp.py check <dead_or_alive_4.exe>      can the starts of its functions be moved (needs capstone)"""
import os, struct, subprocess, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
KIT = Path('E:/Xbox360 Isos/Dance Dance Revolution (USA)/Dance Dance Revolution (USA)/plugin')
XDK, XEXTOOL = Path(os.environ.get('DOA4_XDK') or KIT / 'xdk/XDK'), Path(os.environ.get('DOA4_XEXTOOL') or KIT / 'tools/xextool.exe')
VS = os.environ.get('DOA4_VCVARS') or 'C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Auxiliary/Build/vcvars64.bat'
SRC = next(d for d in (ROOT / 'plugin/recomp', ROOT / 'src/recomp') if d.is_dir())
# what the plugin asks the console for besides functions: where the game keeps its own copy (default.xex Rev 1)
GAME = {'KeTimeStampBundle': 0x820006D4, 'ExThreadObjectType': 0x82000650, 'KeDebugMonitorData': 0x8200063C, 'XexExecutableModuleHandle': 0x820006AC}

def library(p):
    """{(module, number): name} of an import library"""
    d, o, r = p.read_bytes(), 8, {}
    while o + 60 <= len(d):
        n = int(d[o + 48:o + 58]); q = d[o + 60:o + 60 + n]; o += 60 + n + (n & 1)
        if q[:4] == b'\0\0\xff\xff' and len(q) > 20:
            s = q[20:].split(b'\0'); r[s[1].decode().split('@')[0], struct.unpack_from('<H', q, 16)[0]] = s[0].decode()
    return r

def compile_c(src, out, *more, cwd=ROOT):
    with tempfile.TemporaryDirectory() as t:
        bat = Path(t) / 'b.bat'; bat.write_text('@call "%s" >nul\n@cl /nologo %s /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /I"%s" /I"%s" "%s" /Fo"%s\\\\" /Fe"%s" %s\n' % (VS, os.environ.get('BRIDGE', ''), *((ROOT / 'include', ROOT / 'src') if (ROOT / 'src/ppc').is_dir() else (SRC, SRC)), src, t, out, ' '.join(more)), 'mbcs')
        r = subprocess.run(['cmd', '/c', str(bat)], capture_output=True, cwd=t); text = r.stdout.decode('mbcs', 'replace')
        if r.returncode: sys.exit(text)
        print('\n'.join(l for l in text.splitlines() if 'warning' in l))

def make(xex, out):
    out = Path(out).resolve(); out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as t:
        pe = Path(t) / 'm.pe'; subprocess.run([str(XEXTOOL), '-b', str(pe), str(xex)], capture_output=True, check=True); b = pe.read_bytes()
    o = struct.unpack_from('<I', b, 60)[0]; n, opt = struct.unpack_from('<H', b, o + 6)[0], o + 24; entry, size = struct.unpack_from('<I', b, opt + 16)[0], struct.unpack_from('<I', b, opt + 56)[0]
    img, sec = bytearray(b.ljust((size + 0xFFFF) & ~0xFFFF, b'\0')), {}      # xextool gives it as it is in the memory
    for i in range(n):
        s = opt + struct.unpack_from('<H', b, o + 20)[0] + 40 * i; vs, va = struct.unpack_from('<2I', b, s + 8); sec[b[s:s + 8].strip(b'\0').decode()] = (va, vs)
    text, end = sec['.text'][0], sum(sec['.text']); base = struct.unpack_from('>I', img, sec['.pdata'][0])[0] & 0xFFFF0000; base -= text & 0xFFFF0000
    names = {}
    for f in ('xboxkrnl.lib', 'xapilib.lib'): names.update(library(XDK / 'lib/xbox' / f))
    mods, thunks, words = ('xam.xex', 'xboxkrnl.exe'), [], []
    for a in range(text, (end + 0xFFF) & ~0xFFF, 4):
        w = struct.unpack_from('>4I', img, a) if a + 16 <= len(img) else (0,) * 4
        if w[2:] == (0x7D6903A6, 0x4E800420) and w[0] >> 24 == 1 and w[1] >> 24 == 2: thunks.append((base + a, w[0] & 0xFFFFFF, names[mods[w[0] >> 16 & 255], w[0] & 0xFFFF]))
    at = {k: a for a, k, _ in thunks}; a = sec['.rdata'][0]
    while (w := struct.unpack_from('>I', img, a)[0]) >> 16 in (0, 1):
        if w: words.append((base + a, at[w] if w in at else GAME.get(names[mods[w >> 16], w & 0xFFFF], 0)))
        a += 4
    assert len(words) >= len(thunks) > 40, (len(words), len(thunks))
    with open(out / 'doa4mods.bin', 'wb') as f:
        f.write(struct.pack('<4s7I', b'D4RC', base, len(img), base + entry, base + text, base + ((end + 0xFFF) & ~0xFFF), len(thunks), len(words)))
        for a, _, k in thunks: f.write(struct.pack('<I44s', a, k.encode()))
        for w in words: f.write(struct.pack('<2I', *w))
        f.write(img)
    compile_c(SRC / 'bridge.c', out / 'winmm.dll', '/link /DLL /DEF:"%s"' % (SRC / 'winmm.def'))
    for f in ('winmm.lib', 'winmm.exp'): (out / f).unlink(missing_ok=True)
    print('base %X, start %X, %d functions of the console, %s bytes' % (base, base + entry, len(thunks), (out / 'winmm.dll').stat().st_size))

def check(exe):
    import capstone
    d = Path(exe).read_bytes(); o = struct.unpack_from('<I', d, 60)[0]; n, opt = struct.unpack_from('<H', d, o + 6)[0], o + 24; ib = struct.unpack_from('<Q', d, opt + 24)[0]; so = opt + struct.unpack_from('<H', d, o + 20)[0]
    S = [struct.unpack_from('<4I', d, so + 40 * i + 8) for i in range(n)]; off = lambda v: next(v - s[1] + s[3] for s in S if s[1] <= v < s[1] + max(s[0], s[2]))
    i = d.find(struct.pack('<Q', 0x822F0000)); T = []
    while struct.unpack_from('<Q', d, i)[0] >> 24 == 0x82: T.append(struct.unpack_from('<QQ', d, i)); i += 16
    with tempfile.TemporaryDirectory() as t:
        t = Path(t); (t / 'x.c').write_text('#include <stdio.h>\n#include <string.h>\n#include "doa4_types.h"\n#include "%s"\nint main(int c, char **v) { FILE *f = fopen(v[1], "rb"); u8 b[32]; while (fread(b, 1, 24, f) == 24) { u32 n = 0, k; while (n < 5 && (k = X64Len(b + n)) != 0) n += k; printf("%%u\\n", n < 5 ? 0 : n); } return 0; }\n' % (ROOT / 'plugin/recomp/x64len.h').as_posix())
        compile_c(t / 'x.c', t / 'x.exe'); (t / 'in').write_bytes(b''.join(d[off(h - ib):off(h - ib) + 24] for _, h in T))
        got = [int(x) for x in subprocess.run([str(t / 'x.exe'), str(t / 'in')], capture_output=True, text=True).stdout.split()]
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); wrong, no = [], []
    for (g, h), k in zip(T, got):
        n = 0; bad = False; q = d[off(h - ib):off(h - ib) + 24]
        for i in md.disasm(q, h):
            bad |= 'rip' in i.op_str or i.mnemonic[0] == 'j' or i.mnemonic in ('call', 'ret'); n += i.size
            if n >= 5: break
        if k and (bad or k != n): wrong.append('%X %s' % (g, q[:12].hex()))
        if not k and not bad: no.append('%X %s' % (g, q[:12].hex()))
    print(len(T), 'functions,', got.count(0), 'cannot be moved,', len(no), 'of them could be', no[:12], 'WRONG', len(wrong), wrong[:8])
    return got.count(0), len(wrong), {g: k for (g, _), k in zip(T, got)}

if __name__ == '__main__': check(sys.argv[2]) if sys.argv[1] == 'check' else make(*sys.argv[1:3])
