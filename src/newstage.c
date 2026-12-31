/* --- 1.11: new stages (stage = NEW) ---------------------------------------------------
 * A stage number the game has nothing for: its two objects (82C2A6F8[id * 2 + slot]) are copies of
 * MT's with a class table of the plugin's own, so nothing of the game is replaced. Every table the
 * game keeps per stage number has room for them (0 - 0x32). All values come from the entry:
 *   fog = far r g b middle r g b near strength     (82C43E68, 40 bytes a stage)
 *   light = ar ag ab  r g b pitch yaw  r g b pitch yaw   the fighters' light (82C47498)
 *   lamp = the same for the stage itself (82C44660); without it: even white (light in its colours)
 *   wind = stage number whose wind it has          (82C26ED0)
 *   below = section name of the stage under it, fall = x y z back   (rows 82C3A638, 82C59D9C)
 *   break = x z radius object      the floor there breaks: the object is swapped for the pieces
 *   pieces = first object, then x y z of each
 *   snow = first object, copies    15 pictures of a puff, `copies` objects of each
 *   steps = 0 - 15                 step sound (row of 82C57A28's tables; 10 = SE_FOOT_SNW)
 *   ice = 27 28                    the objects of the see-through ice: drawn after all that is solid, the low detail
 *                                  fighters mirrored under them
 *   ground = object numbers        what the fighters' shadows fall on; without it: every object
 *   card = file                    name and picture (tools/modmanager/stagecard.py); 1.12: for any stage = entry
 *   select = 0                     not on the select screen (a stage below)
 *   ring, blast, flip              1.36: the rings of Dead or Alive 1 Ultimate, see NS_DANGER below
 */
#define NS_MAX     9
#define NS_ROBJ    256
#define NS_PIECES  64
#define NS_PUFFS   64
#define NS_FRAMES  15
#define NS_STEPS   10       /* 4 contact points and the body, of 2 fighters */
#define NS_RECTS   45
#define NS_SPRITES 15
#define NS_CARD    (4 + 512 * 128 + 2048)
#define NS_CARDS   24       /* pictures of all entries together: 128 KB each */
typedef DWORD (*Fn1Ns)(DWORD);
typedef DWORD (*VoidRet)(void);
static DWORD TiledOff8(DWORD x, DWORD y, DWORD width);  /* menu.c */
static const BYTE NS_IDS[NS_MAX] = {0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x20, 0x21, 0x22};

typedef struct NsPuff { float p[3], v[3], rot, alpha, scale; long age; } NsPuff;   /* age < 0: free */
#define NS_FLIPS      12
#define NS_TRACKS     20
#define NS_FLIPFRAMES 192
typedef struct NsFlip { WORD first, count; BYTE track, tracks; } NsFlip;      /* a moving picture: its objects, its lists */
typedef struct NsTrack { WORD step, at; DWORD total; } NsTrack;
typedef struct NsStage {
    char name[48], below[48], code[24];
    WORD files[2];
    CollParams coll;
    BOOL has_coll, has_fog, has_light, has_lamp, has_fall, has_break, ice, lifted;
    float fog[10], light[2][13], fall[4], brk[3];
    DWORD brk_obj, piece0, pieces, snow0, copies, wind, steps, entry, robj, obj[2][12];
    float piece[NS_PIECES][3];
    BYTE ground[NS_ROBJ];           /* 1: shadows fall on this object */
    BYTE late[NS_ROBJ];             /* the ice: drawn after all that is solid, in this order */
    float ring;                     /* half its width, 0: no ring */
    DWORD blast, flips;
    NsFlip flip[NS_FLIPS];
    NsTrack track[NS_TRACKS];
    BYTE frame[NS_FLIPFRAMES][2];   /* picture, frames */
    BYTE flipOf[NS_ROBJ];           /* 1 +: object of this moving picture */
    WORD now[NS_FLIPS];
} NsStage;
typedef struct NsCard { BYTE *data; DWORD entry; } NsCard;
static NsStage *s_ns;                /* heap */
static DWORD s_nsN, s_nsVt[90], s_nsFall[(21 + 2 * NS_MAX) * 3], s_nsRec[NS_MAX][20];
static BOOL s_nsOn, s_nsBad;
enum { NK_FOG, NK_LIGHT, NK_LAMP, NK_WIND, NK_BELOW, NK_FALL, NK_BREAK, NK_PIECES, NK_SNOW, NK_STEPS, NK_ICE, NK_CARD, NK_SELECT, NK_NAME, NK_IMAGE, NK_GROUND, NK_RING, NK_BLAST, NK_FLIP, NK_COUNT };
static const char *s_nsKey[NK_COUNT];      /* the entry being read: values in the manifest's copy */
static const char *const NS_KEYS[NK_COUNT] = {"fog", "light", "lamp", "wind", "below", "fall", "break", "pieces", "snow", "steps", "ice", "card", "select", "name", "image", "ground", "ring", "blast", "flip"};
static NsPuff *s_puff;             /* [NS_PUFFS], behind s_ns: the plugin's image must stay small */
static DWORD s_puffMax;
static float s_stepAt[NS_STEPS][3], s_gust[4][3];
static long s_stepCool[NS_STEPS], s_gustT[4], s_gustN[4], s_wispT;
static BYTE s_gustOn[4];
static DWORD s_nsRnd = 0x1234567, s_nsLive;
static NsCard s_nsCard[NS_CARDS];
static DWORD s_nsCardN;
static short s_nsRects[(NS_RECTS + 2 * NS_CARDS) * 6];
static DWORD s_nsHandles[(NS_SPRITES + 2 * NS_CARDS) * 2], (*s_nsRecs)[10];   /* heap, 3 a picture */
static BOOL s_nsCardsOn, s_nsCardsUp;

#pragma optimize("s", on)   /* small: set-up, and questions that seldom come up */
static BOOL NsFlipRead(NsStage *n, const char *name, const char *p);
static BOOL NsIsKey(const char *key, const char *val)
{
    DWORD k;
    for (k = 0; k < NK_COUNT; k++)
        if (!_stricmp(key, NS_KEYS[k])) return s_nsKey[k] = val, TRUE;
    return FALSE;
}

static DWORD NsFloats(const char *p, float *out, DWORD most)
{
    DWORD n = 0;
    char *end;
    while (p && n < most) {
        double v;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        v = strtod(p, &end);
        if (end == p) break;
        out[n++] = (float)v;
        p = end;
    }
    return n;
}

static NsStage *NsOf(DWORD id)
{
    DWORD k;
    for (k = 0; k < s_nsN; k++)
        if (NS_IDS[k] == id) return &s_ns[k];
    return NULL;
}

/* one entry of the manifest; NULL: an error, logged */
static NsStage *NsAdd(const char *name, const char *tpr, const char *dat, const char *coll)
{
    NsStage *n;
    float v[4 + NS_PIECES * 3];
    DWORD k, c;
    if (!s_ns && (s_ns = (NsStage *)MemAlloc(NS_MAX * sizeof *s_ns + NS_PUFFS * sizeof *s_puff)) == NULL) return Log("[%s] no memory", name), NULL;
    s_puff = (NsPuff *)(s_ns + NS_MAX);
    if (s_nsN >= NS_MAX) return Log("[%s] more than %d new stages", name, NS_MAX), NULL;
    if (!tpr[0] || !dat[0]) return Log("[%s] a new stage needs tpr = and dat =", name), NULL;
    n = &s_ns[s_nsN];
    memset(n, 0, sizeof *n);
    strncpy(n->name, name, sizeof n->name - 1);
    if (!AddModFile(tpr, &n->files[0]) || !AddModFile(dat, &n->files[1])) return NULL;
    if (coll[0]) {
        const char *p = coll;
        double d[10];
        char *end;
        for (k = 0; k < 10; k++) {
            while (*p == ' ' || *p == '\t' || *p == ',') p++;
            d[k] = k < 4 || k == 7 || k == 8 ? (double)strtoul(p, &end, 0) : strtod(p, &end);
            if (end == p) return Log("[%s] collision needs 10 numbers: offset nv nt ne x0 z0 cell nx nz height", name), NULL;
            p = end;
        }
        n->coll.offset = (DWORD)d[0], n->coll.nv = (DWORD)d[1], n->coll.nt = (DWORD)d[2], n->coll.ne = (DWORD)d[3];
        n->coll.x0 = (float)d[4], n->coll.z0 = (float)d[5], n->coll.cell = (float)d[6];
        n->coll.nx = (DWORD)d[7], n->coll.nz = (DWORD)d[8], n->coll.height = (float)d[9];
        if (n->coll.nv > 0x7FFF || n->coll.nt > 0x7FFF || n->coll.ne > 0x7FFF || n->coll.nx > 0x7FFF || n->coll.nz > 0x7FFF || n->coll.cell <= 0.0f)
            return Log("[%s] collision numbers out of range", name), NULL;
        n->has_coll = TRUE;
    }
    if (s_nsKey[NK_FOG]) {
        if (NsFloats(s_nsKey[NK_FOG], n->fog, 10) != 10) return Log("[%s] fog needs 10 numbers", name), NULL;
        n->has_fog = TRUE;
    }
    for (k = 0; k < 2; k++) {
        const char *p = s_nsKey[k ? NK_LAMP : NK_LIGHT];
        if (!p) continue;
        if (NsFloats(p, n->light[k], 13) != 13) return Log("[%s] %s needs 13 numbers: ambient r g b, then r g b pitch yaw twice", name, k ? "lamp" : "light"), NULL;
        if (k) n->has_lamp = TRUE; else n->has_light = TRUE;
    }
    n->wind = s_nsKey[NK_WIND] ? strtoul(s_nsKey[NK_WIND], NULL, 0) : 0xFF;
    if (n->wind != 0xFF && n->wind > 0x32) return Log("[%s] wind must be a stage number up to 0x32", name), NULL;
    if (s_nsKey[NK_BELOW]) strncpy(n->below, s_nsKey[NK_BELOW], sizeof n->below - 1);
    if (s_nsKey[NK_FALL]) {
        if (NsFloats(s_nsKey[NK_FALL], n->fall, 4) != 4) return Log("[%s] fall needs 4 numbers", name), NULL;
        n->has_fall = TRUE;
    }
    if (s_nsKey[NK_BREAK]) {
        if (NsFloats(s_nsKey[NK_BREAK], v, 4) != 4) return Log("[%s] break needs 4 numbers: x z radius object", name), NULL;
        n->brk[0] = v[0], n->brk[1] = v[1], n->brk[2] = v[2], n->brk_obj = (DWORD)v[3], n->has_break = TRUE;
    }
    if (s_nsKey[NK_PIECES]) {
        c = NsFloats(s_nsKey[NK_PIECES], v, 1 + NS_PIECES * 3);
        if (c < 4 || (c - 1) % 3) return Log("[%s] pieces needs the first object, then x y z of each piece (up to %d)", name, NS_PIECES), NULL;
        n->piece0 = (DWORD)v[0], n->pieces = (c - 1) / 3;
        memcpy(n->piece, v + 1, n->pieces * 12);
    }
    if (s_nsKey[NK_SNOW]) {
        if (NsFloats(s_nsKey[NK_SNOW], v, 2) != 2 || v[1] < 1.0f || v[1] > 16.0f) return Log("[%s] snow needs 2 numbers: first object, copies", name), NULL;
        n->snow0 = (DWORD)v[0], n->copies = (DWORD)v[1];
    }
    n->steps = s_nsKey[NK_STEPS] ? strtoul(s_nsKey[NK_STEPS], NULL, 0) & 15 : 0;
    if (s_nsKey[NK_ICE]) {              /* what is see-through, in its order (1.32: up to 40, the ice falls too); a lone 1 (older exports) = there is ice */
        c = NsFloats(s_nsKey[NK_ICE], v, 40);
        n->ice = c > 0 && v[0] > 0.0f;
        if (c > 1 || v[0] != 1.0f)
            for (k = 0; k < c; k++)
                if (v[k] >= 1.0f && v[k] < NS_ROBJ) n->late[(DWORD)v[k]] = (BYTE)(k + 1);
    }
    if (s_nsKey[NK_GROUND]) {
        const char *p = s_nsKey[NK_GROUND];
        char *end;
        for (;;) {
            k = strtoul(p, &end, 0);
            if (end == p) break;
            if (k < NS_ROBJ) n->ground[k] = 1;
            for (p = end; *p == ' ' || *p == '\t' || *p == ','; p++) ;
        }
    } else memset(n->ground, 1, sizeof n->ground);
    for (k = 0; k < n->pieces && n->piece0 + k < NS_ROBJ; k++) n->ground[n->piece0 + k] = 1;
    for (k = 0; k < NS_FRAMES * n->copies && n->snow0 + k < NS_ROBJ; k++) n->ground[n->snow0 + k] = 0;
    if (s_nsKey[NK_RING]) {
        if (NsFloats(s_nsKey[NK_RING], v, 1) != 1 || v[0] < 2.0f) return Log("[%s] ring needs half the width of the ring", name), NULL;
        n->ring = v[0];
    }
    if (s_nsKey[NK_BLAST]) {
        n->blast = strtoul(s_nsKey[NK_BLAST], NULL, 0);
        for (k = 0; k < 16 && n->blast + k < NS_ROBJ; k++) n->ground[n->blast + k] = 0;
    }
    if (s_nsKey[NK_FLIP] && !NsFlipRead(n, name, s_nsKey[NK_FLIP])) return NULL;
    n->entry = 0xFFFF;
    s_nsN++;
    Log("[%s] new stage, number %02X", name, NS_IDS[s_nsN - 1]);
    return n;
}

