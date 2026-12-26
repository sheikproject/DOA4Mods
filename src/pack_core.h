/* .zip and .7z unpacking for the download page. Plain C, no console calls (tools/test_modcore.c
 * runs it on the PC). Everything unpacked goes through one file on the disk, read and written in
 * cached pages, so an archive of any size needs little memory. The includer gives
 *   typedef struct { void *h; DWORD size; } OsFile;
 *   BOOL OsOpen(const char *name, BOOL make, OsFile *f); BOOL OsRead(OsFile *f, DWORD at, void *p, DWORD n);
 *   BOOL OsWrite(OsFile *f, DWORD at, const void *p, DWORD n); void OsClose(OsFile *f);
 *   void *CoreAlloc(DWORD n); void CoreFree(void *p); */
#define PF_SHIFT 15
#define PF_PAGE (1u << PF_SHIFT)
#define PF_PAGES 128
#define PACK_LIMIT 0x18000000u       /* 384 MB unpacked */
#define PACK_FILES 160

static const char *s_packErr = "";
static volatile BOOL s_packStop;
static volatile DWORD s_packDone, s_packTotal;   /* bytes, for the bar */

typedef struct Pf {
    OsFile f;
    BOOL open, bad;
    DWORD size, pages, clock, n;        /* n: bytes of the file on the disk */
    BYTE *mem[PF_PAGES];
    DWORD tag[PF_PAGES], use[PF_PAGES];
    BYTE dirty[PF_PAGES];
    DWORD cur, curPage;
} Pf;

static BOOL PfOpen(Pf *p, const char *name, BOOL make, DWORD pages)
{
    DWORD i;
    memset(p, 0, sizeof *p);
    p->curPage = 0xFFFFFFFFu;
    if (pages > PF_PAGES) pages = PF_PAGES;
    for (i = 0; i < pages; i++) {
        if ((p->mem[i] = (BYTE *)CoreAlloc(PF_PAGE)) == NULL) break;
        p->tag[i] = 0xFFFFFFFFu, p->pages++;
    }
    if (p->pages < 2) {
        s_packErr = "the console is out of memory";
        return FALSE;
    }
    if (!OsOpen(name, make, &p->f)) {
        s_packErr = make ? "cannot save files in the mods folder" : "cannot read the download";
        return FALSE;
    }
    p->open = TRUE;
    p->size = p->n = make ? 0 : p->f.size;
    return TRUE;
}

static void PfFlushOne(Pf *p, DWORD i)
{
    DWORD at = p->tag[i] << PF_SHIFT, n = p->size - at;
    if (!p->dirty[i]) return;
    if (n > PF_PAGE) n = PF_PAGE;
    p->dirty[i] = 0;
    if (!OsWrite(&p->f, at, p->mem[i], n)) {
        p->bad = TRUE;
        s_packErr = "the drive is full or cannot be written to";
        return;
    }
    if (at + n > p->n) p->n = at + n;
}

static void PfClose(Pf *p)
{
    DWORD i;
    if (p->open) OsClose(&p->f);
    for (i = 0; i < p->pages; i++) CoreFree(p->mem[i]);
    memset(p, 0, sizeof *p);
}

/* the page as memory: always usable, p->bad on a disk error. The page asked for last is never
 * the one a new page replaces */
static BYTE *PfPage(Pf *p, DWORD page)
{
    DWORD i, best = 0, at = page << PF_SHIFT, n;
    if (page == p->curPage) {
        p->use[p->cur] = ++p->clock;
        return p->mem[p->cur];
    }
    for (i = 0; i < p->pages; i++) {
        if (p->tag[i] == page) break;
        if (p->use[i] < p->use[best]) best = i;
    }
    if (i == p->pages) {
        i = best;
        PfFlushOne(p, i);
        p->tag[i] = page;
        if (at < p->n) {
            n = p->n - at;
            if (n > PF_PAGE) n = PF_PAGE;
            if (!OsRead(&p->f, at, p->mem[i], n)) p->bad = TRUE, s_packErr = "the drive cannot be read";
        }
    }
    p->use[i] = ++p->clock;
    p->curPage = page, p->cur = i;
    return p->mem[i];
}

static BYTE PfAt(Pf *p, DWORD at)
{
    if (at >= p->size) {
        p->bad = TRUE;
        if (!s_packErr[0]) s_packErr = "the file is damaged";
        return 0;
    }
    return PfPage(p, at >> PF_SHIFT)[at & (PF_PAGE - 1)];
}

