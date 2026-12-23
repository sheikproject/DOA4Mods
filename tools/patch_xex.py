#!/usr/bin/env python3
"""patch_xex.py - makes DOA4 Rev 1's default.xex load doa4mods.xex itself (no DashLaunch).

  python tools/patch_xex.py <default.xex> <out.xex>

Only image bytes change (the console refused an added import in the header: 0.92 first try);
the page hash chain, image hash and header hash are recomputed (formulas checked against the
original file first):
  * a loader at 0x82B67000 (unused zeros at the end of the code section), called instead of
    main() at 0x82792B48, after XAPI and the C runtime are set up. It finds XexLoadImage
    (xboxkrnl 409) itself: XexExecutableModuleHandle (the game's import 403) -> the game's
    loader entry -> the module list -> xboxkrnl.exe -> its xex header -> export table.
    Check first: the same lookup for XeCryptSha (402) must give the address the game's own
    import slot got, else nothing is loaded. Then it loads the first doa4mods.xex found in
        Hdd:\\DOA4Mods\\   Usb:\\DOA4Mods\\   <game folder, D:>\\DOA4Mods\\
    and goes on to main() 0x824F41E0 with r3-r5 as they were. No file or any failed check:
    the game runs as is.
The input must be the unmodified Rev 1 default.xex (v0.0.0.9); anything else is refused.
"""
import hashlib
import struct
import sys

BASE = 0x82000000
MAIN_CALL = 0x82792B48                   # bl main, after the start-up
MAIN = 0x824F41E0
SLOT_402 = 0x82000694                    # XeCryptSha, resolved by the loader
SLOT_403 = 0x820006AC                    # XexExecutableModuleHandle (variable)
STUB = 0x82B67000
PATHS = (b"\\Device\\Harddisk0\\Partition1\\DOA4Mods\\doa4mods.xex",
         b"\\Device\\Mass0\\DOA4Mods\\doa4mods.xex",
         b"\\??\\D:\\DOA4Mods\\doa4mods.xex")
SLOT = 64
# LDR_DATA_TABLE_ENTRY: +0 InLoadOrderLinks.Flink, +0x2C BaseDllName.Length, +0x30 .Buffer,
# +0x58 XexHeaderBase. xex header +0x10 security offset; security +0x160 export table
# (image info +0x58). Export table: +0x20 image base >> 16, +0x24 count, +0x28 base, +0x2C offsets.
KRNL_NAME = (0x00780062, 0x006F0078, 0x006B0072)    # UTF-16BE "xboxkr"


def u32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def sha1(*parts):
    h = hashlib.sha1()
    for p in parts:
        h.update(p)
    return h.digest()


