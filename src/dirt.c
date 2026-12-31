/* Dirty fighters (option dirty_fighters), included by wet.c. Each fall leaves dirt on the clothes and bruises and scrapes on the skin,
 * four times at most; water washes the dirt off (WetFeel), the bruises stay. Hair, teeth and eyes stay clean. A new match starts clean.
 * Dirt is mixed into the colour textures where they are in memory (DXT1 / DXT5: the two colours of each block of 4 x 4), bruises and a
 * model's own pictures are painted pixel by pixel and the block is made again. A few thousand blocks a frame, so it fades in. The real
 * blocks are kept beside and go back when the fighter leaves the match or another costume is asked for. tools/modmanager/dirt.py has the
 * same arithmetic for the preview (tools/test_dirt.py compares the two).
 * How much a part gets wet and dirty (Model Editor): the low byte of the last word of its first layer, 4 bits each: 0 = everything,
 * else 1 + tenths. The high byte is F2, or F1 for a texture animation (fire.c).
 * A model's own pictures (Model Editor): a list right before the pool of the .tpr, see ModelExtra. */
#define DIRT_TEX     96
#define DIRT_LEVELS  4
#define DIRT_UNIT    1024               /* blocks: 32 x 32 of them are one piece of a tiled texture */
#define DIRT_PART    128                /* a piece is done in 8 steps of 4 rows */
#define DIRT_FRAME   160                /* a frame: so many steps, or blocks that are painted pixel by pixel, which take as long */
#define DIRT_LIE     0.22f              /* hips lower than this over the floor: fallen (0.1; crouching and low kicks 0.28 and more) */
#define DIRT_UP      0.5f
#define DIRT_WASH    60                 /* frames in water for one fall's dirt */
#define DIRT_CLOTH   1
#define DIRT_SKIN    2
#define DIRT_FACE    3
#define DIRT_OWN     4                  /* only the model's own pictures */
#define DIRT_NEAR    18                 /* how far a texture can be from the fighter's skin colour */
/* two: DXT5. keep: where its real blocks are in save, in blocks of 4 bytes (painted ones: 8, all of a block changes). over: the model's own
 * dirt and bruises, DXT5 of the same size. wx, wy: the middle of each bruise in pixels, FFFF: none */
typedef struct {
    DWORD tex, mips, mem, first, keep, seed, over[2];
    WORD w, h, wide, units, wx[DIRT_LEVELS], wy[DIRT_LEVELS];
    BYTE two, amount, kind, head;
} DirtTex;
typedef struct {
    DWORD base[2], units, at, kept;     /* the models, all steps, the step to do next, how many have their colours kept */
    DWORD *save, room;                  /* the real blocks, how many DWORDs / 1024; after them a sum for each step (DirtSum) */
    BYTE want, level, n, failed, dust, dusty;       /* falls, the dirt that is left of them; what is on the textures now */
    WORD wash, dustOnly;                /* dustOnly: the bruises are the same as before */
    short skin[3];                      /* the fighter's skin colour, as DirtSeen has it */
    DirtTex t[DIRT_TEX];
} DirtSlot;
static DirtSlot *s_dirt;                /* 4, allocated in MainThread */
static BYTE *s_dirtNoise;               /* 256 x 256 */
static WORD *s_dirtAt;                  /* where the blocks of a piece are: 1024 for DXT1, 1024 for DXT5 */
static DWORD s_dirtLost;                /* steps whose kept blocks something else wrote over */
static BYTE s_dirtDown[2];              /* frames on the floor, 255: this fall is counted */

static DWORD PartAmount(DWORD mesh, BOOL dirt)          /* 0 - 10 */
{
    DWORD at = G32(mesh + 0x1C), v, k;
    if (!G32(mesh + 0x18) || at < 0xC0 || at > 0x1000 || !MmIsAddressValid((PVOID)(mesh + at + 0x3C))) return 10;
    v = G32(mesh + at + 0x3C);
    k = v >> 24;
    if (k != 0xF1 && k != 0xF2) return 10;
    k = dirt ? v & 15 : v >> 4 & 15;
    return !k || k > 11 ? 10 : k - 1;
}

static DWORD DirtHash(DWORD a, DWORD b, DWORD o)
{
    DWORD v = a * 374761393u + b * 668265263u + (o + 1) * 1274126177u;
    v = (v ^ (v >> 13)) * 1274126177u;
    return (v ^ (v >> 16)) & 255;
}

/* patches of 256 x 256, dark and light, without a seam */
static BYTE DirtPatch(DWORD x, DWORD y)
{
    static const BYTE OCT[3][2] = {{6, 9}, {5, 5}, {4, 2}};
    DWORD n = 0, o;
    for (o = 0; o < 3; o++) {
        DWORD log = OCT[o][0], size = 1 << log, cells = 256 >> log, a = x >> log, b = y >> log, fx = x & (size - 1), fy = y & (size - 1);
        DWORD a1 = (a + 1) % cells, b1 = (b + 1) % cells, top, low;
        fx = (fx * fx * (3 * size - 2 * fx)) >> (2 * log), fy = (fy * fy * (3 * size - 2 * fy)) >> (2 * log);      /* soft edges */
        top = DirtHash(a, b, o) * (size - fx) + DirtHash(a1, b, o) * fx;
        low = DirtHash(a, b1, o) * (size - fx) + DirtHash(a1, b1, o) * fx;
        n += ((top * (size - fy) + low * fy) >> (2 * log)) * OCT[o][1];
    }
    return (BYTE)(n >> 4);
}