/* card = of the entry being read, which gets place `entry` on the select screen; without it the entry
 * keeps the game's picture it already has. TRUE: there is one */
static BOOL NsCardAdd(const char *name, DWORD entry)
{
    const char *file = s_nsKey[NK_CARD];
    BYTE *d;
    DWORD size;
    if (!file || !file[0]) return FALSE;
    if (s_nsCardN >= NS_CARDS) return Log("[%s] card: more than %d pictures - the game's own one is shown", name, NS_CARDS), FALSE;
    if (!FileSize(file, &size)) return Log("[%s] card: %s is missing - the game's own picture is shown", name, file), FALSE;
    if (size != NS_CARD) return Log("[%s] card: %s is not a stage card - the game's own picture is shown", name, file), FALSE;
    if ((d = (BYTE *)MemAlloc(size)) == NULL) return Log("[%s] card: no memory", name), FALSE;
    if (ReadWhole(file, (char *)d, size) != size || memcmp(d, "DSC1", 4)) {
        MemFree(d);
        return Log("[%s] card: %s is not a stage card - the game's own picture is shown", name, file), FALSE;
    }
    s_nsCard[s_nsCardN].data = d, s_nsCard[s_nsCardN++].entry = entry;
    return TRUE;
}

/* ---- the class: functions of the stage's own, called by the game through its class table */
typedef void (*NsSetMatrix)(DWORD robj, const float *m, DWORD flag);
typedef void (*NsDrawObj)(DWORD robj, DWORD unused, DWORD flag, float alpha);

static DWORD NsObjects(DWORD robj)
{
    DWORD m = ((Fn1Ns)G32(G32(robj) + 4))(robj);
    if ((m >> 28) < 4 || ((m = G32(m)) >> 28) < 4 || ((m = G32(m)) >> 28) < 4) return 0;
    m += G32(m + 0x24);
    m = G32(m + 0x20);
    return m < NS_ROBJ ? m : NS_ROBJ;
}

static void NsIdentity(float *m)
{
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* the game's own fading of what stands between the camera and the fighters (82549A30, run by 825670E8 for the
 * manager at 831A64E0): the Blender plugin puts the test meshes, the manager's place and its records at the end
 * of the stage's dat; the draw function finds an object's record through the byte +0x20 of its render object */
static void NsFade(NsStage *n, DWORD c)
{
    DWORD dat = G32(T(0x831A64E4) + 4 * G8(G_STAGE_CUR_SLOT)), size = s_files[n->files[1] - MOD_FILE_BASE].size, t, man, num, k;
    for (k = 0; k < c; k++) G8(n->robj + k * 0x28 + 0x20) = 0xFF;
    if (!dat || size < 64) return;
    t = dat + size;
    if (!memcmp((void *)(t - 8), "DCOLSEC2", 8)) t -= 16 + 4 * G32(t - 12);
    if (t < dat + 64 || t > dat + size || memcmp((void *)(t - 4), "D4HI", 4)) return;
    man = dat + G32(t - 12), num = G32(t - 8);
    if (num > 250 || man + 0xA0 + num * 0xB0 > t || G32(dat + G32(t - 16)) != 0x00585650) return;
    memset((void *)man, 0, 0xA0);
    G32(man) = T(0x8229BF90);
    G32(man + 0x50) = man + 0xA0, G32(man + 0x54) = dat + G32(t - 16), G32(man + 0x5C) = num;
    *(float *)(man + 0x68) = 0.1f;
    G32(man + 0x70) = 1;
    for (k = 0; k < num; k++) {
        DWORD r = man + 0xA0 + k * 0xB0, o = G32(r + 0x24);
        G32(r + 4) = G32(r + 8) = 1;
        *(float *)(r + 0xC) = *(float *)(r + 0x10) = 1.0f;
        if (o < c) G8(n->robj + o * 0x28 + 0x20) = (BYTE)k;
    }
    G32(T(0x831A64E0)) = man;
}

static void NsRingStart(void);
static void NsStart(DWORD self)
{
    __declspec(align(16)) float m[16];
    NsStage *n = NsOf(G32(self + 0x20));
    DWORD k, c;
    if (!n) return;
    c = NsObjects(n->robj);
    G32(self + 4) = n->robj, G32(self + 8) = c;
    NsIdentity(m);
    for (k = 0; k < c; k++) ((NsSetMatrix)T(0x8254A738))(n->robj + k * 0x28, m, 0);
    /* 1.16: what shows the fighters' shadows (every stage of the game does this for its ground when it starts) */
    for (k = 0; k < c; k++)
        if (n->ground[k]) ((void (*)(DWORD, DWORD, DWORD))T(0x8254D740))(n->robj + k * 0x28, 1, 0xFFFFFFFF);
    for (k = 0; k < NS_PUFFS; k++) s_puff[k].age = -1;
    memset(s_stepCool, 0, sizeof s_stepCool);
    memset(s_gustT, 0, sizeof s_gustT);
    memset(s_gustOn, 0, sizeof s_gustOn);
    s_wispT = 8;
    s_nsLive = 0;
    NsRingStart();
    NsFade(n, c);
}

/* floor and walls from the dat, the way RAY's start does it (BuildCollStart above) */
static void NsCollision(DWORD self)
{
    typedef void (*MeshFn)(DWORD o, DWORD v, DWORD nv, DWORD t, DWORD nt, float height);
    typedef void (*GridFn)(DWORD o, DWORD grid, float x0, float x1, float z0, float z1, float cell, DWORD nx, DWORD nz);
    typedef void (*FlagFn)(DWORD o, DWORD flag);
    typedef void (*WallFn)(DWORD o);
    NsStage *n = NsOf(G32(self + 0x20));
    DWORD fl = T(0x82E76500), wl = T(0x82E76580), m2 = T(0x82E76640), ou = T(0x82E766D0), at;
    const CollParams *c;
    if (!n || !n->has_coll) { ((WallFn)T(STAGE_NO_COLL))(self); return; }
    c = &n->coll;
    at = G32(T(0x831A64E4) + 4 * G8(G_STAGE_CUR_SLOT)) + c->offset;
    G32(T(0x82E764F0)) = 1;
    ((MeshFn)G32(G32(fl) + 8))(fl, at + G32(at), c->nv, at + G32(at + 4), c->nt, c->height);
    ((GridFn)G32(G32(fl) + 0x10))(fl, at + G32(at + 8), c->x0, c->x0 + c->nx * c->cell, c->z0, c->z0 + c->nz * c->cell, c->cell, c->nx, c->nz);
    ((FlagFn)G32(G32(fl)))(fl, T(0x82E764F0));
    G32(wl + 8) = at + G32(at + 12), G32(wl + 4) = c->ne, G32(wl + 12) = at + G32(at + 16);
    ((WallFn)T(0x82555860))(wl);
    ((MeshFn)G32(G32(m2) + 8))(m2, 0, 0, 0, 0, 0.0f);
    ((GridFn)G32(G32(m2) + 0x10))(m2, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0);
    G32(m2 + 0x80) = 0, G32(m2 + 0x84) = 0;
    G32(ou + 4) = 0, G32(ou + 8) = 0, G32(ou + 12) = 0;
    ((WallFn)T(0x82555860))(ou);
}

static DWORD NsStepSound(DWORD self) { NsStage *n = NsOf(G32(self + 0x20)); return n ? n->steps : 0; }