class Xex:
    def __init__(self, data):
        self.d = bytearray(data)
        if self.d[:4] != b"XEX2":
            sys.exit("not an XEX2 file")
        self.pe, self.so, n = u32(self.d, 8), u32(self.d, 0x10), u32(self.d, 0x14)
        self.hdr = {u32(self.d, 0x18 + i * 8): u32(self.d, 0x1C + i * 8) for i in range(n)}
        fi = self.hdr[0x3FF]
        size, enc, comp = struct.unpack_from(">IHH", self.d, fi)
        if enc != 0 or comp != 1:
            sys.exit("expected an unencrypted, basic-compressed xex")
        self.blocks = [struct.unpack_from(">II", self.d, fi + 8 + k * 8) for k in range((size - 8) // 8)]
        self.isz = u32(self.d, self.so + 4)
        self.img = bytearray(self.isz)
        src, io = self.pe, 0
        for ds, zs in self.blocks:
            self.img[io:io + ds] = self.d[src:src + ds]
            src += ds
            io += ds + zs
        self.info = self.so + 8 + 256
        self.descs_at = self.info + 0x7C
        self.npages = u32(self.d, self.info + 0x78)

    def page_chain(self):
        """desc[i].digest = SHA1(page i+1 || desc i+1), last = 0, image hash = SHA1(page 0 || desc 0)"""
        d, at = self.d, self.descs_at
        sizes = [(u32(d, at + i * 24) >> 4) * 0x10000 for i in range(self.npages)]
        offs = [0]
        for s in sizes:
            offs.append(offs[-1] + s)
        for i in range(self.npages - 1, -1, -1):
            if i == self.npages - 1:
                d[at + i * 24 + 4:at + i * 24 + 24] = b"\0" * 20
            else:
                nxt = bytes(d[at + (i + 1) * 24:at + (i + 2) * 24])
                d[at + i * 24 + 4:at + i * 24 + 24] = sha1(self.img[offs[i + 1]:offs[i + 2]], nxt)
        d[self.info + 0x0C:self.info + 0x20] = sha1(self.img[offs[0]:offs[1]], bytes(d[at:at + 24]))

    def header_hash(self):
        """SHA1(header from the end of the signed info to the PE data || header up to the signature)"""
        start = self.so + 8 + u32(self.d, self.info)
        return sha1(self.d[start:self.pe], self.d[0:self.so + 8])

    def verify(self):
        saved = bytes(self.d)
        self.page_chain()
        ok = bytes(self.d) == saved and self.header_hash() == bytes(self.d[self.info + 0x5C:self.info + 0x70])
        self.d = bytearray(saved)
        return ok

    def stored(self, va, n):
        io, pos = va - BASE, 0
        for ds, zs in self.blocks:
            if pos <= io and io + n <= pos + ds:
                return True
            pos += ds + zs
        return False

    def put32(self, va, v):
        if not self.stored(va, 4):
            sys.exit("%08X is not file-backed" % va)
        struct.pack_into(">I", self.img, va - BASE, v)

    def write(self):
        out = bytearray(self.d[:self.pe])
        pos = 0
        for ds, zs in self.blocks:
            out += self.img[pos:pos + ds]
            pos += ds + zs
        return out


def ha(v):
    return ((v + 0x8000) >> 16) & 0xFFFF


def lo(v):
    return v & 0xFFFF


def branch(src, dst, link=False):
    off = dst - src
    assert -0x2000000 <= off < 0x2000000
    return 0x48000000 | (off & 0x03FFFFFC) | (1 if link else 0)


class Asm:
    """tiny PPC assembler: words plus labels for conditional branches"""
    def __init__(self):
        self.w, self.lab, self.fix = [], {}, []

    def __call__(self, *words):
        self.w += words

    def label(self, name):
        self.lab[name] = len(self.w)

    def bc(self, op, name):
        self.fix.append((len(self.w), op, name))
        self.w.append(0)

    def done(self):
        for i, op, name in self.fix:
            self.w[i] = op | (((self.lab[name] - i) * 4) & 0xFFFC)
        return self.w


BEQ, BNE, BLT, BGE = 0x41820000, 0x40820000, 0x41800000, 0x40800000


def lwz(rd, ra, d):
    return 0x80000000 | rd << 21 | ra << 16 | (d & 0xFFFF)


def lhz(rd, ra, d):
    return 0xA0000000 | rd << 21 | ra << 16 | (d & 0xFFFF)


def stw(rs, ra, d):
    return 0x90000000 | rs << 21 | ra << 16 | (d & 0xFFFF)


def cmplwi(ra, imm):
    return 0x28000000 | ra << 16 | imm


def cmplw(ra, rb):
    return 0x7C000040 | ra << 16 | rb << 11


def addi(rd, ra, imm):
    return 0x38000000 | rd << 21 | ra << 16 | (imm & 0xFFFF)


def lis(rd, imm):
    return 0x3C000000 | rd << 21 | (imm & 0xFFFF)


def ori(ra, rs, imm):
    return 0x60000000 | rs << 21 | ra << 16 | (imm & 0xFFFF)


def add(rd, ra, rb):
    return 0x7C000214 | rd << 21 | ra << 16 | rb << 11


def subf(rd, ra, rb):                    # rd = rb - ra
    return 0x7C000050 | rd << 21 | ra << 16 | rb << 11


def slwi(ra, rs, n):
    return 0x54000000 | rs << 21 | ra << 16 | n << 11 | (31 - n) << 1


def lwzx(rd, ra, rb):
    return 0x7C00002E | rd << 21 | ra << 16 | rb << 11


def mr(ra, rs):
    return 0x7C000378 | rs << 21 | ra << 16 | rs << 11


def li(rd, imm):
    return addi(rd, 0, imm)


SAVED = (3, 4, 5, 25, 26, 27, 28, 29, 30, 31)
NT_CREATE, NT_WRITE, NT_CLOSE = 0x82B5E2BC, 0x82B5E2EC, 0x82B5E30C   # the game's thunks
STATUS_PATHS = (b"\\??\\D:\\doa4loader.bin",)     # the game folder only
DUMP_PATH = b"\\??\\D:\\doa4dump.bin"
TEST = None          # None, "control" (stop before the module list) or "dump" (save the kernel's entry/header)
# doa4loader.bin (64 bytes, written every start): 'DLDR', step reached, then what each step
# read: [2] slot 403, [3] game entry, [4] xboxkrnl entry, [5] its xex header, [6] export
# table (security +0x160, else optional header 0xE10402), [7] 402 looked up, [8] slot 402, [9] XexLoadImage, [10..12] status per path,
# [13] export base, [14] count, [15] last list entry. Steps: 1 slot, 2 entry, 3 walk, 4 found, 5 table, 6 check ok, 7 loading.
BUF = 0x80


def loader(at):
    """returns (words, address of the strings, string bytes)"""
    strs = at + 0x800
    a = Asm()
    a(0x9421FE80, 0x7C0802A6, stw(0, 1, 0x178))                # stwu r1,-0x180; mflr r0; stw r0
    # 0x00-0x5F is the area callees may use (their argument save area, 9th argument at 0x54)
    for i, r in enumerate(SAVED):
        a(stw(r, 1, 0x140 + i * 4))
    a(li(0, 0))
    for k in range(16):
        a(stw(0, 1, BUF + k * 4))
    a(lis(0, 0x444C), ori(0, 0, 0x4452), stw(0, 1, BUF))        # 'DLDR'

    def step(n):
        a(li(0, n), stw(0, 1, BUF + 4))

    def rec(idx, r):
        a(stw(r, 1, BUF + idx * 4))

    def kptr(r, fail="out"):             # r must look like a system address (>= 0x30000000:
        a(lis(0, 0x3000), cmplw(r, 0))   # the game's loader entry was 0x30000EC8 on the console)
        a.bc(BLT, fail)

    def status(tag, paths=None, chunks=()):
        # the status file, on Hdd and in the game folder (a title may not open the raw Hdd path):
        # NtCreateFile / NtWriteFile / NtClose through the game's own imports. Keeps r25-r31.
        # chunks: (register, length) written after the 64 status bytes
        spath = strs + SLOT * (len(PATHS) + 1)
        if paths is not None:
            spath = paths
        for k, sp in enumerate(STATUS_PATHS if paths is None else (DUMP_PATH,)):
            n = len(sp)
            a(lis(0, n), ori(0, 0, n + 1), stw(0, 1, 0x118))    # ANSI_STRING
            a(lis(11, ha(spath + k * SLOT)), addi(11, 11, lo(spath + k * SLOT)), stw(11, 1, 0x11C))
            a(li(0, 0), stw(0, 1, 0x108), addi(0, 1, 0x118), stw(0, 1, 0x10C), li(0, 0x40), stw(0, 1, 0x110))
            a(li(0, 0x60), stw(0, 1, 0x54))
            a(addi(3, 1, 0x120), lis(4, 0x4010), addi(5, 1, 0x108), addi(6, 1, 0x100), li(7, 0),
              li(8, 0x80), li(9, 7), li(10, 5))  # GENERIC_WRITE | SYNCHRONIZE, overwrite-if
            a(("bl", NT_CREATE))
            a(0x2C030000)
            a.bc(BLT, "skip%s%d" % (tag, k))
            a(lwz(3, 1, 0x120), li(4, 0), li(5, 0), li(6, 0), addi(7, 1, 0x100), addi(8, 1, BUF), li(9, 64), li(10, 0))
            a(("bl", NT_WRITE))
            for reg, n in chunks:
                a(lwz(3, 1, 0x120), li(4, 0), li(5, 0), li(6, 0), addi(7, 1, 0x100), mr(8, reg), li(9, n), li(10, 0))
                a(("bl", NT_WRITE))
            a(lwz(3, 1, 0x120))
            a(("bl", NT_CLOSE))
            a.label("skip%s%d" % (tag, k))

    step(1)
    a(lis(11, ha(SLOT_403)), lwz(11, 11, lo(SLOT_403)))
    rec(2, 11)
    kptr(11)
    step(2)
    a(lwz(30, 11, 0))                    # r30 = the game's LDR entry
    rec(3, 30)
    kptr(30)
    if TEST == "control":
        a.bc(0x42800000, "out")          # always
    step(3)
    status("walk")
    a(mr(29, 30), li(28, 64))
    a.label("walk")
    a(addi(28, 28, -1), cmplwi(28, 0))
    a.bc(BEQ, "out")
    a(lwz(29, 29, 0))
    rec(15, 29)                          # last entry looked at
    kptr(29)
    a(cmplw(29, 30))
    a.bc(BEQ, "out")
    a(lhz(10, 29, 0x2C), cmplwi(10, 24))
    a.bc(BNE, "walk")
    a(lwz(9, 29, 0x30))
    kptr(9, "walk")
    for k, word in enumerate(KRNL_NAME):
        a(lwz(10, 9, k * 4), lis(8, word >> 16), ori(8, 8, word & 0xFFFF), cmplw(10, 8))
        a.bc(BNE, "walk")
    step(4)
    rec(4, 29)
    a(lwz(9, 29, 0x58))
    rec(5, 9)
    kptr(9)
    if TEST == "dump":                   # entry 0x80, xex header 0x400, its security info 0x200
        a(mr(26, 9), lwz(25, 9, 0x10))
        status("dump", strs + SLOT * (len(PATHS) + 1 + len(STATUS_PATHS)), ((29, 0x80), (26, 0x400), (25, 0x200)))
        a(mr(9, 26))
    # security info: an offset in a file's header, but an address in the kernel's own header
    # (console dump: xboxkrnl header 80040D74 +0x10 = 80040BF0)
    a(lwz(8, 9, 0x10), lis(0, 0x8000), cmplw(8, 0))
    a.bc(BGE, "abs")
    a(add(8, 9, 8))
    a.label("abs")
    a(lwz(27, 8, 0x160))                                        # r27 = export table
    a(cmplwi(27, 0))
    a.bc(BNE, "have")
    # else the optional header 0x00E10402 (export table address): count at +0x14, pairs from +0x18
    a(lwz(28, 9, 0x14), addi(8, 9, 0x18))
    a(cmplwi(28, 64))
    a.bc(BGE, "out")
    a.label("opt")
    a(cmplwi(28, 0))
    a.bc(BEQ, "out")
    a(addi(28, 28, -1), lwz(10, 8, 0), lwz(27, 8, 4), addi(8, 8, 8))
    a(lis(11, 0x00E1), ori(11, 11, 0x0402), cmplw(10, 11))
    a.bc(BNE, "opt")
    a.label("have")
    rec(6, 27)
    kptr(27)
    step(5)
    a(lwz(26, 27, 0x20), slwi(26, 26, 16))                      # r26 = image base
    rec(13, 26)
    a(lwz(10, 27, 0x24))
    rec(14, 10)
    a(cmplwi(10, 0x1000))                # sane export count
    a.bc(BGE, "out")

    def resolve(ordinal, rd):            # rd = address of the ordinal, else to "out"
        a(lwz(10, 27, 0x28), li(9, ordinal), subf(9, 10, 9))    # r9 = ordinal - base
        a(lwz(10, 27, 0x24), cmplw(9, 10))
        a.bc(BGE, "out")                 # unsigned: also ordinal < base
        a(slwi(9, 9, 2), addi(9, 9, 0x2C), lwzx(rd, 27, 9), add(rd, rd, 26))

    resolve(402, 31)
    rec(7, 31)
    a(lis(11, ha(SLOT_402)), lwz(11, 11, lo(SLOT_402)))
    rec(8, 11)
    a(cmplw(31, 11))
    a.bc(BNE, "out")
    step(6)
    resolve(409, 31)                     # r31 = XexLoadImage
    rec(9, 31)
    kptr(31)
    step(7)
    status("load")
    a(lis(30, ha(strs)), addi(30, 30, lo(strs)), addi(29, 1, BUF + 10 * 4))
    a.label("load")
    a(mr(3, 30), li(4, 9), li(5, 0), addi(6, 1, 0x60), 0x7FE903A6, 0x4E800421)   # mtctr r31; bctrl
    a(stw(3, 29, 0), addi(29, 29, 4))
    a(0x2C030000)                        # cmpwi r3,0
    a.bc(BGE, "out")
    a(addi(30, 30, SLOT), 0x881E0000, cmplwi(0, 0))             # lbz r0,0(r30)
    a.bc(BNE, "load")
    a.label("out")
    status("end")
    a.label("end")
    for i, r in enumerate(SAVED):
        a(lwz(r, 1, 0x140 + i * 4))
    a(lwz(0, 1, 0x178), 0x7C0803A6, addi(1, 1, 0x180))         # mtlr r0
    w = a.done()
    w = [branch(at + i * 4, v[1], True) if isinstance(v, tuple) else v for i, v in enumerate(w)]
    w.append(branch(at + len(w) * 4, MAIN))                     # main(r3, r4, r5)
    assert len(w) * 4 <= strs - at
    s = b"".join(p.ljust(SLOT, b"\0") for p in PATHS) + b"\0" * SLOT + b"".join(p.ljust(SLOT, b"\0") for p in STATUS_PATHS + (DUMP_PATH,))
    return w, strs, s


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    x = Xex(open(sys.argv[1], "rb").read())
    if x.pe != 0x4000 or u32(x.img, MAIN_CALL - BASE) != branch(MAIN_CALL, MAIN, True) or \
            u32(x.img, SLOT_402 - BASE) != 0x10192 or u32(x.img, SLOT_403 - BASE) != 0x10193:
        sys.exit("not the unmodified Rev 1 default.xex (v0.0.0.9)")
    if any(x.img[STUB - BASE:STUB - BASE + 0xC00]):
        sys.exit("the free space used by the loader is not free in this file")
    if not x.verify():
        sys.exit("hash formulas do not match this file; nothing written")
    w, strs, s = loader(STUB)
    for i, v in enumerate(w):
        x.put32(STUB + i * 4, v)
    s = s.ljust((len(s) + 3) & ~3, b"\0")
    for i in range(0, len(s), 4):
        x.put32(strs + i, u32(s, i))
    x.put32(MAIN_CALL, branch(MAIN_CALL, STUB, True))
    x.page_chain()
    x.d[x.info + 0x5C:x.info + 0x70] = x.header_hash()
    out = x.write()
    open(sys.argv[2], "wb").write(out)
    print("written %s (%u bytes): loader at %08X (%u instructions)" % (sys.argv[2], len(out), STUB, len(w)))


if __name__ == "__main__":
    main()