static void DirtInit(void)
{
    DWORD x, y, k;
    s_dirt = (DirtSlot *)MemAlloc(4 * sizeof *s_dirt);
    s_dirtNoise = (BYTE *)MemAlloc(0x10000);
    s_dirtAt = (WORD *)MemAlloc(2 * DIRT_UNIT * sizeof *s_dirtAt);
    if (!s_dirt || !s_dirtNoise || !s_dirtAt) {
        s_dirt = NULL;
        return;
    }
    memset(s_dirt, 0, 4 * sizeof *s_dirt);
    for (y = 0; y < 256; y++)
        for (x = 0; x < 256; x++) s_dirtNoise[y * 256 + x] = DirtPatch(x, y);
    for (k = 0; k < 2; k++)
        for (y = 0; y < 32; y++)
            for (x = 0; x < 32; x++) {
                DWORD log = 3 + k, micro = ((x & 7) + ((y & 6) << 2)) << log;
                DWORD off = ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + log)) + ((y & 1) << 4);
                s_dirtAt[k * DIRT_UNIT + y * 32 + x] =
                    (WORD)(((off & ~511u) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) + ((((y & 8) >> 2) + (x >> 3)) & 3) * 64);
            }
}

static DWORD DirtMix(DWORD c, long a)
{
    long r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    return (DWORD)(r + (((14 - r) * a + 128) >> 8)) << 11 | (DWORD)(g + (((23 - g) * a + 128) >> 8)) << 5 | (DWORD)(b + (((8 - b) * a + 128) >> 8));
}

/* where a block of n in one direction is on the patches. A block has one amount of dust, so neighbours have to be close to each other:
 * two steps at most. A smaller texture gets a part of the patches, there and back, so that it still fits together when it repeats */
static DWORD DirtPlace(DWORD k, DWORD n)
{
    return (n >= 128 ? k * (65536 / n) >> 8 : 96 + (k < n - 1 - k ? k : n - 1 - k) * 2) & 255;
}

typedef struct { long x, y, r, strong, way; } DirtWound;   /* pixels; way: the direction of a scrape, -1: a bruise */

static DWORD DirtMany(const DirtTex *t, DWORD level)
{
    DWORD size = t->w * t->h, n = size >= 8192 ? level : size >= 2048 ? (level + 1) >> 1 : 0;
    return t->kind == DIRT_FACE ? (n + 1) >> 1 : n;
}

static long DirtRadius(const DirtTex *t, DWORD k)
{
    long r = (long)((t->w < t->h ? t->w : t->h) * 4 * (40 + (DirtHash(t->seed, k * 64, 9) & 31)) >> (t->kind == DIRT_FACE ? 10 : 9));
    return r < 20 ? 20 : r;
}

static DWORD DirtWounds(const DirtTex *t, DWORD level, DirtWound *q)
{
    DWORD n = DirtMany(t, level), k, out = 0, m = (t->w < t->h ? t->w : t->h) * 4;
    for (k = 0; k < n; k++) {
        if (t->wx[k] == 0xFFFF) continue;
        q->x = t->wx[k], q->y = t->wy[k], q->r = DirtRadius(t, k);
        q->strong = (long)((110 + 40 * (level - k - 1)) * (m > 256 ? 4 : 3) >> 2);
        q->way = k & 1 ? (long)(DirtHash(t->seed, k * 64 + 1, 9) & 7) : -1;
        q++, out++;
    }
    return out;
}

static long DirtDown(long a, long b)    /* a / b rounded down, b > 0 */
{
    return a >= 0 ? a / b : -((b - 1 - a) / b);
}

static long DirtBruise(long x, long y, const DirtWound *q)      /* how strong at a pixel, 0 - 256 */
{
    long dx = x - q->x, dy = y - q->y, d;
    d = (dx * dx + dy * dy) * 256 / (q->r * q->r) - 128 +
        s_dirtNoise[((q->y + DirtDown(dy * 64, q->r)) & 255) << 8 | ((q->x + DirtDown(dx * 64, q->r)) & 255)];
    d = 256 - d;
    return (d < 0 ? 0 : d > 256 ? 256 : d) * q->strong >> 8;
}

typedef struct { long len, gap, mid, lean; } DirtLine;

static void DirtLines(const DirtWound *q, DirtLine *l)
{
    long j;
    for (j = 0; j < 3; j++) {
        long h = (long)DirtHash((DWORD)q->x, (DWORD)q->y, (DWORD)j);
        l[j].len = q->r * (4 + (h & 7)) / 12 + 2;
        l[j].gap = ((j - 1) * 44 + (h >> 3 & 15) - 8) * q->r;
        l[j].mid = DirtDown(((h >> 5) - 4) * q->r, 12);
        l[j].lean = ((h & 15) - 8) * 2;
    }
}

static const short DIRT_WAY[8][2] = {{256, 0}, {237, 98}, {181, 181}, {98, 237}, {0, 256}, {-98, 237}, {-181, 181}, {-237, 98}};

static long DirtScrape(long x, long y, const DirtWound *q, const DirtLine *l, long most)    /* blood on a pixel, 0 - 256 */
{
    long dx = x - q->x, dy = y - q->y, c = DIRT_WAY[q->way][0], s = DIRT_WAY[q->way][1], u = (dx * c + dy * s) >> 8, v = dy * c - dx * s, j, out = 0;
    for (j = 0; j < 3; j++, l++) {
        long t = u - l->mid, d = v - l->gap - t * l->lean, half;
        if (t <= -l->len || t >= l->len) continue;
        half = most * (l->len * l->len - t * t) / (l->len * l->len);
        if (half <= 0) continue;
        half += 128 - (d < 0 ? -d : d);
        if (half > out) out = half;
    }
    return out > 256 ? 256 : out;
}