static void PfGet(Pf *p, DWORD at, void *to, DWORD n)
{
    BYTE *d = (BYTE *)to;
    while (n--) *d++ = PfAt(p, at++);
}

/* appends */
static void PfPut(Pf *p, BYTE c)
{
    DWORD o = p->size & (PF_PAGE - 1);
    BYTE *m = PfPage(p, p->size >> PF_SHIFT);
    p->dirty[p->cur] = 1;
    if (!o) {
        if (s_packStop) p->bad = TRUE, s_packErr = "stopped";
        s_packDone += PF_PAGE;
    }
    m[o] = c;
    p->size++;
}

/* appends n bytes from dist back */
static void PfCopy(Pf *p, DWORD dist, DWORD n)
{
    DWORD from = p->size - dist;
    while (n && !p->bad) {
        DWORD fo = from & (PF_PAGE - 1), to = p->size & (PF_PAGE - 1), k = n, i;
        BYTE *s, *d;
        if (!to) {  /* a new page: PfPut makes it */
            PfPut(p, PfAt(p, from));
            from++, n--;
            continue;
        }
        if (k > PF_PAGE - fo) k = PF_PAGE - fo;
        if (k > PF_PAGE - to) k = PF_PAGE - to;
        s = PfPage(p, from >> PF_SHIFT) + fo;
        d = PfPage(p, p->size >> PF_SHIFT) + to;   /* two pages at least: s stays */
        p->dirty[p->cur] = 1;
        for (i = 0; i < k; i++) d[i] = s[i];
        p->size += k, from += k, n -= k;
    }
}

/* starts the file again (its old content is not needed) */
static void PfRestart(Pf *p)
{
    DWORD i;
    for (i = 0; i < p->pages; i++) p->tag[i] = 0xFFFFFFFFu, p->dirty[i] = 0, p->use[i] = 0;
    p->size = p->n = 0, p->curPage = 0xFFFFFFFFu;
}

