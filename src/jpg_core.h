/* A small JPEG reader for the mods' pictures (baseline and progressive, 8 bits, 1 or 3 colors),
 * scaled down to fit a box. Plain C over CoreAlloc / CoreFree; tools/test_modcore.c runs it on the
 * PC. The data comes from the network: every read and index is checked. */
#define JPG_MAX_SIDE 4096
#define JPG_MAX_PIXELS 2100000      /* 1920 x 1080 */

typedef struct { int maxcode[18], valptr[17]; BYTE vals[256]; BYTE ok; } JpgHuff;
typedef struct {
    BYTE id, h, v, tq, td, ta;
    DWORD bw, bh;        /* blocks in memory (whole MCUs) */
    DWORD w, hgt;        /* blocks the picture needs */
    short *coef;         /* 64 a block, then the 8-bit samples, in place */
    int pred;
} JpgComp;
typedef struct {
    const BYTE *p, *end;
    DWORD bits, nbits;
    WORD q[4][64];
    JpgHuff huff[2][4];
    JpgComp c[3];
    DWORD nc, w, h, hm, vm, restart, eob;
    BYTE progressive, strip;     /* strip: coef holds one row of MCUs, made into pixels at once */
    /* the picture that is made: outW x outH, row by row */
    DWORD *out, pitch, boxW, boxH, outW, outH, outY;
    int *sum;                    /* outW x 3: what the lines of the row add up to */
    int cs[64];
} Jpg;