/* Pixels of a block: red, green and blue in 24ths of the 5, 6 and 5 bits. A block with holes is left alone */
static BOOL DirtOpen(DWORD c, DWORD pick, BOOL two, long px[16][3])
{
    DWORD c0 = c >> 16, c1 = c & 0xFFFF, k, j;
    long a[3], b[3], pal[4][3];
    a[0] = c0 >> 11, a[1] = c0 >> 5 & 63, a[2] = c0 & 31, b[0] = c1 >> 11, b[1] = c1 >> 5 & 63, b[2] = c1 & 31;
    pick = pick << 16 | pick >> 16;             /* two halves, the first rows first */
    if (!two && c0 <= c1 && (pick & pick >> 1 & 0x55555555)) return FALSE;
    for (k = 0; k < 3; k++) {
        pal[0][k] = a[k] * 24, pal[1][k] = b[k] * 24;
        if (two || c0 > c1) pal[2][k] = a[k] * 16 + b[k] * 8, pal[3][k] = a[k] * 8 + b[k] * 16;
        else pal[2][k] = (a[k] + b[k]) * 12, pal[3][k] = 0;
    }
    for (j = 0; j < 16; j++)
        for (k = 0; k < 3; k++) px[j][k] = pal[pick >> (2 * j) & 3][k];
    return TRUE;
}

/* the block again from its pixels: the brightest and the darkest one, rounded outwards, so that soft edges stay soft */
static void DirtShut(DWORD p, long px[16][3], BOOL two)
{
    static const BYTE PICK[4] = {1, 3, 2, 0};
    DWORD j, k, c0, c1, pick = 0;
    long most = -1, least = 0x7FFFFFFF, a[3], b[3], d[3], len;
    const long *hi = px[0], *lo = px[0];
    for (j = 0; j < 16; j++) {
        long s = px[j][0] * 2 + px[j][1] + px[j][2] * 2;
        if (s > most) most = s, hi = px[j];
        if (s < least) least = s, lo = px[j];
    }
    for (k = 0; k < 3; k++) a[k] = (hi[k] + 23) / 24, b[k] = lo[k] / 24;
    c0 = (DWORD)(a[0] << 11 | a[1] << 5 | a[2]), c1 = (DWORD)(b[0] << 11 | b[1] << 5 | b[2]);
    if (!two && c0 < c1) {
        k = c0, c0 = c1, c1 = k;
        for (k = 0; k < 3; k++) len = a[k], a[k] = b[k], b[k] = len;
    }
    for (k = 0; k < 3; k++) d[k] = a[k] - b[k], b[k] *= 24;
    len = (4 * d[0] * d[0] + d[1] * d[1] + 4 * d[2] * d[2]) * 24;
    if (len)
        for (j = 0; j < 16; j++) {
            long t = 4 * (px[j][0] - b[0]) * d[0] + (px[j][1] - b[1]) * d[1] + 4 * (px[j][2] - b[2]) * d[2];
            t = t <= 0 ? 0 : (t * 6 + len) / (2 * len);
            pick |= (DWORD)PICK[t > 3 ? 3 : t] << (2 * j);
        }
    G32(p) = c0 << 16 | c1, G32(p + 4) = pick << 16 | pick >> 16;
}

/* how much a pixel looks like the skin of the fighter, 0 - 256: stockings and gloves on the same texture get no bruises */
static long DirtIsSkin(const long *px, const short *skin)
{
    long r = px[0], g = px[1] / 2, b = px[2], d = r - b, h = (g - b) * 60, own, like;
    if (d <= 0 || h < 0 || h > 42 * d || r * 8 < skin[0] * 18) return 0;
    own = (long)(skin[0] - skin[2]) * 256 / skin[0], like = d * 256 / r;
    if (like > own * 2) return 0;
    like = (like * 2 - own) * 512 / (own + 1);
    return like < 0 ? 0 : like > 256 ? 256 : like;
}

static DWORD DirtOrder(DWORD c, DWORD n0, DWORD n1)     /* DXT1: which one is bigger says if the block has holes */
{
    DWORD c0 = c >> 16, c1 = c & 0xFFFF;
    if (c0 > c1 && n0 <= n1) {
        if (n0 >> 11 < 31) n0 += 0x800;
        else n1 -= 0x800;
    } else if (c0 <= c1 && n1 < n0) {
        if (n1 >> 11 < 31) n1 += 0x800;
        else n0 -= 0x800;
    }
    return n0 << 16 | n1;
}

/* the bruises and scrapes of 4 rows of a piece of skin whose real blocks are in place -> how much work it was */
static DWORD DirtSkin(const DirtTex *t, const short *skin, const WORD *at, DWORD mem, long bx, long by, long row, DWORD level)
{
    static const BYTE TAKE[2][3] = {{62, 104, 66}, {22, 74, 62}}, BLOOD[3] = {138, 52, 46};
    DirtWound w[DIRT_LEVELS];
    DirtLine line[3];
    DWORD n = DirtWounds(t, level, w), k, j, i, work = 0;
    long most = (long)(t->w < t->h ? t->w : t->h) * 4 * 3 / 8, px[16][3];
    if (most < 150) most = 150;
    for (k = 0; k < n; k++) {
        const BYTE *take = TAKE[w[k].way >= 0];
        long far_ = w[k].r * 4 / 3 + 4, x0 = DirtDown(w[k].x - far_, 4) - bx, x1 = (w[k].x + far_) / 4 - bx, y0 = DirtDown(w[k].y - far_, 4) - by,
             y1 = (w[k].y + far_) / 4 - by, x, y;
        if (x0 < 0) x0 = 0;
        if (y0 < row) y0 = row;
        if (x1 > 31) x1 = 31;
        if (y1 > row + 3) y1 = row + 3;
        if (w[k].way >= 0) DirtLines(&w[k], line);
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++) {
                DWORD p = mem + at[y * 32 + x];
                long a[16], b[16], any = 0;
                for (j = 0; j < 16; j++) {
                    long u = (bx + x) * 4 + (long)(j & 3), v = (by + y) * 4 + (long)(j >> 2);
                    a[j] = DirtBruise(u, v, &w[k]) * t->amount / 10, b[j] = w[k].way >= 0 ? DirtScrape(u, v, &w[k], line, most) * t->amount / 10 : 0;
                    any |= a[j] | b[j];
                }
                work++;
                if (!any || !DirtOpen(G32(p), G32(p + 4), t->two, px)) continue;
                work += 3;
                for (any = 0, j = 0; j < 16; j++) {
                    long s = DirtIsSkin(px[j], skin), c = a[j] * s >> 8, e = b[j] * s >> 8;
                    if (!(c | e)) continue;
                    any = 1;
                    for (i = 0; i < 3; i++) {
                        long v = px[j][i] * (256 - (c * take[i] >> 8)) >> 8;
                        px[j][i] = v - ((v - (v * BLOOD[i] >> 8)) * e >> 8);
                    }
                }
                if (any) DirtShut(p, px, t->two);
            }
    }
    return work / 4;
}

