"""DOA4 music tool: puts songs (CRI .adx, .wav, or anything vgmstream-cli reads: .xma ...)
into the game's music bank, looping the way the game's own songs loop.

How DOA4 plays a song (bgm_stream.xsb version 31 / bgm_stream.xwb version 23, Xbox 360
big-endian XACT): a cue's sound is a list of clips, each playing one wave at a time in ms.
A song is an intro wave at 0 and a loop wave played again and again (bgm_kas: intro + 10
loops, about 30 minutes). Some cues (bgm_amazing, bgm_eat, bgm_heli ...) play one wave once.

This tool splits a song at its loop points (from the .adx header, a .wav 'smpl' chunk,
vgmstream's loop info, or given by hand), stores intro and loop as two 16-bit PCM waves
appended to bgm_stream.xwb, and points the cue's clips at them (same clip count, new times).

  python doa4_music.py list  bgm_stream.xsb
  python doa4_music.py info  ks_sng.adx [preview.wav]   (preview: intro + the loop twice)
  python doa4_music.py build --xsb bgm_stream.xsb --xwb bgm_stream.xwb --out OUTDIR \\
         bgm_kas=ks_sng.adx  bgm_hel=song.wav:441000:5292000  bgm_aya=track.xma
  (cue=file[:loop_start:loop_end] in samples; without loop points the whole song loops;
   a cue name the bank does not have becomes a new song: a new cue after the game's 61)

The game's own files are only read. OUTDIR gets the new bgm_stream.xsb / bgm_stream.xwb.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

import numpy as np

# ------------------------------------------------------------------ decoders
def decode_adx(path):
    """CRI ADX (type 3, 4-bit, 18-byte frames). Returns (rate, int16 [n, ch], loop or None)."""
    d = open(path, 'rb').read()
    if d[0:2] != b'\x80\x00':
        raise ValueError('not an ADX file')
    off, enc, bs, bits, ch = struct.unpack_from('>HBBBB', d, 2)
    rate, total, hp = struct.unpack_from('>IIH', d, 8)
    ver, flags = d[0x12], d[0x13]
    if enc not in (3, 4) or bs != 18 or bits != 4:
        raise ValueError('ADX type %d / frame %d / %d bits not supported' % (enc, bs, bits))
    if flags in (8, 9):
        raise ValueError('encrypted ADX not supported')
    loop = None
    lo = {3: 0x18, 4: 0x24}.get(ver)
    if lo and off + 4 >= lo + 0x14 and struct.unpack_from('>I', d, lo)[0]:
        ls, le = struct.unpack_from('>I', d, lo + 4)[0], struct.unpack_from('>I', d, lo + 0x0C)[0]
        if 0 <= ls < le <= total:
            loop = (ls, le)
    a = np.sqrt(2.0) - np.cos(2.0 * np.pi * hp / rate)
    b = np.sqrt(2.0) - 1.0
    c = (a - np.sqrt((a + b) * (a - b))) / b
    c1, c2 = int(np.floor(c * 8192)), int(np.floor(c * c * -4096))
    data = np.frombuffer(d, np.uint8, offset=off + 4)
    nfr = (total + 31) // 32
    frames = data[:nfr * ch * 18].reshape(nfr, ch, 18)
    out = np.empty((total, ch), np.int16)
    for k in range(ch):  # one channel at a time: low RAM
        f = frames[:, k, :]
        scale = ((f[:, 0].astype(np.int32) << 8 | f[:, 1]) & 0x1FFF) + 1
        nib = np.empty((nfr, 32), np.int8)
        nib[:, 0::2] = f[:, 2:] >> 4
        nib[:, 1::2] = f[:, 2:] & 15
        nib[nib >= 8] -= 16
        delta = (nib * scale[:, None]).reshape(-1)
        del nib
        out[:, k] = _adx_predict(delta, c1, c2)[:total]
        del delta
    return rate, out, loop


def _adx_predict(delta, c1, c2):
    """s[n] = clamp(delta[n] + (c1*s[n-1] + c2*s[n-2]) >> 12), done in chunks of plain Python"""
    res = np.empty(len(delta), np.int16)
    h1 = h2 = 0
    for c0 in range(0, len(delta), 1 << 16):  # 64K samples per Python list: a few MB, not hundreds
        dl = delta[c0:c0 + (1 << 16)].tolist()
        o = [0] * len(dl)
        for i, x in enumerate(dl):
            s = x + ((c1 * h1 + c2 * h2) >> 12)
            if s > 32767:
                s = 32767
            elif s < -32768:
                s = -32768
            o[i] = s
            h2, h1 = h1, s
        res[c0:c0 + len(o)] = o
    return res


def decode_wav(path):
    """16-bit PCM .wav; loop from a 'smpl' chunk if there is one"""
    with wave.open(path, 'rb') as w:
        if w.getsampwidth() != 2:
            raise ValueError('only 16-bit .wav')
        ch, rate, n = w.getnchannels(), w.getframerate(), w.getnframes()
        pcm = np.frombuffer(w.readframes(n), '<i2').reshape(-1, ch).copy()
    loop = None
    d = open(path, 'rb').read()
    i = d.find(b'smpl')
    if i > 0 and struct.unpack_from('<I', d, i + 0x24)[0] > 0:
        ls, le = struct.unpack_from('<II', d, i + 0x34)
        if ls < le < len(pcm) + 2:
            loop = (ls, min(le + 1, len(pcm)))  # smpl end is inclusive
    return rate, pcm, loop


def find_xma2encode():
    here = os.path.dirname(os.path.abspath(__file__))
    for p in (os.environ.get('XMA2ENCODE', ''), os.path.join(here, 'xma2encode.exe'),
              os.path.join(os.environ.get('DOA4MM_NEAR') or here, 'xma2encode.exe')):
        if p and os.path.exists(p):
            return p
    return shutil.which('xma2encode')


def xma2_info(path):
    """an XMA2 RIFF: (rate, channels, samples, loop or None, data bytes)"""
    d = open(path, 'rb').read()
    if d[:4] != b'RIFF' or d[8:12] != b'WAVE':
        raise ValueError('not a RIFF .xma')
    fmt = data = None
    p = 12
    while p + 8 <= len(d):
        cid, size = d[p:p + 4], struct.unpack_from('<I', d, p + 4)[0]
        if cid == b'fmt ':
            fmt = d[p + 8:p + 8 + size]
        elif cid == b'data':
            data = d[p + 8:p + 8 + size]
        p += 8 + size + (size & 1)
    if not fmt or struct.unpack_from('<H', fmt, 0)[0] != 0x166:
        raise ValueError('not an XMA2 file (format tag 0x166)')
    ch, rate = struct.unpack_from('<HI', fmt, 2)
    samples, _, _, _, lb, ll = struct.unpack_from('<6I', fmt, 0x18)
    loop = (lb, lb + ll) if ll else None
    return rate, ch, samples, loop, data


def decode_xma(path):
    """XMA2 through xma2encode /DecodeToPCM; loop points from the XMA2 header"""
    exe = find_xma2encode()
    if not exe:
        return decode_vgmstream(path)
    rate, ch, samples, loop, _ = xma2_info(path)
    tmp = tempfile.mkdtemp()
    try:
        out = os.path.join(tmp, 'o.wav')
        r = subprocess.run([exe, path, '/DecodeToPCM', out], capture_output=True, text=True)
        if r.returncode or not os.path.exists(out):
            raise ValueError('xma2encode could not decode %s: %s' % (path, (r.stdout + r.stderr).strip()[-300:]))
        rate, pcm, _ = decode_wav(out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if loop and loop[1] > len(pcm):
        # the header counts whole 128-sample frames past the decoded end: a loop to the end
        loop = (loop[0], len(pcm)) if loop[1] - len(pcm) <= 4096 and loop[0] < len(pcm) else None
    return rate, pcm, loop


def xma2_to_xma1(data, samples=None):
    """the game's 2005 XACT plays XMA1: one unbroken chain of frames (15-bit length first)
    across 2048-byte packets, header u32 = sequence (4 bits, counts up) | 2 (2 bits) | bit
    offset of the first frame starting in the packet (15, 0x7FFF none) | skip (11) - retail
    08000000, 18xxxxxx, 28xxxxxx ... xma2encode writes XMA2: other headers, and blocks of
    packets each ending in 0x7FFF padding. The frames are taken out and packed again, with
    each frame's last bit set for its new packet."""
    P = len(data) // 2048
    if not P:
        return data
    pk = np.frombuffer(data[:P * 2048], np.uint8).reshape(P, 2048)
    bits = np.unpackbits(pk[:, 4:].reshape(-1))
    PB, N = 2044 * 8, len(bits)
    w15 = 1 << np.arange(14, -1, -1)
    hdr = [struct.unpack_from('>I', data, k * 2048)[0] for k in range(P)]
    frames, cur = [], hdr[0] >> 11 & 0x7FFF
    if samples is not None:
        # XMA2: each header's top 6 bits = frames starting in that packet, its offset = the first
        # one. Walking by those counts never mistakes a padding tail shorter than 15 bits plus the
        # next packet's bits for a frame (that lost 5.5 s of a 165 s song from packet 607 on).
        for k in range(P):
            c, o = hdr[k] >> 26, hdr[k] >> 11 & 0x7FFF
            if not c or o == 0x7FFF:
                continue
            cur = k * PB + o
            for _ in range(c):
                n = int(bits[cur:cur + 15] @ w15) if cur + 15 <= N else 0
                if n < 15 or n == 0x7FFF or cur + n > N:
                    raise ValueError('XMA packet %d: bad frame' % k)
                frames.append(bits[cur:cur + n].copy())
                cur += n
        if len(frames) * 512 != samples:
            raise ValueError('XMA: %d frames for %d samples' % (len(frames), samples))
        cur = N  # skip the old walk
    while cur + 15 <= N:
        n = int(bits[cur:cur + 15] @ w15)
        if n in (0, 0x7FFF) or n < 15:  # padding: the next packet that starts a frame
            k = cur // PB + 1
            while k < P and (hdr[k] >> 11 & 0x7FFF) == 0x7FFF:
                k += 1
            if k >= P:
                break
            cur = k * PB + (hdr[k] >> 11 & 0x7FFF)
            continue
        if cur + n > N:
            break
        frames.append(bits[cur:cur + n].copy())
        cur += n
    if not frames:
        raise ValueError('no XMA frames found')
    lens = np.array([len(f) for f in frames])
    starts = np.concatenate(([0], np.cumsum(lens[:-1])))
    # each frame's last bit: 1 = another frame starts in the same packet, 0 = it is the last one
    # starting there (retail waves follow this for every frame); moved frames need it redone
    pk_of = starts // PB
    for k, f in enumerate(frames):
        f[-1] = 1 if k + 1 < len(frames) and pk_of[k + 1] == pk_of[k] else 0
    stream = np.concatenate(frames)
    Q = -(-len(stream) // PB)
    out_bits = np.ones(Q * PB, np.uint8)
    out_bits[:len(stream)] = stream
    body = np.packbits(out_bits).reshape(Q, 2044)
    first = np.searchsorted(starts, np.arange(Q) * PB)
    out = bytearray()
    for k in range(Q):
        f = first[k]
        off = int(starts[f]) - k * PB if f < len(starts) and starts[f] < (k + 1) * PB else 0x7FFF
        out += struct.pack('>I', (k & 15) << 28 | 2 << 26 | off << 11) + body[k].tobytes()
    return bytes(out)


def encode_xma(pcm, rate):
    """16-bit PCM -> raw XMA2 packets (xma2encode, quality 60): (data, samples)"""
    exe = find_xma2encode()
    if not exe:
        raise ValueError('XMA output needs xma2encode.exe')
    tmp = tempfile.mkdtemp()
    try:
        src, dst = os.path.join(tmp, 'i.wav'), os.path.join(tmp, 'o.xma')
        with wave.open(src, 'wb') as w:
            w.setnchannels(pcm.shape[1])
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(pcm.astype('<i2').tobytes())
        r = subprocess.run([exe, src, '/TargetFile', dst], capture_output=True, text=True)
        if r.returncode or not os.path.exists(dst):
            raise ValueError('xma2encode failed: %s' % (r.stdout + r.stderr).strip()[-300:])
        _, _, samples, _, data = xma2_info(dst)
        return xma2_to_xma1(data, samples), samples
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def xma1_to_xma2(data, ch, rate, most=0):
    """a wave of the game (XMA1) as an XMA2 RIFF file, for xma2encode /DecodeToPCM: the same frames, packed into
    blocks of 32 packets that each start with a new frame. most: stop after so many samples. -> the bytes of the file"""
    P, PB, BLOCK, left = len(data) // 2048, 2044 * 8, 32, most // 512 or -1
    pk = np.frombuffer(data[:P * 2048], np.uint8).reshape(P, 2048)
    bits, w15 = np.unpackbits(pk[:, 4:].reshape(-1)), 1 << np.arange(14, -1, -1)
    cur, blocks, block, used = struct.unpack_from('>I', data)[0] >> 11 & 0x7FFF, [], [], 0
    while cur + 15 <= len(bits) and left:
        left -= 1
        n = int(bits[cur:cur + 15] @ w15)
        if n < 15 or n == 0x7FFF or cur + n > len(bits):
            break
        if used + n > BLOCK * PB:
            blocks.append(block)
            block, used = [], 0
        block.append(bits[cur:cur + n].copy())
        used += n
        cur += n
    blocks.append(block)
    out, seek, total = bytearray(), [], 0
    for block in blocks:
        starts = np.cumsum([0] + [len(f) for f in block])
        pack = starts[:-1] // PB
        for k, f in enumerate(block):
            f[-1] = k + 1 < len(block) and pack[k + 1] == pack[k]
        size = BLOCK if block is not blocks[-1] else -(-int(starts[-1]) // PB)
        body = np.ones(size * PB, np.uint8)
        body[:starts[-1]] = np.concatenate(block)
        body = np.packbits(body).reshape(size, 2044)
        for k in range(size):
            mine = np.nonzero(pack == k)[0]
            off = int(starts[mine[0]]) - k * PB if len(mine) else 0x7FFF
            out += struct.pack('>I', len(mine) << 26 | off << 11 | 1 << 8) + body[k].tobytes()
        total += len(block) * 512
        seek.append(total)
    fmt = struct.pack('<HHIIHHHHIIIIIIIBBH', 0x166, ch, rate, len(out) * rate // total, ch * 2, 16, 34, 1, 3 if ch == 2 else 4, total, BLOCK * 2048, 0, total, 0, 0, 0, 4, len(blocks))
    chunks = b''.join(k + struct.pack('<I', len(v)) + v for k, v in ((b'fmt ', fmt), (b'data', bytes(out)), (b'seek', struct.pack('>%dI' % len(seek), *seek))))
    return b'RIFF' + struct.pack('<I', len(chunks) + 4) + b'WAVE' + chunks


def game_song(xsb, xwb_path, cue, seconds=0):
    """a song of the game's own bank as it plays: its waves one after the other, the first seconds of it -> (rate, pcm)"""
    bank, out, rate = Xwb(xwb_path), [], 48000
    for _, wave, _ in xsb.clips(xsb.cues[cue][1]):
        _, fmt, at, size = bank.entries[wave][:4]
        ch, rate = fmt >> 1 & 7, fmt >> 4 & 0x3FFFF
        need = seconds * rate - sum(map(len, out))
        if seconds and need < 2048:
            break
        with open(xwb_path, 'rb') as f:
            f.seek(bank.seg[4][0] + at)
            data = f.read(min(size, need * 2 * ch & ~2047) if seconds else size)      # XMA never takes more room than PCM
        if not fmt & 1:
            out.append(np.frombuffer(data, '>i2').reshape(-1, ch))
            continue
        tmp = tempfile.mkdtemp()
        try:
            path = os.path.join(tmp, 'song.xma')
            with open(path, 'wb') as f:
                f.write(xma1_to_xma2(data[:need + 2047] if seconds else data, ch, rate, need if seconds else 0))
            out.append(decode_xma(path)[1])
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    return rate, np.concatenate(out)


def find_vgmstream():
    here = os.path.dirname(os.path.abspath(__file__))
    for p in (os.path.join(here, 'vgmstream', 'vgmstream-cli.exe'), os.path.join(here, 'vgmstream-cli.exe'),
              os.path.join(os.environ.get('DOA4MM_NEAR') or here, 'vgmstream', 'vgmstream-cli.exe'),
              os.path.join(os.environ.get('DOA4MM_NEAR') or here, 'vgmstream-cli.exe')):
        if os.path.exists(p):
            return p
    return shutil.which('vgmstream-cli')


def decode_vgmstream(path):
    """.xma and everything else through vgmstream-cli: once without looping, plus its loop info"""
    exe = find_vgmstream()
    if not exe:
        raise ValueError('%s needs vgmstream-cli.exe (put it in tools\\vgmstream\\)' % os.path.basename(path))
    tmp = tempfile.mkdtemp()
    try:
        out = os.path.join(tmp, 'o.wav')
        r = subprocess.run([exe, '-i', '-o', out, path], capture_output=True, text=True)
        if r.returncode or not os.path.exists(out):
            raise ValueError('vgmstream could not decode %s: %s' % (path, r.stderr.strip() or r.stdout.strip()))
        rate, pcm, _ = decode_wav(out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    loop = None
    info = subprocess.run([exe, '-m', path], capture_output=True, text=True).stdout
    ls = le = None
    for line in info.splitlines():
        if line.lower().startswith('loop start:'):
            ls = int(line.split(':')[1].split()[0])
        if line.lower().startswith('loop end:'):
            le = int(line.split(':')[1].split()[0])
    if ls is not None and le and ls < le <= len(pcm):
        loop = (ls, le)
    return rate, pcm, loop


# the game's own songs (loop waves of all 46 bgm/rmx cues, decoded, 2026-12-08): average level
# median -12.4 dBFS RMS (-14.6 .. -7.7), peaks at 0 dBFS (mastered with a limiter)
GAME_RMS_DB = -12.4
VOLUME_MODES = ('match', 'peak', 'off')  # like the game's songs / loudest point -0.5 dBFS / as is


def _min_filter(x, h):
    """sliding minimum over [i-h, i+h] (van Herk / Gil-Werman, numpy only)"""
    w = 2 * h + 1
    n = len(x)
    pad = np.full(h + n + h + (-(n + 2 * h)) % w, np.inf)
    pad[h:h + n] = x
    blk = pad.reshape(-1, w)
    pre = np.minimum.accumulate(blk, axis=1).reshape(-1)
    suf = np.minimum.accumulate(blk[:, ::-1], axis=1)[:, ::-1].reshape(-1)
    return np.minimum(suf[:n], pre[w - 1:w - 1 + n])


def _limit(x, rate, ceiling_db=-0.3):
    """x float (samples, ch) -> peaks held under ceiling: the gain dips about 3 ms before a peak
    and comes back over the same time (a smoothed sliding minimum never goes above the gain a
    sample needs)"""
    c = 10 ** (ceiling_db / 20.0)
    env = np.abs(x).max(axis=1)
    need = np.minimum(1.0, c / np.maximum(env, 1e-9))
    if need.min() >= 1.0:
        return x
    h = max(1, int(rate * 0.003))
    g = _min_filter(need, h)
    cs = np.concatenate(([0.0], np.cumsum(np.concatenate((np.full(h, g[0]), g, np.full(h, g[-1]))))))
    g = (cs[2 * h + 1:] - cs[:-2 * h - 1]) / (2 * h + 1)
    return x * np.minimum(g, need)[:, None]


def normalize(pcm, mode='match', rate=48000, peak_db=-0.5):
    """the new song's volume: 'match' = the game's songs' average level (GAME_RMS_DB) with a
    limiter keeping peaks under 0 dBFS, 'peak' = loudest point to peak_db, 'off' = as is.
    Never made quieter. Returns (pcm, gain in dB)"""
    if mode == 'off' or not len(pcm):
        return pcm, 0.0
    x = pcm.astype(np.float64) / 32768.0
    peak = np.abs(x).max()
    if peak <= 0:
        return pcm, 0.0
    if mode == 'peak':
        g = 10 ** (peak_db / 20.0) / peak
        if g <= 1.0:
            return pcm, 0.0
        y = x * g
    else:
        rms = np.sqrt((x * x).mean())
        g = 10 ** (GAME_RMS_DB / 20.0) / rms
        if g <= 1.0:
            return pcm, 0.0
        g = min(g, 10.0)  # +20 dB at most (near-silent files)
        y = _limit(x * g, rate)
        for _ in range(2):  # the limiter takes a little level away: make it up
            r2 = np.sqrt((y * y).mean())
            k = 10 ** (GAME_RMS_DB / 20.0) / r2
            if k < 1.01 or g * k > 10.0:
                break
            g *= k
            y = _limit(x * g, rate)
    out = np.clip(np.round(y * 32768.0), -32768, 32767).astype(pcm.dtype)
    gain = 20 * np.log10(np.sqrt((y * y).mean()) / np.sqrt((x * x).mean()))
    return out, gain


def probe(path):
    """(rate, samples, channels, loop or None) without decoding when the header says it (ADX, WAV)"""
    ext = os.path.splitext(path)[1].lower()
    if ext == '.adx':
        with open(path, 'rb') as f:
            d = f.read(0x1000)
        if d[0:2] == b'\x80\x00':
            off, enc, bs, bits, ch = struct.unpack_from('>HBBBB', d, 2)
            rate, total = struct.unpack_from('>II', d, 8)
            loop, lo = None, {3: 0x18, 4: 0x24}.get(d[0x12])
            if lo and off + 4 >= lo + 0x14 and struct.unpack_from('>I', d, lo)[0]:
                ls, le = struct.unpack_from('>I', d, lo + 4)[0], struct.unpack_from('>I', d, lo + 0x0C)[0]
                if 0 <= ls < le <= total:
                    loop = (ls, le)
            return rate, total, ch, loop
    if ext == '.wav':
        with wave.open(path, 'rb') as w:
            ch, rate, n = w.getnchannels(), w.getframerate(), w.getnframes()
        loop = None
        with open(path, 'rb') as f:
            d = f.read()
        i = d.find(b'smpl')
        if i > 0 and struct.unpack_from('<I', d, i + 0x24)[0] > 0:
            ls, le = struct.unpack_from('<II', d, i + 0x34)
            if ls < le < n + 2:
                loop = (ls, min(le + 1, n))
        return rate, n, ch, loop
    rate, pcm, loop = decode(path)
    return rate, len(pcm), pcm.shape[1], loop


def decode(path):
    ext = os.path.splitext(path)[1].lower()
    if ext == '.adx':
        return decode_adx(path)
    if ext == '.wav':
        return decode_wav(path)
    if ext == '.xma':
        return decode_xma(path)
    return decode_vgmstream(path)

# ------------------------------------------------------------------ sound bank (xsb v31)
class Xsb:
    def __init__(self, path):
        self.d = bytearray(open(path, 'rb').read())
        d = self.d
        if d[:4] != b'KBDS' or struct.unpack_from('>h', d, 4)[0] != 31:
            raise ValueError('%s: not a version 31 big-endian sound bank' % path)
        self.simple = struct.unpack_from('>h', d, 9)[0]
        so, no = struct.unpack_from('>i', d, 0x1A)[0], struct.unpack_from('>i', d, 0x3A)[0]
        self.cues = {}
        for i in range(self.simple):
            name_off = struct.unpack_from('>i', d, no + i * 6)[0]
            name = d[name_off:d.index(0, name_off)].decode()
            self.cues[name] = (i, struct.unpack_from('>i', d, so + i * 5 + 1)[0])

    def clips(self, snd):
        """[(event offset, wave, time ms)] of a sound; a simple sound gives [(None, wave, 0)]"""
        d = self.d
        if not d[snd] & 1:
            return [(None, struct.unpack_from('>h', d, snd + 9)[0], 0)]
        n, p = d[snd + 9], snd + 10
        if d[snd] & 0x0E:
            p += struct.unpack_from('>h', d, p)[0]
        if d[snd] & 0x10:
            p += struct.unpack_from('>h', d, p)[0]
        out = []
        for c in range(n):
            co = struct.unpack_from('>i', d, p + c * 5 + 1)[0]
            if d[co] != 1:
                raise ValueError('clip with %d events' % d[co])
            fl = struct.unpack_from('>I', d, co + 1)[0]
            if fl & 0x1F != 1:
                raise ValueError('clip event %d is not play-wave' % (fl & 0x1F))
            out.append((co + 1, struct.unpack_from('>h', d, co + 1 + 6 + 1)[0], (fl >> 5) & 0xFFFFFF))
        return out

    def add_cue(self, name, template, clips):
        """a new cue at the end (the game's cue numbers stay): a looping sound like template's
        with `clips` clips (filled by set_clip). Layout of version 31, as the game's file has
        it: header | wavebank names | sounds (each with its clip tables) | simple cues (5 B) |
        name hash (2 B per cue) | name offsets (6 B: offset, next in hash chain) | names."""
        d = self.d
        if name in self.cues or not name or len(name) > 60 or not name.isascii():
            raise ValueError('cue name %r is taken or not valid' % name)
        g = lambda f, o: struct.unpack_from(f, d, o)[0]
        n = self.simple
        cue_off, hash_off, names_off, nameoff_off = g('>i', 0x1A), g('>i', 0x36), g('>i', 0x22), g('>i', 0x3A)
        if g('>h', 0x0B) or not (cue_off + n * 5 == hash_off and hash_off + n * 2 == nameoff_off and
                                 nameoff_off + n * 6 == names_off and names_off + g('>i', 0x16) == len(d)):
            raise ValueError('this sound bank is laid out differently, cannot add cues')
        tsnd = self.cues[template][1]
        tclips = self.clips(tsnd)
        if tclips[0][0] is None or d[tsnd] & 0x1E:
            raise ValueError('template must be a looping cue without RPC / DSP blocks')
        tev = tclips[0][0]
        size = 10 + clips * 17
        snd = bytearray(d[tsnd:tsnd + 9])
        snd[0] = (snd[0] & ~0x1E) | 1          # complex, no RPC / DSP blocks
        struct.pack_into('>H', snd, 7, size)
        snd.append(clips)
        at = cue_off                            # the new sound goes after the last one
        tables = bytearray()
        for k in range(clips):
            snd += bytes([d[tsnd + 10]]) + struct.pack('>i', at + 10 + clips * 5 + k * 12)
            tables += b'\x01' + d[tev:tev + 6] + b'\xFF\x00\x00\x00\x00'
        snd += tables
        assert len(snd) == size
        names = d[names_off:] + name.encode() + b'\0'
        new = bytearray(d[:cue_off]) + snd
        cues = d[cue_off:hash_off] + b'\x00' + struct.pack('>i', at)
        hashes = d[hash_off:nameoff_off] + b'\xFF\xFF'
        new_cue_off = len(new)
        new_hash_off = new_cue_off + len(cues)
        new_nameoff_off = new_hash_off + len(hashes)
        new_names_off = new_nameoff_off + (n + 1) * 6
        shift = new_names_off - names_off
        offs = bytearray()
        for i in range(n):
            o, nx = struct.unpack_from('>ih', d, nameoff_off + i * 6)
            offs += struct.pack('>ih', o + shift, nx)
        offs += struct.pack('>ih', new_names_off + len(d) - names_off, -1)
        new += cues + hashes + offs + names
        struct.pack_into('>h', new, 0x09, n + 1)
        struct.pack_into('>h', new, 0x0F, g('>h', 0x0F) + 1)
        struct.pack_into('>h', new, 0x12, g('>h', 0x12) + 1)
        struct.pack_into('>i', new, 0x16, len(names))
        for f, v in ((0x1A, new_cue_off), (0x22, new_names_off), (0x36, new_hash_off), (0x3A, new_nameoff_off)):
            struct.pack_into('>i', new, f, v)
        self.d = new
        self.simple = n + 1
        for c, (i, s) in list(self.cues.items()):
            self.cues[c] = (i, s)  # sounds did not move
        self.cues[name] = (n, at)
        return at

    def set_simple(self, snd, wave_index):
        struct.pack_into('>h', self.d, snd + 9, wave_index)

    def set_clip(self, ev, wave_index, t):
        fl = struct.unpack_from('>I', self.d, ev)[0]
        fl = (fl & ~(0xFFFFFF << 5)) | (t & 0xFFFFFF) << 5
        struct.pack_into('>I', self.d, ev, fl)
        struct.pack_into('>h', self.d, ev + 6 + 1, wave_index)

# ------------------------------------------------------------------ wave bank (xwb v23)
def miniformat(tag, ch, rate, align):
    """the entry's format word as the game's own banks have it (48000 Hz stereo XMA =
    800BB805, 44100 mono = 800AC443, 22050 = 80056223): bit 0 tag (0 PCM, 1 XMA), bits 1-3
    channels, bits 4-21 sample rate, bits 22-30 block align, bit 31 16-bit"""
    return tag | ch << 1 | (rate & 0x3FFFF) << 4 | (align & 0x1FF) << 22 | 1 << 31


class Xwb:
    def __init__(self, path):
        self.path = path
        with open(path, 'rb') as f:
            h = f.read(0x30)
            if h[:4] != b'DNBW' or struct.unpack_from('>I', h, 4)[0] != 23:
                raise ValueError('%s: not a version 23 big-endian wave bank' % path)
            self.seg = [struct.unpack_from('>II', h, 8 + k * 8) for k in range(5)]
            f.seek(self.seg[0][0])
            self.bank = bytearray(f.read(self.seg[0][1]))
            self.count, self.meta_size, self.align = (struct.unpack_from('>I', self.bank, 4)[0],
                                                      struct.unpack_from('>I', self.bank, 0x48)[0],
                                                      struct.unpack_from('>I', self.bank, 0x50)[0])
            if self.meta_size != 24:
                raise ValueError('entry size %d, expected 24' % self.meta_size)
            f.seek(self.seg[1][0])
            self.entries = [list(struct.unpack('>6I', f.read(24))) for _ in range(self.count)]
        self.new = []  # (entry, bytes)
        self.xma = False  # True: new waves as XMA2 packets (xma2encode), else 16-bit PCM

    def add_pcm(self, pcm, rate):
        if self.xma:
            ch = pcm.shape[1]
            data, samples = encode_xma(pcm, rate)
            fmt = miniformat(1, ch, rate, 0)
            self.new.append(([samples << 4, fmt, 0, len(data), 0, 0], data))
            return self.count + len(self.new) - 1
        ch = pcm.shape[1]
        if ch > 2:
            raise ValueError('only mono / stereo')
        data = pcm.astype('>i2').tobytes()
        fmt = miniformat(0, ch, rate, ch * 2)
        self.new.append(([len(pcm) << 4, fmt, 0, len(data), 0, 0], data))
        return self.count + len(self.new) - 1

    def write(self, out):
        a = self.align or 0x800
        rnd = lambda x: (x + a - 1) // a * a
        n = self.count + len(self.new)
        meta_off = self.seg[1][0]
        data_off = rnd(meta_off + n * 24)
        old_data_off, old_data_len = self.seg[4]
        pos = rnd(old_data_len)
        entries = [e[:] for e in self.entries]
        for e, data in self.new:
            e = e[:]
            e[2] = pos
            entries.append(e)
            pos = rnd(pos + len(data))
        bank = bytearray(self.bank)
        struct.pack_into('>I', bank, 4, n)
        with open(out, 'wb') as f:
            h = bytearray(b'DNBW' + struct.pack('>I', 23))
            segs = list(self.seg)
            segs[1] = (meta_off, n * 24)
            segs[4] = (data_off, pos)
            for o, l in segs:
                h += struct.pack('>II', o, l)
            f.write(h)
            f.seek(segs[0][0])
            f.write(bank)
            f.seek(meta_off)
            for e in entries:
                f.write(struct.pack('>6I', *e))
            f.seek(data_off)
            with open(self.path, 'rb') as src:  # the game's waves, unchanged
                src.seek(old_data_off)
                left = old_data_len
                while left:
                    b = src.read(min(left, 1 << 22))
                    if not b:
                        raise ValueError('%s ends early' % self.path)
                    f.write(b)
                    left -= len(b)
            for (e, data), ent in zip(self.new, entries[self.count:]):
                f.seek(data_off + ent[2])
                f.write(data)
            f.truncate(data_off + pos)

# ------------------------------------------------------------------ commands
def parse_song(arg):
    cue, rest = arg.split('=', 1)
    parts = rest.rsplit(':', 2)
    if len(parts) == 3 and parts[1].isdigit() and parts[2].isdigit():
        return cue, parts[0], (int(parts[1]), int(parts[2]))
    return cue, rest, None


def build_bank(xsb_path, xwb_path, out_dir, songs, xma=False, log=print, cache=None, volume='match'):
    """songs: [(cue, file, (loop_start, loop_end) or None)]; writes out_dir/bgm_stream.xsb + .xwb"""
    xsb, xwb = Xsb(xsb_path), Xwb(xwb_path)
    xwb.xma = xma
    used = {}
    # new songs are named zz_... and added in name order: the game numbers songs by their
    # place in the sorted cue names, so they come after all of the game's 61 and none moves
    old = [t for t in songs if t[0] in xsb.cues]
    new = sorted((c if c.startswith('zz_') else 'zz_' + c, p, l) for c, p, l in songs if c not in xsb.cues)
    songs = old + new
    for cue, path, loop in songs:
        if cue not in xsb.cues:  # a new song: a new cue that loops like bgm_kas (intro + 10 loops)
            xsb.add_cue(cue, 'bgm_kas', 11)
            log('%s: new cue number %d' % (cue, xsb.cues[cue][0]))
        snd = xsb.cues[cue][1]
        if snd in used:
            log('note: %s shares its sound with %s, both change' % (cue, used[snd]))
        used[snd] = cue
        log('%s: reading %s ...' % (cue, os.path.basename(path)))
        rate, pcm, found = (cache or {}).get(path) or decode(path)
        std = min((48000, 44100, 32000, 24000, 22050), key=lambda r: abs(r - rate))
        if rate != std and abs(rate - std) <= std // 200:
            # retail waves are 48000 / 44100 / 22050 Hz; DOA5 files say 47999 / 47998 (0.002 % off):
            # the console's XMA decoder runs at fixed rates, so the wave gets the standard one
            log('%s: %d Hz stored as %d Hz' % (cue, rate, std))
            rate = std
        pcm, gain = normalize(pcm, volume, rate)
        if gain > 0.05:
            log('%s: %.1f dB louder (%s)' % (cue, gain, 'average level of the game songs' if volume == 'match'
                                             else 'loudest point -0.5 dBFS'))
        ls, le = loop or found or (0, len(pcm))
        clips = xsb.clips(snd)
        if clips[0][0] is None:  # one wave played once: the whole song
            xsb.set_simple(snd, xwb.add_pcm(pcm, rate))
            log('%s <- %s: %.1f s, played once (this cue does not loop)' % (cue, os.path.basename(path), len(pcm) / rate))
            continue
        # the game's order: the intro wave, then the loop wave right after it
        intro_w = xwb.add_pcm(pcm[:ls], rate) if ls > 0 else None
        loop_w = xwb.add_pcm(pcm[ls:le], rate)
        if intro_w is None:
            intro_w = loop_w
        intro_ms = int(round(ls * 1000.0 / rate))
        loop_ms = int(round((le - ls) * 1000.0 / rate))
        for k, (ev, _, _) in enumerate(clips):
            if k == 0:
                xsb.set_clip(ev, intro_w, 0)
            else:
                xsb.set_clip(ev, loop_w, intro_ms + (k - 1) * loop_ms if ls > 0 else k * loop_ms)
        log('%s <- %s: %d Hz %d ch, intro %.2f s, loop %.2f s x %d (%.1f min in all)' % (
            cue, os.path.basename(path), rate, pcm.shape[1], ls / rate, (le - ls) / rate,
            len(clips) - (1 if ls > 0 else 0), (intro_ms + (len(clips) - 1) * loop_ms) / 60000.0))
    os.makedirs(out_dir, exist_ok=True)
    open(os.path.join(out_dir, 'bgm_stream.xsb'), 'wb').write(xsb.d)
    log('writing bgm_stream.xwb (the game\'s waves are copied) ...')
    xwb.write(os.path.join(out_dir, 'bgm_stream.xwb'))
    log('wrote %s: bgm_stream.xsb and bgm_stream.xwb (%d new waves, %s)' % (out_dir, len(xwb.new), 'XMA' if xma else 'PCM'))


def cmd_build(argv):
    import argparse
    ap = argparse.ArgumentParser(prog='doa4_music.py build')
    ap.add_argument('--xsb', required=True)
    ap.add_argument('--xwb', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--xma', action='store_true', help='new waves as XMA (xma2encode) instead of PCM')
    ap.add_argument('--volume', choices=VOLUME_MODES, default='match',
                    help="new songs' volume: match = like the game's songs (default), peak, off")
    ap.add_argument('songs', nargs='+', help='cue=file[:loop_start:loop_end]')
    a = ap.parse_args(argv)
    build_bank(a.xsb, a.xwb, a.out, [parse_song(s) for s in a.songs], a.xma, volume=a.volume)


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    if cmd == 'list':
        x = Xsb(sys.argv[2])
        for name, (i, snd) in x.cues.items():
            c = x.clips(snd)
            kind = 'once' if c[0][0] is None else 'intro w%d + loop w%d x %d' % (c[0][1], c[-1][1], len(c) - 1)
            print('%2d %-14s %s' % (i, name, kind))
    elif cmd == 'info':
        rate, pcm, loop = decode(sys.argv[2])
        print('%d Hz, %d channel(s), %d samples (%.1f s)' % (rate, pcm.shape[1], len(pcm), len(pcm) / rate))
        print('loop: %s' % ('%d - %d (%.2f s - %.2f s)' % (loop[0], loop[1], loop[0] / rate, loop[1] / rate) if loop
                            else 'none (the whole song loops)'))
        if len(sys.argv) > 3:
            ls, le = loop or (0, len(pcm))
            prev = np.concatenate([pcm[:le], pcm[ls:le]])
            with wave.open(sys.argv[3], 'wb') as w:
                w.setnchannels(pcm.shape[1]); w.setsampwidth(2); w.setframerate(rate)
                w.writeframes(prev.astype('<i2').tobytes())
            print('preview: %s (listen around %.1f s for the loop seam)' % (sys.argv[3], le / rate))
    elif cmd == 'build':
        cmd_build(sys.argv[2:])
    else:
        raise SystemExit(__doc__)


# the names the plugin's music page shows for the game's cues (doa4mods.c GAME_TITLES)
GAME_TITLES = {
    'bgm_alp': 'Alpha-152',
    'bgm_amazing': 'Amazing',
    'bgm_aya': 'Shade',
    'bgm_bas': 'Steel Horse Rider',
    'bgm_bas_doa2': 'YES or YES (DOA2)',
    'bgm_bas_doa3': 'Bass (DOA3)',
    'bgm_bay': 'Russian Roulette',
    'bgm_boy': 'Successor',
    'bgm_bra': 'Drunk Wolf',
    'bgm_cri': 'Serpent Dance',
    'bgm_eat': 'Eat',
    'bgm_ein': 'Vigaku',
    'bgm_ein_doa2': 'Vigaku (DOA2)',
    'bgm_gen': 'Mentor',
    'bgm_hak': 'Moonlit Lady',
    'bgm_hel': 'Solitary Desperation',
    'bgm_hel_doa2': 'Blazed Up Melpomene (DOA2)',
    'bgm_hel_doa3': 'Helena (DOA3)',
    'bgm_heli': 'Heliport',
    'bgm_hyt': 'The Wind Is Howling',
    'bgm_jan': 'Fang',
    'bgm_kas': 'Purity',
    'bgm_kor': 'Turn On The Lights',
    'bgm_lei': 'Flowerbed',
    'bgm_leo': 'Sorrow',
    'bgm_lis': 'Tribal Beats',
    'bgm_market': 'Market',
    'bgm_ringin': 'Ring In',
    'bgm_ryu': "Hunter's Moon",
    'bgm_ryu_doa2': 'The Shooted (DOA2)',
    'bgm_ryu_doa3': 'Hayabusa (DOA3)',
    'bgm_select': 'Zero Hour',
    'bgm_shop': "Zack's Shop",
    'bgm_spa': 'Spartan-458',
    'bgm_sparring': 'Evolution',
    'bgm_tin': 'I Feel For You',
    'bgm_tng': 'Jintsuriki',
    'bgm_ups': 'User Profiles',
    'bgm_zac': 'Zany Zapper',
    'rmx_alp': 'Alpha-152 Remix',
    'rmx_aya': 'Ayane Remix',
    'rmx_bas': 'Bass Remix',
    'rmx_bay': 'Bayman Remix',
    'rmx_boy': 'Eliot Remix',
    'rmx_bra': 'Brad Wong Remix',
    'rmx_cri': 'Christie Remix',
    'rmx_ein': 'Ein Remix',
    'rmx_gen': 'Gen Fu Remix',
    'rmx_hak': 'Kokoro Remix',
    'rmx_hel': 'Helena Remix',
    'rmx_hyt': 'Hayate Remix',
    'rmx_jan': 'Jann Lee Remix',
    'rmx_kas': 'Kasumi Remix',
    'rmx_kor': 'Hitomi Remix',
    'rmx_lei': 'Lei Fang Remix',
    'rmx_leo': 'Leon Remix',
    'rmx_lis': 'La Mariposa Remix',
    'rmx_ryu': 'Hayabusa Remix',
    'rmx_tin': 'Tina Remix',
    'rmx_tng': 'Tengu Remix',
    'rmx_zac': 'Zack Remix',
}


def bank_cue(cue, xsb_cues=()):
    """the cue name in the built bank: new songs get a zz_ prefix (see build_bank)"""
    return cue if cue in xsb_cues or cue.startswith('zz_') else 'zz_' + cue


def write_names(out_dir, names, hidden):
    """out_dir/bgm_names.ini for the plugin: cue = name; cue = - leaves the song out of the
    music page. names / hidden use bank cue names."""
    os.makedirs(out_dir, exist_ok=True)
    lines = ['; song names for the doa4mods music page (DOA4 Music Studio). Copy next to bgm_stream.xsb.',
             '; cue = name shown in game,  cue = -  leaves the song out of the list']
    for cue in sorted(set(names) | set(hidden)):
        lines.append('%s = %s' % (cue, '-' if cue in hidden else names[cue]))
    path = os.path.join(out_dir, 'bgm_names.ini')
    with open(path, 'w', encoding='cp1252', errors='replace', newline='\r\n') as f:
        f.write('\n'.join(lines) + '\n')
    return path


if __name__ == '__main__':
    main()
