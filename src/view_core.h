/* 1.0: a costume's picture for the MODS page, drawn by the processor from its .tpr / .cat (the mods
 * folder's, or the game's own out of its .afs archives) into plain pixels. Nothing here touches the
 * game's model or drawing code. Standing in its bind pose, high detail tier, colour textures only.
 * Plain C over the calls mod_core.h names, plus
 *   BOOL OsOpenGame(const char *name, OsFile *f);   (a file of the game's folder)
 *   const BYTE *GameImage(DWORD address);           (the game's memory, 0x82......)
 * tools/test_modcore.c runs it on the PC (view). Files are read big endian and every offset is checked. */

/* ---- where a file is */
typedef struct { OsFile f; DWORD at, size; BOOL open; } Src;
#define GF_FILES 0x82C3B2E8  /* file number -> {archive, -, index16} */
#define MV_MATS_ALL  0x821F0C48  /* the materials the game changes in every costume (MvMats), */
#define MV_MATS_CHAR 0x821F3108  /* and in a character's: 25 pointers */
#define GF_NAMES 0x82C5BC10  /* file number -> its path */
#define GF_COUNT 1640
static const char *const GF_AFS[10] = {"avt", "stg", "anm", "chrone", "chrtwo", "chrthree", "cmn", "mot", "snd", "spr"};

static BOOL SrcRead(Src *s, DWORD at, void *p, DWORD n)
{
    return at <= s->size && n <= s->size - at && OsRead(&s->f, s->at + at, p, n);
}
static void SrcClose(Src *s) { if (s->open) OsClose(&s->f); s->open = FALSE; }

static BOOL SrcMod(const char *name, Src *s)
{
    memset(s, 0, sizeof *s);
    if (!name[0] || strpbrk(name, "/\\:") || !OsOpen(name, FALSE, &s->f)) return FALSE;
    s->size = s->f.size;
    return s->open = TRUE;
}

/* one of the game's own files by its name without folders, e.g. "kas01.tpr" */
static BOOL SrcGame(const char *name, Src *s)
{
    DWORD i, k = (DWORD)strlen(name), n;
    memset(s, 0, sizeof *s);
    for (i = 0; i < GF_COUNT; i++) {
        DWORD a = NGetB(GameImage(GF_NAMES + i * 4));
        const char *p;
        const BYTE *e;
        BYTE w[8];
        char afs[16];
        if (a < 0x82000000 || a >= 0x82F60000) continue;
        p = (const char *)GameImage(a), n = (DWORD)strlen(p);
        if (n <= k || _stricmp(p + n - k, name) || (p[n - k - 1] != '\\' && p[n - k - 1] != '/')) continue;
        e = GameImage(GF_FILES + i * 4);
        if (e[0] > 9) return FALSE;
        _snprintf(afs, sizeof afs, "%s.afs", GF_AFS[e[0]]);
        if (!OsOpenGame(afs, &s->f)) return FALSE;
        n = 8 + 8 * ((DWORD)e[2] << 8 | e[3]);
        if (OsRead(&s->f, n, w, 8)) {
            s->at = NGetL(w), s->size = NGetL(w + 4);
            if (s->at <= s->f.size && s->size <= s->f.size - s->at) return s->open = TRUE;
        }
        OsClose(&s->f);
        return FALSE;
    }
    return FALSE;
}