/* the model's own picture of the dirt or the bruises over 4 rows of a piece. over: its blocks, DXT5 */
static DWORD DirtOver(const DirtTex *t, const WORD *at, DWORD mem, DWORD over, DWORD from, DWORD level)
{
    static const WORD MUCH[DIRT_LEVELS + 1] = {0, 102, 153, 204, 256};
    long px[16][3], pic[16][3], a[16], any;
    DWORD i, j, k, work = 0;
    for (i = from; i < from + DIRT_PART; i++) {
        DWORD o = over + s_dirtAt[DIRT_UNIT + i], p = mem + at[i], w[4];
        long a0 = G8(o + 1), a1 = G8(o);
        w[0] = G16(o + 2), w[1] = G16(o + 4), w[2] = G16(o + 6), w[3] = 0;
        if (!(a0 | a1 | (long)(w[0] | w[1] | w[2]))) continue;
        for (any = 0, j = 0; j < 16; j++) {
            DWORD q = 3 * j;
            long s = (long)((w[q >> 4] | w[(q >> 4) + 1] << 16) >> (q & 15) & 7);
            s = s == 0 ? a0 : s == 1 ? a1 : a0 > a1 ? ((8 - s) * a0 + (s - 1) * a1) / 7 : s < 6 ? ((6 - s) * a0 + (s - 1) * a1) / 5 : s == 6 ? 0 : 255;
            any |= a[j] = (s + (s >> 7)) * MUCH[level] * t->amount / 2560;
        }
        if (!any || !DirtOpen(G32(p), G32(p + 4), t->two, px)) continue;
        DirtOpen(G32(o + 8), G32(o + 12), TRUE, pic);
        for (j = 0; j < 16; j++)
            for (k = 0; k < 3; k++) px[j][k] += (pic[j][k] - px[j][k]) * a[j] >> 8;
        DirtShut(p, px, t->two);
        work++;
    }
    return work;
}

static BOOL DirtPaints(const DirtTex *t)        /* whole blocks change, not only their two colours */
{
    return t->kind != DIRT_CLOTH || t->over[0] || t->over[1];
}

/* The kept blocks can be damaged by something else in the game (2026-12-30: the clothes of kas04 got other colours when water washed the
 * dust off, the skin, which is not put back then, did not). Damaged ones are never put back: that step stays as it looks now */
static DWORD DirtSum(const DWORD *q, DWORD n)
{
    DWORD v = 0x44495254;
    while (n--) v = (v << 5 | v >> 27) ^ *q++;
    return v;
}

/* 4 rows of a piece of a texture: the kept blocks with the dirt and the bruises of so many falls on them -> how much work it was */
static DWORD DirtPiece(DirtSlot *d, const DirtTex *t, DWORD step, DWORD level, DWORD dust)
{
    DWORD unit = step >> 3, from = (step & 7) * DIRT_PART, to = from + DIRT_PART, work = 1;
    DWORD size = t->two ? 0x4000 : 0x2000, mem = t->mem + unit * size + (t->two ? 8 : 0), i, all = DirtPaints(t);
    DWORD *save = d->save + (t->keep + (unit << all)) * DIRT_UNIT, bx = unit % t->wide * 32, by = unit / t->wide * 32;
    const WORD *at = s_dirtAt + (t->two ? DIRT_UNIT : 0);
    BOOL keep = t->first + step >= d->kept, mix = t->kind == DIRT_CLOTH && !t->over[0] && dust;
    short lut[256];
    BYTE px[32], py[32];
    DWORD *sum = d->save + d->room * DIRT_UNIT + t->first + step;
    if (!keep && *sum != DirtSum(save + (from << all), DIRT_PART << all)) {
        if (!s_dirtLost) Trace(TRACE_MENU, 0xD2, (DWORD)(save + (from << all)), save[from << all], *sum);
        s_dirtLost++;
        return 1;
    }
    for (i = from; i < to; i++) {
        DWORD p = mem + at[i];
        if (keep) save[i << all] = G32(p);
        else G32(p) = save[i << all];
        if (all && keep) save[i * 2 + 1] = G32(p + 4);
        else if (all) G32(p + 4) = save[i * 2 + 1];
    }
    if (keep) *sum = DirtSum(save + (from << all), DIRT_PART << all);
    if (mix) {
        for (i = 0; i < 32; i++)
            px[i] = (BYTE)(DirtPlace(bx + i, t->w) + t->seed * 83), py[i] = (BYTE)(DirtPlace(by + i, t->h) + t->seed * 29);
        for (i = 0; i < 256; i++) {
            long a = ((long)i - 191 + 8 * (long)dust) * 4, most = 60 + 16 * (long)dust;
            lut[i] = (short)(a < 0 ? 0 : a > most ? most : a);
        }
        for (i = from; i < to; i++) {
            DWORD x = px[i & 31], y = py[i >> 5], c, n0, n1;
            long a = lut[s_dirtNoise[y << 8 | x]];
            if (!a || (a = a * (64 + s_dirtNoise[(y * 5 & 255) << 8 | (x * 5 & 255)]) * t->amount / 2560) == 0) continue;
            c = save[i << all], n0 = DirtMix(c >> 16, a), n1 = DirtMix(c & 0xFFFF, a);
            G32(mem + at[i]) = t->two ? n0 << 16 | n1 : DirtOrder(c, n0, n1);
        }
    }
    if (level && !t->over[1] && (t->kind == DIRT_SKIN || t->kind == DIRT_FACE)) work += DirtSkin(t, d->skin, at, mem, (long)bx, (long)by, (long)from / 32, level), mix = TRUE;
    if (t->over[1] && level) work += DirtOver(t, at, mem, t->over[1] + unit * 0x4000, from, level), mix = TRUE;
    if (t->over[0] && dust) work += DirtOver(t, at, mem, t->over[0] + unit * 0x4000, from, dust), mix = TRUE;
    if (keep) d->kept = t->first + step + 1;
    /* the smaller copies of a texture have no dirt: they are not used while it is on */
    G32(t->tex + 0x20) = mix ? t->mips & ~0x3C0u : t->mips;
    for (i = 0; i < size; i += 128) __dcbst(i, (void *)(t->mem + unit * size));
    return work;
}