/* the edge fighters fall over: open space, nothing stands on it (1.26). +0x50 picks the move of the fall. 8 (Kyoto's bridge, Seaside
 * Market, Waterfall Valley, the balustrades of DOATEC Great Hall) goes OVER A RAILING: the body is put on the floor and lifted 0.7 m
 * to get across. 3 (Ninja Hideout, 1.16 - 1.25) goes through a window. 4 is the plain free fall (moves 43F9..): the body keeps the
 * height and the speed the hit gave it, the game's gravity takes it down past the edge. Kind 16, the river bank of Kyoto, only stops
 * the fighters. +0xBC = it can be gone over. The file has kind 26 with number 0;
 * older exports have kind 23 with the numbers 0, 2, 2B or 2D: all the same edge */
static DWORD NsFalls(DWORD self) { NsStage *n = NsOf(G32(self + 0x20)); return n && n->below[0]; }
static DWORD NsDrop(DWORD self, DWORD edge)
{
    DWORD a = G8(edge + 6), b = G8(edge + 7), k = G8(edge + 8) & 0x7F;
    if (!NsFalls(self)) return 0;
    return a == 0x23 || b == 0x23 ? !k || k == 2 || k == 0x2B || k == 0x2D : (a == 0x26 || b == 0x26) && !k;
}
static DWORD NsEdgeKind(DWORD self, DWORD edge)
{
    DWORD a = G8(edge + 6), b = G8(edge + 7);
    if (NsDrop(self, edge)) return 4;
    return a == 0x22 || a == 0x26 || a == 0x27 || b == 0x22 || b == 0x26 || b == 0x27 ? 8 : 0;
}
static DWORD NsEdgeOver(DWORD self, DWORD edge) { return NsEdgeKind(self, edge) != 0; }
/* +C0: "is it met only by crossing its line outwards?". 1.32: the answers of Kyoto in Bloom, yes for its drop, no for walls. With no
 * (the other stages, 1.16 - 1.31) whoever is already past the edge is still found inside it, as behind a wall */
static DWORD NsEdgeWall(DWORD self, DWORD edge)                 /* without a stage below: the answer of the class we start from */
{
    typedef DWORD (*AskFn)(DWORD self, DWORD edge);
    return NsFalls(self) ? NsDrop(self, edge) : ((AskFn)T(0x8257FD78))(self, edge);
}
/* the answers of the game's own drops into another stage (+C4 .. +FC) */
static DWORD NsAskC4(DWORD self, DWORD k) { return !k && NsFalls(self); }
static DWORD NsAskC8(DWORD self, DWORD k) { (void)k; return NsFalls(self); }
static DWORD NsAskCC(DWORD self, DWORD k) { (void)k; return NsFalls(self); }
static DWORD NsAskD0(DWORD self, DWORD k) { (void)self; (void)k; return 0; }
/* 1.20: "does the fall begin at once?". Ninja Hideout says yes where its next level is a part of the same stage; where a stage
 * of the game changes to another one (Seaside Market, Ninja Hideout's last level) the answer is no: the game waits until the
 * body has gone over the edge and down to the floor's height. Yes put the fighter below in the moment they touched the edge */
static DWORD NsAskDC(DWORD self, DWORD k, DWORD edge) { (void)self; (void)k; (void)edge; return 0; }
static DWORD NsAskFC(DWORD self, DWORD k) { return k == 2 && NsFalls(self); }
static DWORD NsAskE8(DWORD self) { (void)self; return 0; }

#define NS_FIGHTER(p) (T(0x83033B40) + (p) * 0x9C)
static float NsF(DWORD a) { return *(volatile float *)a; }

/* 1.24: a body that touches the edge (824F9CE0 decides what comes of it). The game lets it fall only when it had found the edge at
 * the moment of the hit (824FBAD8: within the hit's own reach and nearly straight ahead); a body that rolls or slides farther than
 * that, or comes at a slant, hits an unseen wall (state 1), and so does every one in the five rolling reactions of 824FA8AC. At an
 * edge of ours each of them gets what the game notes when it has found one, and its own code goes on from there */
static void InstallHook(DWORD func, DWORD hook, DWORD tramp);  /* doa4mods.c */
__declspec(naked) static void Tramp_EdgeTouch(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 141  /* never runs; keeps the slots distinct */
        blr
    }
}
static void Hook_EdgeTouch(const DWORD *edges)
{
    DWORD p, self, id = G8(T(0x82FCC967)), stage = id < 2 ? G8(T(0x83035CC4) + id) : 0xFF;
    self = s_nsOn && NsOf(stage) ? G32(T(0x82C2B3A0)) : 0;
    for (p = 0; self && p < 2; p++) {
        DWORD f = NS_FIGHTER(p), w = T(0x83101918) + p * 0x250, edge = edges[p], code = G16(f + 0x30), out;
        BOOL hit = G8(f + 0x66) == 2 || G8(f + 0x66) == 4;
        BOOL rolls = G8(f + 0x4F) == 2 && ((code >= 0x2211 && code <= 0x2213) || code == 0x202C || code == 0x202D);
        /* state 2 = only stopped: for a rolling body too, but not when it goes along the edge or away from it (824FA904's own question) */
        rolls = rolls && ((G32(f + 0x1C) - G32(f + 0x70) + 0xA000) & 0xFFFF) <= 0x4000;
        if ((G8(f + 0x44) != 1 && G8(f + 0x44) != 4 && !(rolls && G8(f + 0x44) == 2)) || (!hit && !rolls) || !MmIsAddressValid((void *)edge) || !NsDrop(self, edge)) continue;
        if (hit && G8(f + 0x44) == 4 && G8(w + 0x95) == 1 && !G8(w + 0x96) && (long)G32(w + 0xBC) < 0 && G32(w + 0xC0)) continue;      /* found by the game */
        out = G16(edge + 4);                 /* straight out over the edge */
        G32(w + 0x98) = G32(f + 4), G32(w + 0x9C) = G32(f + 8), G32(w + 0xA0) = G32(f + 0xC);
        G32(w + 0xA8) = out, G32(w + 0xAC) = 0, G32(w + 0xB0) = G8(edge + 6), G32(w + 0xB8) = out;
        G32(w + 0xBC) = 0xFFFFFFFF, G32(w + 0xC0) = edge;
        G8(w + 0x94) = G8(w + 0x95) = 1, G8(w + 0x96) = 0;
        G8(f + 0x44) = 4;
        if (!hit) G8(f + 0x66) = 2;
    }
    ((void (*)(const DWORD *))Tramp_EdgeTouch)(edges);
}
/* 1.29: a throw or hit that has a version against a wall (825033B0, list 8310152C: fighter, move, wall version, reach, 0 = wall / 1, 2 =
 * railing). When the edge behind the other fighter is near enough the game carries both to it and takes that version. Behind an edge
 * of ours is nothing to throw anybody against: the answer is the one for "no wall near" (its own end at 82503920), the usual throw
 * goes on, and who comes to the edge falls (Hook_EdgeTouch) */
__declspec(naked) static void Tramp_ThrowWall(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 142  /* never runs; keeps the slots distinct */
        blr
    }
}
static DWORD Hook_ThrowWall(DWORD p, float reach)
{
    DWORD w = T(0x83101918) + ((p & 1) ^ 1) * 0x250, id = G8(T(0x82FCC967)), stage = id < 2 ? G8(T(0x83035CC4) + id) : 0xFF;
    DWORD self = s_nsOn && NsOf(stage) ? G32(T(0x82C2B3A0)) : 0, edge = G32(w + 0xC0);
    if (self && G8(w + 0x95) == 1 && (long)G32(w + 0xBC) < 0 && edge && MmIsAddressValid((void *)edge) && NsDrop(self, edge)) {
        G8(w + 0x8F) = G8(w + 0x95) = 0;
        return 0;
    }
    return ((DWORD (*)(DWORD, float))Tramp_ThrowWall)(p, reach);
}
/* 1.32: Sparring's reset (8272FC68) down in the lower stage. The game changes the stage back in the middle of its tasks: everything
 * after it in that frame works with the fighters of the lower stage and the floor of the upper one (1.31 stopped there on the
 * console). A fall changes the stage in the main loop, before the stage is started again (82566430): so does the reset now. The
 * lower stage is reset like a stage without a second level, the change follows right before the game's own new start */
static DWORD s_nsBack;                /* 1 + the slot to go back to */
__declspec(naked) static void Tramp_Reset(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 143  /* never runs; keeps the slots distinct */
        blr
    }
}
__declspec(naked) static void Tramp_StageTurn(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 144  /* never runs; keeps the slots distinct */
        blr
    }
}
#pragma optimize("s", on)
static void Hook_Reset(void)
{
    DWORD id = G8(T(0x82FCC967)), stage = id < 2 ? G8(T(0x83035CC4) + id) : 0xFF, row = T(0x82C59D9C) + stage;
    BOOL back = s_nsOn && NsOf(stage) && G8(row) == 0xFE && G8(T(0x830ADCDF) + 12 * (id ^ 1)) != 0xFF;
    if (back) G8(row) = 0xFF;
    ((void (*)(void))Tramp_Reset)();
    if (back) G8(row) = 0xFE, s_nsBack = 1 + (id ^ 1);
}
static void Hook_StageTurn(void)
{
    if (s_nsBack) {
        G8(T(0x82FCC967)) = (BYTE)(s_nsBack - 1), s_nsBack = 0;
        ((void (*)(void))T(0x82550B80))();       /* the upper stage's floor and walls */
        ((void (*)(void))T(0x823E1B30))();       /* its start places, on its own floor */
    }
    ((void (*)(void))Tramp_StageTurn)();
}
static float NsRand(void) { s_nsRnd = s_nsRnd * 1103515245u + 12345u; return ((s_nsRnd >> 16) & 0x7FFF) / 32768.0f; }
static float NsGround(float x, float z)
{
    typedef float (*GroundFn)(DWORD o, float x, float z, float up);
    DWORD fl = T(0x82E76500);
    return ((GroundFn)G32(G32(fl) + 0x2C))(fl, x, z, NsF(T(0x8204045C)));
}

/* ---- 1.36: the rings of Dead or Alive 1 Ultimate. Numbers from its program (Doa1.xbe):
 *   ring = half safe     half the width of the ring and of the safe square in the middle, metres. The ring's top is at height 0. What lies
 *                        round the square is floor kind 7 of the .dat, the explosive floor DOA4 has itself (824F65E8: it throws a fighter
 *                        who is knocked down on it up again, once a fall)
 *   blast = first        16 objects of the explosion: flame and smoke for each fighter, 6 sparks for each
 *   flip = first x1 picture:frames picture:frames ... x7 picture:frames ...     a moving picture, an object for each of its pictures; every
 *                        x starts a list that runs on its own, the object is first + the sum of step * picture; more of them on the same line */