/* ---- pictures of a package (XPR2) */
typedef struct { DWORD fmt, off, w, h, pitch, tiled, cx, cy, swz, px, py; } PkTex;   /* px, py: where in its block of 32 x 32 a small one is */
static void PkRead(const BYTE *rec, PkTex *t)
{
    DWORD w0 = NGetB(rec + 16), w1 = NGetB(rec + 20), w2 = NGetB(rec + 24);
    t->fmt = w1 & 63, t->off = w1 & 0xFFFFF000, t->w = (w2 & 0x1FFF) + 1, t->h = ((w2 >> 13) & 0x1FFF) + 1;
    t->pitch = ((w0 >> 22) & 0x1FF) * 32, t->tiled = w0 >> 31;
    /* one with a side of 16 or less lies with its smaller copies (packed mips), 16 texels in */
    t->px = t->py = 0;
    if (NGetB(rec + 36) & 0x800 && (t->w <= 16 || t->h <= 16)) *(t->w > t->h ? &t->py : &t->px) = 16;
    t->cx = (w0 >> 10) & 7, t->cy = (w0 >> 13) & 7, t->swz = (NGetB(rec + 28) >> 1) & 0xFFF;
}
/* a texel (or block) in a tiled picture, width texels (blocks) wide */
static DWORD PkTiled(DWORD x, DWORD y, DWORD width, DWORD lb)
{
    DWORD al = (width + 31) & ~31u, macro = ((x >> 5) + (y >> 5) * (al >> 5)) << (lb + 7);
    DWORD micro = ((x & 7) + ((y & 6) << 2)) << lb;
    DWORD off = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + lb)) + ((y & 1) << 4);
    return (((off & ~511u) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> lb;
}

static void PkBlock(const BYTE *b, DWORD fmt, BYTE px[16][4])   /* A R G B */
{
    const BYTE *c = fmt == 18 ? b : b + 8;
    DWORD c0 = (DWORD)c[0] << 8 | c[1], c1 = (DWORD)c[2] << 8 | c[3], i, k, bits;
    int p[4][4];
    p[0][1] = (int)(c0 >> 11) * 255 / 31, p[0][2] = (int)((c0 >> 5) & 63) * 255 / 63, p[0][3] = (int)(c0 & 31) * 255 / 31;
    p[1][1] = (int)(c1 >> 11) * 255 / 31, p[1][2] = (int)((c1 >> 5) & 63) * 255 / 63, p[1][3] = (int)(c1 & 31) * 255 / 31;
    p[0][0] = p[1][0] = p[2][0] = p[3][0] = 255;
    for (k = 1; k < 4; k++) {
        if (fmt != 18 || c0 > c1) p[2][k] = (2 * p[0][k] + p[1][k]) / 3, p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
        else p[2][k] = (p[0][k] + p[1][k]) / 2, p[3][k] = 0, p[3][0] = 0;
    }
    bits = (DWORD)c[4] << 8 | c[5] | (DWORD)c[6] << 24 | (DWORD)c[7] << 16;
    for (i = 0; i < 16; i++, bits >>= 2) for (k = 0; k < 4; k++) px[i][k] = (BYTE)p[bits & 3][k];
    if (fmt == 20) {
        int a[8];
        DWORD lo, hi;
        a[0] = b[1], a[1] = b[0];
        for (i = 2; i < 8; i++)
            a[i] = a[0] > a[1] ? ((8 - (int)i) * a[0] + ((int)i - 1) * a[1]) / 7
                               : i < 6 ? ((6 - (int)i) * a[0] + ((int)i - 1) * a[1]) / 5 : i == 6 ? 0 : 255;
        lo = b[3] | (DWORD)b[2] << 8 | (DWORD)b[5] << 16, hi = b[4] | (DWORD)b[7] << 8 | (DWORD)b[6] << 16;
        for (i = 0; i < 8; i++) px[i][0] = (BYTE)a[(lo >> (3 * i)) & 7], px[i + 8][0] = (BYTE)a[(hi >> (3 * i)) & 7];
    } else if (fmt == 19) {
        for (i = 0; i < 16; i++) {
            DWORD v = (DWORD)b[(i / 4) * 2] << 8 | b[(i / 4) * 2 + 1];
            px[i][0] = (BYTE)(((v >> ((i & 3) * 4)) & 15) * 17);
        }
    }
}

/* the picture as ARGB, each side divided by 1 << shift (averaged); NULL: not one it can read */
static DWORD *PkDecode(Src *s, DWORD data, const PkTex *t, DWORD shift, BYTE *clear)
{
    DWORD bs = t->fmt == 18 ? 8 : t->fmt == 19 || t->fmt == 20 ? 16 : t->fmt == 6 ? 4 : 0, lb = bs == 8 ? 3 : bs == 16 ? 4 : 2;
    DWORD unit = bs == 4 ? 1 : 4, bx = t->px / unit, by = t->py / unit, bw, bh, pitch, size, ow, oh, x, y, i, k, seen = 0;
    BYTE *raw = NULL, px[16][4];
    WORD *sum = NULL;
    DWORD *out = NULL;
    if (!bs || t->w > 2048 || t->h > 2048) return NULL;
    bw = (t->w + unit - 1) / unit, bh = (t->h + unit - 1) / unit;
    pitch = (bw + bx + 31) & ~31u;
    if (t->pitch / unit > pitch) pitch = t->pitch / unit;
    size = pitch * (t->tiled ? (bh + by + 31) & ~31u : bh + by) * bs;
    if (data > s->size || t->off >= s->size - data) return NULL;
    if (size > s->size - data - t->off) size = s->size - data - t->off;   /* the last picture may be cut */
    ow = t->w >> shift, oh = t->h >> shift;
    if (!ow) ow = 1;
    if (!oh) oh = 1;
    raw = (BYTE *)CoreAlloc(size), out = (DWORD *)CoreAlloc(ow * oh * 4), sum = (WORD *)CoreAlloc(ow * 4 * sizeof(WORD));
    if (!raw || !out || !sum || !SrcRead(s, data + t->off, raw, size)) {
        CoreFree(raw), CoreFree(out), CoreFree(sum);
        return NULL;
    }
    if (bs == 4 || shift < 2) {   /* whole texels: straight into out, then the averaging */
        DWORD *full = shift ? (DWORD *)CoreAlloc(t->w * t->h * 4) : out;
        if (!full) {
            CoreFree(raw), CoreFree(out), CoreFree(sum);
            return NULL;
        }
        for (y = 0; y < bh; y++)
            for (x = 0; x < bw; x++) {
                DWORD at = (t->tiled ? PkTiled(x + bx, y + by, pitch, lb) : (y + by) * pitch + x + bx) * bs;
                if (at + bs > size) {
                    for (i = 0; i < unit * unit; i++)
                        if (x * unit + i % unit < t->w && y * unit + i / unit < t->h) full[(y * unit + i / unit) * t->w + x * unit + i % unit] = 0xFF808080;
                    continue;
                }
                if (bs == 4) {
                    full[y * t->w + x] = NGetB(raw + at);
                    continue;
                }
                PkBlock(raw + at, t->fmt, px);
                for (i = 0; i < 16; i++)
                    if (x * 4 + (i & 3) < t->w && y * 4 + i / 4 < t->h) full[(y * 4 + i / 4) * t->w + x * 4 + (i & 3)] = NGetB(px[i]);
            }
        if (shift) {
            DWORD n = 1u << shift;
            for (y = 0; y < oh; y++)
                for (x = 0; x < ow; x++) {
                    DWORD c[4] = {0, 0, 0, 0}, cnt = 0, u, v;
                    for (v = y * n; v < (y + 1) * n && v < t->h; v++)
                        for (u = x * n; u < (x + 1) * n && u < t->w; u++, cnt++)
                            for (k = 0; k < 4; k++) c[k] += (full[v * t->w + u] >> (24 - 8 * k)) & 255;
                    if (!cnt) cnt = 1;
                    out[y * ow + x] = c[0] / cnt << 24 | c[1] / cnt << 16 | c[2] / cnt << 8 | c[3] / cnt;
                }
            CoreFree(full);
        }
    } else {                      /* a block is one texel or less */
        DWORD n = 1u << (shift - 2);
        for (y = 0; y < oh; y++)
            for (x = 0; x < ow; x++) {
                DWORD c[4] = {0, 0, 0, 0}, cnt = 0, u, v;
                for (v = y * n; v < (y + 1) * n && v < bh; v++)
                    for (u = x * n; u < (x + 1) * n && u < bw; u++) {
                        DWORD at = (t->tiled ? PkTiled(u + bx, v + by, pitch, lb) : (v + by) * pitch + u + bx) * bs;
                        if (at + bs > size) continue;
                        PkBlock(raw + at, t->fmt, px);
                        for (i = 0; i < 16; i++, cnt++) for (k = 0; k < 4; k++) c[k] += px[i][k];
                    }
                if (!cnt) cnt = 1;
                out[y * ow + x] = c[0] / cnt << 24 | c[1] / cnt << 16 | c[2] / cnt << 8 | c[3] / cnt;
            }
    }
    CoreFree(raw), CoreFree(sum);
    if (t->swz != 0x688 && bs != 4)   /* the picture's channels are swapped around (fetch constant) */
        for (i = 0; i < ow * oh; i++) {
            DWORD v[6], o = 0;
            v[0] = (out[i] >> 16) & 255, v[1] = (out[i] >> 8) & 255, v[2] = out[i] & 255, v[3] = out[i] >> 24, v[4] = 0, v[5] = 255;
            for (k = 0; k < 4; k++) {
                DWORD f = (t->swz >> (3 * k)) & 7, sh = k == 3 ? 24 : 16 - 8 * k;
                o |= (f < 6 ? v[f] : (out[i] >> sh) & 255) << sh;
            }
            out[i] = o;
        }
    for (i = 0; i < ow * oh; i++) seen |= ~out[i] >> 24;
    *clear = seen > 8;
    return out;
}

/* ---- the model */
#define MV_PARTS 2               /* the costume and its extra part (hair) */
#ifndef MV_FLIP
#define MV_FLIP 1.0f
#endif
#define MV_TEX_BYTES 0x600000    /* what the pictures may take; larger ones are halved until they fit */
#define MV_FX_BYTES 0x300000     /* and the normal maps, reflections and masks */
#define MV_N 1023                /* a normal's length in MvVert */
typedef struct { float p[3]; short n[3]; WORD lit; float u, v; } MvVert;
typedef struct MvPt { float x, y, z, l, u, v, g, b; } MvPt;   /* l, g, b: the light in red, green and blue */
typedef struct { MvVert *v; WORD *ix; DWORD nv, ni; float *wt; WORD bone[4]; struct MvPt *pt; float mid[3], ball;
    signed char *tg; float *uv[2]; struct MvEx *ex; BYTE want; } MvBuf;   /* wt: 4 weights a vertex (only with Mv.skin); mid, ball: a ball around a room's */
typedef struct { DWORD buf, first, count; int tex; BYTE blend, add, test, ref, cull, shadow; float col[3];
    /* what the game's material adds (MvShine): which of the MvEx values it needs, the pictures beside the colour's */
    WORD obj, nr;                                 /* object, and which of its meshes (material = lines) */
    BYTE sh, need, mode, uset[4]; int lay[4];     /* shader; second colour, normal map, mask, reflection: picture and uv set */
    float spec[4], mat[8]; DWORD key; int si[3]; const BYTE *pw; } MvMesh;
typedef struct { DWORD *px; DWORD w, h, cx, cy; DWORD *lv[4]; BYTE clear; } MvTex;   /* lv: the picture at 1, 1/2, 1/4, 1/8 */
enum { ML_TWO, ML_NRM, ML_MASK, ML_ENV };
/* a point's values for that: the light's halfway direction against the normal (h), light and halfway along
 * the normal map's two axes, and two more places in pictures */
typedef struct MvEx { float h, lt, lb, ht, hb, a[2], b[2]; } MvEx;
#define MX_H 1
#define MX_T 2
#define MX_P 64                  /* a picture beside the colour's, wherever its place is */
#define MX_A 4
#define MX_B 8
#define MX_ENV 16                /* a is the place in the reflection */
typedef struct { MvBuf *buf; DWORD nbuf; MvMesh *mesh; DWORD nmesh; MvTex *tex; DWORD ntex; BYTE *pw; } MvPart;
typedef struct {
    MvPart part[MV_PARTS];
    float lo[3], hi[3];
    float *z;                    /* zn floats */
    DWORD w, h, zn;
    float slot[256][16];         /* the matrices of the costume's slots, for the extra parts */
    DWORD back;
    BOOL glass;                  /* Alpha-152's look: what is behind, times tint, and the aura at the edges */
    float tint[3], aura[3];
    DWORD aur[3];
    BYTE slotOn[256];
    BOOL shine;                  /* specular, normal maps, reflections (MvShine) */
    BOOL lite;                   /* while it moves, when all of that takes too long: no normal maps */
    int chr;                     /* whose colour list of the game applies, -1 none */
    BOOL skin;                   /* keep weights and bones (nik_core.h) */
    BOOL all;                    /* every object of the file, not only the first tree (a room) */
    BOOL cam;                    /* a camera instead of the flat view (MvDraw: zoom is how far, angle the turn) */
    float camY, camPitch, camFocal;   /* what it looks at, from how high, and pixels a metre at a metre */
    float amb[2][3], dcol[4][3], dway[4][3];   /* the game's lights of this fighter (MvLights), +z towards the eye */
    BOOL lamps;
    float key[2][3], half[2][3], kcol[2][3], keyl;   /* [1]: for the normal mapped ones */
    const DWORD *pic;            /* what is behind instead of `back`: w * h pixels */
    MvEx *ex;                    /* the points' values for MvShine's things */
    void *work;                  /* MvDraw's: the points and triangles of a picture */
    DWORD workN;
    DWORD tris, verts, bytes;
    const char *err;
} Mv;

static float MvF32(const BYTE *p) { union { DWORD d; float f; } u; u.d = NGetB(p); return u.f; }
static float MvF16(const BYTE *p)
{
    DWORD h = (DWORD)p[0] << 8 | p[1], e = (h >> 10) & 31, m = h & 1023;
    union { DWORD d; float f; } u;
    if (!e) return (h & 0x8000 ? -1.0f : 1.0f) * m / 16777216.0f;
    if (e == 31) return 0;   /* (the console's half floats have no infinity: far outside any use here) */
    u.d = (h & 0x8000) << 16 | (e + 112) << 23 | m << 13;
    return u.f;
}
/* out = a then b (rows, as the files have them); out may be a */
static void MvMul(const float *a, const float *b, float *out)
{
    float r[16];
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    memcpy(out, r, sizeof r);
}
static BOOL MvOk(float f) { return f > -1000.0f && f < 1000.0f; }

/* the header: a chunk (0x2C bytes at least) at o; its children */
typedef struct { const BYTE *b; DWORD n; } MvHead;
static DWORD MvCount(const MvHead *h, DWORD o) { DWORD c = o + 0x2C <= h->n ? NGetB(h->b + o + 0x14) : 0; return c < 0x4000 ? c : 0; }
#if defined _XBOX && !defined DOA4_TITLE   /* (reading models: small rather than fast in the DashLaunch build) */
#pragma optimize("s", on)
#endif
static DWORD MvChild(const MvHead *h, DWORD o, DWORD i)
{
    DWORD t = o + NGetB(h->b + o + 0x20) + 4 * i, c;
    if (t < o || t + 4 > h->n) return 0;
    c = o + NGetB(h->b + t);
    return c > o && c + 0x2C <= h->n ? c : 0;
}

/* .cat: what the game draws of the high detail tier, as 82352A00 walks its program (command 0x200) with
 * variant 0: object -> slot (0xFF none), which objects are drawn. A thing that hangs under one of them is not
 * drawn for that: spare eyes, necks and skirts of the file stay hidden. What swings (hair, bows, breasts)
 * is not in the program but named by the swing records (header + 8): hang gets their bone and place.
 * FALSE = no use */
typedef struct { BYTE on, slot; float at[3]; } MvHang;
static BOOL MvCatIf(const BYTE *p)   /* a condition's outcome for variant 0 in a fight between two */
{
    DWORD i, n = (*p >> 6);
    BOOL any = FALSE;
    if (*p == 0x47 || *p == 0x87 || *p == 0xC7) {
        for (i = 1; i <= n; i++) if (p[i] == 0) any = TRUE;
        return any;
    }
    if (*p == 0x48 || *p == 0x88 || *p == 0xC8) {
        for (i = 1; i <= n; i++) if (p[i] == 0) any = TRUE;
        return !any;
    }
    for (i = 1; i <= n; i++) if (p[i] == 1) any = TRUE;
    return *p & 1 ? any : !any;   /* 0x45.. the case, 0x46.. not */
}
static void MvCatHang(MvHang *h, DWORD o, DWORD objects, DWORD slot, const BYTE *at)
{
    DWORD j;
    if (o & 0x1800 || (o &= 0x7FF) >= objects || h[o].on) return;   /* (0x1800: not in the normal pass) */
    h[o].on = 1, h[o].slot = (BYTE)slot;
    for (j = 0; j < 3; j++) if (!at || !MvOk(h[o].at[j] = MvF32(at + 4 * j))) h[o].at[j] = 0;
}
static BOOL MvCat(const BYTE *b, DWORD size, BYTE *slot, BYTE *in, MvHang *hang, DWORD objects)
{
    const BYTE *e = b + size, *p, *t = NULL, *tier = NULL;
    DWORD at, guard = 0, n = 0, sw, i, skip = 0;
    int off = 0, prev = 99;   /* off: inside how many conditions that do not hold */
    #define MV_CAT16(o) ((DWORD)b[o] << 8 | b[(o) + 1])
    for (at = NGetB(b + 4); at && at < size - 8 && NGetB(b + at) && ++guard < 4096; at += 4 * ((b[at] & 3) + 1))
        if ((NGetB(b + at) & 0xFFFF) == 0x200 && NGetB(b + at + 4) < size) t = b + NGetB(b + at + 4);
    if (!t) return FALSE;
    for (p = t; p + 4 < e && *p; p += (*p >> 6) + 1) if (*p == 1) tier = p + 1;
    for (p = tier ? tier : t; p + 4 < e && *p; p += (*p >> 6) + 1) {
        BYTE c = *p;
        if (c >= 1 && c <= 4) break;
        if (skip) {
            skip--;
            continue;
        }
        if (c == 5 || c == 7) {
            if (off) off = 0;
        } else if (c == 6 || c == 8) off = !off;
        else if ((c >= 0x45 && c <= 0x48) || (c >= 0x85 && c <= 0x88) || (c >= 0xC5 && c <= 0xC8)) off = !MvCatIf(p);
        else if (off) continue;
        else if (c == 0x60) {
            if (p[1] & 15) skip = p[1] >> 4;
        } else if ((c == 0x90 || c == 0x91 || c == 0xA1 || c == 0xA2) && p[2] < objects) {
            in[p[2]] = 1, n++;
            if (c < 0xA0 && slot[p[2]] == 0xFF) slot[p[2]] = p[1];
        }
    }
    sw = NGetB(b + 8);
    for (at = sw, i = 0; sw && n && i < 1024 && at >= sw && at + 8 <= size; at += 8, i++) {
        int k = (signed char)b[at];
        DWORD q = NGetB(b + at + 4), l, m;
        if (k == -1) break;
        if (k == -2) k = prev;
        else if (k >= 0) prev = k;
        if (k < 0 || k > 3 || !q || q == 0xFFFFFFFF || q > size || (q += sw) > size - 0x60) continue;
        if (k == 0) MvCatHang(hang, MV_CAT16(q + 0x32), objects, b[q + 1], b + q + 0x1C);
        else if (k == 2) MvCatHang(hang, MV_CAT16(q + 4), objects, b[q + 2], NULL);
        else if (k == 3) MvCatHang(hang, MV_CAT16(q), objects, b[q + 3], b + q + 4);
        else if ((l = NGetB(b + q + 0x4C)) != 0 && l < size && (l += sw) < size - 4) {
            DWORD w = MV_CAT16(l), have = 0;
            if (w == 0xFFFE) continue;   /* it moves points only */
            if (w == 0xFFFF) {
                MvCatHang(hang, MV_CAT16(l + 2), objects, b[q + 1], b + q + 0x14);
                continue;
            }
            for (m = 0; have < b[q] && m < 256 && l + 2 <= size; m++, l += 2) {
                w = MV_CAT16(l);
                if (w == 0xFFFD) continue;
                if (w == 0xFFFF) break;
                if (b[q + 3] != 1 || !(w & 0x8000)) have++;   /* (0x8000: more of the same link) */
                else w &= 0x7FFF;
                MvCatHang(hang, w, objects, b[q + 1], b + q + 0x14);
            }
        }
    }
    #undef MV_CAT16
    return n != 0;
}

#if defined _XBOX && !defined DOA4_TITLE   /* reading a model need not be fast (the DashLaunch build has little space) */
#pragma optimize("s", on)
#endif
/* the material the game gives a mesh when it loads the costume (823710B8): records of 0x40 bytes, one after
 * the other. +0 what: 1 mesh +0xA of object +8, 2 those of object +8 and 3 all whose file specular is the
 * key; +0xC for the lamps, +0x1C for the light around, +0x2C specular, +0x3C its power */
static void MvMats(MvPart *pt, const BYTE *r, const BYTE *end)
{
    DWORD n, i, k;
    for (n = 0; n < 1024 && r + 0x40 <= end; n++, r += 0x40) {
        DWORD what = (DWORD)r[0] << 8 | r[1], obj = (DWORD)r[8] << 8 | r[9], nr = (DWORD)r[10] << 8 | r[11], key = NGetB(r + 4);
        if (what == 0xFFFF) break;
        for (i = 0; i < pt->nmesh; i++) {
            MvMesh *ms = &pt->mesh[i];
            if (what == 1 ? ms->obj != obj || ms->nr != nr : what == 2 ? ms->obj != obj || ms->key != key : what != 3 || ms->key != key) continue;
            for (k = 0; k < 4; k++) ms->mat[4 + k] = MvF32(r + 0xC + 4 * k), ms->mat[k] = MvF32(r + 0x1C + 4 * k);
            for (k = 0; k < 3; k++) ms->spec[k] = MvF32(r + 0x2C + 4 * k);
            ms->spec[3] = MvF32(r + 0x3C);
        }
    }
}

static DWORD MvElSize(DWORD t) { return t == 0x2A23B9 ? 12 : t == 0x2C23A5 || t == 0x1A2360 ? 8 : t == 0x1A23A6 ? 16 : 4; }

/* the smaller copies of a picture, in one block at its lv[1]; without memory it stays as it is */
static void MvLevels(MvTex *q)
{
    DWORD k, w = q->w, h = q->h, n = 0, x, y, *p;
    for (k = 0; k < 4; k++) q->lv[k] = q->px;
    if (!q->px) return;
    for (k = 1; k < 4; k++) n += (w >> k ? w >> k : 1) * (h >> k ? h >> k : 1);
    if ((p = (DWORD *)CoreAlloc(n * 4)) == NULL) return;
    for (k = 1; k < 4; k++) {
        const DWORD *s = q->lv[k - 1];
        DWORD nw = w > 1 ? w >> 1 : 1, nh = h > 1 ? h >> 1 : 1;
        q->lv[k] = p;
        for (y = 0; y < nh; y++)
            for (x = 0; x < nw; x++) {
                DWORD x0 = x * 2 < w ? x * 2 : w - 1, y0 = y * 2 < h ? y * 2 : h - 1, x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
                DWORD a = s[y0 * w + x0], b = s[y0 * w + x1], c = s[y1 * w + x0], d = s[y1 * w + x1];
                DWORD lo = (a & 0xFF00FF) + (b & 0xFF00FF) + (c & 0xFF00FF) + (d & 0xFF00FF);
                DWORD hi = ((a >> 8) & 0xFF00FF) + ((b >> 8) & 0xFF00FF) + ((c >> 8) & 0xFF00FF) + ((d >> 8) & 0xFF00FF);
                *p++ = ((lo >> 2) & 0xFF00FF) | ((hi >> 2) & 0xFF00FF) << 8;
            }
        w = nw, h = nh;
    }
}

/* one .tpr with its .cat into part k */
static BOOL MvAdd(Mv *m, DWORD k, Src *s, Src *cat)
{
    MvPart *pt = &m->part[k];
    MvHead h;
    BYTE top[16], *slot = NULL, *in = NULL, *used = NULL, *cb = NULL;
    MvHang *hang = NULL;
    DWORD kind, res, i, o, geo = 0, hie = 0, info = 0, objects, nodes, data, nd = 0, nm = 0, d, j, size, lim;
    DWORD *vrec = NULL, *irec = NULL, *trec = NULL, nvb = 0, nib = 0, ntx = 0;
    float (*pos)[16] = NULL;
    short *par = NULL, *ofn = NULL, *nof = NULL;
    BOOL ok = FALSE;
    h.b = NULL;
    m->err = "not a model this can read";
    if (!SrcRead(s, 0, top, 16) || memcmp(top, "XPR2", 4) || (h.n = 0xC + NGetB(top + 4)) > 0x800000 || h.n < 0x10) return FALSE;
    res = NGetB(top + 12), data = h.n;
    if (!res || res > 0x4000 || 0x10 + res * 16 > h.n) return FALSE;
    m->err = "not enough memory";
    h.b = (BYTE *)CoreAlloc(h.n), vrec = (DWORD *)CoreAlloc(res * 12);
    if (!h.b || !vrec) goto end;
    m->err = "the model cannot be read";
    if (!SrcRead(s, 0, (void *)h.b, h.n)) goto end;
    irec = vrec + res, trec = irec + res;
    for (i = 0; i < res; i++) {
        const BYTE *e = h.b + 0x10 + i * 16;
        DWORD t = NGetB(e), r = 0xC + NGetB(e + 4);
        if (r < 0x10 || r + 0x2C > h.n) goto end;
        if (t == 0x54583244) trec[ntx++] = r;
        else if (t == 0x56425546) vrec[nvb++] = r;
        else if (t == 0x49425546) irec[nib++] = r;
        else if (t == 0x55534552) {
            if (!memcmp(h.b + r, "MdlGeo", 7) && h.b[r + 8] == 0xFF) geo = r;
            else if (!memcmp(h.b + r, "Hie", 4)) hie = r;
            else if (!memcmp(h.b + r, "MdlInfo", 8)) info = r;
        }
    }
    if (!geo) goto end;
    objects = MvCount(&h, geo), nodes = hie ? MvCount(&h, hie) : 0;
    for (o = 0; o < objects; o++) {
        DWORD c = MvChild(&h, geo, o), g;
        if (!c) goto end;
        g = c + NGetB(h.b + c + 0x28);
        if (g < c || g + 0x2C > h.n) goto end;
        nd += MvCount(&h, g), nm += MvCount(&h, c);
    }
    if (!objects || !nd || !nm || nd > 0x2000 || nm > 0x2000) goto end;
    m->err = "not enough memory";
    slot = (BYTE *)CoreAlloc(objects * 2 + ntx + 1);
    par = (short *)CoreAlloc((nodes * 2 + objects + 1) * 2);
    pos = (float (*)[16])CoreAlloc((nodes + 1) * 64);
    pt->buf = (MvBuf *)CoreAlloc(nd * sizeof(MvBuf)), pt->mesh = (MvMesh *)CoreAlloc(nm * sizeof(MvMesh));
    pt->tex = (MvTex *)CoreAlloc((ntx + 1) * sizeof(MvTex));
    hang = (MvHang *)CoreAlloc(objects * sizeof(MvHang));
    if (!hang || !slot || !par || !pos || !pt->buf || !pt->mesh || !pt->tex) goto end;
    m->err = "not a model this can read";
    in = slot + objects, used = in + objects, ofn = par + nodes, nof = ofn + nodes;   /* node's object, object's node */
    memset(slot, 0xFF, objects), memset(in, 0, objects + ntx + 1), memset(nof, 0xFF, objects * 2), memset(hang, 0, objects * sizeof(MvHang));
    memset(pt->buf, 0, nd * sizeof(MvBuf)), memset(pt->tex, 0, (ntx + 1) * sizeof(MvTex));
    pt->nbuf = nd, pt->ntex = ntx;
    /* the skeleton: where each object stands (parents come first in the file, but do not count on it) */
    for (i = 0; i < nodes; i++) {
        DWORD c = MvChild(&h, hie, i);
        if (!c || c + 0x50 > h.n) goto end;
        ofn[i] = (short)((DWORD)h.b[c + 0x40] << 8 | h.b[c + 0x41]), par[i] = (short)((DWORD)h.b[c + 0x42] << 8 | h.b[c + 0x43]);
        if (par[i] >= (short)nodes) par[i] = -1;
        for (j = 0; j < 16; j++) if (!MvOk(pos[i][j] = MvF32(h.b + c + 4 * j))) pos[i][j] = 0;
        if (ofn[i] >= 0 && ofn[i] < (short)objects) nof[ofn[i]] = (short)i;
        else ofn[i] = -1;
    }
    if (cat->open && cat->size >= 0x18 && cat->size <= 0x400000 && (cb = (BYTE *)CoreAlloc(cat->size)) != NULL &&
        (!SrcRead(cat, 0, cb, cat->size) || memcmp(cb, "CAT", 4))) CoreFree(cb), cb = NULL;
    if (!cb || !MvCat(cb, cat->size, slot, in, hang, objects)) {   /* no .cat: the first tree of the skeleton is the high detail one */
        for (i = 0; i < nodes && par[i] >= 0; i++) {}
        if (i < nodes && ofn[i] >= 0 && !m->all) in[ofn[i]] = 1;
        else memset(in, 1, objects);
        for (d = 1, j = 0; d && j < 64; j++)    /* and what hangs under those */
            for (d = 0, i = 0; i < nodes; i++)
                if (ofn[i] >= 0 && par[i] >= 0 && ofn[par[i]] >= 0 && in[ofn[par[i]]] && !in[ofn[i]]) in[ofn[i]] = 1, d = 1;
        memset(hang, 0, objects * sizeof(MvHang));
    }
    for (o = 0; o < objects; o++)
        if (hang[o].on && in[o]) hang[o].on = 0;
        else if (hang[o].on) in[o] = 1;
    {   /* the nodes' matrices, times their parents'; an extra part's slotted objects go where the costume's are */
        BYTE *done = used;                  /* (nodes may be more than objects: its own memory) */
        if ((done = (BYTE *)CoreAlloc(nodes + 1)) == NULL) goto end;
        memset(done, 0, nodes + 1);
        for (j = 0; j < 64; j++)
            for (i = 0; i < nodes; i++) {
                BYTE sl = ofn[i] >= 0 ? slot[ofn[i]] : 0xFF;
                if (done[i]) continue;
                if (k && sl != 0xFF && m->slotOn[sl]) memcpy(pos[i], m->slot[sl], 64), done[i] = 1;
                else if (par[i] < 0) done[i] = 1;
                else if (done[par[i]]) {
                    MvMul(pos[i], pos[par[i]], pos[i]);
                    done[i] = 1;
                }
            }
        CoreFree(done);
        for (i = 0; !k && i < nodes; i++)
            if (ofn[i] >= 0 && in[ofn[i]] && slot[ofn[i]] != 0xFF && !m->slotOn[slot[ofn[i]]])
                memcpy(m->slot[slot[ofn[i]]], pos[i], 64), m->slotOn[slot[ofn[i]]] = 1;
        for (i = 0; i < nodes; i++) {   /* what swings and is not in the tree: at its bone */
            const MvHang *g = ofn[i] >= 0 ? &hang[ofn[i]] : NULL;
            const float *q;
            if (!g || !g->on || par[i] >= 0 || !m->slotOn[g->slot]) continue;
            memcpy(pos[i], q = m->slot[g->slot], 64);
            for (j = 0; j < 3; j++) pos[i][12 + j] += g->at[0] * q[j] + g->at[1] * q[4 + j] + g->at[2] * q[8 + j];
        }
    }
    /* meshes and vertices of those objects */
    for (o = d = 0; o < objects; o++) {
        DWORD c = MvChild(&h, geo, o), g = c + NGetB(h.b + c + 0x28), first = d, n = MvCount(&h, g);
        for (i = 0; i < n; i++, d++) {
            DWORD q = MvChild(&h, g, i), at[3], ty[3], ua[2], ut[2], ta = 0xFFFFFFFF, wat = 0, wn = 0, el, stride = 0, nv, ni, vat, iat, x;
            MvBuf *b = &pt->buf[d];
            BYTE *raw;
            const float *place = nof[o] >= 0 ? pos[nof[o]] : NULL;
            if (!q || q + 0x30 > h.n) goto end;
            if (!in[o]) continue;
            x = NGetB(h.b + q);   /* the stream record, which names the buffer: it is not always in file order */
            if (x > h.n - q - 4) goto end;
            x = NGetB(h.b + q + x);
            ni = NGetB(h.b + q + 0xC), nv = NGetB(h.b + q + 0x14);
            at[0] = at[1] = at[2] = ua[0] = ua[1] = 0xFFFFFFFF, ut[0] = ut[1] = 0, ty[0] = ty[1] = ty[2] = 0;
            for (el = q + 0x30; el + 12 <= h.n && h.b[el + 1] != 0xFF && el < q + 0x30 + 12 * 16; el += 12) {
                DWORD of = (DWORD)h.b[el + 2] << 8 | h.b[el + 3], t = NGetB(h.b + el + 4), u = h.b[el + 9];
                j = u == 0 ? 0 : u == 3 ? 1 : u == 5 && !h.b[el + 10] ? 2 : 3;
                if (j < 3 && at[j] == 0xFFFFFFFF) at[j] = of, ty[j] = t;
                if (u == 5 && (h.b[el + 10] == 1 || h.b[el + 10] == 2) && (t == 0x2C235F || t == 0x2C23A5)) ua[h.b[el + 10] - 1] = of, ut[h.b[el + 10] - 1] = t;
                if (u == 6 && t == 0x2A23B9) ta = of;
                if (u == 1 && MvElSize(t) >= 8) wat = of, wn = MvElSize(t) / 4;
                if (of + MvElSize(t) > stride) stride = of + MvElSize(t);
            }
            if (x >= nvb || NGetB(h.b + q + 8) >= nib || !nv || nv > 0xFFFF || ni > 0x80000 || !stride || stride > 256 || at[0] == 0xFFFFFFFF) continue;
            vat = data + (NGetB(h.b + vrec[x] + 0xC) & ~3u), iat = data + (NGetB(h.b + irec[NGetB(h.b + q + 8)] + 0xC) & ~3u);
            size = nv * stride;
            m->err = "not enough memory";
            raw = (BYTE *)CoreAlloc(size > ni * 2 ? size : ni * 2);
            b->v = (MvVert *)CoreAlloc(nv * sizeof(MvVert)), b->ix = (WORD *)CoreAlloc(ni * 2 + 2);
            if (!raw || !b->v || !b->ix) {
                CoreFree(raw);
                goto end;
            }
            m->err = "the model cannot be read";
            if (!SrcRead(s, iat, raw, ni * 2)) {
                CoreFree(raw);
                goto end;
            }
            for (x = 0; x < ni; x++) b->ix[x] = (WORD)((DWORD)raw[x * 2] << 8 | raw[x * 2 + 1]);
            if (!SrcRead(s, vat, raw, size)) {
                CoreFree(raw);
                goto end;
            }
            b->nv = nv, b->ni = ni, m->verts += nv, m->bytes += nv * sizeof(MvVert) + ni * 2;
            for (x = 0; x < nv; x++) {
                const BYTE *r = raw + x * stride;
                MvVert *v = &b->v[x];
                for (j = 0; j < 3; j++) {
                    float f = ty[0] == 0x1A2360 ? MvF16(r + at[0] + 2 * j) : MvF32(r + at[0] + 4 * j);
                    if (!MvOk(f)) f = 0;
                    v->p[j] = f;
                    v->n[j] = 0;
                }
                v->lit = at[1] != 0xFFFFFFFF;
                if (v->lit && ty[1] == 0x2A2190) {
                    DWORD w = NGetB(r + at[1]);
                    v->n[0] = (short)((int)(w << 21) >> 21), v->n[1] = (short)((int)(w << 10) >> 21), v->n[2] = (short)(((int)w >> 22) * 2);
                } else if (v->lit && ty[1] == 0x2A23B9)
                    for (j = 0; j < 3; j++) {
                        float f = MvF32(r + at[1] + 4 * j);
                        v->n[j] = (short)(f > -1.0f && f < 1.0f ? f * MV_N : f > 0 ? MV_N : -MV_N);
                    }
                else v->lit = 0;
                if (place) {
                    float q[3], w[3], len;
                    for (j = 0; j < 3; j++) q[j] = v->p[j], w[j] = (float)v->n[j];
                    for (j = 0; j < 3; j++) v->p[j] = q[0] * place[j] + q[1] * place[4 + j] + q[2] * place[8 + j] + place[12 + j];
                    if (v->lit) {
                        float t[3];
                        for (j = 0; j < 3; j++) t[j] = w[0] * place[j] + w[1] * place[4 + j] + w[2] * place[8 + j];
                        len = (float)sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
                        for (j = 0; j < 3; j++) v->n[j] = (short)(len > 0.01f ? t[j] * MV_N / len : 0);
                    }
                }
                v->u = v->v = 0;
                if (at[2] != 0xFFFFFFFF) {
                    v->u = ty[2] == 0x2C235F ? MvF16(r + at[2]) : ty[2] == 0x2C23A5 ? MvF32(r + at[2]) : 0;
                    v->v = ty[2] == 0x2C235F ? MvF16(r + at[2] + 2) : ty[2] == 0x2C23A5 ? MvF32(r + at[2] + 4) : 0;
                    if (!MvOk(v->u)) v->u = 0;
                    if (!MvOk(v->v)) v->v = 0;
                }
            }
            for (j = 0; j < 2 && !m->all && !m->skin; j++) {   /* the other places in pictures, when they are others */
                float *w;
                BOOL same = TRUE;
                if (ua[j] == 0xFFFFFFFF || (w = b->uv[j] = (float *)CoreAlloc(nv * 8)) == NULL) continue;
                for (x = 0; x < nv; x++, w += 2) {
                    const BYTE *r = raw + x * stride + ua[j];
                    float du, dv;
                    w[0] = ut[j] == 0x2C235F ? MvF16(r) : MvF32(r), w[1] = ut[j] == 0x2C235F ? MvF16(r + 2) : MvF32(r + 4);
                    if (!MvOk(w[0])) w[0] = 0;
                    if (!MvOk(w[1])) w[1] = 0;
                    du = w[0] - b->v[x].u, dv = w[1] - b->v[x].v;
                    if (du > 0.002f || du < -0.002f || dv > 0.002f || dv < -0.002f) same = FALSE;
                }
                if (same) CoreFree(b->uv[j]), b->uv[j] = NULL;
                else m->bytes += nv * 8;
            }
            if (ta != 0xFFFFFFFF && !m->all && !m->skin && (b->tg = (signed char *)CoreAlloc(nv * 3)) != NULL)
                for (x = 0; x < nv; x++) {
                    float q[3], w[3], len = 0;
                    for (j = 0; j < 3; j++) q[j] = MvF32(raw + x * stride + ta + 4 * j), q[j] = MvOk(q[j]) ? q[j] : 0;
                    for (j = 0; j < 3; j++) w[j] = place ? q[0] * place[j] + q[1] * place[4 + j] + q[2] * place[8 + j] : q[j], len += w[j] * w[j];
                    len = len > 1e-6f ? 127 / (float)sqrt(len) : 0;
                    for (j = 0; j < 3; j++) b->tg[x * 3 + j] = (signed char)(w[j] * len);
                }
            if (m->skin) {   /* which bones move it: the object's own node, or the list in its MdlInfo */
                DWORD f = info ? MvChild(&h, info, o) : 0;
                b->bone[0] = nof[o] >= 0 ? (WORD)nof[o] : 0;
                if (wn && f && f + 0x98 <= h.n && (b->wt = (float *)CoreAlloc(nv * 16)) != NULL) {
                    for (j = 0; j < 4; j++) b->bone[j] = (WORD)((DWORD)h.b[f + 0x90 + j * 2] << 8 | h.b[f + 0x91 + j * 2]);
                    for (x = 0; x < nv; x++)
                        for (j = 0; j < 4; j++) {
                            float w = j < wn ? MvF32(raw + x * stride + wat + 4 * j) : 0;
                            b->wt[x * 4 + j] = w >= 0 && w <= 1 ? w : 0;
                        }
                }
            }
            CoreFree(raw);
            m->err = "not a model this can read";
        }
        for (i = 0; in[o] && i < MvCount(&h, c); i++) {
            DWORD q = MvChild(&h, c, i), l, n2;
            MvMesh *ms = &pt->mesh[pt->nmesh];
            if (!q || q + 0x100 > h.n) goto end;
            ms->buf = first + NGetB(h.b + q + 8), ms->first = NGetB(h.b + q + 0x10), ms->count = NGetB(h.b + q + 0x14);
            if (ms->buf >= nd || !pt->buf[ms->buf].v || ms->first > pt->buf[ms->buf].ni || ms->count > pt->buf[ms->buf].ni - ms->first) continue;
            ms->blend = h.b[q + 0x53] != 0, ms->add = h.b[q + 0x5B] == 1, ms->test = h.b[q + 0x63] != 0, ms->ref = h.b[q + 0x67];
            ms->cull = h.b[q + 0x73] == 2, ms->shadow = NGetB(h.b + q + 0x30) == 7;
            ms->tex = -1;
            ms->obj = (WORD)o, ms->nr = (WORD)i, ms->sh = (BYTE)NGetB(h.b + q + 0x30), ms->need = 0, ms->mode = 3, ms->pw = NULL;
            for (j = 0; j < 4; j++) ms->lay[j] = -1, ms->uset[j] = 0;
            n2 = NGetB(h.b + q + 0x18), l = q + NGetB(h.b + q + 0x1C);
            for (j = 0; j < n2 && j < 4 && l > q && l + 0x40 <= h.n; j++, l += 0x40) {
                int tx = (int)NGetB(h.b + l + 8), kind = (int)NGetB(h.b + l + 4), as;
                BOOL mask = j && j + 1 == n2 && ((ms->sh >= 0x28 && ms->sh <= 0x2D) || ms->sh >= 0x3B);
                if (tx < 0 || tx >= (int)ntx) continue;
                if (ms->tex < 0 && kind != 5 && kind != 6 && !mask) {   /* not the reflection or normal map */
                    ms->tex = tx, used[tx] = 1;
                    continue;
                }
                if (m->all || m->skin || ms->tex < 0) continue;
                as = kind == 6 ? ML_NRM : kind == 5 ? ML_ENV : mask ? ML_MASK : ML_TWO;
                if (ms->lay[as] >= 0) continue;
                if (as == ML_TWO) {
                    DWORD mode = NGetB(h.b + l + 0x10);
                    if (mode != 0 && mode != 1 && mode != 4 && mode != 6) continue;
                    ms->mode = (BYTE)mode;
                }
                ms->lay[as] = tx, ms->uset[as] = (BYTE)(j > 2 ? 0 : j);
                if (!used[tx]) used[tx] = 2;
            }
            {   /* its material: for the light around (4), for the lamps (4), specular (3) and a colour key */
                DWORD at = q + NGetB(h.b + q + 0x20), key = 0;
                if (at <= q || at + 0x40 > h.n) at = q + 0x80;
                for (j = 0; j < 8; j++) ms->mat[j] = MvF32(h.b + at + 4 * j);
                for (j = 4; j--;) {
                    float f = MvF32(h.b + at + 0x20 + 4 * j);
                    key = key << 8 | ((DWORD)(int)((MvOk(f) ? f : 0) * 255 + 0.5f) & 255);
                    if (j < 3) ms->spec[j] = f;
                }
                ms->spec[3] = MvF32(h.b + at + 0x30), ms->key = key;
            }
            for (j = 0; j < 3; j++) {
                float f = ms->mat[j];
                ms->col[j] = f >= 0 && f <= 4 ? f : 1;
            }
            pt->nmesh++;
        }
    }
    if (!m->all && !m->skin) {   /* the game's own changes to the materials, then the costume's */
        if (!k && m->chr >= 0 && m->chr < 25) {
            const BYTE *r = GameImage(MV_MATS_ALL);
            if (!r[0] && r[1] >= 1 && r[1] <= 3) MvMats(pt, r, r + 0x40 * 1024);
            if ((i = NGetB(GameImage(MV_MATS_CHAR + 4 * m->chr))) >= 0x82000000 && i < 0x82F00000) r = GameImage(i), MvMats(pt, r, r + 0x40 * 1024);
        }
        for (d = cb ? NGetB(cb + 4) : 0, j = 0; d && d < cat->size - 8 && NGetB(cb + d) && ++j < 4096; d += 4 * ((cb[d] & 3) + 1))
            if ((NGetB(cb + d) & 0xFFFF) == 0x400 && NGetB(cb + d + 4) < cat->size) MvMats(pt, cb + NGetB(cb + d + 4), cb + cat->size);
    }
    /* the colour pictures (kind 1) and the others (2), each at a size that fits */
    for (kind = 1; kind <= 2; kind++) {
    for (lim = 512; lim > 32; lim >>= 1) {
        for (i = 0, size = 0; i < ntx; i++) {
            PkTex t;
            if (used[i] != kind) continue;
            PkRead(h.b + trec[i], &t);
            for (j = 0; (t.w >> j) > lim || (t.h >> j) > lim; j++) {}
            size += (t.w >> j) * (t.h >> j) * 4;
        }
        if (size <= (DWORD)(kind == 1 ? MV_TEX_BYTES : MV_FX_BYTES) >> (k && !m->all ? 1 : 0)) break;
    }
    for (i = 0; i < ntx; i++) {
        PkTex t;
        MvTex *q = &pt->tex[i];
        if (used[i] != kind) continue;
        PkRead(h.b + trec[i], &t);
        for (j = 0; (t.w >> j) > lim || (t.h >> j) > lim; j++) {}
        q->px = PkDecode(s, data, &t, j, &q->clear);
        q->w = t.w >> j ? t.w >> j : 1, q->h = t.h >> j ? t.h >> j : 1, q->cx = t.cx, q->cy = t.cy;
        m->bytes += q->w * q->h * 4;
        MvLevels(q);
    }
    }
    m->err = NULL;
    ok = TRUE;
end:
    CoreFree((void *)h.b), CoreFree(vrec), CoreFree(slot), CoreFree(par), CoreFree(pos), CoreFree(cb), CoreFree(hang);
    return ok;
}

static void MvPartFree(MvPart *p)
{
    DWORD i;
    CoreFree(p->pw);
    for (i = 0; p->buf && i < p->nbuf; i++) CoreFree(p->buf[i].tg), CoreFree(p->buf[i].uv[0]), CoreFree(p->buf[i].uv[1]);
    for (i = 0; p->buf && i < p->nbuf; i++) CoreFree(p->buf[i].v), CoreFree(p->buf[i].ix), CoreFree(p->buf[i].wt);
    for (i = 0; p->tex && i < p->ntex; i++) {
        if (p->tex[i].lv[1] != p->tex[i].px) CoreFree(p->tex[i].lv[1]);
        CoreFree(p->tex[i].px);
    }
    CoreFree(p->buf), CoreFree(p->mesh), CoreFree(p->tex);
    memset(p, 0, sizeof *p);
}
static void MvFree(Mv *m)
{
    DWORD i;
    if (!m) return;
    for (i = 0; i < MV_PARTS; i++) MvPartFree(&m->part[i]);
    CoreFree(m->z), CoreFree(m->work), CoreFree(m->ex);
    CoreFree(m);
}

/* what the game's shaders add to the colour picture, ready for MvTri: which meshes have what, and the table
 * of each one's highlight. h is the cosine to halfway between eye and light; the game takes the light's
 * mirror image, whose cosine is 2 h h - 1, to the material's power */
#define MV_H0 46341              /* below this (of 65536) there is no highlight */
#if defined _XBOX && !defined DOA4_TITLE
#pragma optimize("", on)
#endif
static BOOL MvPow2(const MvPart *p, int t)
{
    const MvTex *q = t >= 0 ? &p->tex[t] : NULL;
    return q && q->px && !q->cx && !q->cy && !(q->w & (q->w - 1)) && !(q->h & (q->h - 1));
}
/* a picture that is white all over: multiplying by it does nothing (the game's plain second colour) */
static BOOL MvWhite(const MvTex *t)
{
    DWORD i;
    if (!t->px || t->w * t->h > 65536) return FALSE;
    for (i = 0; i < t->w * t->h; i++) if (t->px[i] != 0xFFFFFFFF) return FALSE;
    return TRUE;
}
/* the select screen's lights of a fighter, as 8245E9C8 sets them: a plain material takes half of the lamps */
static void MvLights(Mv *m)
{
    const BYTE *q = LD_SET[m->chr >= 0 && m->chr < 25 ? m->chr : 5];
    DWORD i, j, best = 0;
    float most = -1;
    for (i = 0; i < 6; i++) m->amb[i / 3][i % 3] = q[i] / 128.0f;
    for (i = 0, q += 6; i < 4; i++, q += 6) {
        float f = 0;
        for (j = 0; j < 3; j++) {
            m->dcol[i][j] = q[j] / 256.0f, m->dway[i][j] = (signed char)q[3 + j] / 127.0f;
            f += m->dcol[i][j];
        }
        if ((f *= m->dway[i][2]) > most) most = f, best = i;
    }
    m->keyl = (m->dcol[0][0] + m->dcol[0][1] + m->dcol[0][2]) / 3;
    for (i = 0; i < 2; i++, best = 0) {   /* the lamp that makes the highlights: the normal mapped ones take the first */
        float *h = m->half[i];
        for (j = 0; j < 3; j++) m->key[i][j] = m->dway[best][j], h[j] = m->key[i][j] + (j == 2) * 1.001f, m->kcol[i][j] = i ? 0.5f : m->dcol[best][j];
        most = 1 / (float)sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
        for (j = 0; j < 3; j++) h[j] *= most;
    }
    m->lamps = TRUE;
}
static void MvShine(Mv *m)
{
    DWORD p, i, j;
    m->shine = TRUE;
    for (p = 0; p < MV_PARTS; p++) {
        MvPart *pt = &m->part[p];
        if (!pt->nmesh || (!pt->pw && (pt->pw = (BYTE *)CoreAlloc(pt->nmesh * 256)) == NULL)) continue;
        for (i = 0; i < pt->nmesh; i++) {
            MvMesh *ms = &pt->mesh[i];
            MvBuf *b = &pt->buf[ms->buf];
            BOOL on = FALSE;
            ms->need = 0, ms->pw = NULL;
            /* the light around and the lamps, half each: a plain material (1, 0.5) stays as it is */
            for (j = 0; j < 3; j++) {
                float f = ms->mat[j] * 0.5f + ms->mat[4 + j];
                ms->col[j] = f >= 0 && f <= 2 ? f : 1;
                if (ms->col[j] > 0.98f && ms->col[j] < 1.02f) ms->col[j] = 1;
                if (!(ms->spec[j] > -16 && ms->spec[j] < 16)) ms->spec[j] = 0;
                /* (82768E88: a normal mapped one's is times 0.5, the select screen's, and not the light's colour) */
                ms->si[j] = (int)(ms->spec[j] * 255 * m->kcol[b->tg != NULL][j] * (!b->tg && ms->mat[4 + j] >= 0 && ms->mat[4 + j] <= 2 ? ms->mat[4 + j] * 2 : 1));
                if (ms->si[j] > 2 || ms->si[j] < -2) on = TRUE;
            }
            if (!MvPow2(pt, ms->tex) || ms->shadow || !b->v) continue;
            for (j = 0; j < 4; j++) {
                if (ms->lay[j] >= 0 && !MvPow2(pt, ms->lay[j])) ms->lay[j] = -1;
                if (!ms->uset[j] || !b->uv[ms->uset[j] - 1]) ms->uset[j] = 0;   /* the colour's own place */
            }
            if (ms->lay[ML_TWO] >= 0 && ms->mode == 6 && MvWhite(&pt->tex[ms->lay[ML_TWO]])) ms->lay[ML_TWO] = -1;
            if (!b->tg) ms->lay[ML_NRM] = -1;
            if (ms->lay[ML_ENV] >= 0) {
                ms->need |= MX_A | MX_ENV;
                for (j = 0; j < 3; j++) if (ms->uset[j] == 1) ms->lay[j] = -1;   /* (one place too many: no shipped mesh) */
            }
            /* no highlight in the game's shader: 00, 01, 04, 07, 08, 0A, 0B, 0E, 11 - 16, 1D - 1F, 2E - 33, 36, 37, 3A, 3B, 3E, 3F, 42 */
            if (ms->sh == 0 || ms->sh == 1 || ms->sh == 4 || ms->sh == 7 || ms->sh == 8 || ms->sh == 0xA || ms->sh == 0xB || ms->sh == 0xE ||
                (ms->sh >= 0x11 && ms->sh <= 0x16) || (ms->sh >= 0x1D && ms->sh <= 0x1F) || (ms->sh >= 0x2E && ms->sh != 0x34 && ms->sh != 0x38 && ms->sh != 0x3C && ms->sh != 0x40)) on = FALSE;
            if (!b->v[0].lit) on = FALSE, ms->lay[ML_NRM] = -1;
            if (on) {
                float w = ms->spec[3] > 0.5f && ms->spec[3] < 1000 ? ms->spec[3] : 1;
                BYTE *q = pt->pw + i * 256;
                for (j = 0; j < 256; j++) {
                    float h = (MV_H0 + (j + 0.5f) * (65536 - MV_H0) / 256) / 65536.0f, c = 2 * h * h - 1;
                    q[j] = (BYTE)(c <= 0 ? 0 : 255 * (float)pow(c, w));
                }
                ms->need |= MX_H, ms->pw = q;
            } else ms->lay[ML_MASK] = -1;
            if (ms->lay[ML_NRM] >= 0) ms->need |= MX_T;
            for (j = 0; j < 3; j++) if (ms->lay[j] >= 0 && ms->uset[j]) ms->need |= ms->uset[j] == 1 ? MX_A : MX_B;
            for (j = 0; j < 4; j++) if (ms->lay[j] >= 0) ms->need |= MX_P;
            b->want |= ms->need;
        }
    }
}

static void MvSize(Mv *m)   /* how large the costume is (its meshes, not the parts': hair adds little) */
{
    DWORD p, i, j, k;
    BOOL any = FALSE;
    for (p = 0; p < MV_PARTS; p++)
        for (i = 0; i < m->part[p].nmesh; i++) {
            const MvMesh *ms = &m->part[p].mesh[i];
            const MvBuf *b = &m->part[p].buf[ms->buf];
            for (j = 0; j < ms->count; j++) {
                DWORD x = b->ix[ms->first + j];
                if (x >= b->nv) continue;
                for (k = 0; k < 3; k++) {
                    float f = b->v[x].p[k];
                    if (!any || f < m->lo[k]) m->lo[k] = f;
                    if (!any || f > m->hi[k]) m->hi[k] = f;
                }
                any = TRUE;
            }
        }
    for (p = 0; p < MV_PARTS && !m->skin; p++)   /* and a ball around each buffer: what is beside the picture is left out */
        for (i = 0; i < m->part[p].nbuf; i++) {
            MvBuf *b = &m->part[p].buf[i];
            float lo[3], hi[3], r = 0;
            if (!b->v || !b->nv) continue;
            for (k = 0; k < 3; k++) lo[k] = hi[k] = b->v[0].p[k];
            for (j = 1; j < b->nv; j++)
                for (k = 0; k < 3; k++) {
                    if (b->v[j].p[k] < lo[k]) lo[k] = b->v[j].p[k];
                    if (b->v[j].p[k] > hi[k]) hi[k] = b->v[j].p[k];
                }
            for (k = 0; k < 3; k++) b->mid[k] = (lo[k] + hi[k]) * 0.5f, r += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
            b->ball = (float)sqrt(r);
        }
}

#ifdef _XBOX
#pragma optimize("", on)
#endif

typedef struct { const MvPt *p[3]; const MvMesh *ms; const MvTex *t; const MvBuf *b; } MvFace;
typedef struct { const DWORD *px; DWORD wm, hm; int lw, su, sv, ou, ov; } MvSmp;   /* a picture beside the colour's: a place's shifts and what to add first */

/* the picture is made in bands of rows, MV_BANDS of them however high it is, which any number of threads
 * take one at a time (MvBands; mods_draw.c has helpers call it all the time). s_mvNext below MV_BANDS means
 * there is one to take, and s_mvM, s_mvOut and what they point to stay until all of them are done */
#define MV_BANDS 24
#define MV_NEAR 0.2f     /* a camera's: what is nearer is cut off */
#define MV_CUT 4096      /* and how many points that may make */
static Mv *s_mvM;
static DWORD *s_mvOut;
static MvFace *s_mvFace;
static BYTE *s_mvSpan;     /* first and last band of each triangle */
typedef struct { const MvMesh *ms; const MvBuf *b; const MvTex *t; DWORD at, n; BYTE b0, b1; } MvRun;   /* a mesh in the picture: its triangles (n from at), first and last band */
static MvRun *s_mvRun;
static DWORD s_mvRuns, s_mvIx;   /* how many, and of how many points together */
static volatile LONG s_mvNext = MV_BANDS, s_mvDone;
static volatile BOOL s_mvBusy;   /* a picture is being made: there is more to take in a moment */
static void (*s_mvJob)(Mv *m, DWORD k);   /* not NULL: the bands are shares of this, not rows of a picture */
static struct { MvPt *pt, *pool; DWORD n, cut; float cs, sn, cp, sp, mx, my, cx, cy, cz, scale, dist; } s_mvPt;

/* four texels mixed, weights of 1/16 each way; every channel at once */
static __inline DWORD MvMix(DWORD a, DWORD b, DWORD c, DWORD d, DWORD fx, DWORD fy)
{
    DWORD w3 = fx * fy, w2 = 16 * fy - w3, w1 = 16 * fx - w3, w0 = 256 - w1 - w2 - w3;
    DWORD lo = (a & 0xFF00FF) * w0 + (b & 0xFF00FF) * w1 + (c & 0xFF00FF) * w2 + (d & 0xFF00FF) * w3;
    DWORD hi = ((a >> 8) & 0xFF00FF) * w0 + ((b >> 8) & 0xFF00FF) * w1 + ((c >> 8) & 0xFF00FF) * w2 + ((d >> 8) & 0xFF00FF) * w3;
    return ((lo >> 8) & 0xFF00FF) | (hi & 0xFF00FF00);
}
/* a texel's column (or row) in the picture; how 0 repeated, 1 mirrored, else held at the edge */
static __inline int MvWrap(int x, int w, DWORD how)
{
    if (how == 0) return w & (w - 1) ? ((x % w) + w) % w : x & (w - 1);
    if (how == 1) {
        x = w & (w - 1) ? ((x % (2 * w)) + 2 * w) % (2 * w) : x & (2 * w - 1);
        return x < w ? x : 2 * w - 1 - x;
    }
    return x < 0 ? 0 : x >= w ? w - 1 : x;
}
/* whole pictures to take away from a coordinate, so that it stays small */
static float MvBase(float u, DWORD how) { return how > 1 ? 0 : (float)(((int)(u + 2048.0f) - 2048) & ~1); }

/* what the pixels of a mesh with highlights share: k its light (128 = 1), s the highlight (0 - 255), the
 * colour behind when it is see-through, and the picture's colour in r, g, b (bytes) with al */
#define MV_PUT() \
    if (r > 255) r = 255; else if (r < 0) r = 0; \
    if (g > 255) g = 255; else if (g < 0) g = 0; \
    if (b > 255) b = 255; else if (b < 0) b = 0; \
    if (ms->blend) { \
        const DWORD q = *o; \
        const int ia = ms->add ? 256 : 256 - al; \
        r = (r * al + (int)((q >> 16) & 255) * ia) >> 8, g = (g * al + (int)((q >> 8) & 255) * ia) >> 8, b = (b * al + (int)(q & 255) * ia) >> 8; \
        if (ms->add) { if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255; } \
        if (al > 200) *z = d - 5e-5f; \
    } else *z = d - 5e-5f; \
    *o = 0xFF000000u | (DWORD)r << 16 | (DWORD)g << 8 | (DWORD)b
/* the light at a pixel, 128 = 1 (the triangle has its colour in it already) */
#define MV_K(l) ((l) > 0 ? (l) >> 9 : 0)
#define MV_KN(l) ((l) > 13000 ? (l) >> 9 : 25)   /* (and with a normal map: never quite dark) */
#define MV_REF(ms) ((ms)->blend && (!(ms)->test || (ms)->ref < 4) ? 4 : (ms)->test ? (ms)->ref : 0)
/* the highlight inside the picture's colour (one light for all: shaders 02 - 1C), not on top of it */
#define MV_INSIDE(ms) ((ms)->sh < 0x20)

/* a row of a mesh whose material shines and has nothing else (most of what does) */
static void MvRowH(const MvMesh *ms, const DWORD *px, int tw, int th, float *z, DWORD *o, int n, float d, float dz, const int *lv, const int *dlv, int u, int du, int v, int dv, int h, int dh)
{
    const DWORD wm = (DWORD)tw - 1, hm = (DWORD)th - 1;
    const int ref = (int)MV_REF(ms), inside = MV_INSIDE(ms);
    const int sr = ms->si[0], sg = ms->si[1], sb = ms->si[2];
    const BYTE *pw = ms->pw;
    int lr = lv[0], lg = lv[1], lbl = lv[2];
    const int dlr = dlv[0], dlg = dlv[1], dlbl = dlv[2];
    for (; n--; z++, o++, d += dz, lr += dlr, lg += dlg, lbl += dlbl, u += du, v += dv, h += dh) {
        DWORD ty, p;
        const DWORD *q0, *q1;
        int r, g, b, al, k, s, kr, kg, kb;
        if (d < *z) continue;
        ty = (DWORD)(v >> 12), q0 = px + (ty & hm) * tw, q1 = px + ((ty + 1) & hm) * tw, k = u >> 12;
        p = MvMix(q0[k & wm], q0[(k + 1) & wm], q1[k & wm], q1[(k + 1) & wm], ((DWORD)u >> 8) & 15, ((DWORD)v >> 8) & 15);
        al = (int)(p >> 24);
        if (al < ref) continue;
        kr = MV_K(lr), kg = MV_K(lg), kb = MV_K(lbl);
        s = h - MV_H0;
        s = s <= 0 ? 0 : pw[s >= 65536 - MV_H0 ? 255 : (s * 218) >> 14];
        if (inside) {
            r = ((int)((p >> 16) & 255) * (kr + (s * sr >> 8))) >> 7, g = ((int)((p >> 8) & 255) * (kg + (s * sg >> 8))) >> 7, b = ((int)(p & 255) * (kb + (s * sb >> 8))) >> 7;
        } else {
            r = ((int)((p >> 16) & 255) * kr) >> 7, g = ((int)((p >> 8) & 255) * kg) >> 7, b = ((int)(p & 255) * kb) >> 7;
            if (s) r += (s * sr) >> 8, g += (s * sg) >> 8, b += (s * sb) >> 8;
        }
        MV_PUT();
    }
}

static __inline DWORD MvTexel(const MvSmp *s, int u, int v)
{
    const int x = u + s->ou, y = v + s->ov, tx = x >> s->su, ty = y >> s->sv;
    const DWORD *q0 = s->px + (((DWORD)ty & s->hm) << s->lw), *q1 = s->px + (((DWORD)ty + 1 & s->hm) << s->lw);
    return MvMix(q0[(DWORD)tx & s->wm], q0[(DWORD)(tx + 1) & s->wm], q1[(DWORD)tx & s->wm], q1[(DWORD)(tx + 1) & s->wm], ((DWORD)x >> (s->su - 4)) & 15, ((DWORD)y >> (s->sv - 4)) & 15);
}
/* a row with any of the rest: a second colour, a normal map, a mask, a reflection. What each does is
 * the pixel shader's (22, 28, 34, 3C, 0C ...); the order too */
static void MvRowX(const MvMesh *ms, int need, const MvSmp *sm, const DWORD *px, int tw, int th, float *z, DWORD *o, int n, float d, float dz, const int *lv, const int *dlv, int u, int du, int v, int dv, const int *q, const int *dq)
{
    const DWORD wm = (DWORD)tw - 1, hm = (DWORD)th - 1;
    const int ref = (int)MV_REF(ms), inside = MV_INSIDE(ms);
    const int sr = ms->si[0], sg = ms->si[1], sb = ms->si[2];
    const BYTE *pw = ms->pw;
    int lr = lv[0], lg = lv[1], lbl = lv[2];
    const int dlr = dlv[0], dlg = dlv[1], dlbl = dlv[2];
    const MvSmp *two = sm[ML_TWO].px ? &sm[ML_TWO] : NULL, *nrm = sm[ML_NRM].px ? &sm[ML_NRM] : NULL;
    const MvSmp *mask = sm[ML_MASK].px ? &sm[ML_MASK] : NULL, *env = sm[ML_ENV].px ? &sm[ML_ENV] : NULL;
    int h = q[0], lt = q[1], lb = q[2], ht = q[3], hb = q[4], au = q[5], av = q[6], bu = q[7], bv = q[8];
    const int dh = dq[0], dlt = dq[1], dlb = dq[2], dht = dq[3], dhb = dq[4], dau = dq[5], dav = dq[6], dbu = dq[7], dbv = dq[8];
    #define MV_AT(w) ms->uset[w] == 0 ? u : ms->uset[w] == 1 ? au : bu, ms->uset[w] == 0 ? v : ms->uset[w] == 1 ? av : bv
    for (; n--; z++, o++, d += dz, lr += dlr, lg += dlg, lbl += dlbl, u += du, v += dv, h += dh, lt += dlt, lb += dlb, ht += dht, hb += dhb, au += dau, av += dav, bu += dbu, bv += dbv) {
        DWORD ty, p;
        const DWORD *q0, *q1;
        int r, g, b, al, k, s, R, G, B, li = 0, hh = h, kr, kg, kb;
        if (d < *z) continue;
        ty = (DWORD)(v >> 12), q0 = px + (ty & hm) * tw, q1 = px + ((ty + 1) & hm) * tw, k = u >> 12;
        p = MvMix(q0[k & wm], q0[(k + 1) & wm], q1[k & wm], q1[(k + 1) & wm], ((DWORD)u >> 8) & 15, ((DWORD)v >> 8) & 15);
        al = (int)(p >> 24);
        if (al < ref) continue;
        R = (int)((p >> 16) & 255), G = (int)((p >> 8) & 255), B = (int)(p & 255);
        if (two) {
            const DWORD t = MvTexel(two, MV_AT(ML_TWO));
            const int a = (int)(t >> 24) + (int)(t >> 31), tr = (int)((t >> 16) & 255), tg = (int)((t >> 8) & 255), tb = (int)(t & 255);
            if (ms->mode == 6) R = (R * tr * a) >> 16, G = (G * tg * a) >> 16, B = (B * tb * a) >> 16;
            else if (ms->mode == 1) R += (tr * a) >> 8, G += (tg * a) >> 8, B += (tb * a) >> 8;
            else if (ms->mode == 4) R += (R * (2 * tr - 255) * a) >> 16, G += (G * (2 * tg - 255) * a) >> 16, B += (B * (2 * tb - 255) * a) >> 16;
            else R += ((tr - R) * a) >> 8, G += ((tg - G) * a) >> 8, B += ((tb - B) * a) >> 8;
        }
        if (nrm) {
            const DWORD t = MvTexel(nrm, MV_AT(ML_NRM));
            const int x = (int)((t >> 16) & 255) - 128, y = (int)((t >> 8) & 255) - 128, w = (int)(t & 255) - 128;
            li = (x * lt + y * lb) >> 7;
            hh = ((h >> 4) * w + (ht >> 4) * x + (hb >> 4) * y) >> 3;
        }
        kr = MV_KN(lr + li), kg = MV_KN(lg + li), kb = MV_KN(lbl + li);
        if (pw && (s = hh - MV_H0) > 0) s = pw[s >= 65536 - MV_H0 ? 255 : (s * 218) >> 14];
        else s = 0;
        if (inside) {
            r = (R * (kr + (s * sr >> 8))) >> 7, g = (G * (kg + (s * sg >> 8))) >> 7, b = (B * (kb + (s * sb >> 8))) >> 7;
        } else {
            r = (R * kr) >> 7, g = (G * kg) >> 7, b = (B * kb) >> 7;
            if (s) {
                int mr = 256, mg = 256, mb = 256;
                if (mask) {
                    const DWORD t = MvTexel(mask, MV_AT(ML_MASK));
                    if (ms->sh >= 0x3B) mr = mg = mb = (int)(t >> 24) + 1;   /* the normal mapped ones: its alpha */
                    else mr = (int)((t >> 16) & 255) + 1, mg = (int)((t >> 8) & 255) + 1, mb = (int)(t & 255) + 1;
                }
                r += (s * sr * mr) >> 16, g += (s * sg * mg) >> 16, b += (s * sb * mb) >> 16;
            }
        }
        if (env) {   /* added, times its alpha (RefBlendMode off) */
            const DWORD t = MvTexel(env, au, av);
            const int a = (int)(t >> 24) + 1;
            r += (int)((t >> 16) & 255) * a >> 8, g += (int)((t >> 8) & 255) * a >> 8, b += (int)(t & 255) * a >> 8;
        }
        MV_PUT();
    }
    #undef MV_AT
    (void)need;
}

#define MV_UV 1048576.0f         /* a place in a picture of its own: whole numbers of 2^-20 */
static int MvLog(DWORD n) { int k = 0; while (n > 1) n >>= 1, k++; return k; }
/* the triangle's steps for them; 0: it is drawn without (a sliver, whose steps are too large) */
static int MvRich(const Mv *m, const MvFace *f, MvSmp *sm, int *iv, int *dq, int *yq, float dw1, float dw2, float e1y, float e2y, float w1, float w2, float big, float rr, int tw, int th)
{
    const MvMesh *ms = f->ms;
    const MvBuf *mb = f->b;
    const MvPart *pt = mb >= m->part[0].buf && mb < m->part[0].buf + m->part[0].nbuf ? &m->part[0] : &m->part[1];
    const MvEx *a = mb->ex + (f->p[0] - mb->pt), *b = mb->ex + (f->p[1] - mb->pt), *c = mb->ex + (f->p[2] - mb->pt);
    const float *A = &a->h, *B = &b->h, *C = &c->h;
    float s[9], r1 = rr, r2 = rr;
    int k, last, need = m->lite ? ms->need & ~MX_T : ms->need;
    if (need & MX_P && m->lite && ms->lay[ML_NRM] >= 0 && ms->lay[ML_TWO] < 0 && ms->lay[ML_MASK] < 0 && ms->lay[ML_ENV] < 0) need &= MX_H;
    last = need & (MX_A | MX_B) ? 9 : need & MX_T ? 5 : 1;
    s[0] = 65536, s[1] = s[2] = m->keyl * 65536, s[3] = s[4] = 65536, s[5] = s[6] = s[7] = s[8] = MV_UV;
    for (k = 0; k < last; k++) {
        const float base = k > 4 ? MvBase(A[k], 0) : 0, p = (B[k] - A[k]) * s[k], q = (C[k] - A[k]) * s[k];
        float dx, dy;
        iv[k] = dq[k] = yq[k] = 0;
        if (!(k == 0 ? need & MX_H : k < 5 ? need & MX_T : k < 7 ? need & MX_A : need & MX_B)) continue;
        dx = p * dw1 + q * dw2, dy = p * e1y + q * e2y;
        if (dx > big || dx < -big || dy > big || dy < -big) return 0;
        iv[k] = (int)((A[k] - base) * s[k] + p * w1 + q * w2), dq[k] = (int)dx, yq[k] = (int)dy;
    }
    if (need == MX_H) return need;
    for (k = 0; k < 4; k++) sm[k].px = NULL;
    /* how many pixels one whole picture of each place takes (MvTri's: rr), for the size of its copy */
    if (need & MX_A) r1 = ((B[5] - A[5]) * (C[6] - A[6]) - (B[6] - A[6]) * (C[5] - A[5])) * (dw1 * e2y - dw2 * e1y);
    if (need & MX_B) r2 = ((B[7] - A[7]) * (C[8] - A[8]) - (B[8] - A[8]) * (C[7] - A[7])) * (dw1 * e2y - dw2 * e1y);
    if (r1 < 0) r1 = -r1;
    if (r2 < 0) r2 = -r2;
    for (k = 0; k < 4; k++) {
        const MvTex *t;
        const int set = k == ML_ENV ? 1 : ms->uset[k];
        float r;
        int L = 0, lw, lh;
        if (ms->lay[k] < 0 || (k == ML_NRM && m->lite)) continue;
        t = &pt->tex[ms->lay[k]];
        r = (set == 0 ? rr : set == 1 ? r1 : r2) * t->w * t->h;
        if (t->lv[1] != t->px) for (; L < 3 && r > 2.5f; r *= 0.25f) L++;
        lw = MvLog(t->w >> L ? t->w >> L : 1), lh = MvLog(t->h >> L ? t->h >> L : 1);
        sm[k].px = t->lv[L], sm[k].wm = (1u << lw) - 1, sm[k].hm = (1u << lh) - 1, sm[k].lw = lw;
        if (set) sm[k].su = 20 - lw, sm[k].sv = 20 - lh, sm[k].ou = -(1 << (19 - lw)), sm[k].ov = -(1 << (19 - lh));
        else {   /* the colour's place, in 1/4096 of its own texels and less half of one */
            sm[k].su = 12 + MvLog(tw) - lw, sm[k].sv = 12 + MvLog(th) - lh;
            if (sm[k].su < 4 || sm[k].sv < 4) return 0;
            sm[k].ou = 2048 - (1 << sm[k].su >> 1), sm[k].ov = 2048 - (1 << sm[k].sv >> 1);
        }
    }
    return need;
}

/* the two of them that most pixels are, as MvRowX draws them: a mask at the colour's place (hair, cloth) */
static void MvRowM(const MvMesh *ms, BOOL near_, const MvSmp *mask, const DWORD *px, int tw, int th, float *z, DWORD *o, int n, float d, float dz, const int *lv, const int *dlv, int u, int du, int v, int dv, int h, int dh)
{
    const DWORD wm = (DWORD)tw - 1, hm = (DWORD)th - 1;
    const int ref = (int)MV_REF(ms), alpha = ms->sh >= 0x3B;
    const int sr = ms->si[0], sg = ms->si[1], sb = ms->si[2];
    const BYTE *pw = ms->pw;
    int lr = lv[0], lg = lv[1], lbl = lv[2];
    const int dlr = dlv[0], dlg = dlv[1], dlbl = dlv[2];
    for (; n--; z++, o++, d += dz, lr += dlr, lg += dlg, lbl += dlbl, u += du, v += dv, h += dh) {
        DWORD ty, p;
        const DWORD *q0, *q1;
        int r, g, b, al, k, s, kr, kg, kb;
        if (d < *z) continue;
        ty = (DWORD)(v >> 12), q0 = px + (ty & hm) * tw, q1 = px + ((ty + 1) & hm) * tw, k = u >> 12;
        p = MvMix(q0[k & wm], q0[(k + 1) & wm], q1[k & wm], q1[(k + 1) & wm], ((DWORD)u >> 8) & 15, ((DWORD)v >> 8) & 15);
        al = (int)(p >> 24);
        if (al < ref) continue;
        kr = MV_K(lr), kg = MV_K(lg), kb = MV_K(lbl);
        r = ((int)((p >> 16) & 255) * kr) >> 7, g = ((int)((p >> 8) & 255) * kg) >> 7, b = ((int)(p & 255) * kb) >> 7;
        s = h - MV_H0;
        if (s > 0 && (s = pw[s >= 65536 - MV_H0 ? 255 : (s * 218) >> 14]) != 0) {
            const DWORD t = near_ ? mask->px[((DWORD)(v + 2048) >> mask->sv & mask->hm) << mask->lw | ((DWORD)(u + 2048) >> mask->su & mask->wm)] : MvTexel(mask, u, v);
            const int mg = alpha ? (int)(t >> 24) + 1 : (int)((t >> 8) & 255) + 1;
            r += (s * sr * (alpha ? mg : (int)((t >> 16) & 255) + 1)) >> 16, g += (s * sg * mg) >> 16, b += (s * sb * (alpha ? mg : (int)(t & 255) + 1)) >> 16;
        }
        MV_PUT();
    }
}
/* and a normal map as large as the colour's picture and at its place (skin) */
static void MvRowN(const MvMesh *ms, const DWORD *nx, const DWORD *px, int tw, int th, float *z, DWORD *o, int n, float d, float dz, const int *lv, const int *dlv, int u, int du, int v, int dv, const int *q, const int *dq)
{
    const DWORD wm = (DWORD)tw - 1, hm = (DWORD)th - 1;
    const int ref = (int)MV_REF(ms);
    const int sr = ms->si[0], sg = ms->si[1], sb = ms->si[2];
    const int dh = dq[0], dlt = dq[1], dlb = dq[2], dht = dq[3], dhb = dq[4];
    const BYTE *pw = ms->pw;
    int lr = lv[0], lg = lv[1], lbl = lv[2];
    const int dlr = dlv[0], dlg = dlv[1], dlbl = dlv[2];
    int h = q[0], lt = q[1], lb = q[2], ht = q[3], hb = q[4];
    for (; n--; z++, o++, d += dz, lr += dlr, lg += dlg, lbl += dlbl, u += du, v += dv, h += dh, lt += dlt, lb += dlb, ht += dht, hb += dhb) {
        DWORD x0, x1, y0, y1, fx, fy, w0, w1, w2, w3, A, B, C, D, rb, ag, t;
        int r, g, b, al, k, s, x, y, kr, kg, kb;
        if (d < *z) continue;
        x0 = (DWORD)(u >> 12), x1 = (x0 + 1) & wm, x0 &= wm;
        y0 = (DWORD)(v >> 12), y1 = ((y0 + 1) & hm) * tw, y0 = (y0 & hm) * tw;
        fx = ((DWORD)u >> 8) & 15, fy = ((DWORD)v >> 8) & 15;
        w3 = fx * fy, w2 = 16 * fy - w3, w1 = 16 * fx - w3, w0 = 256 - w1 - w2 - w3;
        A = px[y0 + x0], B = px[y0 + x1], C = px[y1 + x0], D = px[y1 + x1];
        ag = ((A >> 8) & 0xFF00FF) * w0 + ((B >> 8) & 0xFF00FF) * w1 + ((C >> 8) & 0xFF00FF) * w2 + ((D >> 8) & 0xFF00FF) * w3;
        al = (int)(ag >> 24);
        if (al < ref) continue;
        rb = (A & 0xFF00FF) * w0 + (B & 0xFF00FF) * w1 + (C & 0xFF00FF) * w2 + (D & 0xFF00FF) * w3;
        A = nx[y0 + x0], B = nx[y0 + x1], C = nx[y1 + x0], D = nx[y1 + x1];
        t = (A & 0xFF00FF) * w0 + (B & 0xFF00FF) * w1 + (C & 0xFF00FF) * w2 + (D & 0xFF00FF) * w3;
        x = (int)(t >> 24) - 128;
        y = (int)((((A >> 8) & 255) * w0 + ((B >> 8) & 255) * w1 + ((C >> 8) & 255) * w2 + ((D >> 8) & 255) * w3) >> 8) - 128;
        k = (x * lt + y * lb) >> 7;
        kr = MV_KN(lr + k), kg = MV_KN(lg + k), kb = MV_KN(lbl + k);
        r = ((int)(rb >> 24) * kr) >> 7, g = ((int)((ag >> 8) & 255) * kg) >> 7, b = ((int)((rb >> 8) & 255) * kb) >> 7;
        s = (((h >> 4) * ((int)((t >> 8) & 255) - 128) + (ht >> 4) * x + (hb >> 4) * y) >> 3) - MV_H0;
        if (s > 0) s = pw[s >= 65536 - MV_H0 ? 255 : (s * 218) >> 14], r += (s * sr) >> 8, g += (s * sg) >> 8, b += (s * sb) >> 8;
        MV_PUT();
    }
}

/* one triangle, its rows y0 .. y1 - 1. Along a row everything steps in whole numbers: turning a float
 * into one is what the console is slowest at */
static void MvTri(Mv *m, DWORD *out, const MvFace *f, int top, int end)
{
    const MvPt *a = f->p[0], *b = f->p[1], *c = f->p[2];
    const MvMesh *ms = f->ms;
    const MvTex *t = f->t && f->t->px ? f->t : NULL;
    const DWORD *px = NULL;
    float area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x), inv, x0, x1, y0, y1;
    int iy0, iy1, y, tw = 1, th = 1, du = 0, dv = 0, dl[3], glass[3];
    float dw1, dw2, w1r, w2r, e1y, e2y, dw, r1, r2, r3, dz, au = 0, av = 0, ub = 0, uc = 0, vb = 0, vc = 0, la[3], lb[3], lc[3];
    float rr = 0;
    MvSmp sm[4];
    int lean = 0, need = 0, iv[9], dq[9], yq[9];   /* MvEx's values in whole numbers: at the row's xa, a pixel on, a row on */
    int lod = 0, fast = 0, xa, ur = 0, vr = 0, lr[3], uy = 0, vy = 0, ly[3], even, i;
    if (area > -1e-6f && area < 1e-6f) return;
    x0 = a->x < b->x ? a->x : b->x, x1 = a->x > b->x ? a->x : b->x, y0 = a->y < b->y ? a->y : b->y, y1 = a->y > b->y ? a->y : b->y;
    if (c->x < x0) x0 = c->x;
    if (c->x > x1) x1 = c->x;
    if (c->y < y0) y0 = c->y;
    if (c->y > y1) y1 = c->y;
    if (x1 < 0 || y1 < (float)top || x0 >= (float)m->w || y0 >= (float)end) return;
    iy0 = y0 <= (float)top ? top : (int)y0, iy1 = y1 >= (float)end ? end - 1 : (int)y1;
    inv = 1 / area;
    for (i = 0; i < 3; i++) {   /* the light times the material's colour, below 4 */
        const float f = m->glass ? 65536.0f : ms->col[i] * 65536.0f, A = (i ? i > 1 ? a->b : a->g : a->l) * f;
        la[i] = A, lb[i] = (i ? i > 1 ? b->b : b->g : b->l) * f - A, lc[i] = (i ? i > 1 ? c->b : c->g : c->l) * f - A;
        lr[i] = ly[i] = 0;
    }
    dw1 = (c->y - a->y) * inv, e1y = -(c->x - a->x) * inv, dw2 = -(b->y - a->y) * inv, e2y = (b->x - a->x) * inv;
    if (t && !m->glass) {
        float ou = MvBase(a->u, t->cx), ov = MvBase(a->v, t->cy);
        if (t->lv[1] != t->px) {   /* texels a pixel */
            float r = ((b->u - a->u) * (c->v - a->v) - (b->v - a->v) * (c->u - a->u)) * t->w * t->h * inv;
            if (r < 0) r = -r;
            rr = r / (t->w * t->h);
            for (; lod < 3 && r > 2.5f; r *= 0.25f) lod++;
        }
        px = t->lv[lod], tw = (int)(t->w >> lod ? t->w >> lod : 1), th = (int)(t->h >> lod ? t->h >> lod : 1);
        if (m->cam) {   /* (what is linear on the screen is u / depth) */
            au = (a->u - ou) * tw * 4096.0f * a->z, av = (a->v - ov) * th * 4096.0f * a->z;
            ub = (b->u - ou) * tw * 4096.0f * b->z - au, uc = (c->u - ou) * tw * 4096.0f * c->z - au;
            vb = (b->v - ov) * th * 4096.0f * b->z - av, vc = (c->v - ov) * th * 4096.0f * c->z - av;
        } else {
        au = ((a->u - ou) * tw - 0.5f) * 4096.0f, av = ((a->v - ov) * th - 0.5f) * 4096.0f;
        ub = (b->u - a->u) * tw * 4096.0f, uc = (c->u - a->u) * tw * 4096.0f, vb = (b->v - a->v) * th * 4096.0f, vc = (c->v - a->v) * th * 4096.0f;
        du = (int)(ub * dw1 + uc * dw2), dv = (int)(vb * dw1 + vc * dw2);
        }
    } else if (m->glass) {   /* 8245C270: (what is behind her * 0.8) * tint, then the aura, strongest at the edges */
        for (y = 0; y < 3; y++) glass[y] = (int)(((m->back >> (16 - 8 * y)) & 255) * 0.8f * m->tint[y]);
    }
    if (px && t->cx == 0 && t->cy == 0 && !(tw & (tw - 1)) && !(th & (th - 1))) fast = 1;
    dw = dw1 + dw2;
    r1 = dw1 > 1e-9f || dw1 < -1e-9f ? 1 / dw1 : 0, r2 = dw2 > 1e-9f || dw2 < -1e-9f ? 1 / dw2 : 0, r3 = dw > 1e-9f || dw < -1e-9f ? 1 / dw : 0;
    for (i = 0; i < 3; i++) dl[i] = (int)(lb[i] * dw1 + lc[i] * dw2);
    dz = (b->z - a->z) * dw1 + (c->z - a->z) * dw2;
    w1r = (0.5f - a->x) * dw1 + (iy0 + 0.5f - a->y) * e1y, w2r = (0.5f - a->x) * dw2 + (iy0 + 0.5f - a->y) * e2y;
    /* what steps in whole numbers, at the row's pixel xa (kept near the triangle, so that nothing adds up) */
    xa = x0 < 0 ? 0 : (int)x0;
    {
        /* (a sliver's steps are too large for that: its rows are begun one by one) */
        float w1 = w1r + xa * dw1, w2 = w2r + xa * dw2, far_ = x1 - x0 + y1 - y0 + 4, big = 1e9f / far_;
        #define MV_BIG(p, q) ((p) * dw1 + (q) * dw2 > big || (p) * dw1 + (q) * dw2 < -big || (p) * e1y + (q) * e2y > big || (p) * e1y + (q) * e2y < -big)
        even = !MV_BIG(lb[0], lc[0]) && !MV_BIG(lb[1], lc[1]) && !MV_BIG(lb[2], lc[2]) && (!px || m->cam || (!MV_BIG(ub, uc) && !MV_BIG(vb, vc)));
        #undef MV_BIG
        if (even) {
            for (i = 0; i < 3; i++) lr[i] = (int)(la[i] + lb[i] * w1 + lc[i] * w2), ly[i] = (int)(lb[i] * e1y + lc[i] * e2y);
            if (fast && ms->need && !m->cam && f->b->ex) need = MvRich(m, f, sm, iv, dq, yq, dw1, dw2, e1y, e2y, w1, w2, big, rr, tw, th);
            if (need & MX_H && need != MX_H && !MV_INSIDE(ms) && !sm[ML_TWO].px && !sm[ML_ENV].px) {
                if (sm[ML_MASK].px) lean = !sm[ML_NRM].px && !ms->uset[ML_MASK];
                else if (sm[ML_NRM].px && !ms->uset[ML_NRM] && sm[ML_NRM].lw == MvLog(tw) && sm[ML_NRM].hm == (DWORD)th - 1) lean = 2;
            }
            if (px && !m->cam) ur = (int)(au + ub * w1 + uc * w2), uy = (int)(ub * e1y + uc * e2y), vr = (int)(av + vb * w1 + vc * w2), vy = (int)(vb * e1y + vc * e2y);
        }
    }
    for (y = iy0; y <= iy1; y++, w1r += e1y, w2r += e2y, lr[0] += ly[0], lr[1] += ly[1], lr[2] += ly[2], ur += uy, vr += vy) {
        const int row = y - iy0;
        /* the pixels of the row: where w1 >= 0, w2 >= 0, w1 + w2 <= 1 */
        float lo = x0 < 1 ? 0 : x0 - 1, hi = x1 > (float)m->w - 1 ? (float)m->w - 1 : x1, w1, w2, d, *z;
        int x, xe, u, v, l[3], seg = -1;
        float uz = 0, vz = 0, iz = 0, fu = 0, fv = 0;
        DWORD *o;
        if (dw1 > 1e-9f) { float q = -w1r * r1; if (q > lo) lo = q; } else if (dw1 < -1e-9f) { float q = -w1r * r1; if (q < hi) hi = q; } else if (w1r < 0) continue;
        if (dw2 > 1e-9f) { float q = -w2r * r2; if (q > lo) lo = q; } else if (dw2 < -1e-9f) { float q = -w2r * r2; if (q < hi) hi = q; } else if (w2r < 0) continue;
        d = 1 - w1r - w2r;
        if (dw > 1e-9f) { float q = d * r3; if (q < hi) hi = q; } else if (dw < -1e-9f) { float q = d * r3; if (q > lo) lo = q; } else if (d < 0) continue;
        if (!(hi >= lo) || lo < 0 || hi > (float)m->w) continue;
        lo -= 0.002f, hi += 0.002f;   /* shared edges leave no gap */
        if (lo < 0) lo = 0;
        x = (int)lo, xe = (int)hi;
        if ((float)x < lo) x++;
        if (x > xe || xe >= (int)m->w) continue;
        w1 = w1r + x * dw1, w2 = w2r + x * dw2;
        d = a->z + (b->z - a->z) * w1 + (c->z - a->z) * w2 + 5e-5f;   /* at the same depth the later one shows (LESSEQUAL) */
        for (i = 0; i < 3; i++) l[i] = even ? lr[i] + (x - xa) * dl[i] : (int)(la[i] + lb[i] * w1 + lc[i] * w2);
        if (px && m->cam) {
            uz = au + ub * w1 + uc * w2, vz = av + vb * w1 + vc * w2, iz = d - 5e-5f;
            if (iz < 1e-4f) iz = 1e-4f;
            fu = uz / iz - 2048.0f, fv = vz / iz - 2048.0f;
            u = v = 0, seg = 0;
        } else if (even) u = ur + (x - xa) * du, v = vr + (x - xa) * dv;
        else u = (int)(au + ub * w1 + uc * w2), v = (int)(av + vb * w1 + vc * w2);
        z = m->z + y * m->w + x, o = out + y * m->w + x;
        if (need) {
            int q[9], k;
            for (k = 0; k < (need & (MX_A | MX_B) ? 9 : need & MX_T ? 5 : 1); k++) q[k] = iv[k] + yq[k] * row + dq[k] * (x - xa);
            for (; k < 9; k++) q[k] = dq[k] = 0;
            if (need == MX_H) MvRowH(ms, px, tw, th, z, o, xe - x + 1, d, dz, l, dl, u, du, v, dv, q[0], dq[0]);
            else if (lean == 1) MvRowM(ms, m->lite, &sm[ML_MASK], px, tw, th, z, o, xe - x + 1, d, dz, l, dl, u, du, v, dv, q[0], dq[0]);
            else if (lean == 2) MvRowN(ms, sm[ML_NRM].px, px, tw, th, z, o, xe - x + 1, d, dz, l, dl, u, du, v, dv, q, dq);
            else MvRowX(ms, need, sm, px, tw, th, z, o, xe - x + 1, d, dz, l, dl, u, du, v, dv, q, dq);
            continue;
        }
        if (fast && seg < 0) {   /* what nearly all of a costume is: a repeated picture whose sides are powers of two */
            const DWORD wm = (DWORD)tw - 1, hm = (DWORD)th - 1, ref = ms->blend && (!ms->test || ms->ref < 4) ? 4 : ms->test ? ms->ref : 0;
            const float *e = z + (xe - x);
            const int d0 = dl[0], d1 = dl[1], d2 = dl[2];
            int l0 = l[0], l1 = l[1], l2 = l[2];
            for (; z <= e; z++, o++, d += dz, l0 += d0, l1 += d1, l2 += d2, u += du, v += dv) {
                DWORD tx, ty, fx, fy, w0, wb, wc, w3, A, B, C, D, rb, g, al;
                const DWORD *q0, *q1;
                if (d < *z) continue;
                tx = (DWORD)(u >> 12), ty = (DWORD)(v >> 12), fx = ((DWORD)u >> 8) & 15, fy = ((DWORD)v >> 8) & 15;
                q0 = px + (ty & hm) * tw, q1 = px + ((ty + 1) & hm) * tw;
                A = q0[tx & wm], B = q0[(tx + 1) & wm], C = q1[tx & wm], D = q1[(tx + 1) & wm];
                w3 = fx * fy, wc = 16 * fy - w3, wb = 16 * fx - w3, w0 = 256 - wb - wc - w3;
                g = ((A >> 8) & 0xFF00FF) * w0 + ((B >> 8) & 0xFF00FF) * wb + ((C >> 8) & 0xFF00FF) * wc + ((D >> 8) & 0xFF00FF) * w3;
                al = g >> 24;
                if (al < ref) continue;
                rb = (((A & 0xFF00FF) * w0 + (B & 0xFF00FF) * wb + (C & 0xFF00FF) * wc + (D & 0xFF00FF) * w3) >> 8) & 0xFF00FF;
                A = ((rb >> 16) * (DWORD)MV_K(l0)) >> 7, B = ((rb & 255) * (DWORD)MV_K(l2)) >> 7, g = (((g >> 8) & 255) * (DWORD)MV_K(l1)) >> 7;
                rb = (A > 255 ? 255 : A) << 16 | (B > 255 ? 255 : B);
                if (g > 255) g = 255;
                if (ms->blend) {
                    const DWORD q = *o, ia = ms->add ? 256 : 256 - al;
                    if (ms->add) {
                        rb = ((rb * al >> 8) & 0xFF00FF) + (q & 0xFF00FF), g = (g * al >> 8) + ((q >> 8) & 255);
                        A = rb & 0x1000100, rb = (rb | (A - (A >> 8))) & 0xFF00FF;
                        if (g > 255) g = 255;
                    } else rb = ((rb * al + (q & 0xFF00FF) * ia) >> 8) & 0xFF00FF, g = (g * al + ((q >> 8) & 255) * ia) >> 8;
                    *o = 0xFF000000u | rb | g << 8;
                    if (al > 200) *z = d - 5e-5f;
                    continue;
                }
                *o = 0xFF000000u | rb | g << 8;
                *z = d - 5e-5f;
            }
            continue;
        }
        for (; x <= xe; x++, z++, o++, d += dz, l[0] += dl[0], l[1] += dl[1], l[2] += dl[2], u += du, v += dv) {
            DWORD p, al;
            int r, g, bl;
            if (seg >= 0 && --seg < 0) {   /* the picture's place: right every 16 pixels, straight between */
                int n = xe - x < 16 ? xe - x : 16;
                float nu, nv, q;
                if (n < 1) n = 1;
                q = 1.0f / n;
                uz += (ub * dw1 + uc * dw2) * n, vz += (vb * dw1 + vc * dw2) * n, iz += dz * n;
                if (iz < 1e-4f) iz = 1e-4f;
                nu = uz / iz - 2048.0f, nv = vz / iz - 2048.0f;
                u = (int)fu, v = (int)fv, du = (int)((nu - fu) * q), dv = (int)((nv - fv) * q);
                fu = nu, fv = nv, seg = n;
            }
            if (d < *z) continue;
            if (m->glass) {
                const DWORD k = l[0] > 0 ? (DWORD)l[0] >> 8 : 0;
                r = glass[0] + (int)(k * m->aur[0] >> 8), g = glass[1] + (int)(k * m->aur[1] >> 8), bl = glass[2] + (int)(k * m->aur[2] >> 8);
                *o = 0xFF000000u | (DWORD)(r > 255 ? 255 : r) << 16 | (DWORD)(g > 255 ? 255 : g) << 8 | (DWORD)(bl > 255 ? 255 : bl);
                *z = d - 5e-5f;
                continue;
            }
            p = 0xFFC0C0C0, al = 255;
            if (px) {
                int tx = u >> 12, ty = v >> 12, X = MvWrap(tx, tw, t->cx), X1 = MvWrap(tx + 1, tw, t->cx);
                const DWORD *r0 = px + MvWrap(ty, th, t->cy) * tw, *r1 = px + MvWrap(ty + 1, th, t->cy) * tw;
                p = MvMix(r0[X], r0[X1], r1[X], r1[X1], (u >> 8) & 15, (v >> 8) & 15);
                al = p >> 24;
                if (ms->test && al < ms->ref) continue;
                if (ms->blend && al < 4) continue;
            }
            r = (int)((p >> 16) & 255) * MV_K(l[0]) >> 7, g = (int)((p >> 8) & 255) * MV_K(l[1]) >> 7, bl = (int)(p & 255) * MV_K(l[2]) >> 7;
            if (ms->blend) {
                DWORD q = *o, ia = ms->add ? 256 : 256 - al;
                r = (r * (int)al >> 8) + (int)(((q >> 16) & 255) * ia >> 8), g = (g * (int)al >> 8) + (int)(((q >> 8) & 255) * ia >> 8);
                bl = (bl * (int)al >> 8) + (int)((q & 255) * ia >> 8);
            }
            *o = 0xFF000000u | (DWORD)(r > 255 ? 255 : r) << 16 | (DWORD)(g > 255 ? 255 : g) << 8 | (DWORD)(bl > 255 ? 255 : bl);
            if (!ms->blend || al > 200) *z = d - 5e-5f;
        }
    }
}