static BOOL DirtSame(DWORD p)           /* the models are still the ones the dust is on */
{
    DWORD k, h, b;
    for (k = 0; k < 2; k++) {
        if (!s_dirt[p].base[k]) continue;
        h = G32(G_MODEL_RES + (k ? 4 + p : p) * 4);
        if (!h || !MmIsAddressValid((PVOID)h) || !(b = G32(h)) || !MmIsAddressValid((PVOID)b) || G32(b) != s_dirt[p].base[k] ||
            !MmIsAddressValid((PVOID)s_dirt[p].base[k]) || G32(s_dirt[p].base[k]) != 0x58505232)
            return FALSE;
    }
    return TRUE;
}

static void DirtForget(DWORD p)
{
    DirtSlot *d = &s_dirt[p];
    if (d->save) XPhysicalFree(d->save);
    memset(d, 0, sizeof *d);
}

/* steps from the one that is next */
static void DirtWork(DirtSlot *d, DWORD count)
{
    DWORD i;
    for (i = 0; i < d->n && count; i++) {
        const DirtTex *t = &d->t[i];
        while (count && d->at >= t->first && d->at < t->first + t->units * 8 && d->at < d->units) {
            /* the real blocks are kept in the order of the pieces, so none may be left out, also when it has nothing on it yet */
            if (d->at < d->kept ? !d->dustOnly || t->over[0] || t->kind == DIRT_CLOTH : d->level | d->dusty) {
                DWORD work = DirtPiece(d, t, d->at - t->first, d->level, d->dusty);
                count -= work < count ? work : count;
            }
            d->at++;
        }
    }
}

/* game thread: the real colours back at once, before the game reads another model over this one */
static void DirtClean(DWORD p)
{
    DirtSlot *d;
    if (p >= 4 || !s_dirt) return;
    d = &s_dirt[p];
    if (d->save && d->kept && DirtSame(p)) d->level = d->dusty = 0, d->dustOnly = 0, d->at = 0, DirtWork(d, 0xFFFFFFFF);
    DirtForget(p);
}

/* The eyes stay clean, so their textures do too. Which objects they are: slots 17 and 21 of the .cat's list. Fighters without a head of
 * their own (aya01) have them in no slot: a left and a right object, each a single part, with a texture nobody else wears. */
#define G_SLOT_LISTS   T(0x8302B940)    /* + player * 0x78, + 0x18 the body's list, + 0x54 the head's */
#define DIRT_EYES      16
static BYTE s_dirtObj[256];             /* 1: has a slot, 2: an eye, 4: the head (slot 1), 8: another part of the body */
static DWORD s_dirtEye[DIRT_EYES], s_dirtEyes;

static DWORD DirtTexOf(DWORD mesh)      /* where the colour texture of a part is */
{
    DWORD l, tex;
    if (!mesh || !G32(mesh + 0x18)) return 0;
    l = mesh + G32(mesh + 0x1C);
    if (!MmIsAddressValid((PVOID)l) || !(tex = G32(l + 0xC)) || !MmIsAddressValid((PVOID)tex) ||
        !MmIsAddressValid((PVOID)(tex + 0x24)))
        return 0;
    return G32(tex + 0x14) & 0xFFFFF000;
}

static DWORD DirtSingle(DWORD tbl, DWORD o)     /* the texture of an object without a slot that is one part */
{
    DWORD m, mc = 1, mesh, n = 0, last = 0;
    if (o > 255 || s_dirtObj[o]) return 0;
    for (m = 0; m < mc; m++)
        if ((mesh = MatMesh(tbl, o, m, &mc)) != 0 && G32(mesh + 0x18)) last = mesh, n++;
    return n == 1 && FV(last + 0xB0) > 0 ? DirtTexOf(last) : 0;
}

static void DirtNoteEye(DWORD tex)
{
    if (tex && s_dirtEyes < DIRT_EYES) s_dirtEye[s_dirtEyes++] = tex;
}