static const BYTE JPG_ZIG[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

static DWORD JpgBit(Jpg *j)
{
    if (!j->nbits) {
        DWORD c = 0;
        if (j->p < j->end) {
            c = *j->p;
            if (c != 0xFF) j->p++;
            else if (j->p + 1 < j->end && !j->p[1]) j->p += 2;
            else c = 0;          /* a marker: zeros from here on */
        }
        j->bits = c, j->nbits = 8;
    }
    return (j->bits >> --j->nbits) & 1;
}
static int JpgBits(Jpg *j, DWORD n)
{
    int v = 0;
    while (n--) v = v << 1 | (int)JpgBit(j);
    return v;
}
/* n bits as a signed value */
static int JpgValue(Jpg *j, DWORD n)
{
    int v = JpgBits(j, n);
    return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}
static int JpgSymbol(Jpg *j, const JpgHuff *h)
{
    int code = 0, n;
    for (n = 1; n <= 16; n++) {
        code = code << 1 | (int)JpgBit(j);
        if (code <= h->maxcode[n]) return h->vals[(h->valptr[n] + code) & 255];
    }
    return 0;
}

/* one block of a scan: coefficients ss..se, bit al (ah: refine) */
static void JpgBlock(Jpg *j, JpgComp *c, short *b, int ss, int se, int ah, int al)
{
    const JpgHuff *ac = &j->huff[1][c->ta];
    int k = ss, s, r, p1 = 1 << al;
    if (!k) {
        if (ah) {
            if (JpgBit(j)) b[0] |= (short)p1;
        } else {
            s = JpgSymbol(j, &j->huff[0][c->td]) & 15;
            c->pred += JpgValue(j, s);
            b[0] = (short)(c->pred * p1);
        }
        k = 1;
    }
    if (k > se) return;
    if (!ah) {
        if (j->eob) {
            j->eob--;
            return;
        }
        for (; k <= se; k++) {
            s = JpgSymbol(j, ac), r = s >> 4, s &= 15;
            if (s) {
                k += r;
                r = JpgValue(j, s);
                if (k <= se) b[JPG_ZIG[k]] = (short)(r * p1);
            } else if (r == 15) k += 15;
            else {
                j->eob = (1u << r) - 1 + (DWORD)JpgBits(j, r);
                return;
            }
        }
        return;
    }
    if (!j->eob)
        for (; k <= se; k++) {
            int val = 0;
            s = JpgSymbol(j, ac), r = s >> 4, s &= 15;
            if (s) val = JpgBit(j) ? p1 : -p1;
            else if (r < 15) {
                j->eob = (1u << r) + (DWORD)JpgBits(j, r);
                break;
            }
            for (; k <= se; k++) {
                short *q = &b[JPG_ZIG[k]];
                if (*q) {
                    if (JpgBit(j) && !(*q & p1)) *q = (short)(*q + (*q > 0 ? p1 : -p1));
                } else if (!r--) {
                    if (val) *q = (short)val;
                    break;
                }
            }
        }
    if (j->eob) {
        for (; k <= se; k++) {
            short *q = &b[JPG_ZIG[k]];
            if (*q && JpgBit(j) && !(*q & p1)) *q = (short)(*q + (*q > 0 ? p1 : -p1));
        }
        j->eob--;
    }
}

static BOOL JpgStart(Jpg *j, BOOL strip);
static void JpgRow(Jpg *j, DWORD y);
static BOOL JpgScan(Jpg *j, const BYTE *s, DWORD n)
{
    JpgComp *in[3];
    DWORD k, i, x, y, nx, ny, left;
    int ss, se, ah, al;
    if (n < 1 || s[0] < 1 || s[0] > j->nc || n < 4u + 2 * s[0]) return FALSE;
    k = s[0];
    ss = s[1 + k * 2], se = s[2 + k * 2], ah = s[3 + k * 2] >> 4, al = s[3 + k * 2] & 15;
    if (!j->progressive) ss = 0, se = 63, ah = al = 0;
    if (ss > se || se > 63 || al > 13 || (j->progressive && (ss ? k > 1 : se > 0))) return FALSE;
    for (i = 0; i < k; i++) {
        BYTE t = s[2 + i * 2];
        for (x = 0; x < j->nc && j->c[x].id != s[1 + i * 2]; x++) {}
        if (x == j->nc || (t >> 4) > 3 || (t & 15) > 3) return FALSE;
        in[i] = &j->c[x];
        in[i]->td = t >> 4, in[i]->ta = t & 15;
        if ((!ss && !ah && !j->huff[0][t >> 4].ok) || (se && !j->huff[1][t & 15].ok)) return FALSE;
    }
    if (j->strip || (!j->sum && !JpgStart(j, !j->progressive && k == j->nc))) return FALSE;
    for (i = 0; i < j->nc; i++) j->c[i].pred = 0;
    j->nbits = j->eob = 0;
    nx = k == 1 ? in[0]->w : (j->w + 8 * j->hm - 1) / (8 * j->hm);
    ny = k == 1 ? in[0]->hgt : (j->h + 8 * j->vm - 1) / (8 * j->vm);
    left = j->restart;
    for (y = 0; y < ny; y++) {
        DWORD my = j->strip ? 0 : y;
        for (x = 0; x < nx; x++) {
            if (j->restart && !left--) {
                j->nbits = j->eob = 0;
                while (j->p + 1 < j->end && !(j->p[0] == 0xFF && j->p[1] && j->p[1] != 0xFF)) j->p++;
                if (j->p + 1 < j->end && (j->p[1] & 0xF8) == 0xD0) j->p += 2;
                for (i = 0; i < j->nc; i++) j->c[i].pred = 0;
                left = j->restart - 1;
            }
            if (k == 1) JpgBlock(j, in[0], in[0]->coef + (my * in[0]->bw + x) * 64, ss, se, ah, al);
            else
                for (i = 0; i < k; i++) {
                    DWORD u, v;
                    for (v = 0; v < in[i]->v; v++)
                        for (u = 0; u < in[i]->h; u++)
                            JpgBlock(j, in[i], in[i]->coef + ((my * in[i]->v + v) * in[i]->bw + x * in[i]->h + u) * 64, ss, se, ah, al);
                }
        }
        if (j->strip) JpgRow(j, y);
    }
    return TRUE;
}

/* cos(k pi / 16) * 4096 */
static int JpgCos(DWORD k)
{
    static const int C[9] = {4096, 4017, 3784, 3406, 2896, 2276, 1567, 799, 0};
    k &= 31;
    return k <= 8 ? C[k] : k <= 16 ? -C[16 - k] : k <= 24 ? -C[k - 16] : C[32 - k];
}
/* a block's coefficients to its 64 samples (0..255), in place */
static void JpgIdct(short *b, const WORD *q, const int *cs)
{
    int t[64], x, u, v, y;
    for (v = 0; v < 8; v++)
        for (x = 0; x < 8; x++) {
            int a = 0;
            for (u = 0; u < 8; u++) if (b[v * 8 + u]) a += b[v * 8 + u] * (int)q[v * 8 + u] * cs[u * 8 + x] >> 3;
            t[v * 8 + x] = a;   /* * 4096 * 2 / 8 = * 1024 */
        }
    for (x = 0; x < 8; x++)
        for (y = 0; y < 8; y++) {
            int a = 0;
            for (v = 0; v < 8; v++) a += (t[v * 8 + x] >> 4) * cs[v * 8 + y] >> 4;   /* * 64, * 4096 * 2, / 16 */
            a = ((a + (1 << 14)) >> 15) + 128;
            b[y * 8 + x] = (short)(a < 0 ? 0 : a > 255 ? 255 : a);
        }
}

static BOOL JpgFrame(Jpg *j, const BYTE *s, DWORD n)
{
    DWORD i, mx, my;
    if (j->nc || n < 6 || s[0] != 8 || (s[5] != 1 && s[5] != 3) || n < 6u + 3 * s[5]) return FALSE;
    j->h = (DWORD)s[1] << 8 | s[2], j->w = (DWORD)s[3] << 8 | s[4];
    if (!j->w || !j->h || j->w > JPG_MAX_SIDE || j->h > JPG_MAX_SIDE || j->w * j->h > JPG_MAX_PIXELS) return FALSE;
    j->hm = j->vm = 1;
    for (i = 0; i < s[5]; i++) {
        JpgComp *c = &j->c[i];
        c->id = s[6 + i * 3], c->h = s[7 + i * 3] >> 4, c->v = s[7 + i * 3] & 15, c->tq = s[8 + i * 3];
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->tq > 3) return FALSE;
        if (s[5] == 1) c->h = c->v = 1;
        if (c->h > j->hm) j->hm = c->h;
        if (c->v > j->vm) j->vm = c->v;
    }
    mx = (j->w + 8 * j->hm - 1) / (8 * j->hm), my = (j->h + 8 * j->vm - 1) / (8 * j->vm);
    for (i = 0; i < s[5]; i++) {
        JpgComp *c = &j->c[i];
        c->bw = mx * c->h, c->bh = my * c->v;
        c->w = ((j->w * c->h + j->hm - 1) / j->hm + 7) / 8, c->hgt = ((j->h * c->v + j->vm - 1) / j->vm + 7) / 8;
    }
    j->nc = s[5];
    return TRUE;
}