#define NS_DANGER   T(0x82C3A6E0)    /* 0.16 4 10 10 | 0.16 4 10 10: share of a throw's damage + this much, blow, fall */
static DWORD s_nsDangerWas[8], s_nsTimeUp[8];
static BOOL s_nsDangerOn, s_nsRingOn, s_nsTextOn;
static long s_nsOutT[2], s_nsBlastT[2];      /* frames since the ring out / the explosion, < 0: none */
static float s_nsBlastAt[2][2], s_nsFallY[2], s_nsFallV[2];
typedef struct NsSpark { float x, y, vx, vy; short wait, life; } NsSpark;
static NsSpark s_nsSpark[2][6];
static const WORD NS_RINGOUT[9] = {'R', 'I', 'N', 'G', ' ', 'O', 'U', 'T', 0};
static DWORD s_nsTime;

static NsStage *NsHere(void)
{
    DWORD id = G8(T(0x82FCC967));
    NsStage *n = s_nsOn && id < 2 ? NsOf(G8(T(0x83035CC4) + id)) : NULL;
    return n && n->ring > 0.0f ? n : NULL;
}

/* DOA1's fighters have 160 points of life, DOA4's 320 */
static void NsDanger(BOOL ours)
{
    static const float D[8] = {0.16f, 8.0f, 20.0f, 20.0f, 0.16f, 8.0f, 20.0f, 20.0f};
    DWORD k;
    if (ours == s_nsDangerOn) return;
    for (k = 0; k < 8; k++) {
        if (ours) s_nsDangerWas[k] = G32(NS_DANGER + k * 4);
        G32(NS_DANGER + k * 4) = ours ? ((const DWORD *)D)[k] : s_nsDangerWas[k];
    }
    s_nsDangerOn = ours;
}

static BOOL NsKnocked(DWORD f) { DWORD st = G8(f + 0x37); return st == 9 || st == 0xF || st == 0xA || st == 0xB; }
static BOOL NsPast(const NsStage *n, DWORD f, float in)
{
    float x = NsF(f + 4), z = NsF(f + 0xC), h = n->ring - in;
    return x > h || x < -h || z > h || z < -h;
}

/* 8241A010, the game's own step that keeps both fighters inside the walls (every frame of a fight, any stage). There are no walls
 * at the ring's edge: who stands or walks is held on it as in DOA1, who was hit goes over */
__declspec(naked) static void Tramp_Walls(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 145  /* never runs; keeps the slots distinct */
        blr
    }
}
static void Hook_Walls(void)
{
    NsStage *n = NsHere();
    DWORD p;
    NsDanger(n != NULL);
    ((void (*)(void))Tramp_Walls)();
    for (p = 0; n && p < 2; p++) {
        DWORD f = NS_FIGHTER(p), k;
        if (NsKnocked(f)) {              /* a body that slides over the edge falls the last metre, the game would put it down there at once */
            float y = NsF(f + 8);
            if (NsPast(n, f, 0.0f) && y < s_nsFallY[p] - 0.02f && s_nsFallY[p] < 4.0f) {
                s_nsFallV[p] += 0.00272f;
                if (s_nsFallY[p] - s_nsFallV[p] > y) *(volatile float *)(f + 8) = y = s_nsFallY[p] - s_nsFallV[p];
            } else s_nsFallV[p] = 0.0f;
            s_nsFallY[p] = y;
            continue;
        }
        s_nsFallY[p] = NsF(f + 8), s_nsFallV[p] = 0.0f;
        if (!G16(f + 0x24) || !NsPast(n, f, 0.3f)) continue;        /* where nobody loses life (Sparring) they are back on the ring when they are up */
        for (k = 4; k <= 0xC; k += 8) {
            float v = NsF(f + k), h = n->ring - 0.3f;
            *(volatile float *)(f + k) = v > h ? h : v < -h ? -h : v;
        }
    }
}

/* 82544640: the announcer; the message on the screen has been set just before. After a ring out: "RING OUT" in the letters of TIME UP
 * (message 7, its text is taken from a list of one a language) and the announcer's own line. It is still in the game for every fighter
 * who can be the announcer, right behind their K.O. The usual announcer never recorded one: then the winner's, or the loser's */
__declspec(naked) static void Tramp_Announce(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 146  /* never runs; keeps the slots distinct */
        blr
    }
}
static DWORD NsRingVoice(DWORD at) { return at >= 3 && at < 18 ? G32(G32(T(0x82C2C8B0) + at * 4) + 8) + 1 : 0; }
static DWORD NsAnnouncer(DWORD ch) { return ch < 3 ? ch + 3 : ch >= 4 && ch <= 15 ? ch + 2 : 0; }
/* the list of its text, from the code that shows message 7 (823C89D8) */
static DWORD NsTimeUp(void) { return AddiPair(G32(T(0x823C89F8)), G32(T(0x823C8A00))) + (G32(T(0x823C8A08)) & 0xFFFF); }
static void Hook_Announce(DWORD what)
{
    DWORD k = what - 0xFFFFFF00, t = NsTimeUp(), i, id = 0;
    BOOL out = (s_nsOutT[0] >= 0 || s_nsOutT[1] >= 0) && NsHere() && (k == 3 || k == 4 || k == 7 || k == 8);
    if (s_nsTextOn && !out && k == 5) {       /* a real TIME UP */
        for (i = 0; i < 8; i++) G32(t + i * 4) = s_nsTimeUp[i];
        s_nsTextOn = FALSE;
    }
    if (out) {
        DWORD win = G8(T(0x830366A5)), who = G32(T(0x83035CC8));
        if (!s_nsTextOn) for (i = 0; i < 8; i++) s_nsTimeUp[i] = G32(t + i * 4), G32(t + i * 4) = (DWORD)NS_RINGOUT;
        s_nsTextOn = TRUE;
        G8(T(0x8303681A)) = 7;
        if (win > 1) win = 0;
        if (MmIsAddressValid((void *)who)) id = NsRingVoice(G8(who + 0x1C));
        if (!id) id = NsRingVoice(NsAnnouncer(G8(NS_FIGHTER(win) + 1)));
        if (!id) id = NsRingVoice(NsAnnouncer(G8(NS_FIGHTER(win ^ 1) + 1)));
        if (id) what = id;
    }
    ((void (*)(DWORD))Tramp_Announce)(what);
}

static void NsBlast(DWORD p, float x, float z)
{
    static const signed char X[6] = {-20, -75, 55, 0, -35, 20}, Y[6] = {120, 100, 80, 110, 100, 120}, V[6] = {0, 20, -15, 10, -35, 30};
    static const BYTE WAIT[6] = {0, 4, 8, 2, 6, 10}, LIFE[6] = {60, 60, 55, 50, 60, 50};
    DWORD k;
    s_nsBlastT[p] = 0, s_nsBlastAt[p][0] = x, s_nsBlastAt[p][1] = z;
    for (k = 0; k < 6; k++) {
        NsSpark *s = &s_nsSpark[p][k];
        s->x = X[k] * 0.01f, s->y = Y[k] * 0.01f, s->vx = V[k] * 0.001f, s->vy = 0.032f, s->wait = WAIT[k], s->life = LIFE[k];
    }
    ((void (*)(DWORD, float))T(0x82543010))(0, 1.0f);      /* SE_BAKUHATU */
}

/* 824F65E8, the game's own explosive floor: it marks a fighter (+0x56) who has just been thrown up by it, and 82510CEC takes the mark
 * away again before NsRing's turn in the next frame (1.36 looked for it there: never an explosion). So: right behind it */
__declspec(naked) static void Tramp_Danger(void)
{
    __asm {
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        li r3, 147  /* never runs; keeps the slots distinct */
        blr
    }
}
static void Hook_Danger(void)
{
    NsStage *n = NsHere();
    DWORD p;
    ((void (*)(void))Tramp_Danger)();
    for (p = 0; n && n->blast && p < 2; p++) {
        DWORD f = NS_FIGHTER(p);
        if (G8(f + 0x56) == 1) NsBlast(p, NsF(f + 4), NsF(f + 0xC));
    }
}

/* once a frame of the fight, from NsBreak */
static void NsRing(NsStage *n)
{
    static const BYTE G[6] = {5, 20, 15, 30, 30, 10};      /* what pulls each spark down, 0.00001 */
    DWORD p, k;
    /* the game's own step of the round (82510298): 2 = it runs, 3 = decided. 1.37: not 823E5B38, that one only says that the other
     * place for a stage is free or holds the stage below; after the first stage of an evening it is neither, and nobody was ever out */
    BOOL fight = G8(T(0x82FCC952)) == 2;
    for (p = 0; p < 2; p++) {
        DWORD f = NS_FIGHTER(p), life = G16(f + 0x24);
        if (s_nsBlastT[p] >= 0 && ++s_nsBlastT[p] > 140) s_nsBlastT[p] = -1;
        for (k = 0; k < 6 && s_nsBlastT[p] >= 0; k++) {
            NsSpark *s = &s_nsSpark[p][k];
            if (s->wait > 0) { s->wait--; continue; }
            if (s->life <= 0) continue;
            if (--s->life == 30) s->vy = -0.005f;
            s->x += s->vx, s->y += s->vy, s->vx *= 0.8f, s->vy -= G[k] * 0.00001f;
            if (s->vx < 0.002f && s->vx > -0.002f) s->vx = (float)((long)(NsRand() * 31.0f) - 15) * 0.001f;
            if (s->y < 0.0f) s->life = 0;
        }
        if (s_nsOutT[p] >= 0 && ++s_nsOutT[p] > 600) s_nsOutT[p] = -1;
        if (!fight) continue;
        if (s_nsOutT[p] >= 0) { if (life && !NsPast(n, f, 0.0f)) s_nsOutT[p] = -1; continue; }
        /* over the edge and down there (its floor is a metre under the ring): the round is lost, whatever life is left */
        if (!life || !NsKnocked(f) || !NsPast(n, f, 0.0f) || NsF(f + 8) > -0.2f || NsGround(NsF(f + 4), NsF(f + 0xC)) > -0.5f) continue;
        G16(f + 0x26) = (WORD)(G16(f + 0x26) + life), G16(f + 0x2A) = (WORD)(G16(f + 0x2A) + life);
        G8(T(0x82FCC90B)) = 3, G8(T(0x83033A87)) = 5;         /* as the game does when its explosive floor ends a round */
        s_nsOutT[p] = 0;
    }
}