/* takes bands of the picture being made until there are none left; FALSE: there was nothing to do */
static BOOL MvBands(void)
{
    BOOL any = FALSE;
    while (s_mvNext < MV_BANDS) {
        LONG k = InterlockedIncrement(&s_mvNext) - 1;
        Mv *m;
        DWORD i, y0, y1, n;
        if (k >= MV_BANDS) break;
        __lwsync();
        any = TRUE;
        m = s_mvM;
        if (s_mvJob) {
            s_mvJob(m, (DWORD)k);
            __lwsync();
            InterlockedIncrement(&s_mvDone);
            continue;
        }
        n = (m->h + MV_BANDS - 1) / MV_BANDS;
        y0 = (DWORD)k * n, y1 = y0 + n > m->h ? m->h : y0 + n;
        if (y0 < y1) {
            for (i = y0 * m->w; i < y1 * m->w; i++) s_mvOut[i] = m->pic ? m->pic[i] : m->back, m->z[i] = -1e9f;
            for (n = 0; n < s_mvRuns; n++) {
                const MvRun *u = &s_mvRun[n];
                if (!u->n || u->b0 > k || u->b1 < k) continue;
                for (i = u->at; i < u->at + u->n; i++)
                    if (s_mvSpan[i * 2] <= k && s_mvSpan[i * 2 + 1] >= k) MvTri(m, s_mvOut, &s_mvFace[i], (int)y0, (int)y1);
            }
        }
        __lwsync();
        InterlockedIncrement(&s_mvDone);
    }
    return any;
}