static BOOL JpgTables(Jpg *j, BYTE m, const BYTE *s, DWORD n)
{
    DWORD i, k;
    while (n) {
        if (m == 0xDB) {
            DWORD wide = s[0] >> 4, t = s[0] & 15;
            if (t > 3 || n < 1 + 64 * (wide ? 2u : 1u)) return FALSE;
            for (i = 0; i < 64; i++) j->q[t][JPG_ZIG[i]] = (WORD)(wide ? s[1 + i * 2] << 8 | s[2 + i * 2] : s[1 + i]);
            i = 1 + 64 * (wide ? 2 : 1);
        } else {
            JpgHuff *h;
            int code = 0;
            if (n < 17 || (s[0] >> 4) > 1 || (s[0] & 15) > 3) return FALSE;
            h = &j->huff[s[0] >> 4][s[0] & 15];
            for (i = 1, k = 0; i <= 16; i++) {
                h->valptr[i] = (int)k - code;
                code += s[i], k += s[i];
                h->maxcode[i] = s[i] ? code - 1 : -1;
                code <<= 1;
            }
            if (k > 256 || n < 17 + k) return FALSE;
            memcpy(h->vals, s + 17, k);
            h->ok = 1;
            i = 17 + k;
        }
        s += i, n -= i;
    }
    return TRUE;
}