static void DirtFindEyes(DWORD p, DWORD part, DWORD tbl, DWORD n)
{
    DWORD at = G32(G_SLOT_LISTS + p * 0x78 + (part ? 0x54 : 0x18)), k, o, q, m, mc, mesh, t;
    s_dirtEyes = 0;
    memset(s_dirtObj, 0, sizeof s_dirtObj);
    if (!at || !MmIsAddressValid((PVOID)at) || !MmIsAddressValid((PVOID)(at + 2048))) return;
    for (k = 0; k < 2048 && G8(at + k); k += (G8(at + k) >> 6) + 1)
        if (G8(at + k) >> 6 == 2) {
            DWORD slot = G8(at + k + 1);
            s_dirtObj[G8(at + k + 2)] |= slot == 17 || slot == 21 ? 3 : slot == 1 ? 5 : slot < 15 ? 9 : 1;
        }
    for (o = 0; o < n; o++) {
        mc = 1;
        for (m = 0; m < mc; m++)
            if ((mesh = MatMesh(tbl, o, m, &mc)) != 0 && ((o < 256 && s_dirtObj[o] & 2) || (G32(mesh + 0x30) == 1 && !(FV(mesh + 0xB0) > 0))))
                DirtNoteEye(DirtTexOf(mesh));
        if (!(t = DirtSingle(tbl, o))) continue;
        for (q = o + 5; q < n && DirtSingle(tbl, q) != t; q++) {}
        if (q >= n) continue;
        for (k = 0; k < n; k++) {
            if (k == o || k == q) continue;
            mc = 1;
            for (m = 0; m < mc && DirtTexOf(MatMesh(tbl, k, m, &mc)) != t; m++) {}
            if (m < mc) break;
        }
        if (k >= n) DirtNoteEye(t);
    }
}

/* does only the head wear this texture? */
static BOOL DirtOnHead(DWORD tbl, DWORD n, DWORD tex)
{
    DWORD o, m, mc, who = 0;
    for (o = 0; o < n && o < 256; o++) {
        if (!(s_dirtObj[o] & 12) || (who & s_dirtObj[o] & 12) == (s_dirtObj[o] & 12)) continue;
        mc = 1;
        for (m = 0; m < mc; m++)
            if (DirtTexOf(MatMesh(tbl, o, m, &mc)) == tex) {
                who |= s_dirtObj[o];
                break;
            }
        if (who & 8) return FALSE;
    }
    return (who & 4) != 0;
}

/* A model's own pictures. Right before the pool of the .tpr: the word WEAR, before it how many (16 bits, after 16 empty ones), before that
 * 4 x 16 bits each: a colour texture and what goes with it: 1 the dirt, 2 the bruises, 3 the specular when wet. FFFF: none.
 * -> the texture's record, 0: none */
static DWORD ModelExtra(DWORD b, DWORD pic, DWORD what)
{
    DWORD end = b + 0xC + G32(b + 4), n, i, user, e, k;
    if (G32(end - 4) != 0x57454152 || (n = G32(end - 8)) > 256) return 0;
    for (i = 0; i < n; i++) {
        e = end - 8 - (n - i) * 8;
        if (G16(e) != pic) continue;
        k = G16(e + 2 * what), user = b + G32(b + 0x14) + 0xC;
        if (k >= G32(user + 8)) return 0;
        e = b + 0x10 + (G32(user + 0xC) + k) * 16;
        return b + G32(e + 4) + 0xC;
    }
    return 0;
}

#define DIRT_ROUGH   12                 /* percent: how different the two colours of a block are. Skin is smoother, brown cloth and leather are not */
typedef struct { DWORD hit, all, weight, rough; long c[3]; } DirtSeen;

static BOOL DirtNear(const DirtSeen *a, const DirtSeen *b, long d)
{
    DWORD k;
    for (k = 0; k < 3; k++)
        if (a->c[k] - b->c[k] > d || b->c[k] - a->c[k] > d) return FALSE;
    return TRUE;
}

/* a place on the skin for each bruise: the first of 12 whose middle and surroundings are skin */
static void DirtPlaces(DirtTex *t, const short *skin)
{
    static const signed char ROUND[5][2] = {{0, 0}, {-3, 0}, {3, 0}, {0, -3}, {0, 3}};
    const WORD *at = s_dirtAt + (t->two ? DIRT_UNIT : 0);
    DWORD k, j, i;
    for (k = 0; k < DIRT_LEVELS; k++) {
        long r = DirtRadius(t, k);
        t->wx[k] = t->wy[k] = 0xFFFF;
        for (j = 0; j < 12; j++) {
            long x = (long)(t->w * 4 * (16 + DirtHash(t->seed, k * 64 + 2 + 2 * j, 9) * 7 / 8) >> 8);
            long y = (long)(t->h * 4 * (16 + DirtHash(t->seed, k * 64 + 3 + 2 * j, 9) * 7 / 8) >> 8);
            for (i = 0; i < 5; i++) {
                long u = DirtDown(x + DirtDown(ROUND[i][0] * r, 4), 4), v = DirtDown(y + DirtDown(ROUND[i][1] * r, 4), 4), px[3];
                DWORD c;
                if (u < 0 || v < 0 || u >= t->w || v >= t->h) break;
                c = G32(t->mem + ((DWORD)(v >> 5) * t->wide + (DWORD)(u >> 5)) * (t->two ? 0x4000 : 0x2000) + at[(v & 31) * 32 + (u & 31)] + (t->two ? 8 : 0));
                px[0] = (long)((c >> 27) + (c >> 11 & 31)) * 12, px[1] = (long)((c >> 21 & 63) + (c >> 5 & 63)) * 12, px[2] = (long)((c >> 16 & 31) + (c & 31)) * 12;
                if (DirtIsSkin(px, skin) < 192) break;
            }
            if (i < 5) continue;
            t->wx[k] = (WORD)x, t->wy[k] = (WORD)y;
            break;
        }
    }
}