/* a camera's point: z is 1 / depth; not above 0 it is behind (x, y then as they are, z its depth less MV_NEAR) */
static __inline void MvEye(const Mv *m, MvPt *r, float x, float y, float depth, float mx, float my)
{
    float k;
    if (depth <= MV_NEAR) {
        r->x = x, r->y = y, r->z = depth - MV_NEAR;
        return;
    }
    k = 1 / depth;
    r->x = mx + x * m->camFocal * k, r->y = my - y * m->camFocal * k, r->z = k;
}
/* what is left of a triangle that reaches behind the camera: 0, 3 or 4 points */
static DWORD MvCut(const Mv *m, const MvPt *const q[3], const MvPt *o[4], MvPt *pool, DWORD *used, float mx, float my)
{
    DWORD i, n = 0;
    for (i = 0; i < 3; i++) {
        const MvPt *a = q[i], *b = q[(i + 1) % 3];
        if (a->z > 0) o[n++] = a;
        if ((a->z > 0) != (b->z > 0)) {
            const MvPt *in = a->z > 0 ? a : b, *be = a->z > 0 ? b : a;
            float d = 1 / in->z, f = 1 / m->camFocal, x = (in->x - mx) * d * f, y = (my - in->y) * d * f, bd = be->z + MV_NEAR, t = (d - MV_NEAR * 1.001f) / (d - bd);
            MvPt *r;
            if (*used >= MV_CUT) return 0;
            r = &pool[(*used)++];
            MvEye(m, r, x + (be->x - x) * t, y + (be->y - y) * t, MV_NEAR * 1.001f, mx, my);
            r->l = in->l + (be->l - in->l) * t, r->g = in->g + (be->g - in->g) * t, r->b = in->b + (be->b - in->b) * t, r->u = in->u + (be->u - in->u) * t, r->v = in->v + (be->v - in->v) * t;
            o[n++] = r;
        }
    }
    return n;
}