static void NsRingStart(void)
{
    s_nsOutT[0] = s_nsOutT[1] = s_nsBlastT[0] = s_nsBlastT[1] = -1;
    s_nsFallY[0] = s_nsFallY[1] = 9.0f, s_nsTime = 0;
}

/* the explosion: a cone of flame five times one after the other, each longer, then one of smoke; sparks that spin on their way */
static void NsBlastDraw(const NsStage *n, DWORD c, const float *right)
{
    __declspec(align(16)) float m[16];
    NsSetMatrix set = (NsSetMatrix)T(0x8254A738);
    NsDrawObj draw = (NsDrawObj)T(0x8254C9C0);
    static const signed char AT[6][2] = {{-1, 1}, {1, -1}, {-1, -1}, {1, 1}, {0, 0}, {0, 0}};
    DWORD p, k, j;
    if (!n->blast || n->blast + 16 > c) return;
    for (p = 0; p < 2; p++) {
        long t = s_nsBlastT[p], step, left;
        if (t < 0) continue;
        for (step = 0, left = t; step < 5 && left > 4 + step; step++) left -= 5 + step;
        if (step < 5 || left <= 10) {
            DWORD r = n->robj + (n->blast + (step < 5 ? p : 2 + p)) * 0x28;
            float s = step < 5 ? 0.5f * (left + 1) : 3.0f + 0.3f * (left + 1), a = step * 0.58904862f, cs = cosf(a) * s * 3.0f, sn = sinf(a) * s * 3.0f;
            NsIdentity(m);
            m[0] = cs, m[2] = -sn, m[5] = s * 1.8f, m[8] = sn, m[10] = cs;
            m[12] = s_nsBlastAt[p][0] + AT[step][0] * 0.3f, m[14] = s_nsBlastAt[p][1] + AT[step][1] * 0.3f;
            set(r, m, 0);
            draw(r, 0, 0, 1.0f);
        }
        for (k = 0; k < 6; k++) {
            const NsSpark *s = &s_nsSpark[p][k];
            DWORD r = n->robj + (n->blast + 4 + p * 6 + k) * 0x28;
            float a = k * 0.03834952f, b = (float)(t & 7) * 0.78539816f, u[3], v[3], ca = cosf(a) * 0.6f, sa = sinf(a) * 0.6f, cb = cosf(b), sb = sinf(b);
            if (s->wait > 0 || s->life <= 0 || ((k + (DWORD)t) & 1)) continue;
            u[0] = ca, u[1] = sa * cb, u[2] = sa * sb;                 /* its own x: right, up, towards the camera */
            v[0] = -sa, v[1] = ca * cb, v[2] = ca * sb;
            NsIdentity(m);
            for (j = 0; j < 3; j++) {
                float f = j == 0 ? -right[2] : j == 2 ? right[0] : 0.0f, up = j == 1 ? 1.0f : 0.0f;
                m[j] = u[0] * right[j] + u[1] * up + u[2] * f;
                m[4 + j] = v[0] * right[j] + v[1] * up + v[2] * f;
                m[8 + j] = f * 0.6f;
                m[12 + j] = s->x * right[j] + s->y * up + f * 0.5f + (j == 0 ? s_nsBlastAt[p][0] : j == 2 ? s_nsBlastAt[p][1] : 0.0f);
            }
            set(r, m, 0);
            draw(r, 0, 0, 1.0f);
        }
    }
}

/* flip =: which object of each moving picture is on now */
static void NsFlipNow(NsStage *n)
{
    DWORD i, k, e;
    for (i = 0; i < n->flips; i++) {
        const NsFlip *q = &n->flip[i];
        n->now[i] = q->first;
        for (k = q->track; k < (DWORD)(q->track + q->tracks); k++) {
            const NsTrack *t = &n->track[k];
            DWORD at = s_nsTime % t->total;
            for (e = t->at; at >= n->frame[e][1]; e++) at -= n->frame[e][1];
            n->now[i] = (WORD)(n->now[i] + t->step * n->frame[e][0]);
        }
    }
}

#pragma optimize("s", on)
static BOOL NsFlipRead(NsStage *n, const char *name, const char *p)
{
    DWORD frames = 0, tracks = 0, k, v, top = 0;
    NsFlip *q = NULL;
    NsTrack *t = NULL;
    char *end;
    for (;;) {
        BOOL x;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        x = *p == 'x';
        v = strtoul(p + x, &end, 0);
        if (end == p + x) break;
        p = end;
        if (x) {
            if (!q || tracks >= NS_TRACKS || !v) goto bad;
            if (t) q->count = (WORD)(q->count + t->step * top);
            t = &n->track[tracks++], t->step = (WORD)v, t->at = (WORD)frames, t->total = 0, q->tracks++, top = 0;
        } else if (*p == ':') {
            k = strtoul(p + 1, &end, 0);
            if (!t || frames >= NS_FLIPFRAMES || v > 255 || !k || k > 255 || end == p + 1) goto bad;
            p = end;
            n->frame[frames][0] = (BYTE)v, n->frame[frames++][1] = (BYTE)k, t->total += k;
            if (v > top) top = v;
        } else {
            if ((q && !t) || n->flips >= NS_FLIPS || v >= NS_ROBJ) goto bad;
            if (t) q->count = (WORD)(q->count + t->step * top);
            q = &n->flip[n->flips++], q->first = (WORD)v, q->count = 1, q->track = (BYTE)tracks, q->tracks = 0, t = NULL;
        }
    }
    if (*p || !t) goto bad;
    q->count = (WORD)(q->count + t->step * top);
    for (k = 0; k < tracks; k++) if (!n->track[k].total) goto bad;
    for (k = 0; k < n->flips; k++)
        for (v = 0; v < n->flip[k].count && n->flip[k].first + v < NS_ROBJ; v++) n->flipOf[n->flip[k].first + v] = (BYTE)(k + 1);
    return TRUE;
bad:
    return Log("[%s] flip is not understood near '%.12s': first object, then x1 and picture:frames for each step", name, p), FALSE;
}

static void NsRingInstall(void)
{
    if (CodeIs(0x8241A010, 0x7D8802A6) && CodeIs(0x8241A018, 0x3981FF68) && CodeIs(0x8241A020, 0x9421FDF0) && CodeIs(0x824F65E8, 0x7D8802A6) && G32(NS_DANGER + 8) == 0x41200000)
        InstallHook(T(0x8241A010), (DWORD)Hook_Walls, (DWORD)Tramp_Walls);
    else Log("new stages: the game's code differs, no ring");
    if (CodeIs(0x824F65E8, 0x7D8802A6) && CodeIs(0x824F65F0, 0x3981FF68) && CodeIs(0x824F65F8, 0x9421FEC0) && CodeIs(0x82510CEC, 0x9BDD001F))
        InstallHook(T(0x824F65E8), (DWORD)Hook_Danger, (DWORD)Tramp_Danger);
    else Log("new stages: the game's code differs, no explosions");
    if (CodeIs(0x82544640, 0x7D8802A6) && CodeIs(0x8254464C, 0x9421FED0) && CodeIs(0x82544658, 0x396300FF) &&
        G32(T(0x823C89F8)) >> 16 == 0x3D60 && G32(T(0x823C8A00)) >> 16 == 0x394B && G32(T(0x823C8A08)) >> 16 == 0x38EA)
        InstallHook(T(0x82544640), (DWORD)Hook_Announce, (DWORD)Tramp_Announce);
}

/* the floor breaks (every frame, before the game's own counting of 120 + 90 frames 824FB948):
 * a fighter knocked down within the spot while both have half their life, the stage below loaded.
 * 1.13, as on the PS2: state 1 shakes the picture, state 2 drops the floor; the camera goes round both
 * fighters (319570) and the picture ends pale. 1.20: in state 1 (two seconds) everybody can still move, the
 * game takes the controls away itself when the floor drops */
static DWORD s_nsBreakT;            /* frames since state 1 began */
static long s_nsPale, s_nsPaleT;    /* the pale picture: 0 - 255, frames without news */

static DWORD NsBreak(DWORD self)
{
    NsStage *n = NsOf(G32(self + 0x20));
    DWORD p, flag = T(0x830CA7BF), t = G32(T(0x831017C4));
    if (n && n->ring > 0.0f) NsRing(n);
    if (!n || !n->has_break) return 0;
    if (G8(flag)) {
        s_nsBreakT++;
        if (G8(flag) == 2) s_nsPale = t <= 40 ? 0 : t >= 85 ? 255 : (long)(t - 40) * 255 / 45, s_nsPaleT = 0;
        return 0;
    }
    s_nsBreakT = 0;
    if (G16(NS_FIGHTER(0) + 0x24) < 160 || G16(NS_FIGHTER(1) + 0x24) < 160) return 0;
    for (p = 0; p < 2; p++) {
        DWORD f = NS_FIGHTER(p), st = G8(f + 0x37);
        float x = NsF(f + 4) - n->brk[0], z = NsF(f + 0xC) - n->brk[1];
        if (st != 9 && st != 0xF && st != 0xA && st != 0xB) continue;
        if (G8(f + 0x4F) != 1 || G8(f + 0x55) == 0xF || x * x + z * z >= n->brk[2] * n->brk[2]) continue;
        if (!(BYTE)((VoidRet)T(0x823E5B38))()) continue;
        G8(flag) = 1;
        G32(T(0x831017C4)) = 0;
        break;
    }
    return 0;
}

/* the stage of the fight while its floor breaks, else NULL */
static NsStage *NsBreaking(void)
{
    NsStage *n;
    if (!s_nsOn || !G8(T(0x830CA7BF)) || !s_nsBreakT || s_nsLive < 30) return NULL;
    n = NsOf(G8(T(0x83035CC4) + G8(T(0x82FCC967))));
    return n && n->has_break ? n : NULL;
}

