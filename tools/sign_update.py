"""Makes the plugin's update files for the GitHub repo: update/ with the three builds and update.txt, which
says the version and each file's size and SHA-256 and is signed. The plugin only installs what this key signed.

    python tools/sign_update.py <repo folder> <private.pem> <build folder of plugin/doa4mods>
    python tools/sign_update.py --header <private.pem> <update_key.h>      the public half, for the plugin

Never put private.pem online."""
import hashlib
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path


def ssl(*a, data=None):
    return subprocess.run(['openssl', *map(str, a)], input=data, capture_output=True, check=True).stdout


def header(key, out):
    n = int(ssl('rsa', '-in', key, '-noout', '-modulus').decode().strip().split('=')[1], 16)
    if n.bit_length() != 2048:
        raise SystemExit('the key must have 2048 bits')
    w = ['0x%08X' % (n >> 32 * i & 0xFFFFFFFF) for i in range(64)]
    Path(out).write_text('/* the public key of the updates (RSA 2048, lowest word first), made by tools/sign_update.py */\n'
                         'static const DWORD UPD_KEY[64] = {\n' + ''.join('    %s,\n' % ', '.join(w[i:i + 8]) for i in range(0, 64, 8)) + '};\n', newline='\n')


def stamp(b):
    """the link time in a .xex (its .pe has the same)"""
    for i in range(struct.unpack_from('>I', b, 0x14)[0]):
        k, v = struct.unpack_from('>2I', b, 0x18 + i * 8)
        if k == 0x18002:
            return struct.unpack_from('>I', b, v + 4)[0]


def main(a):
    if a[0] == '--header':
        return header(a[1], a[2])
    repo, key, builds = Path(a[0]), a[1], Path(a[2])
    builds = {'dashlaunch': (builds / 'doa4mods.xex', builds / 'doa4mods_devkit.pe'),
              'no_dashlaunch': (builds / 'title/doa4mods.xex', builds / 'title/doa4mods_devkit.pe'),
              'xenia': (builds / 'xenia/plugins/544307D1/doa4mods.xex', builds / 'xenia_obj/doa4mods_devkit.pe')}
    ver = re.search(r'PLUGIN_VERSION\s+"([\d.]+)"', (repo / 'src' / 'doa4mods.c').read_text('utf-8'))[1]
    out = repo / 'update'
    out.mkdir(exist_ok=True)
    text = 'doa4mods update 1\nversion %s\n' % ver
    for kind, (f, pe) in builds.items():
        b, p = f.read_bytes(), pe.read_bytes()
        if b'doa4mods-build %s %s;' % (kind.encode(), ver.encode()) not in p or stamp(b) != struct.unpack_from('<I', p, struct.unpack_from('<I', p, 0x3C)[0] + 8)[0]:
            raise SystemExit('%s is not the %s build of %s' % (f, kind, ver))
        shutil.copyfile(f, out / ('doa4mods_%s.xex' % kind))
        text += '%s %d %s\n' % (kind, len(b), hashlib.sha256(b).hexdigest())
    sig = ssl('dgst', '-sha256', '-sign', key, data=text.encode())
    (out / 'update.txt').write_bytes(text.encode() + b'sig ' + sig.hex().encode() + b'\n')
    print('update %s ready in %s' % (ver, out))


if __name__ == '__main__':
    main(sys.argv[1:])