/* job in MV_BANDS shares, by all threads */
static void MvShare(Mv *m, void (*job)(Mv *m, DWORD k))
{
    s_mvM = m, s_mvJob = job, s_mvDone = 0;
    __lwsync();
    s_mvNext = 0;
    MvBands();
    while (s_mvDone < MV_BANDS) Sleep(0);
    s_mvJob = NULL;
}
/* share k of MV_BANDS of the points of the picture that is being made (s_mvPt) */
static void MvPoints(Mv *m, DWORD k)
{
    const DWORD each = (s_mvPt.n + MV_BANDS - 1) / MV_BANDS, first = each * k, end = first + each < s_mvPt.n ? first + each : s_mvPt.n;
    const float cs = s_mvPt.cs, sn = s_mvPt.sn, cp = s_mvPt.cp, sp = s_mvPt.sp, mx = s_mvPt.mx, my = s_mvPt.my;
    const float cx = s_mvPt.cx, cy = s_mvPt.cy, cz = s_mvPt.cz, scale = s_mvPt.scale, dist = s_mvPt.dist;
    DWORD p, i;
    for (p = 0; p < MV_PARTS; p++)
        for (i = 0; i < m->part[p].nbuf; i++) {
            const MvBuf *b = &m->part[p].buf[i];
            const MvVert *v = b->v, *e;
            DWORD at, a, z;
            MvPt *r;
            if (!v || !b->pt) continue;
            at = (DWORD)(b->pt - s_mvPt.pt), a = first > at ? first - at : 0, z = end > at ? end - at : 0;
            if (z > b->nv) z = b->nv;
            if (a >= z) continue;
            r = b->pt + a, e = v + z, v += a;
            for (; v < e; v++, r++) {
                float dx = v->p[0] - cx, dz = v->p[2] - cz, nx, ny, nz = 1, l = 1;
                r->x = mx + (dx * cs + dz * sn) * scale * MV_FLIP;
                r->y = my - (v->p[1] - cy) * scale;
                r->z = -dx * sn + dz * cs;
                if (m->cam) {   /* (it turns the other way than the costume would) */
                    float to = v->p[0] * sn + v->p[2] * cs, y = v->p[1] - m->camY;
                    MvEye(m, r, (v->p[0] * cs - v->p[2] * sn) * MV_FLIP, y * cp - to * sp, dist - to * cp - y * sp, mx, my);
                }
                r->u = v->u, r->v = v->v;
                if (v->lit) {
                    nx = (v->n[0] * cs + v->n[2] * sn) * (1.0f / MV_N) * MV_FLIP, ny = v->n[1] * (1.0f / MV_N), nz = (-v->n[0] * sn + v->n[2] * cs) * (1.0f / MV_N);
                    if (nz < 0) nx = -nx, ny = -ny, nz = -nz;
                    if (m->lamps && !m->glass) {   /* as the game's vertex shaders: the light around, more from above, and four lamps */
                        float R = m->amb[0][0] + m->amb[1][0] * ny, G = m->amb[0][1] + m->amb[1][1] * ny, B = m->amb[0][2] + m->amb[1][2] * ny;
                        DWORD j;
                        for (j = 0; j < 4; j++) {
                            float f = nx * m->dway[j][0] + ny * m->dway[j][1] + nz * m->dway[j][2];
                            if (f > 0) R += f * m->dcol[j][0], G += f * m->dcol[j][1], B += f * m->dcol[j][2];
                        }
                        r->l = R > 1.9f ? 1.9f : R, r->g = G > 1.9f ? 1.9f : G, r->b = B > 1.9f ? 1.9f : B;
                        continue;
                    }
                    l = 0.62f + 0.55f * (nz * 0.72f + ny * 0.5f - nx * 0.48f);
                    if (l < 0.45f) l = 0.45f;
                }
                if (m->glass) {
                    l = v->lit ? 1 - nz : 0.5f;
                    l = 0.12f + l * l;
                }
                r->l = r->g = r->b = l;
            }
            if (m->shine && b->ex && b->want) {   /* light and halfway direction in the model's space instead of each normal in the picture's */
                const float *L = m->key[b->tg != NULL], *H = m->half[b->tg != NULL];
                const float l0 = L[0] * cs * MV_FLIP - L[2] * sn, l1 = L[1], l2 = L[0] * sn * MV_FLIP + L[2] * cs;
                const float h0 = H[0] * cs * MV_FLIP - H[2] * sn, h1 = H[1], h2 = H[0] * sn * MV_FLIP + H[2] * cs;
                MvEx *q = b->ex + a;
                const BYTE want = b->want;
                for (v = b->v + a; v < e; v++, q++, a++) {
                    const float n0 = v->n[0] * (1.0f / MV_N), n1 = v->n[1] * (1.0f / MV_N), n2 = v->n[2] * (1.0f / MV_N);
                    const float s = -n0 * sn + n2 * cs < 0 ? -1.0f : 1.0f;
                    q->h = (n0 * h0 + n1 * h1 + n2 * h2) * s;
                    if (want & MX_T && b->tg) {
                        const signed char *g = b->tg + a * 3;
                        const float t0 = g[0] * (1 / 127.0f), t1 = g[1] * (1 / 127.0f), t2 = g[2] * (1 / 127.0f);
                        const float b0 = n1 * t2 - n2 * t1, b1 = n2 * t0 - n0 * t2, b2 = n0 * t1 - n1 * t0;   /* normal x tangent, as shader 34 */
                        q->lt = t0 * l0 + t1 * l1 + t2 * l2, q->lb = b0 * l0 + b1 * l1 + b2 * l2;
                        q->ht = t0 * h0 + t1 * h1 + t2 * h2, q->hb = b0 * h0 + b1 * h1 + b2 * h2;
                    }
                    if (want & MX_ENV) q->a[0] = 0.5f + (n0 * cs + n2 * sn) * MV_FLIP * s * 0.49f, q->a[1] = 0.5f - n1 * s * 0.49f;
                    else if (want & MX_A && b->uv[0]) q->a[0] = b->uv[0][a * 2], q->a[1] = b->uv[0][a * 2 + 1];
                    if (want & MX_B && b->uv[1]) q->b[0] = b->uv[1][a * 2], q->b[1] = b->uv[1][a * 2 + 1];
                }
            }
        }
}