static int JpgClip(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* before the first scan: the size of the picture and the memory. A strip needs little: a whole picture of 1280 x 720 is 5.5 MB,
 * and the console has no more than a few. Progressive pictures come in layers, so they need all of it */
static BOOL JpgStart(Jpg *j, BOOL strip)
{
    DWORD i, x, w = j->boxW, h = (j->h * j->boxW + j->w / 2) / j->w;
    if (h > j->boxH) h = j->boxH, w = (j->w * j->boxH + j->h / 2) / j->h;
    if (w > j->w) w = j->w, h = j->h;   /* never larger than it is */
    if (!w) w = 1;
    if (!h) h = 1;
    j->outW = w, j->outH = h, j->outY = 0;
    for (i = 0; i < 8; i++) for (x = 0; x < 8; x++) j->cs[i * 8 + x] = i ? JpgCos((2 * x + 1) * i) : 2896;
    for (i = 0; i < j->nc; i++) {
        JpgComp *c = &j->c[i];
        DWORD size = c->bw * (strip ? c->v : c->bh) * 64 * sizeof(short);
        if ((c->coef = (short *)CoreAlloc(size)) == NULL) return FALSE;
        memset(c->coef, 0, size);
    }
    if ((j->sum = (int *)CoreAlloc(w * 3 * sizeof(int))) == NULL) return FALSE;
    memset(j->sum, 0, w * 3 * sizeof(int));
    j->strip = (BYTE)strip;
    return TRUE;
}

/* the row y of MCUs: its samples, then every line goes into the sums of the pixels it belongs to */
static void JpgRow(Jpg *j, DWORD y)
{
    DWORD i, k, x, u, top = y * 8 * j->vm, line;
    for (i = 0; i < j->nc; i++) {
        JpgComp *c = &j->c[i];
        short *b = c->coef + (j->strip ? 0 : y * c->v * c->bw * 64);
        for (k = 0; k < c->bw * c->v; k++) JpgIdct(b + k * 64, j->q[c->tq], j->cs);
    }
    for (line = 0; line < 8 * j->vm && top + line < j->h && j->outY < j->outH; line++) {
        DWORD y0 = j->outY * j->h / j->outH, y1 = (j->outY + 1) * j->h / j->outH;
        for (i = 0; i < j->nc; i++) {
            const JpgComp *c = &j->c[i];
            DWORD cy = line * c->v / j->vm;
            const short *b = c->coef + (((j->strip ? 0 : y * c->v) + (cy >> 3)) * c->bw) * 64 + (cy & 7) * 8;
            for (x = 0; x < j->outW; x++) {
                DWORD x1 = (x + 1) * j->w / j->outW;
                int s = 0;
                for (u = x * j->w / j->outW; u < x1; u++) {
                    DWORD cx = u * c->h / j->hm;
                    s += b[(cx >> 3) * 64 + (cx & 7)];
                }
                j->sum[x * 3 + i] += s;
            }
        }
        if (top + line + 1 < y1) continue;
        for (x = 0; x < j->outW; x++) {
            int *s = j->sum + x * 3, cnt = (int)(((x + 1) * j->w / j->outW - x * j->w / j->outW) * (y1 - y0)), r, g, b;
            for (i = 0; i < j->nc; i++) s[i] = (s[i] * 16 + cnt / 2) / cnt;   /* four more bits */
            if (j->nc == 1) r = g = b = s[0] >> 4;
            else {
                int cb = s[1] - 128 * 16, cr = s[2] - 128 * 16, l = s[0] * 1024 + 8192;
                r = (l + 1436 * cr) >> 14, g = (l - 352 * cb - 731 * cr) >> 14, b = (l + 1815 * cb) >> 14;
            }
            j->out[j->outY * j->pitch + x] = 0xFF000000u | (DWORD)JpgClip(r) << 16 | (DWORD)JpgClip(g) << 8 | (DWORD)JpgClip(b);
            s[0] = s[1] = s[2] = 0;
        }
        j->outY++;
    }
    if (j->strip) for (i = 0; i < j->nc; i++) memset(j->c[i].coef, 0, j->c[i].bw * j->c[i].v * 64 * sizeof(short));
}

/* the file p as ARGB in out (pitch pixels a row, only written to), fitted into boxW x boxH; its size goes to w, h */
static BOOL JpgFit(const BYTE *p, DWORD n, DWORD *out, DWORD pitch, DWORD boxW, DWORD boxH, DWORD *w, DWORD *h)
{
    Jpg *j = (Jpg *)CoreAlloc(sizeof(Jpg));
    DWORD i, k, y, scans = 0;
    BOOL ok = FALSE, bad = FALSE;
    *w = *h = 0;
    if (!j) return FALSE;
    memset(j, 0, sizeof *j);
    j->p = p, j->end = p + n;
    j->out = out, j->pitch = pitch, j->boxW = boxW, j->boxH = boxH;
    if (n < 4 || p[0] != 0xFF || p[1] != 0xD8) bad = TRUE;
    else j->p += 2;
    while (!bad) {
        BYTE m;
        const BYTE *s;
        while (j->p + 3 < j->end && !(j->p[0] == 0xFF && j->p[1] && j->p[1] != 0xFF && (j->p[1] & 0xF8) != 0xD0)) j->p++;
        if (j->p + 3 >= j->end || (m = j->p[1]) == 0xD9) break;
        s = j->p + 4, k = (DWORD)j->p[2] << 8 | j->p[3];
        if (k < 2 || (DWORD)(j->end - j->p) < k + 2) break;
        j->p += k + 2, k -= 2;
        if (m == 0xDB || m == 0xC4) bad = !JpgTables(j, m, s, k);
        else if (m == 0xDD && k >= 2) j->restart = (DWORD)s[0] << 8 | s[1];
        else if (m == 0xC0 || m == 0xC1 || m == 0xC2) j->progressive = m == 0xC2, bad = !JpgFrame(j, s, k);
        else if (m > 0xC2 && m < 0xD0 && m != 0xC8 && m != 0xCC) bad = TRUE;   /* lossless, arithmetic */
        else if (m == 0xDA) {
            if (++scans > 40 || !j->nc || !JpgScan(j, s, k)) bad = TRUE;
            else ok = TRUE;
            if (j->strip) break;
        }
    }
    if (ok) {
        if (!j->strip) for (y = 0; y * 8 * j->vm < j->h; y++) JpgRow(j, y);
        *w = j->outW, *h = j->outH;
    }
    CoreFree(j->sum);
    for (i = 0; i < 3; i++) CoreFree(j->c[i].coef);
    CoreFree(j);
    return ok;
}