/* What is skin, what are clothes. The skin of a fighter is the colour that most of the skin-coloured textures have; leather and wood have
 * another one. What only the head wears and is no skin (hair, teeth, hats) is taken off the list */
static void DirtSort(DirtSlot *d)
{
    static DirtSeen seen[DIRT_TEX];
    DWORD i, k, x, y, best = 0, n = 0;
    const DirtSeen *skin = NULL;
    for (i = 0; i < d->n; i++) {
        const DirtTex *t = &d->t[i];
        const WORD *at = s_dirtAt + (t->two ? DIRT_UNIT : 0);
        DirtSeen *q = &seen[i];
        DWORD size = t->two ? 0x4000 : 0x2000, step = 1, sum[3] = {0, 0, 0};
        while ((DWORD)t->w * t->h > 512 * step * step) step *= 2;
        q->hit = q->all = q->rough = 0, q->weight = (DWORD)t->w * t->h < 16384 ? (DWORD)t->w * t->h : 16384;
        for (y = 0; y < t->h; y += step)
            for (x = 0; x < t->w; x += step) {
                DWORD c = G32(t->mem + ((y >> 5) * t->wide + (x >> 5)) * size + at[(y & 31) * 32 + (x & 31)] + (t->two ? 8 : 0));
                long r = (long)((c >> 27) + (c >> 11 & 31)) * 2, g = (long)((c >> 21 & 63) + (c >> 5 & 63)), b = (long)((c >> 16 & 31) + (c & 31)) * 2;
                long e = r - b, h = (g - b) * 60;
                q->all++;
                if (h < 8 * e || h > 34 * e || e * 100 < 18 * r || e * 100 > 68 * r || r < 30) continue;
                {
                    long p0 = (long)((c >> 27) * 2 + (c >> 21 & 63) + (c >> 16 & 31) * 2), p1 = (long)((c >> 11 & 31) * 2 + (c >> 5 & 63) + (c & 31) * 2);
                    q->rough += (DWORD)((p0 > p1 ? p0 - p1 : p1 - p0) * 100 / (p0 + p1));
                }
                q->hit++, sum[0] += r, sum[1] += g, sum[2] += b;
            }
        if ((DWORD)t->w * t->h >= 2048 && q->rough >= q->hit * DIRT_ROUGH) q->hit = 0;
        for (k = 0; k < 3; k++) q->c[k] = q->hit ? (long)(sum[k] / q->hit) : 0;
    }
    for (i = 0; i < d->n; i++) {
        DWORD w = 0;
        if (seen[i].hit * 10 < seen[i].all * 9) continue;
        for (k = 0; k < d->n; k++)
            if (seen[k].hit * 10 >= seen[k].all * 9 && DirtNear(&seen[i], &seen[k], 12)) w += seen[k].weight;
        if (w > best) best = w, skin = &seen[i];
    }
    for (k = 0; k < 3; k++) d->skin[k] = (short)(skin ? skin->c[k] : 0);
    d->units = d->room = 0;
    for (i = 0; i < d->n; i++) {
        DirtTex t = d->t[i];
        if (skin && seen[i].hit * 4 >= seen[i].all && DirtNear(&seen[i], skin, DIRT_NEAR)) t.kind = t.head ? DIRT_FACE : DIRT_SKIN;
        else if (!t.head) t.kind = DIRT_CLOTH;
        else if (t.over[0] || t.over[1]) t.kind = DIRT_OWN;
        else continue;
        if (t.kind == DIRT_SKIN || t.kind == DIRT_FACE) DirtPlaces(&t, d->skin);
        t.first = d->units, t.keep = d->room;
        d->units += t.units * 8, d->room += DirtPaints(&t) ? t.units * 2 : t.units;
        d->t[n++] = t;
    }
    d->n = (BYTE)n;
}