/* share k of MV_BANDS of the picture's triangles: the meshes that begin in it */
static void MvFaces(Mv *m, DWORD k)
{
    const DWORD each = (s_mvIx + MV_BANDS - 1) / MV_BANDS, h = m->h;
    const float w = (float)m->w, ib = 1.0f / ((h + MV_BANDS - 1) / MV_BANDS);
    MvFace *f = s_mvFace;
    BYTE *span = s_mvSpan;
    DWORD i;
    for (i = 0; i < s_mvRuns; i++) {
        MvRun *u = &s_mvRun[i];
        const MvMesh *ms = u->ms;
        const MvBuf *b = u->b;
        const MvTex *t = u->t;
        const MvPt *q[3], *c4[4];
        DWORD have = 0, odd = 0, j, faces = u->at;
        if (u->at < each * k) continue;
        if (u->at >= each * (k + 1)) break;
        q[0] = q[1] = q[2] = NULL;
        for (j = 0; j < ms->count; j++) {
            DWORD x = b->ix[ms->first + j];
            float y0, y1;
            if (x == 0xFFFF || x >= b->nv) {
                have = odd = 0;
                continue;
            }
            q[0] = q[1], q[1] = q[2], q[2] = b->pt + x;
            if (++have < 3) continue;
            have = 3, odd ^= 1;
            if (q[0] == q[1] || q[1] == q[2] || q[0] == q[2]) continue;
            if (m->cam && (q[0]->z <= 0 || q[1]->z <= 0 || q[2]->z <= 0)) {
                DWORD c = q[0]->z <= 0 && q[1]->z <= 0 && q[2]->z <= 0 ? 0 : MvCut(m, q, c4, s_mvPt.pool, &s_mvPt.cut, s_mvPt.mx, s_mvPt.my), e;
                for (e = 2; e < c; e++) {
                    if (ms->cull) {
                        float a = (c4[e - 1]->x - c4[0]->x) * (c4[e]->y - c4[0]->y) - (c4[e - 1]->y - c4[0]->y) * (c4[e]->x - c4[0]->x);
                        if (odd ? a > 0 : a < 0) continue;
                    }
                    span[faces * 2] = 0, span[faces * 2 + 1] = MV_BANDS - 1;
                    f[faces].p[0] = c4[0], f[faces].p[1] = c4[e - 1], f[faces].p[2] = c4[e], f[faces].ms = ms, f[faces].t = t, f[faces].b = b;
                    faces++;
                }
                continue;
            }
            if (((q[0]->x < 0 && q[1]->x < 0 && q[2]->x < 0) || (q[0]->x >= w && q[1]->x >= w && q[2]->x >= w))) continue;
            if (ms->cull) {   /* D3DCULL_CW: clockwise on the screen is the back; every second one of a strip is turned */
                float a = (q[1]->x - q[0]->x) * (q[2]->y - q[0]->y) - (q[1]->y - q[0]->y) * (q[2]->x - q[0]->x);
                if (odd ? a > 0 : a < 0) continue;
            }
            y0 = q[0]->y < q[1]->y ? q[0]->y : q[1]->y, y1 = q[0]->y > q[1]->y ? q[0]->y : q[1]->y;
            if (q[2]->y < y0) y0 = q[2]->y;
            if (q[2]->y > y1) y1 = q[2]->y;
            if (!(y1 >= 0) || !(y0 < (float)h)) continue;
            span[faces * 2] = (BYTE)(y0 <= 0 ? 0 : (int)(y0 * ib)), span[faces * 2 + 1] = (BYTE)(y1 >= (float)h ? MV_BANDS - 1 : (int)(y1 * ib));
            f[faces].p[0] = q[0], f[faces].p[1] = q[1], f[faces].p[2] = q[2], f[faces].ms = ms, f[faces].t = t, f[faces].b = b;
            faces++;
        }
        u->n = faces - u->at, u->b0 = 255, u->b1 = 0;
        for (j = u->at; j < faces; j++) {
            if (span[j * 2] < u->b0) u->b0 = span[j * 2];
            if (span[j * 2 + 1] > u->b1) u->b1 = span[j * 2 + 1];
        }
    }
}