/* the PS2's camera of the breaking floor (319570) into eye[3], tgt[3]; FALSE: the fight's own */
static BOOL NsBreakCamera(volatile float *eye, volatile float *tgt)
{
    static const signed char SHAKE[7] = {50, 25, 0, -25, -50, -25, 0};     /* its shake 10, millimetres, a frame each */
    DWORD a = NS_FIGHTER(0), b = NS_FIGHTER(1), t = G32(T(0x831017C4)), st = G8(T(0x830CA7BF));
    float r, w, y;
    if (!NsBreaking()) return FALSE;
    r = 4.0f + (float)s_nsBreakT / 18.0f;
    if (r > 10.0f) r = 10.0f;
    w = (float)s_nsBreakT * 54.0f * 6.2831853f / 65536.0f;
    tgt[0] = (NsF(a + 4) + NsF(b + 4)) * 0.5f, tgt[2] = (NsF(a + 0xC) + NsF(b + 0xC)) * 0.5f;
    y = NsGround(tgt[0], tgt[2]) + 0.75f;
    if (st == 1) y += SHAKE[t % 7] * 0.001f;
    tgt[1] = y;
    eye[0] = tgt[0] + cosf(w) * r, eye[2] = tgt[2] - sinf(w) * r;
    eye[1] = y - 0.2f + (float)s_nsBreakT * 0.02f + (st == 2 ? 0.0015f * (float)t * (float)(t + 1) : 0.0f);
    return TRUE;
}

/* sprite pass: how pale the picture is, 0 = not at all. When the floor is gone it clears again */
static DWORD NsPale(void)
{
    if (!s_nsPale) return 0;
    if (G8(T(0x82FCCC3F))) return (DWORD)s_nsPale;                                  /* paused */
    if (++s_nsPaleT > (NsBreaking() ? 240 : 4) && (s_nsPale -= 6) < 0) s_nsPale = 0;
    return (DWORD)s_nsPale;
}

/* ---- the storm (the PS2 stage's 0x318A78): dust at the fighters' feet, gusts, wisps before the camera */
/* the PS2 drops a puff born where there is no arena floor (30E290: floor type 8 and up). Here nothing is under such a spot */
static BOOL NsOnFloor(float y) { float at = NsF(T(0x83031090)); return y > at - 6.0f && y < at + 4.0f; }

static NsPuff *NsPuffNew(float x, float y, float z, float up, float scale, float alpha)
{
    NsPuff *q = NULL;
    DWORD k, born = 0;
    for (k = 0; k < NS_PUFFS; k++) {
        if (s_puff[k].age < 0) q = &s_puff[k];
        else if (s_puff[k].age < 3) born++;
    }
    /* those of three frames share a picture all their life, an object each: no more than there are, else one in the
     * air jumps to another picture or is gone (1.13). All 64 in use = no new one, as on the PS2 (3193A8) */
    if (!q || born >= s_puffMax) return NULL;
    q->p[0] = x, q->p[1] = y, q->p[2] = z;
    q->v[0] = q->v[2] = 0.0f, q->v[1] = up;
    q->rot = NsRand() * 6.2831853f, q->alpha = alpha, q->scale = scale, q->age = 0;
    return q;
}

static void NsStorm(const NsStage *n)
{
    DWORD p, k, i = 0;
    float ex = NsF(T(0x83033A74)), ez = NsF(T(0x83031934));
    float tx = NsF(T(0x830367CC)), tz = NsF(T(0x83031418));
    BOOL still = G8(T(0x830CA7BF)) == 0;
    s_puffMax = n->copies;
    for (k = 0; k < NS_PUFFS; k++) {
        NsPuff *q = &s_puff[k];
        if (q->age < 0) continue;
        q->p[0] += q->v[0], q->p[1] += q->v[1], q->p[2] += q->v[2];
        q->v[0] -= 0.006f;          /* the wind of a fight; the other one (z, 0.003) is of the PS2's cut scenes only (319180) */
        if (still) {
            float g = NsGround(q->p[0], q->p[2]) + 0.15f;
            if (q->p[1] < g && NsOnFloor(g)) q->p[1] = g;
        }
        if (++q->age >= NS_FRAMES * 3) q->age = -1;
    }
    for (p = 0; p < 2; p++) {
        DWORD f = NS_FIGHTER(p), foot = T(0x830BB8A8) + p * 0x240, st = G8(f + 0x37);
        for (k = 0; k < 5; k++, i++) {
            float x, y, z, g, dx, dy, dz, *o = s_stepAt[i];
            BOOL low;
            if (s_stepCool[i] > 0) s_stepCool[i]--;
            if (!G8(f + 0x20)) continue;
            if (k < 4) x = NsF(foot + k * 0x90 + 0x20), y = NsF(foot + k * 0x90 + 0x24), z = NsF(foot + k * 0x90 + 0x28);
            else x = NsF(f + 4), y = NsF(f + 8), z = NsF(f + 0xC);
            dx = x - o[0], dy = y - o[1], dz = z - o[2];
            o[0] = x, o[1] = y, o[2] = z;
            if (!still || s_stepCool[i] || dx * dx + dy * dy + dz * dz < 0.0001f || dx * dx + dy * dy + dz * dz > 4.0f) continue;
            g = NsGround(x, z);
            low = k < 4 ? y - g < 0.15f : st == 9 || st == 0xA || st == 0xB || st == 0xF;
            if (!low || !NsOnFloor(g)) continue;
            NsPuffNew(x, g + 0.15f, z, 0.001f, 0.75f, 0.75f);
            s_stepCool[i] = 3;
        }
    }
    if (G8(T(0x830CA7BF)) == 1 && NsRand() < 0.25f) {
        float x = n->brk[0] + (NsRand() - 0.5f) * 4.0f, z = n->brk[1] + (NsRand() - 0.5f) * 4.0f;
        float g = NsGround(x, z);
        if (NsOnFloor(g)) NsPuffNew(x, g + 0.15f, z, 0.015f, 1.0f, 0.75f);
    }
    if (!still) return;
    for (k = 0; k < 4; k++) {
        if (--s_gustT[k] <= 0) {
            s_gustOn[k] ^= 1;
            if (s_gustOn[k]) {
                s_gustT[k] = 0x3C, s_gustN[k] = 4;
                s_gust[k][0] = tx + NsRand() * 4.0f - 2.0f, s_gust[k][2] = tz + NsRand() * 4.0f - 2.0f;
                s_gust[k][1] = NsGround(s_gust[k][0], s_gust[k][2]) + 0.15f;
            } else s_gustT[k] = (long)(NsRand() * 120.0f) * 2;
        }
        if (s_gustOn[k] && --s_gustN[k] <= 0) {
            if (NsOnFloor(s_gust[k][1])) NsPuffNew(s_gust[k][0], s_gust[k][1], s_gust[k][2], 0.001f, 0.75f, 0.75f);
            s_gustN[k] = 4;
        }
    }
    if (--s_wispT <= 0) {
        float x = tx - ex, z = tz - ez, l = sqrtf(x * x + z * z);
        s_wispT = 8;
        if (l > 0.01f) {
            x = ex + x / l * 4.0f + 1.5f + NsRand() * 2.0f, z = ez + z / l * 4.0f + NsRand() * 4.0f - 2.0f;
            l = NsGround(x, z);
            if (NsOnFloor(l)) NsPuffNew(x, l + NsRand() * 2.0f, z, 0.001f, 4.0f, 0.3f);
        }
    }
}

/* 1.16: the low detail fighters upside down under the see-through ice, as the PS2 draws them: into the picture itself, after all
 * that is solid; the ice then goes over them. Up to 1.15 it was the mirror pass of DS (825E2F18): that one makes a picture of its
 * own for a water shader of the stage, so nothing was to be seen. The world is turned over at the height of the ice in
 * front of the camera's matrix; that turns every triangle round too, so the device's cull setting is swapped */
typedef void (*NsStateFn)(DWORD dev, DWORD value);
static DWORD s_nsCull;
static void NsCullTurned(DWORD dev, DWORD value) { ((NsStateFn)s_nsCull)(dev, value ? value ^ 4 : 0); }    /* 2 = CW, 6 = CCW */

static void NsMirror(void)
{
    typedef void (*StateFn)(DWORD o, DWORD state, DWORD value);
    typedef void (*ManFn)(DWORD player, DWORD low);
    DWORD p, k, j, i, rs = T(0x83579C28), slot = G32(rs + 0x3C) + 0x60 + 0x38, cam = T(0x82E6EE10) + 0x40, list = T(0x8357D1F8), kept[36];
    if (!MmIsAddressValid((void *)slot) || !G32(slot)) return;
    s_nsCull = G32(slot);
    memcpy(kept, (void *)list, sizeof kept);
    ((StateFn)T(0x82766248))(rs, 0x3C, 0), ((StateFn)T(0x82766248))(rs, 0x28, 1), ((StateFn)T(0x82766248))(rs, 0x30, 1);
    for (p = 0; p < 2; p++) {
        DWORD f = NS_FIGHTER(p);
        float h, v[16];
        if (!G8(f + 0x20)) continue;
        h = NsGround(NsF(f + 4), NsF(f + 0xC));
        /* 1.20: the simple models of a reflection (8234F9A8, 1) do not look at the camera but at the game's own mirror (82474960:
         * its matrix at +0x40, and the height of the surface in 830C9500). It was never filled in: small fighters stood in the air */
        for (k = 0; k < 16; k++) v[k] = NsF(T(0x8321B130) + k * 4);
        for (k = 0; k < 4; k++) v[12 + k] += 2.0f * h * v[4 + k], v[4 + k] = -v[4 + k];       /* y -> 2h - y */
        for (i = 0; i < 4; i++)
            for (j = 0; j < 4; j++) {
                float t = 0.0f;
                for (k = 0; k < 4; k++) t += v[i * 4 + k] * NsF(T(0x8321B0B0) + (k * 4 + j) * 4);
                *(volatile float *)(cam + (i * 4 + j) * 4) = t;
            }
        *(volatile float *)T(0x830C9500) = h, *(volatile float *)T(0x830C9504) = 0.05f;
        G32(slot) = (DWORD)NsCullTurned;
        ((ManFn)T(0x8234F9A8))(p, 1);
        G32(slot) = s_nsCull;
    }
    memcpy((void *)list, kept, sizeof kept);        /* see-through parts of theirs were put off to be drawn later, by then without the mirror */
    ((StateFn)T(0x82766248))(rs, 0x38, 2);
    ((VoidFn)T(0x8231DCD8))();      /* the camera's own matrices */
    ((VoidFn)T(0x8245EF00))();      /* the stage's light again */
}