/* the colour textures of the parts that can get dirty */
static BOOL DirtFind(DWORD p)
{
    DirtSlot *d = &s_dirt[p];
    DWORD part, o, m, n, mc, tbl, mesh, col, l, h, b, i, need, f0, f1, f2;
    for (part = 0; part < 2; part++) {
        DWORD end, phys;
        if (!(tbl = MatGeo(p, part, &n))) continue;
        h = G32(G_MODEL_RES + (part ? 4 + p : p) * 4), b = G32(G32(h));
        if (G32(b) != 0x58505232 || (part && b == d->base[0])) continue;
        d->base[part] = b, phys = MmGetPhysicalAddress((PVOID)b), end = phys + 0xC + G32(b + 4) + G32(b + 8);
        DirtFindEyes(p, part, tbl, n);
        for (o = 0; o < n; o++) {
            mc = 1;
            for (m = 0; m < mc; m++) {
                DWORD tex, mem, raw, amount, w, high, pitch, units, n2;
                BOOL two;
                if (!(mesh = MatMesh(tbl, o, m, &mc)) || !(col = MatCol(mesh)) || !(FV(col + 0x30) > 0) || !G32(mesh + 0x18)) continue;
                if (G32(mesh + 0x50) && G32(mesh + 0x58) == 1) continue;                     /* light */
                l = mesh + G32(mesh + 0x1C);
                if (!MmIsAddressValid((PVOID)l) || !(tex = G32(l + 0xC)) || !MmIsAddressValid((PVOID)tex) ||
                    !MmIsAddressValid((PVOID)(tex + 0x24)) || PICTURE_MARK(G32(l + 0x3C)))
                    continue;
                f0 = G32(tex + 0x10), f1 = G32(tex + 0x14), f2 = G32(tex + 0x18), mem = f1 & 0xFFFFF000, raw = mem, amount = PartAmount(mesh, TRUE);
                two = (f1 & 63) == 20;
                if ((!two && (f1 & 63) != 18) || !(f0 >> 31)) continue;
                /* the loader (8276E430) puts the address of the memory into the texture, the GPU's own comes when it is drawn */
                if (mem >= b && mem < b + (end - phys)) mem = mem - b + phys;
                if (mem < phys || mem >= end) continue;
                for (i = 0; i < s_dirtEyes && s_dirtEye[i] != raw; i++) {}
                if (i < s_dirtEyes) continue;
                mem = b + (mem - phys);
                for (i = 0; i < d->n && d->t[i].mem != mem; i++) {}
                if (i < d->n) {
                    if (amount > d->t[i].amount) d->t[i].amount = (BYTE)amount;
                    continue;
                }
                w = ((f2 & 0x1FFF) + 4) >> 2, high = ((f2 >> 13 & 0x1FFF) + 4) >> 2;
                pitch = (f0 >> 22 & 0x1FF) * 8;
                if (pitch < ((w + 31) & ~31u)) pitch = (w + 31) & ~31u;
                units = pitch / 32 * ((high + 31) / 32);
                if (d->n >= DIRT_TEX || (pitch & 31) || (mem - b) + phys + units * (two ? 0x4000 : 0x2000) > ((end + 0xFFF) & ~0xFFFu)) continue;
                d->t[i].tex = tex, d->t[i].mips = G32(tex + 0x20);
                d->t[i].mem = mem, d->t[i].two = (BYTE)two, d->t[i].amount = (BYTE)amount;
                d->t[i].w = (WORD)w, d->t[i].h = (WORD)high, d->t[i].wide = (WORD)(pitch / 32), d->t[i].units = (WORD)units;
                for (n2 = 0; n2 < 2; n2++) {        /* of the same size, or it is not used */
                    DWORD own = ModelExtra(b, G32(l + 8), 1 + n2), o1;
                    d->t[i].over[n2] = 0;
                    if (!own || (G32(own + 0x14) & 63) != 20 || G32(own + 0x18) != f2 || ((G32(own + 0x10) >> 22 & 0x1FF) * 8 + 31 & ~31u) != pitch) continue;
                    o1 = G32(own + 0x14) & 0xFFFFF000;
                    if (o1 >= b && o1 < b + (end - phys)) o1 = o1 - b + phys;
                    if (o1 >= phys && o1 + units * 0x4000 <= ((end + 0xFFF) & ~0xFFFu)) d->t[i].over[n2] = b + (o1 - phys);
                }
                d->t[i].seed = (mem - b - 0xC - G32(b + 4)) >> 12, d->t[i].head = (BYTE)(part || DirtOnHead(tbl, n, raw)), d->n++;
            }
        }
    }
    DirtSort(d);
    need = (d->room * DIRT_UNIT + d->units) * 4;
    s_dirtLost = 0;
    if (need) {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        if (ms.dwAvailPhys >= need + PART_MEM_LEAVE) d->save = (DWORD *)XPhysicalAlloc(need, MAXULONG_PTR, 0, PAGE_READWRITE);
    }
    Trace(TRACE_MENU, 0xD1, p, d->n, d->save ? need : 0);
    return d->save != NULL;
}

/* game thread, per fighter and frame: how high the hips are over the floor */
static void DirtFeel(DWORD p, DWORD slot, float high, BOOL water)
{
    if (!s_dirt || !s_opt_dirt) return;
    if (high > DIRT_UP) s_dirtDown[p] = 0;
    else if (high < DIRT_LIE && s_dirtDown[p] != 255 && ++s_dirtDown[p] >= 4) {
        s_dirtDown[p] = 255;
        if (s_dirt[slot].want < DIRT_LEVELS) s_dirt[slot].want++;
        if (!water && s_dirt[slot].dust < DIRT_LEVELS) s_dirt[slot].dust++;
    }
    /* water: lying in it washes all of the dirt off, standing in it a bit every second */
    if (water && s_dirt[slot].dust && (high < DIRT_LIE || ++s_dirt[slot].wash >= DIRT_WASH)) {
        s_dirt[slot].wash = 0;
        s_dirt[slot].dust = high < DIRT_LIE ? 0 : s_dirt[slot].dust - 1;
    }
}

/* game thread, every frame */
static void DirtStep(void)
{
    DWORD p;
    BOOL fight = !s_on_select && (ViewerFighterOk(0) || ViewerFighterOk(1));
    if (!s_dirt) return;
    for (p = 0; p < 4; p++) {
        DirtSlot *d = &s_dirt[p];
        if (!d->want && !d->base[0]) continue;
        if (G8(G_LOAD_STATE + p * 0x2C) != 0xFF) {
            DirtClean(p);
            continue;
        }
        if (d->base[0] && !DirtSame(p)) {
            DirtForget(p);
            continue;
        }
        if (!fight || !s_opt_dirt) {
            if (!d->save) {
                DirtForget(p);
                continue;
            }
            d->want = d->dust = 0;
        }
        if (d->failed) continue;
        if (d->want && !d->base[0] && !DirtFind(p)) {
            d->failed = 1;              /* no memory, or nothing to put it on: this fighter stays clean until the next match */
            if (!d->base[0]) DirtForget(p);
            continue;
        }
        if (d->level != d->want || d->dusty != d->dust) d->dustOnly = d->level == d->want && d->at >= d->units, d->level = d->want, d->dusty = d->dust, d->at = 0;
        if (d->at < d->units) DirtWork(d, d->level ? DIRT_FRAME : DIRT_FRAME * 4);
        else if (!d->level) DirtForget(p);
    }
}