/* the costume seen from the angle (radians, 0 = the front), zoom 1 = all of it, up: the middle's place
 * from the feet (0) to the top (1); jx, jy: parts of a pixel. out: w * h pixels, cleared to back first.
 * One picture at a time. FALSE: no memory */
static BOOL MvDraw(Mv *m, DWORD *out, DWORD w, DWORD h, float angle, float zoom, float up, float jx, float jy, DWORD back)
{
    DWORD i, p, pass, n = w * h, pts = 0, faces = 0;
    float cs = (float)cos(angle), sn = (float)sin(angle), high = m->hi[1] - m->lo[1], scale, cy, cx, cz;
    MvPt *pt;
    MvFace *f;
    BYTE *span;
    MvPt *pool;
    MvRun *run;
    DWORD runs = 0;
    float cp = m->cam ? (float)cos(m->camPitch) : 1, sp = m->cam ? (float)sin(m->camPitch) : 0, mx = w * 0.5f + jx, my = h * 0.5f + jy;
    if (m->zn < n || !m->z) {
        CoreFree(m->z);
        m->zn = 0;
        if ((m->z = (float *)CoreAlloc(n * 4)) == NULL) return FALSE;
        m->zn = n;
    }
    for (p = 0; p < MV_PARTS; p++) {
        for (i = 0; i < m->part[p].nbuf; i++) pts += m->part[p].buf[i].v ? m->part[p].buf[i].nv : 0;
        for (i = 0; i < m->part[p].nmesh; i++) faces += m->part[p].mesh[i].count * (m->cam ? 2 : 1);
        runs += m->part[p].nmesh;
    }
    if (m->cam) pts += MV_CUT;
    if (!m->work || m->workN != pts + faces) {
        CoreFree(m->work);
        m->workN = pts + faces;
        if ((m->work = CoreAlloc(pts * sizeof(MvPt) + faces * (sizeof(MvFace) + 2) + runs * sizeof(MvRun) + 16)) == NULL) return FALSE;
        if (m->shine && !m->ex) {   /* (without memory for it: no highlights) */
            DWORD at = 0;
            for (p = 0; p < MV_PARTS; p++) for (i = 0; i < m->part[p].nbuf; i++) at += m->part[p].buf[i].want ? m->part[p].buf[i].nv : 0;
            if (at && (m->ex = (MvEx *)CoreAlloc(at * sizeof(MvEx))) != NULL)
                for (at = p = 0; p < MV_PARTS; p++)
                    for (i = 0; i < m->part[p].nbuf; i++) if (m->part[p].buf[i].want) m->part[p].buf[i].ex = m->ex + at, at += m->part[p].buf[i].nv;
        }
    }
    pt = (MvPt *)m->work, run = (MvRun *)(pt + pts), f = (MvFace *)(run + runs), span = (BYTE *)(f + faces), pool = pt + pts - MV_CUT;
    m->w = w, m->h = h, m->back = back;
    for (i = 0; i < 3; i++) m->aur[i] = (DWORD)(255 * (m->aura[i] < 0 ? 0 : m->aura[i]));
    if (high < 0.01f) high = 0.01f;
    scale = h * 0.94f / high * zoom;
    cy = m->lo[1] + high * up, cx = (m->lo[0] + m->hi[0]) * 0.5f, cz = 0;
    faces = runs = 0;
    /* the points: which buffers are seen, then their points in shares */
    {
        MvPt *r = pt;
        for (p = 0; p < MV_PARTS; p++)
            for (i = 0; i < m->part[p].nbuf; i++) {
                MvBuf *b = &m->part[p].buf[i];
                b->pt = NULL;
                if (!b->v) continue;
                if (m->cam && b->ball > 0) {   /* all of it beside, above, below or behind the picture */
                    float to = b->mid[0] * sn + b->mid[2] * cs, y = b->mid[1] - m->camY, X = b->mid[0] * cs - b->mid[2] * sn, Y = y * cp - to * sp, D = zoom - to * cp - y * sp;
                    float ax = (w * 0.5f + 1) / m->camFocal, ay = ((Y > 0 ? my : h - my) + 1) / m->camFocal, len = (float)sqrt(1 + ay * ay);
                    if (X < 0) X = -X;
                    if (D < -b->ball || X - D * ax > b->ball * (1 + ax) || (Y > 0 ? Y : -Y) - D * ay > b->ball * len) continue;
                }
                if (!m->cam && b->ball > 0) {
                    float X = (b->mid[0] - cx) * cs + (b->mid[2] - cz) * sn, Y = b->mid[1] - cy, R = b->ball * scale + 2;
                    X *= scale * MV_FLIP, Y *= scale;
                    if (X - R > w * 0.5f || X + R < w * -0.5f || Y - R > h * 0.5f || Y + R < h * -0.5f) continue;
                }
                b->pt = r, r += b->nv;
            }
        s_mvPt.pt = pt, s_mvPt.n = (DWORD)(r - pt), s_mvPt.cs = cs, s_mvPt.sn = sn, s_mvPt.cp = cp, s_mvPt.sp = sp, s_mvPt.mx = mx, s_mvPt.my = my;
        s_mvPt.cx = cx, s_mvPt.cy = cy, s_mvPt.cz = cz, s_mvPt.scale = scale, s_mvPt.dist = zoom;
        s_mvBusy = TRUE;
        MvShare(m, MvPoints);
    }
    /* the meshes in the order they are drawn, what is solid first; then their triangles in shares */
    for (pass = 0; pass < 2; pass++)
        for (p = 0; p < MV_PARTS; p++)
            for (i = 0; i < m->part[p].nmesh; i++) {
                const MvMesh *ms = &m->part[p].mesh[i];
                const MvBuf *b = &m->part[p].buf[ms->buf];
                MvRun *u = &run[runs];
                if (m->glass ? pass || ms->shadow : ms->blend != (pass != 0)) continue;
                if (!b->pt) continue;
                u->ms = ms, u->b = b, u->t = ms->tex >= 0 ? &m->part[p].tex[ms->tex] : NULL, u->at = faces, u->n = 0;
                runs++, faces += ms->count * (m->cam ? 2 : 1);   /* (one that is cut can make two) */
            }
    s_mvFace = f, s_mvSpan = span, s_mvRun = run, s_mvRuns = runs, s_mvIx = faces;
    s_mvPt.pool = pool, s_mvPt.cut = 0;
    if (m->cam) for (s_mvM = m, i = 0; i < MV_BANDS; i++) MvFaces(m, i);   /* (the points cut off are counted together) */
    else MvShare(m, MvFaces);
    for (i = 0, m->tris = 0; i < runs; i++) m->tris += run[i].n;
    s_mvM = m, s_mvOut = out, s_mvDone = 0;
    __lwsync();
    s_mvNext = 0;
    MvBands();
    while (s_mvDone < MV_BANDS) Sleep(0);
    s_mvBusy = FALSE;
    return TRUE;
}