static void NsFrame(DWORD self)
{
    NsStage *n = NsOf(G32(self + 0x20));
    BOOL there;
    if (!n) return;
    /* 1.13: each stage of the game asks for the fading of what blocks the view in its own frame
     * (TS 826F3870, DS 825DAA48), only in a normal fight */
    if (G32(T(0x831A64E0)) && !G32(T(0x82E76830) + 0x30)) {
        ((Fn1Ns)T(0x82549E10))(G32(T(0x831A64E0)));
        ((void (*)(DWORD, DWORD))T(0x82549A30))(G32(T(0x831A64E0)), 0);
    }
    ((VoidFn)T(0x82636ED0))();      /* 1.16: the fighters' shadow models into the shadow picture, for what NsStart named */
    if (!G8(T(0x82FCCC3F))) s_nsTime++;
    there = G8(NS_FIGHTER(0) + 0x20) || G8(NS_FIGHTER(1) + 0x20);
    /* the fighters and the floor are there for a moment: the preview of the select screen has neither */
    s_nsLive = there ? s_nsLive + 1 : 0;
    if (s_nsLive < 30) return;
    if (n->copies && !G8(T(0x82FCCC3F))) NsStorm(n);
}

static void NsDraw(DWORD self)
{
    __declspec(align(16)) float m[16];
    NsSetMatrix set = (NsSetMatrix)T(0x8254A738);
    NsDrawObj draw = (NsDrawObj)T(0x8254C9C0);
    NsStage *n = NsOf(G32(self + 0x20));
    DWORD k, c, flag = G8(T(0x830CA7BF)), t = G32(T(0x831017C4)), used[NS_FRAMES];
    float right[3], up[3], fwd[3], l;
    BOOL broken;
    float lift;
    if (!n || !G32(self + 4)) return;
    c = G32(self + 8);
    NsFlipNow(n);
    broken = n->has_break && n->pieces && flag == 2;
    lift = broken ? 0.00125f * (float)t * (float)(t + 1) : 0.0f;     /* all else goes up while the fighters fall (3184C0) */
    for (k = 0; k < c; k++) {
        if (n->pieces && k >= n->piece0 && k < n->piece0 + n->pieces) continue;
        if (n->copies && k >= n->snow0 && k < n->snow0 + NS_FRAMES * n->copies) continue;
        if (n->flipOf[k] && n->now[n->flipOf[k] - 1] != k) continue;
        if (n->blast && k >= n->blast && k < n->blast + 16) continue;
        if (n->has_break && k == n->brk_obj) {
            if (broken) continue;
        } else if (n->has_break && (broken || n->lifted)) {
            NsIdentity(m);
            m[13] = lift;
            set(n->robj + k * 0x28, m, 0);
        }
        if (n->late[k]) {                /* the ice waits for all that is solid, but comes before what is see-through on the shore and on the fighters:
             * the game empties its lists in the order 0x08, solid, 0x10, see-through (far to near), 0x20 */
            G16(n->robj + k * 0x28 + 0xC) |= 0x10;
            G32(n->robj + k * 0x28 + 0x10) = (DWORD)(n->late[k] - 100);        /* a whole number: the lowest is drawn first */
        }
        draw(n->robj + k * 0x28, 0, 0, 1.0f);
    }
    n->lifted = broken;
    if (broken) {                    /* the PS2's 0x319E18: they drop and tip over, the middle ones first */
        float mx = (NsF(NS_FIGHTER(0) + 4) + NsF(NS_FIGHTER(1) + 4)) * 0.5f, mz = (NsF(NS_FIGHTER(0) + 0xC) + NsF(NS_FIGHTER(1) + 0xC)) * 0.5f;
        float drop = -0.005f * (float)t * (float)(t + 1);
        for (k = 0; k < n->pieces && n->piece0 + k < c; k++) {
            const float *q = n->piece[k];
            float x = q[0] - mx, z = q[2] - mz, d, a, cs, sn, kx, kz;
            d = sqrtf(x * x + q[1] * q[1] + z * z) + 1.0f;
            l = sqrtf(x * x + z * z);
            if (l < 0.001f) x = 1.0f, z = 0.0f, l = 1.0f;
            kx = -z / l, kz = x / l;                 /* level axis across the way to the middle */
            a = -drop * 15.0f / d * 0.017453293f;
            cs = cosf(a), sn = sinf(a);
            NsIdentity(m);
            m[0] = cs + kx * kx * (1 - cs), m[1] = kz * sn, m[2] = kx * kz * (1 - cs);
            m[4] = -kz * sn, m[5] = cs, m[6] = kx * sn;
            m[8] = kx * kz * (1 - cs), m[9] = -kx * sn, m[10] = cs + kz * kz * (1 - cs);
            m[12] = q[0], m[13] = q[1] + drop / d, m[14] = q[2];
            set(n->robj + (n->piece0 + k) * 0x28, m, 0);
            draw(n->robj + (n->piece0 + k) * 0x28, 0, 0, 1.0f);
        }
    }
    if (n->ice && s_nsLive >= 30) NsMirror();
    if (n->snow0 + NS_FRAMES * n->copies > c || s_nsLive < 30 || (!n->copies && !n->blast)) return;
    fwd[0] = NsF(T(0x83033A74)) - NsF(T(0x830367CC)), fwd[1] = NsF(T(0x83036910)) - NsF(T(0x83031090)), fwd[2] = NsF(T(0x83031934)) - NsF(T(0x83031418));
    l = sqrtf(fwd[0] * fwd[0] + fwd[1] * fwd[1] + fwd[2] * fwd[2]);
    if (l < 0.001f) return;
    for (k = 0; k < 3; k++) fwd[k] /= l;
    l = sqrtf(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if (l < 0.001f) return;
    right[0] = fwd[2] / l, right[1] = 0.0f, right[2] = -fwd[0] / l;
    NsBlastDraw(n, c, right);
    if (!n->copies) return;
    up[0] = fwd[1] * right[2], up[1] = fwd[2] * right[0] - fwd[0] * right[2], up[2] = -fwd[1] * right[0];
    memset(used, 0, sizeof used);
    for (k = 0; k < NS_PUFFS; k++) {
        const NsPuff *q = &s_puff[k];
        DWORD f, j, r;
        float cs, sn, dx, dy, dz;
        if (q->age < 0) continue;
        f = (DWORD)q->age / 3;
        if (f >= NS_FRAMES || used[f] >= n->copies) continue;      /* the game keeps the matrix until the frame ends: an object each */
        r = n->robj + (n->snow0 + f * n->copies + used[f]++) * 0x28;
        dx = NsF(T(0x83033A74)) - q->p[0], dy = NsF(T(0x83036910)) - q->p[1], dz = NsF(T(0x83031934)) - q->p[2];
        l = sqrtf(dx * dx + dy * dy + dz * dz);
        if (l < 0.3f) continue;
        cs = cosf(q->rot) * q->scale, sn = sinf(q->rot) * q->scale;
        NsIdentity(m);
        for (j = 0; j < 3; j++) {
            m[j] = cs * right[j] + 0.6f * sn * up[j];
            m[4 + j] = -sn * right[j] + 0.6f * cs * up[j];
            m[8 + j] = fwd[j] * q->scale;
        }
        m[12] = q->p[0] + dx / l * 0.2f, m[13] = q->p[1] + dy / l * 0.2f, m[14] = q->p[2] + dz / l * 0.2f;
        set(r, m, 0);
        draw(r, 0, 0, q->alpha);
    }
}

/* ---- the game's tables */
static void NsLight(DWORD rec, const float *v)     /* v NULL: even white, the light is in the stage's colours */
{
    DWORD k, w;
    for (k = 0; k < 6; k++) *(float *)(rec + k * 4) = v ? v[k % 3] : 1.0f;
    for (k = 0; k < 4; k++) {
        DWORD l = rec + 24 + k * 52;
        G32(l) = v && k < 2;
        for (w = 0; w < 3; w++) *(float *)(l + 4 + w * 4) = v && k < 2 ? v[3 + k * 5 + w] : 0.0f;
        G32(l + 16) = v && k < 2 ? (DWORD)(long)v[6 + k * 5] : 0;
        G32(l + 20) = v && k < 2 ? (DWORD)(long)v[7 + k * 5] : 0;
    }
}

#pragma optimize("s", on)   /* small: runs once, when the game starts */
static void NsInstall(void)
{
    DWORD vt = T(0x8229EF50), start, base, k, i, w = 0, tab = T(0x82C2A6F8), row, rows = T(0x82C3A638);
    BOOL falls = FALSE;
    if (s_nsOn || s_nsBad || !s_nsN) return;
    start = G32(vt + 0x0C);
    /* 8231DCD8: its fifth word, Photo Mode has put its own code over the first four by now (1.16 stopped here) */
    if (vt == (DWORD)s_scratch || G32(vt) != T(0x8257FCD0) || !CodeIs(0x82665018, 0x7D8802A6) || G32(start + 0x10) >> 16 != 0x3D60 ||
        G32(start + 0x18) >> 16 != 0x3BAB || !CodeIs(0x8254A738, 0x7D8802A6) || !CodeIs(0x8254C9C0, 0x7D8802A6) ||
        !CodeIs(0x82555860, 0x7D8802A6) || !CodeIs(0x824F8F48, 0x3D6082C4) || !CodeIs(0x824F9000, 0x3D6082C4) ||
        !CodeIs(0x8234F9A8, 0x7D8802A6) || !CodeIs(0x82636ED0, 0x7D8802A6) || !CodeIs(0x8254D740, 0x7D8802A6) ||
        !CodeIs(0x8276A6F0, 0x7D8802A6) || !CodeIs(0x8231DCD8 + 16, 0x9421FF40) || !CodeIs(0x82766248, 0x89630040) || s_t_missing) {
        s_nsBad = TRUE;
        Log("new stages: the game's code differs, they are not set up");
        return;
    }
    if (!G32(tab + 0x12 * 8) || G32(G32(tab + 0x12 * 8)) != vt) return;      /* the game has not made its stage objects yet */
    for (k = 0; k < 90; k++) s_nsVt[k] = G32(vt + k * 4);
    s_nsVt[0x0C / 4] = (DWORD)NsStart, s_nsVt[0x18 / 4] = (DWORD)NsFrame, s_nsVt[0x1C / 4] = (DWORD)NsDraw;
    s_nsVt[0x3C / 4] = (DWORD)NsCollision, s_nsVt[0x70 / 4] = (DWORD)NsBreak, s_nsVt[0x120 / 4] = (DWORD)NsStepSound;
    s_nsVt[0x50 / 4] = (DWORD)NsEdgeKind, s_nsVt[0xBC / 4] = (DWORD)NsEdgeOver;
    s_nsVt[0xC0 / 4] = (DWORD)NsEdgeWall;
    s_nsVt[0xC4 / 4] = (DWORD)NsAskC4;
    s_nsVt[0xC8 / 4] = (DWORD)NsAskC8;
    s_nsVt[0xD0 / 4] = (DWORD)NsAskD0;
    s_nsVt[0xCC / 4] = (DWORD)NsAskCC;
    s_nsVt[0xDC / 4] = (DWORD)NsAskDC;
    s_nsVt[0xE8 / 4] = (DWORD)NsAskE8;
    s_nsVt[0xFC / 4] = (DWORD)NsAskFC;
    base = AddiPair(G32(start + 0x10), G32(start + 0x18));
    for (row = rows; G8(row) != 0xFF && w < 60; row += 12, w += 3)
        for (k = 0; k < 3; k++) s_nsFall[w + k] = G32(row + k * 4);
    for (i = 0; i < s_nsN; i++) {
        NsStage *n = &s_ns[i];
        DWORD id = NS_IDS[i], b;
        n->robj = (DWORD)MemAlloc(NS_ROBJ * 0x28);
        if (!n->robj) { s_nsBad = TRUE; return; }
        for (k = 0; k < NS_ROBJ; k++) {
            memcpy((void *)(n->robj + k * 0x28), (void *)base, 0x28);
            G16(n->robj + k * 0x28 + 0x1E) = (WORD)k;
        }
        for (k = 0; k < 2; k++) {
            DWORD o = (DWORD)n->obj[k];
            memcpy((void *)o, (void *)G32(tab + 0x12 * 8 + k * 4), 0x30);
            G32(o) = (DWORD)s_nsVt;
            G32(o + 4) = 0, G32(o + 8) = 0, G32(o + 0x20) = id, G32(o + 0x24) = k;
            G32(tab + id * 8 + k * 4) = o;
        }
        for (k = 0; k < 2; k++) {
            G16(G_STAGE_FILES + id * 4 + k * 2) = n->files[k];
            if (id < NUM_STAGE_IDS) s_disc_files[id][k] = n->files[k];      /* what the older code puts back */
        }
        if (n->has_fog) memcpy((void *)(T(0x82C43E68) + id * 40), n->fog, 40);
        NsLight(T(0x82C44660) + id * 0xE8, n->has_lamp ? n->light[1] : NULL);
        if (n->has_light) NsLight(T(0x82C47498) + id * 0xE8, n->light[0]);
        /* the light that throws the shadows (82E76890): empty for these numbers. Steep as in the game's own stages, from where the fighters' light comes */
        G32(T(0x82E76890) + id * 0x30 + 0x20) = 0x4800;
        G32(T(0x82E76890) + id * 0x30 + 0x24) = n->has_light ? (DWORD)(long)n->light[0][7] & 0xFFFF : 0;
        *(float *)(T(0x82E76890) + id * 0x30 + 0x10) = 0.45f;
        *(float *)(T(0x82E76890) + id * 0x30 + 0x28) = 13.0f;
        if (n->wind != 0xFF) G32(T(0x82C26ED0) + id * 4) = G32(T(0x82C26ED0) + n->wind * 4);
        for (b = 0; b < s_nsN; b++)
            if (n->below[0] && b != i && !_stricmp(n->below, s_ns[b].name)) {
                for (k = 0; k < 20; k++) s_nsRec[i][k] = k % 5 < 3 ? *(DWORD *)&n->fall[k % 5] : k % 5 == 3 ? 0x00000100 : 0;
                for (k = 0; k < 2; k++) {
                    s_nsFall[w++] = (k ? NS_IDS[b] : id) << 24 | k << 16;
                    s_nsFall[w++] = (DWORD)s_nsRec[i];
                    s_nsFall[w++] = 0;     /* how far under the floor the fall begins: 0 in every shipped stage (-3 never began) */
                }
                G8(T(0x82C59D9C) + id) = NS_IDS[b];
                G8(T(0x82C59D9C) + NS_IDS[b]) = 0xFE;
                falls = TRUE;
            }
    }
    if (falls && CodeIs(0x824F9CE0, 0x7D8802A6) && CodeIs(0x824F9CE8, 0xDBE1FF60) && CodeIs(0x824F9CEC, 0x9421FEE0) && CodeIs(0x824FA808, 0x7D8802A6))
        InstallHook(T(0x824F9CE0), (DWORD)Hook_EdgeTouch, (DWORD)Tramp_EdgeTouch);
    if (falls && CodeIs(0x825033B0, 0x7D8802A6) && CodeIs(0x825033B8, 0x3981FF88) && CodeIs(0x825033C0, 0x9421FEA0) && CodeIs(0x82503928, 0x7EFD51AE))
        InstallHook(T(0x825033B0), (DWORD)Hook_ThrowWall, (DWORD)Tramp_ThrowWall);
    if (falls && CodeIs(0x8272FC68, 0x7D8802A6) && CodeIs(0x8272FC70, 0x9421FF70) && CodeIs(0x82566430, 0x7D8802A6) && CodeIs(0x82566438, 0x9421FF60) &&
        CodeIs(0x823E1B30, 0x3D60830B)) {
        InstallHook(T(0x8272FC68), (DWORD)Hook_Reset, (DWORD)Tramp_Reset);
        InstallHook(T(0x82566430), (DWORD)Hook_StageTurn, (DWORD)Tramp_StageTurn);
    }
    if (falls) {
        DWORD a = (DWORD)s_nsFall, ha = (a + 0x8000) >> 16;
        s_nsFall[w] = 0xFF000000;
        __dcbst(0, s_nsFall);
        WriteCode(T(0x824F8F48), 0x3D600000 | ha), WriteCode(T(0x824F8F4C), 0x396B0000 | (a & 0xFFFF));
        WriteCode(T(0x824F9000), 0x3D600000 | ha), WriteCode(T(0x824F9004), 0x396B0000 | (a & 0xFFFF));
    }
    for (i = 0; i < s_nsN && s_ns[i].ring == 0.0f; i++) ;
    if (i < s_nsN) NsRingInstall();
    __sync();
    s_nsOn = TRUE;
}

/* ---- name and picture: the select screen's sprite slot 8 gets two more pictures a card */
#define NS_SLOT_HANDLES (T(0x82C6DBA8) + 8 * 4)
#define NS_SLOT_RECTS   (T(0x82C77D08) + 8 * 4)
static void NsCardRects(void)        /* at start-up: longer tables, RANDOM's picture until the cards are in */
{
    const short *r = (const short *)G32(NS_SLOT_RECTS);
    DWORD h = G32(NS_SLOT_HANDLES), k;
    if (!MmIsAddressValid((void *)r) || !MmIsAddressValid((void *)h) || G16(T(0x82C791B8) + 8 * 8) != NS_SPRITES || r[24 * 6 + 2] != 160 || r[25 * 6 + 2] != 393) return;
    if (!s_nsRecs && (s_nsRecs = (DWORD (*)[10])MemAlloc(3 * NS_CARDS * sizeof *s_nsRecs)) == NULL) return;
    memcpy(s_nsRects, r, NS_RECTS * 12);
    memcpy(s_nsHandles, (void *)h, NS_SPRITES * 8);
    for (k = 0; k < NS_CARDS; k++) {
        memcpy(s_nsRects + (NS_RECTS + 2 * k) * 6, r + 24 * 6, 12);
        memcpy(s_nsRects + (NS_RECTS + 2 * k + 1) * 6, r + 36 * 6, 12);
    }
    G32(NS_SLOT_HANDLES) = (DWORD)s_nsHandles;
    G32(NS_SLOT_RECTS) = (DWORD)s_nsRects;
    s_nsCardsOn = TRUE;
}

static void NsCards(void)            /* game thread, the stage select is open: its pictures are loaded */
{
    const DWORD *tex = (const DWORD *)s_nsHandles[2], *pal = (const DWORD *)s_nsHandles[3];   /* the names: 512 wide */
    DWORD i, k, x, y;
    if (!s_nsCardsOn || s_nsCardsUp || !tex || !pal || !MmIsAddressValid((void *)tex) || !MmIsAddressValid((void *)pal)) return;
    s_nsCardsUp = TRUE;
    for (i = 0; i < s_nsCardN; i++) {
        const BYTE *c = s_nsCard[i].data;
        BYTE *mem;
        DWORD phys;
        if (!c) continue;
        mem = (BYTE *)XPhysicalAlloc(0x20000, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE);
        if (!mem) return;
        c += 4;
        for (y = 0; y < 128; y++)
            for (x = 0; x < 512; x++) mem[TiledOff8(x, y, 512)] = c[y * 512 + x];
        for (k = 0; k < 2; k++)           /* the game's palettes are tiled too: 256 x 1, 4 bytes a texel */
            for (x = 0; x < 256; x++)
                memcpy(mem + 0x10000 + k * 0x8000 + ((x >> 5) << 12) + ((x >> 3 & 3) << 6) + ((x & 4) << 3) + ((x & 3) << 2), c + 0x10000 + k * 0x400 + x * 4, 4);
        __sync();
        phys = MmGetPhysicalAddress(mem);
        for (k = 0; k < 10; k++) s_nsRecs[i * 3][k] = tex[k], s_nsRecs[i * 3 + 1][k] = s_nsRecs[i * 3 + 2][k] = pal[k];
        s_nsRecs[i * 3][5] = (phys & 0xFFFFF000) | (tex[5] & 0xFFF);
        s_nsRecs[i * 3][6] = 511 | 127 << 13;
        for (k = 0; k < 2; k++) {
            short *r = s_nsRects + (NS_RECTS + 2 * i + k) * 6;
            s_nsRecs[i * 3 + 1 + k][5] = ((phys + 0x10000 + k * 0x8000) & 0xFFFFF000) | (pal[5] & 0xFFF);
            s_nsHandles[(NS_SPRITES + 2 * i + k) * 2] = (DWORD)s_nsRecs[i * 3];
            s_nsHandles[(NS_SPRITES + 2 * i + k) * 2 + 1] = (DWORD)s_nsRecs[i * 3 + 1 + k];
            r[0] = 0, r[1] = k ? 96 : 0, r[2] = k ? 393 : 160, r[3] = k ? 128 : 96;
            *(DWORD *)(r + 4) = 8 << 16 | (NS_SPRITES + 2 * i + k);
        }
        MemFree(s_nsCard[i].data), s_nsCard[i].data = NULL;
    }
}

/* a pick or a preview; everything is in place before the game asks for the stage */
static void NsReady(void)
{
    if (s_nsN) NsInstall();
    if (s_nsCardN) NsCards();
}
#pragma optimize("", on)