static DWORD Crc32(DWORD crc, const BYTE *p, DWORD n)
{
    static DWORD t[256];
    DWORD i, k, c;
    if (!t[255])
        for (i = 0; i < 256; i++) {
            for (c = i, k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
    crc = ~crc;
    while (n--) crc = t[(crc ^ *p++) & 255] ^ (crc >> 8);
    return ~crc;
}

static DWORD PfCrc(Pf *p, DWORD at, DWORD n)
{
    DWORD crc = 0;
    while (n && !p->bad) {
        DWORD o = at & (PF_PAGE - 1), k = PF_PAGE - o;
        if (k > n) k = n;
        if (at + k > p->size) {
            p->bad = TRUE;
            break;
        }
        crc = Crc32(crc, PfPage(p, at >> PF_SHIFT) + o, k);
        at += k, n -= k;
    }
    return crc;
}

/* ---- what is packed: input position and end */
typedef struct { Pf *in, *out; DWORD at, end, bits, nbits, start; } Un;
static void UnBad(Un *u)
{
    u->out->bad = TRUE;
    if (!s_packErr[0]) s_packErr = "the file is damaged";
}
static BYTE UnByte(Un *u)
{
    if (u->at >= u->end) {
        UnBad(u);
        return 0;
    }
    return PfAt(u->in, u->at++);
}

/* ---- deflate (zip method 8) */
static DWORD InfBits(Un *u, DWORD n)
{
    DWORD v;
    while (u->nbits < n) u->bits |= (DWORD)UnByte(u) << u->nbits, u->nbits += 8;
    v = u->bits & ((1u << n) - 1);
    u->bits >>= n, u->nbits -= n;
    return v;
}

typedef struct { WORD count[16], sym[288]; } Huff;
static void HuffMake(Huff *h, const BYTE *len, DWORD n)
{
    WORD offs[16];
    DWORD i;
    memset(h, 0, sizeof *h);
    for (i = 0; i < n; i++) h->count[len[i] & 15]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (i = 1; i < 15; i++) offs[i + 1] = (WORD)(offs[i] + h->count[i]);
    for (i = 0; i < n; i++)
        if (len[i]) h->sym[offs[len[i] & 15]++] = (WORD)i;
}

static DWORD HuffGet(Un *u, const Huff *h)
{
    int code = 0, first = 0, index = 0, len;
    for (len = 1; len < 16; len++) {
        int count = h->count[len];
        code |= (int)InfBits(u, 1);
        if (code - count < first) return h->sym[index + code - first];
        index += count, first = (first + count) << 1, code <<= 1;
    }
    UnBad(u);
    return 256;
}

static void Inflate(Un *u)
{
    static const WORD lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const BYTE lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const WORD dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                                   4097, 6145, 8193, 12289, 16385, 24577};
    static const BYTE order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    BYTE len[320];
    Huff *lc = (Huff *)CoreAlloc(2 * sizeof(Huff)), *dc = lc + 1;
    DWORD last, type, i, n, s, k, nl, nd;
    Pf *o = u->out;
    if (!lc) {
        o->bad = TRUE, s_packErr = "the console is out of memory";
        return;
    }
    do {
        last = InfBits(u, 1), type = InfBits(u, 2);
        if (type == 0) {
            u->bits = u->nbits = 0;
            n = UnByte(u), n |= (DWORD)UnByte(u) << 8, u->at += 2;
            while (n-- && !o->bad) PfPut(o, UnByte(u));
            continue;
        }
        if (type == 3) {
            UnBad(u);
            break;
        }
        if (type == 1) {
            for (i = 0; i < 288; i++) len[i] = (BYTE)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
            HuffMake(lc, len, 288);
            memset(len, 5, 30);
            HuffMake(dc, len, 30);
        } else {
            nl = InfBits(u, 5) + 257, nd = InfBits(u, 5) + 1, n = InfBits(u, 4) + 4;
            memset(len, 0, sizeof len);
            for (i = 0; i < n; i++) len[order[i]] = (BYTE)InfBits(u, 3);
            HuffMake(lc, len, 19);
            memset(len, 0, sizeof len);
            for (i = 0; i < nl + nd && !o->bad;) {
                s = HuffGet(u, lc);
                if (s < 16) {
                    len[i++] = (BYTE)s;
                    continue;
                }
                k = s == 16 && i ? len[i - 1] : 0;
                n = s == 16 ? 3 + InfBits(u, 2) : s == 17 ? 3 + InfBits(u, 3) : 11 + InfBits(u, 7);
                while (n-- && i < nl + nd) len[i++] = (BYTE)k;
            }
            HuffMake(dc, len + nl, nd);
            HuffMake(lc, len, nl > 288 ? 288 : nl);
        }
        while (!o->bad) {
            s = HuffGet(u, lc);
            if (s < 256) {
                PfPut(o, (BYTE)s);
                continue;
            }
            if (s == 256) break;
            if (s > 285) {
                UnBad(u);
                break;
            }
            n = lbase[s - 257] + InfBits(u, lext[s - 257]);
            s = HuffGet(u, dc);
            if (s > 29) {
                UnBad(u);
                break;
            }
            k = dbase[s] + InfBits(u, s < 4 ? 0 : (s >> 1) - 1);
            if (k > o->size - u->start) UnBad(u);
            else PfCopy(o, k, n);
        }
        if (o->size > PACK_LIMIT) o->bad = TRUE, s_packErr = "the file is too big";
    } while (!last && !o->bad);
    CoreFree(lc);
}

/* ---- LZMA and LZMA2 (7z) */
typedef struct LzLen { WORD choice, choice2, low[16][8], mid[16][8], high[256]; } LzLen;
typedef struct Lz {
    Un *u;
    DWORD range, code, lc, lp, pb, state, rep[4], nprob;
    WORD *lit;
    WORD match[12 << 4], isrep[12], rep0[12], rep1[12], rep2[12], rep0l[12 << 4];
    WORD slot[4][64], spec[128], align[16];
    LzLen len, rlen;
} Lz;

static DWORD LzBit(Lz *z, WORD *p)
{
    DWORD b = (z->range >> 11) * *p, bit;
    if (z->code < b) z->range = b, *p = (WORD)(*p + ((2048 - *p) >> 5)), bit = 0;
    else z->range -= b, z->code -= b, *p = (WORD)(*p - (*p >> 5)), bit = 1;
    if (z->range < 1u << 24) z->range <<= 8, z->code = z->code << 8 | UnByte(z->u);
    return bit;
}
static DWORD LzTree(Lz *z, WORD *p, DWORD bits)
{
    DWORD m = 1, i;
    for (i = 0; i < bits; i++) m = m << 1 | LzBit(z, p + m);
    return m - (1u << bits);
}
static DWORD LzRev(Lz *z, WORD *p, DWORD bits)
{
    DWORD m = 1, i, v = 0, b;
    for (i = 0; i < bits; i++) b = LzBit(z, p + m), m = m << 1 | b, v |= b << i;
    return v;
}
static DWORD LzLenGet(Lz *z, LzLen *l, DWORD ps)
{
    if (!LzBit(z, &l->choice)) return 2 + LzTree(z, l->low[ps], 3);
    if (!LzBit(z, &l->choice2)) return 10 + LzTree(z, l->mid[ps], 3);
    return 18 + LzTree(z, l->high, 8);
}

static void LzReset(Lz *z)
{
    WORD *p = z->match, *e = (WORD *)(z + 1);
    DWORD i;
    for (; p < e; p++) *p = 1024;
    for (i = 0; i < z->nprob; i++) z->lit[i] = 1024;
    z->state = 0, z->rep[0] = z->rep[1] = z->rep[2] = z->rep[3] = 0;
}
static BOOL LzProps(Lz *z, DWORD d)
{
    DWORD n;
    if (d >= 225) return FALSE;
    z->lc = d % 9, d /= 9, z->lp = d % 5, z->pb = d / 5;
    n = 0x300u << (z->lc + z->lp);
    if (n > z->nprob) {
        CoreFree(z->lit);
        z->nprob = 0;
        if ((z->lit = (WORD *)CoreAlloc(n * 2)) == NULL) {
            s_packErr = "the console is out of memory";
            return FALSE;
        }
        z->nprob = n;
    }
    return TRUE;
}
static void LzStart(Lz *z)
{
    DWORD i;
    UnByte(z->u);
    for (z->code = 0, i = 0; i < 4; i++) z->code = z->code << 8 | UnByte(z->u);
    z->range = 0xFFFFFFFFu;
}

/* until the output is at end (or the end mark) */
static void LzRun(Lz *z, DWORD end)
{
    Pf *o = z->u->out;
    DWORD start = z->u->start;
    while (o->size < end && !o->bad) {
        DWORD at = o->size - start, ps = at & ((1u << z->pb) - 1), st = z->state, n, d, s;
        if (!LzBit(z, &z->match[st << 4 | ps])) {
            DWORD prev = at ? PfAt(o, o->size - 1) : 0, sym = 1;
            WORD *p = z->lit + 0x300 * (((at & ((1u << z->lp) - 1)) << z->lc) + (prev >> (8 - z->lc)));
            if (st >= 7) {
                DWORD m = z->rep[0] < at ? PfAt(o, o->size - z->rep[0] - 1) : 0;
                do {
                    DWORD mb = (m >> 7) & 1, b;
                    m <<= 1;
                    b = LzBit(z, p + ((1 + mb) << 8) + sym);
                    sym = sym << 1 | b;
                    if (mb != b) break;
                } while (sym < 0x100);
            }
            while (sym < 0x100) sym = sym << 1 | LzBit(z, p + sym);
            PfPut(o, (BYTE)sym);
            z->state = st < 4 ? 0 : st < 10 ? st - 3 : st - 6;
            continue;
        }
        if (LzBit(z, &z->isrep[st])) {
            if (!LzBit(z, &z->rep0[st])) {
                if (!LzBit(z, &z->rep0l[st << 4 | ps])) {
                    z->state = st < 7 ? 9 : 11;
                    if (z->rep[0] >= at) break;
                    PfCopy(o, z->rep[0] + 1, 1);
                    continue;
                }
            } else {
                if (!LzBit(z, &z->rep1[st])) d = z->rep[1];
                else {
                    if (!LzBit(z, &z->rep2[st])) d = z->rep[2];
                    else d = z->rep[3], z->rep[3] = z->rep[2];
                    z->rep[2] = z->rep[1];
                }
                z->rep[1] = z->rep[0], z->rep[0] = d;
            }
            n = LzLenGet(z, &z->rlen, ps);
            z->state = st < 7 ? 8 : 11;
        } else {
            z->rep[3] = z->rep[2], z->rep[2] = z->rep[1], z->rep[1] = z->rep[0];
            n = LzLenGet(z, &z->len, ps);
            z->state = st < 7 ? 7 : 10;
            s = LzTree(z, z->slot[n - 2 < 3 ? n - 2 : 3], 6);
            d = s;
            if (s >= 4) {
                DWORD nb = (s >> 1) - 1, i, hi = 0;
                d = (2 | (s & 1)) << nb;
                if (s < 14) d += LzRev(z, z->spec + d - s, nb);
                else {
                    for (i = 0; i < nb - 4; i++) {
                        z->range >>= 1;
                        hi <<= 1;
                        if (z->code >= z->range) z->code -= z->range, hi |= 1;
                        if (z->range < 1u << 24) z->range <<= 8, z->code = z->code << 8 | UnByte(z->u);
                    }
                    d += hi << 4;
                    d += LzRev(z, z->align, 4);
                }
            }
            z->rep[0] = d;
            if (d == 0xFFFFFFFFu) return;  /* the end mark */
        }
        if (z->rep[0] >= at) break;
        if (n > end - o->size) n = end - o->size;
        PfCopy(o, z->rep[0] + 1, n);
    }
    if (o->size < end) UnBad(z->u);
}

/* one packed stream: the method's id and settings */
static BOOL LzUnpack(Un *u, DWORD method, const BYTE *prop, DWORD size)
{
    Lz *z = (Lz *)CoreAlloc(sizeof(Lz));
    Pf *o = u->out;
    DWORD end = o->size + size;
    BOOL ok = FALSE;
    if (!z) {
        s_packErr = "the console is out of memory";
        return FALSE;
    }
    memset(z, 0, sizeof *z);
    z->u = u;
    u->start = o->size;
    if (method == 0x030101) {
        if (LzProps(z, prop[0])) {
            LzReset(z), LzStart(z), LzRun(z, end);
            ok = TRUE;
        }
    } else {  /* LZMA2: chunks */
        for (ok = TRUE; !o->bad;) {
            DWORD c = UnByte(u), n, packed, next;
            if (!c || o->bad) break;
            ok = FALSE;
            n = (DWORD)UnByte(u) << 8, n |= UnByte(u);
            if (c < 0x80) {  /* stored */
                if (c > 2 || n + 1 > end - o->size) break;
                for (n++; n && !o->bad; n--) PfPut(o, UnByte(u));
                ok = TRUE;
                continue;
            }
            n += ((c & 31) << 16) + 1;
            packed = (DWORD)UnByte(u) << 8, packed |= UnByte(u), packed++;
            if (c >= 0xC0 && !LzProps(z, UnByte(u))) break;
            if (!z->lit || n > end - o->size) break;
            if (c >= 0xA0) LzReset(z);
            next = u->at + packed;
            LzStart(z), LzRun(z, o->size + n);
            u->at = next;
            ok = TRUE;
        }
    }
    CoreFree(z->lit);
    CoreFree(z);
    if (!ok && !s_packErr[0]) s_packErr = "the file is damaged";
    return ok && !o->bad && o->size == end;
}

/* ---- the archives: the files the mods folder can use, unpacked one after the other */
typedef struct { char name[104]; DWORD at, size; } PackFile;   /* the name's last 103 characters */
#define PACK_ODD "this kind of .zip or .7z is not supported"

static BOOL PackWant(const char *n)
{
    DWORD l = (DWORD)strlen(n);
    return l > 4 && (!_stricmp(n + l - 4, ".tpr") || !_stricmp(n + l - 4, ".cat") || !_stricmp(n + l - 4, ".bin") ||
                     !_stricmp(n + l - 4, ".dsc") || !_stricmp(n + l - 4, ".ini"));   /* (the last two: a stage's name and picture, its settings) */
}

static void PackAdd(PackFile *list, DWORD *count, const char *name, DWORD at, DWORD size)
{
    DWORD k = (DWORD)strlen(name);
    if (*count >= PACK_FILES) return;
    strcpy(list[*count].name, name + (k > 103 ? k - 103 : 0));
    list[*count].at = at, list[*count].size = size;
    ++*count;
}

static DWORD ZipL(Pf *in, DWORD at, DWORD n)
{
    DWORD v = 0, i;
    for (i = 0; i < n; i++) v |= (DWORD)PfAt(in, at + i) << (8 * i);
    return v;
}

static BOOL ZipRead(Pf *in, Pf *out, PackFile *list, DWORD *count)
{
    DWORD at, n, i, pass, total;
    if (in->size < 22) return FALSE;
    for (at = in->size - 22; ZipL(in, at, 4) != 0x06054b50; at--)
        if (!at || in->size - at > 66000) return FALSE;
    n = ZipL(in, at + 10, 2);
    for (pass = 0, total = 0; pass < 2; pass++) {
        DWORD p = ZipL(in, at + 16, 4);
        for (i = 0; i < n && !in->bad && !out->bad; i++) {
            char name[256];
            DWORD flags = ZipL(in, p + 8, 2), how = ZipL(in, p + 10, 2), crc = ZipL(in, p + 16, 4), packed = ZipL(in, p + 20, 4);
            DWORD size = ZipL(in, p + 24, 4), nl = ZipL(in, p + 28, 2), head = ZipL(in, p + 42, 4), k = nl < 255 ? nl : 255;
            Un u;
            if (ZipL(in, p, 4) != 0x02014b50) return FALSE;
            PfGet(in, p + 46 + nl - k, name, k);
            name[k] = 0;
            p += 46 + nl + ZipL(in, p + 30, 2) + ZipL(in, p + 32, 2);
            if (!PackWant(name) || !size) continue;
            if (size > PACK_LIMIT || (total += pass ? 0 : size) > PACK_LIMIT) {
                s_packErr = "the file is too big";
                return FALSE;
            }
            if (!pass) continue;
            if (flags & 1) {
                s_packErr = "the file has a password";
                return FALSE;
            }
            memset(&u, 0, sizeof u);
            u.in = in, u.out = out, u.start = out->size;
            u.at = head + 30 + ZipL(in, head + 26, 2) + ZipL(in, head + 28, 2);
            u.end = u.at + packed;
            if (u.end > in->size || u.end < u.at) return FALSE;
            if (how == 8) Inflate(&u);
            else if (how == 0) while (u.at < u.end && !out->bad) PfPut(out, UnByte(&u));
            else {
                s_packErr = PACK_ODD;
                return FALSE;
            }
            if (out->bad || out->size - u.start != size || PfCrc(out, u.start, size) != crc) return FALSE;
            PackAdd(list, count, name, u.start, size);
        }
        if (!pass) s_packTotal = total;
    }
    return !in->bad && !out->bad;
}

/* 7z: a header in memory */
typedef struct { const BYTE *p, *e; BOOL bad; } Rd;
static DWORD RdByte(Rd *r)
{
    if (r->p >= r->e) {
        r->bad = TRUE;
        return 0;
    }
    return *r->p++;
}
static DWORD RdNum(Rd *r)
{
    DWORD first = RdByte(r), mask = 0x80, i;
    NU64 v = 0;
    for (i = 0; i < 8; i++, mask >>= 1) {
        if (!(first & mask)) {
            v |= (NU64)(first & (mask - 1)) << (8 * i);
            break;
        }
        v |= (NU64)RdByte(r) << (8 * i);
    }
    if (v >> 31) r->bad = TRUE;   /* nothing here is that big */
    return (DWORD)v;
}
/* a bit list, or all set; returns how many are set */
static DWORD RdBits(Rd *r, DWORD n, BOOL all, BYTE *out)
{
    DWORD i, c = 0, k = 0;
    if (all && RdByte(r)) {
        if (out) memset(out, 1, n);
        return n;
    }
    for (i = 0; i < n && !r->bad; i++) {
        BYTE on;
        if (!(i & 7)) c = RdByte(r);
        on = (c & (0x80 >> (i & 7))) != 0;
        k += on;
        if (out) out[i] = on;
    }
    return k;
}
static void RdSkip(Rd *r, DWORD n)
{
    while (n-- && !r->bad) RdByte(r);
}

#define Z_FOLDERS 64
#define Z_SUBS 1024
typedef struct {
    DWORD pos, npack, pack[Z_FOLDERS], nfold, method[Z_FOLDERS], size[Z_FOLDERS], crc[Z_FOLDERS], files[Z_FOLDERS];
    BYTE prop[Z_FOLDERS][5], hascrc[Z_FOLDERS];
    DWORD nsub, sub[Z_SUBS];
} Zs;

static BOOL ZStreams(Rd *r, Zs *z)
{
    DWORD t, n, i, k;
    BOOL subs = FALSE;
    memset(z, 0, sizeof *z);
    while ((t = RdNum(r)) != 0 && !r->bad) {
        if (t == 6) {
            z->pos = RdNum(r), z->npack = RdNum(r);
            if (z->npack > Z_FOLDERS) return FALSE;
            while ((t = RdNum(r)) != 0 && !r->bad) {
                if (t == 9) for (i = 0; i < z->npack; i++) z->pack[i] = RdNum(r);
                else if (t == 10) RdSkip(r, RdBits(r, z->npack, TRUE, NULL) * 4);
                else return FALSE;
            }
        } else if (t == 7) {
            if (RdNum(r) != 11) return FALSE;
            z->nfold = RdNum(r);
            if (z->nfold > Z_FOLDERS || RdByte(r)) return FALSE;
            for (i = 0; i < z->nfold; i++) {
                DWORD f, nc = RdNum(r);
                if (nc != 1) {
                    s_packErr = PACK_ODD;
                    return FALSE;
                }
                f = RdByte(r);
                for (k = 0; k < (f & 15); k++) z->method[i] = z->method[i] << 8 | RdByte(r);
                if (f & 16) return FALSE;
                if (f & 32) {
                    n = RdNum(r);
                    for (k = 0; k < n && !r->bad; k++) {
                        BYTE c = (BYTE)RdByte(r);
                        if (k < 5) z->prop[i][k] = c;
                    }
                }
                z->files[i] = 1;
            }
            if (RdNum(r) != 12) return FALSE;
            for (i = 0; i < z->nfold; i++) z->size[i] = RdNum(r);
            while ((t = RdNum(r)) != 0 && !r->bad) {
                if (t != 10) return FALSE;
                RdBits(r, z->nfold, TRUE, z->hascrc);
                for (i = 0; i < z->nfold; i++)
                    if (z->hascrc[i]) for (k = 0; k < 4; k++) z->crc[i] |= RdByte(r) << (8 * k);
            }
        } else if (t == 8) {
            DWORD digests = 0;
            subs = TRUE;
            t = RdNum(r);
            if (t == 13) {
                for (i = 0; i < z->nfold; i++) z->files[i] = RdNum(r);
                t = RdNum(r);
            }
            for (i = 0; i < z->nfold; i++) {
                DWORD left = z->size[i];
                for (k = 0; k < z->files[i] && !r->bad; k++) {
                    n = k + 1 == z->files[i] ? left : t == 9 ? RdNum(r) : 0;
                    if (n > left || z->nsub >= Z_SUBS) return FALSE;
                    z->sub[z->nsub++] = n, left -= n;
                }
                if (z->files[i] != 1 || !z->hascrc[i]) digests += z->files[i];
            }
            if (t == 9) t = RdNum(r);
            while (t != 0 && !r->bad) {
                if (t != 10) return FALSE;
                RdSkip(r, RdBits(r, digests, TRUE, NULL) * 4);
                t = RdNum(r);
            }
        } else return FALSE;
    }
    if (!subs)
        for (i = 0; i < z->nfold; i++) z->sub[z->nsub++] = z->size[i];
    return !r->bad && z->npack == z->nfold;
}

static BOOL ZFolder(Pf *in, Pf *out, Zs *z, DWORD i, DWORD at)
{
    Un u;
    BOOL ok = FALSE;
    DWORD start = out->size;
    memset(&u, 0, sizeof u);
    u.in = in, u.out = out, u.at = at, u.end = at + z->pack[i];
    if (u.end > in->size || u.end < at) return FALSE;
    if (z->method[i] == 0) {
        while (u.at < u.end && !out->bad) PfPut(out, UnByte(&u));
        ok = !out->bad;
    } else if (z->method[i] == 0x030101 || z->method[i] == 0x21) {
        ok = LzUnpack(&u, z->method[i], z->prop[i], z->size[i]);
    } else if (z->method[i] == 0x06F10701) {
        s_packErr = "the file has a password";
    } else {
        s_packErr = PACK_ODD;
    }
    return ok && out->size - start == z->size[i] && (!z->hascrc[i] || PfCrc(out, start, z->size[i]) == z->crc[i]);
}

static BOOL SevenRead(Pf *in, Pf *out, PackFile *list, DWORD *count)
{
    DWORD at = ZipL(in, 12, 4) + 32, n = ZipL(in, 20, 4), t, i, k;
    BYTE *head = NULL, *empty = NULL;
    Zs *z = (Zs *)CoreAlloc(sizeof(Zs));
    BOOL ok = FALSE;
    Rd r;
    if (!z || at + n > in->size || at + n < at || n > 0x100000 || (head = (BYTE *)CoreAlloc(n + 1)) == NULL) goto done;
    PfGet(in, at, head, n);
    if (Crc32(0, head, n) != ZipL(in, 28, 4)) goto done;
    r.p = head, r.e = head + n, r.bad = FALSE;
    while ((t = RdNum(&r)) == 23) {  /* the header is packed itself */
        if (!ZStreams(&r, z) || z->nfold != 1 || z->size[0] > 0x100000) goto done;
        PfRestart(out);
        if (!ZFolder(in, out, z, 0, 32 + z->pos)) goto done;
        CoreFree(head);
        n = z->size[0];
        if ((head = (BYTE *)CoreAlloc(n + 1)) == NULL) goto done;
        PfGet(out, 0, head, n);
        PfRestart(out);
        r.p = head, r.e = head + n, r.bad = FALSE;
    }
    if (t != 1) goto done;
    memset(z, 0, sizeof *z);
    while ((t = RdNum(&r)) != 0 && !r.bad) {
        if (t == 4) {
            if (!ZStreams(&r, z)) goto done;
        } else if (t == 5) {
            DWORD files = RdNum(&r), sub = 0, fold = 0, infold = 0, base = 0;
            const BYTE *names = NULL, *namesEnd = NULL;
            if (empty || files > 4096 || (empty = (BYTE *)CoreAlloc(files + 1)) == NULL) goto done;
            memset(empty, 0, files + 1);
            while ((t = RdNum(&r)) != 0 && !r.bad) {
                n = RdNum(&r);
                if (n > (DWORD)(r.e - r.p)) goto done;
                if (t == 14) {
                    Rd q = r;
                    RdBits(&q, files, FALSE, empty);
                } else if (t == 17 && n) {
                    if (*r.p) goto done;
                    names = r.p + 1, namesEnd = r.p + n;
                }
                r.p += n;
            }
            if (!names || r.bad) goto done;
            for (i = 0, s_packTotal = 0; i < z->nfold; i++) {
                s_packTotal += z->size[i];
                if (z->size[i] > PACK_LIMIT || s_packTotal > PACK_LIMIT) {
                    s_packErr = "the file is too big";
                    goto done;
                }
            }
            s_packDone = 0;
            for (i = 0, at = 32 + z->pos; i < z->nfold; at += z->pack[i], i++)
                if (!ZFolder(in, out, z, i, at)) goto done;
            for (i = 0; i < files; i++) {
                char name[256];
                for (k = 0; names + 1 < namesEnd; names += 2) {
                    DWORD c = names[0] | (DWORD)names[1] << 8;
                    if (!c) break;
                    if (k == 255) memmove(name, name + 1, --k);
                    name[k++] = (char)(c < 128 ? c : '_');
                }
                names += 2;
                name[k] = 0;
                if (empty[i]) continue;
                while (fold < z->nfold && infold >= z->files[fold]) infold = 0, fold++;
                if (sub >= z->nsub) goto done;
                if (PackWant(name) && z->sub[sub]) PackAdd(list, count, name, base, z->sub[sub]);
                base += z->sub[sub++], infold++;
            }
            ok = TRUE;
        } else goto done;
    }
done:
    CoreFree(head), CoreFree(empty), CoreFree(z);
    if (!ok && !s_packErr[0]) s_packErr = "the file is damaged or not supported";
    return ok && !in->bad && !out->bad;
}

/* unpacks the archive in to out; the files' places go to list */
static BOOL PackRead(Pf *in, Pf *out, PackFile *list, DWORD *count)
{
    BYTE h[6];
    BOOL ok;
    *count = 0, s_packErr = "", s_packDone = s_packTotal = 0;
    if (in->size < 32) {
        s_packErr = "it is not a .zip or .7z file";
        return FALSE;
    }
    PfGet(in, 0, h, 6);
    if (h[0] == 'P' && h[1] == 'K') ok = ZipRead(in, out, list, count);
    else if (!memcmp(h, "7z\xBC\xAF\x27\x1C", 6)) ok = SevenRead(in, out, list, count);
    else {
        s_packErr = !memcmp(h, "Rar!", 4) ? ".rar files are not supported, only .zip and .7z" : "it is not a .zip or .7z file";
        return FALSE;
    }
    if (!ok && !s_packErr[0]) s_packErr = "the file is damaged";
    return ok;
}