/* half of a, half of b, into a */
static void MvHalf(DWORD *a, const DWORD *b, DWORD n)
{
    for (; n--; a++, b++) *a = (*a & *b) + (((*a ^ *b) & 0xFEFEFEFE) >> 1);
}

/* the picture with smooth edges: 1, 2 or 4 of it, moved by parts of a pixel (tmp: as many pixels, times 2 for 4) */
static BOOL MvSmooth(Mv *m, DWORD *out, DWORD *tmp, DWORD w, DWORD h, float angle, float zoom, float up, DWORD back, DWORD times)
{
    DWORD n = w * h;
    if (times < 2) return MvDraw(m, out, w, h, angle, zoom, up, 0, 0, back);
    if (!MvDraw(m, out, w, h, angle, zoom, up, -0.25f, times < 4 ? -0.25f : -0.125f, back) || !MvDraw(m, tmp, w, h, angle, zoom, up, 0.25f, times < 4 ? 0.25f : 0.125f, back)) return FALSE;
    MvHalf(out, tmp, n);
    if (times < 4) return TRUE;
    if (!MvDraw(m, tmp, w, h, angle, zoom, up, -0.125f, 0.375f, back) || !MvDraw(m, tmp + n, w, h, angle, zoom, up, 0.125f, -0.375f, back)) return FALSE;
    MvHalf(tmp, tmp + n, n);
    MvHalf(out, tmp, n);
    return TRUE;
}

/* one side of a part: a file of the mods folder (with a dot), else a part's name: the mods folder first (a
 * replaced part), then the game */
static void MvSide(const char *spec, const char *ext, Src *s)
{
    char n[56];
    memset(s, 0, sizeof *s);
    if (!spec[0] || SrcMod(spec, s) || strchr(spec, '.')) return;
    _snprintf(n, sizeof n, "%.40s%s", spec, ext);
    if (!SrcMod(n, s)) SrcGame(n, s);
}

/* ---- the heads (the game's "extra parts") a costume can wear: those it has, the game's for the fighter, and
 * those of the fighter's other costumes in doa4lr.ini */
#define HD_MAX 40
#define HD_WORN 16        /* MAX_HAIR, and the characters of hair = (doa4mods.c) */
#define HD_TEXT 255
static char (*s_hd)[96];
static volatile DWORD s_hdN;
static BYTE s_hdOn[HD_WORN];     /* the worn ones' numbers in s_hd, in their order */
static DWORD s_hdOnN;
static char s_mvHead[96];        /* the head MvLoad puts on instead of the costume's own setting */

static void HdAdd(const char *list, BOOL on)
{
    while (*list) {
        DWORD n = (DWORD)strcspn(list, ","), k, i;
        const char *p = list;
        char v[96];
        list += n + (list[n] == ',');
        while (n && *p == ' ') p++, n--;
        while (n && p[n - 1] == ' ') n--;
        if (!n || n >= sizeof v || (n == 4 && !_strnicmp(p, "none", 4))) continue;
        memcpy(v, p, n), v[n] = 0;
        for (i = k = s_hdN; i-- > 0;) if (!_stricmp(s_hd[i], v)) k = i;
        if (k == s_hdN) {
            if (k >= HD_MAX) continue;
            strcpy(s_hd[k], v), s_hdN = k + 1;
        }
        if (on && s_hdOnN < HD_WORN) s_hdOn[s_hdOnN++] = (BYTE)k;
    }
}
static void HdOf(const char *t, const MmSec *s, BOOL on)
{
    char v[256], c[48];
    MmSetting(t, s, "extra_tpr", v, 48), MmSetting(t, s, "extra_cat", c, sizeof c);
    if (v[0] && c[0]) strcat(v, "/"), strcat(v, c), HdAdd(v, on);
    MmSetting(t, s, "extra", v, sizeof v), HdAdd(v, on);
    MmSetting(t, s, "hair", v, sizeof v), HdAdd(v, on);
}
/* the heads that came with a mod of the fighter and that no costume uses now: files of the record no section names */
static void HdLeft(const char *t, int c)
{
    DWORD cap;
    char *r = MmText(MM_RECORD, 0, &cap), a[48], v[96];
    const char *p, *m, *x;
    if (r && JsOk(r)) for (p = JsWs(JsWs(r) + 1); *p == '"'; p = JsWs(JsSkip(JsWs(JsSkip(p))))) {
        BOOL his = FALSE;
        MmSec s;
        JsStr(p, a, 16);
        m = JsKey(r, a);
        for (x = JsFirst(JsKey(m, "sections")); x && !his; x = JsNext(x)) {
            JsStr(x, a, sizeof a);
            if (!MmFind(t, a, &s)) continue;
            MmSetting(t, &s, "char", v, sizeof v);
            his = v[0] && (int)strtoul(v, NULL, 0) == c;
        }
        for (x = his ? JsFirst(JsKey(m, "files")) : NULL; x; x = JsNext(x)) {
            DWORD k;
            JsStr(x, a, sizeof a - 4);
            k = (DWORD)strlen(a);
            if (k < 5 || _stricmp(a + k - 4, ".tpr") || strpbrk(a, "/\\:") || MmNames(t, a, NULL) || !OsExists(a)) continue;
            _snprintf(v, sizeof v, "%s/%.*s.cat", a, (int)k - 4, a);
            if (OsExists(v + k + 1) && !MmNames(t, v + k + 1, NULL)) HdAdd(v, FALSE);
        }
    }
    CoreFree(r);
}
static BOOL MmHeads(const char *name)
{
    DWORD cap, i, at = 0;
    char *t = MmText(s_mmIni, 0, &cap), chr[44], a[44], b[44];
    MmSec s;
    int c;
    s_hdN = s_hdOnN = 0;
    if (!s_hd) s_hd = (char (*)[96])CoreAlloc(HD_MAX * 96);
    if (t && s_hd && MmFind(t, name, &s) && !s.off) {
        MmSetting(t, &s, "char", chr, sizeof chr);
        c = (int)strtoul(chr, NULL, 0);
        if (c < MD_CHARS && MmHeadCount(c)) {
            strcpy(s_hd[0], "none"), s_hdN = 1;     /* the first row: no head */
            HdOf(t, &s, TRUE);
            for (i = sizeof MD_HAIR / sizeof MD_HAIR[0]; i-- > 0;) if (!strncmp(MD_HAIR[i][0], MD_PREFIX[c], 3)) HdAdd(MD_HAIR[i][1], FALSE);
            while (MmNextSec(t, &at, &s, chr, a, b)) if (chr[0] && (int)strtoul(chr, NULL, 0) == c) HdOf(t, &s, FALSE);
            HdLeft(t, c);
        }
    }
    CoreFree(t);
    return TRUE;
}
/* number k: on at the end of the worn ones, or off */
static BOOL HdFlip(DWORD k)
{
    DWORD i, n = (DWORD)strlen(s_hd[k]);
    if (!k) {                    /* no head */
        s_hdOnN = 0;
        return TRUE;
    }
    for (i = 0; i < s_hdOnN; i++) {
        if (s_hdOn[i] != k) {
            n += (DWORD)strlen(s_hd[s_hdOn[i]]) + 2;
            continue;
        }
        for (s_hdOnN--; i < s_hdOnN; i++) s_hdOn[i] = s_hdOn[i + 1];
        return TRUE;
    }
    if (s_hdOnN >= HD_WORN || n > HD_TEXT) return FALSE;
    s_hdOn[s_hdOnN++] = (BYTE)k;
    return TRUE;
}
/* the worn ones into the costume's section */
static BOOL MmWear(const char *name)
{
    DWORD cap, i;
    char *t = MmText(s_mmIni, 1024, &cap), *old = NULL, line[HD_TEXT + 16];
    const char *eol = t && strstr(t, "\r\n") ? "\r\n" : "\n";
    BOOL ok = FALSE;
    line[0] = 0;
    for (i = 0; i < s_hdOnN; i++)
        Cat(line, sizeof line, "%s%s", i ? ", " : s_hdOnN > 1 || strchr(s_hd[s_hdOn[0]], '/') ? "hair = " : "extra = ", s_hd[s_hdOn[i]]);
    if (i) Cat(line, sizeof line, "%s", eol);
    if (!t || (old = (char *)CoreAlloc((DWORD)strlen(t) + 1)) == NULL) MmFail("doa4lr.ini could not be read");
    else {
        strcpy(old, t);
        if (t[0] && t[strlen(t) - 1] != '\n') Cat(t, cap, "%s", eol);
        ok = IniSetLines(t, cap, name, "extra", "") && IniSetLines(t, cap, name, "extra_tpr", "") &&
             IniSetLines(t, cap, name, "extra_cat", "") && IniSetLines(t, cap, name, "hair", line);
        ok = ok ? MmSaveIni(t, old) : MmFail("not in doa4lr.ini any more");
    }
    CoreFree(t), CoreFree(old);
    return ok;
}

/* the costume of the section, ready to draw; NULL: s_mmErr says why */
static Mv *MvLoad(const char *name)
{
    char *t, tpr[48], cat[48], model[48], extra[96];
    DWORD cap;
    const DWORD k = 1;
    MmSec s;
    Src a, b;
    Mv *m;
    if ((t = MmText(s_mmIni, 0, &cap)) == NULL || !MmFind(t, name, &s)) {
        CoreFree(t);
        MmFail("it is not in doa4lr.ini any more");
        return NULL;
    }
    MmSetting(t, &s, "model", model, sizeof model);
    MmSetting(t, &s, "tpr", tpr, sizeof tpr), MmSetting(t, &s, "cat", cat, sizeof cat);
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
    if (model[0]) MvSide(model, ".tpr", &a), MvSide(model, ".cat", &b);
    if (tpr[0]) SrcClose(&a), SrcMod(tpr, &a);
    if (cat[0]) SrcClose(&b), SrcMod(cat, &b);
    m = (Mv *)CoreAlloc(sizeof *m);
    if (m) {
        memset(m, 0, sizeof *m);
        MmSetting(t, &s, "char", extra, sizeof extra);
        m->chr = extra[0] >= '0' && extra[0] <= '9' ? atoi(extra) : -1;
    }
    if (!m || !a.open || !MvAdd(m, 0, &a, &b)) {
        MmFail(!m ? "not enough memory" : !a.open ? "its model file is not there" : m->err);
        SrcClose(&a), SrcClose(&b), CoreFree(t), MvFree(m);
        return NULL;
    }
    SrcClose(&a), SrcClose(&b);
    /* the extra part (head), as the plugin gives it to the game: extra_tpr / extra_cat, extra, or the first of hair */
    MmSetting(t, &s, "extra_tpr", tpr, sizeof tpr), MmSetting(t, &s, "extra_cat", cat, sizeof cat);
    MmSetting(t, &s, "extra", extra, sizeof extra);
    if (!extra[0]) MmSetting(t, &s, "hair", extra, sizeof extra);
    if (s_mvHead[0]) _snprintf(extra, sizeof extra, "%.95s", s_mvHead), tpr[0] = 0;
    extra[strcspn(extra, ",")] = 0;
    if (!tpr[0] && _stricmp(extra, "none")) {   /* "hakAA/hakAB": the first one's model with the second one's .cat */
        DWORD n = (DWORD)strcspn(extra, "/");
        const char *two = extra[n] ? extra + n + 1 : extra;
        while (*two == ' ') two++;
        while (n && extra[n - 1] == ' ') n--;
        _snprintf(cat, sizeof cat, "%.47s", two);
        extra[n] = 0;
        _snprintf(tpr, sizeof tpr, "%.47s", extra);
    }
    if (tpr[0]) {
        MvSide(tpr, ".tpr", &a), MvSide(cat, ".cat", &b);
        if (a.open && !MvAdd(m, k, &a, &b)) MvPartFree(&m->part[k]);
        SrcClose(&a), SrcClose(&b);
    }
    m->err = NULL;
    {   /* Alpha-152's look: hers, or asked for by one of the three settings */
        static const char *const key[2] = {"alpha_tint", "alpha_aura"};
        float v[2][4] = {{0.9f, 1, 1, 1}, {0.1f, 0.4f, 0.3f, 10}};
        DWORD i, j;
        MmSetting(t, &s, "alpha_look", extra, sizeof extra);
        m->glass = extra[0] == '1' || !_strnicmp(model, "alp", 3);
        for (i = 0; i < 2; i++) {
            char *p = extra, *e;
            MmSetting(t, &s, key[i], extra, sizeof extra);
            if (!extra[0]) continue;
            m->glass = TRUE;
            for (j = 0; j < 4; j++, p = e) {
                float f = (float)strtod(p, &e);
                if (e == p) break;
                if (f >= 0 && f <= 100) v[i][j] = f;
            }
        }
        for (j = 0; j < 3; j++) m->tint[j] = v[0][j], m->aura[j] = v[1][j] * (v[1][3] > 20 ? 20 : v[1][3]) * 0.1f;
    }
    if (!m->glass) {
        /* material = body|extra object mesh r g b power: the recolours of the Material editor, over all else */
        const char *p = t + s.first, *end = t + s.end;
        while (p < end) {
            const char *e = p + strcspn(p, "\r\n"), *q = p;
            while (q < e && (*q == ' ' || *q == '\t')) q++;
            if (e - q > 8 && !_strnicmp(q, "material", 8) && strchr(" \t=", q[8]) && (q = strchr(q, '=')) != NULL && q < e) {
                float f[6];
                DWORD i, j;
                MvPart *pt;
                for (q++; q < e && (*q == ' ' || *q == '\t');) q++;
                pt = &m->part[e - q > 5 && !_strnicmp(q, "extra", 5) ? k : 0];
                while (q < e && *q != ' ' && *q != '\t') q++;
                for (i = 0; i < 6 && q < e; i++) {
                    char *to;
                    f[i] = (float)strtod(q, &to);
                    if (to == q || to > e) break;
                    q = to;
                }
                if (i == 6)
                    for (j = 0; j < pt->nmesh; j++)
                        if (pt->mesh[j].obj == (DWORD)f[0] && pt->mesh[j].nr == (DWORD)f[1])
                            for (i = 0; i < 4; i++) pt->mesh[j].spec[i] = f[2 + i];
            }
            p = e;
            while (p < end && (*p == '\r' || *p == '\n')) p++;
        }
        MvLights(m);
        MvShine(m);
    }
    CoreFree(t);
    MvSize(m);
    return m;
}
#if defined _XBOX && !defined DOA4_TITLE
#pragma optimize("", on)
#endif
