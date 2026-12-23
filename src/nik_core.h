/* 1.1: Nikki of Zack's Shop for the MODS page, out of the game's avt_nik.tdp (avt.afs): "AVATAR", +0x18 its
 * sections, +0x30 where they are: [2] motions, [5] an ordinary model package (XPR2) of 20 objects on 20 nodes
 * whose rest pose has no turned node. Motions: +0x1C 20 offsets of {frames, 192, frames * 48 floats}: where the
 * hips are, then Rz Ry Rx of nodes 0 - 14 against their parents, 60 a second. Skinned parts name their (up to 4)
 * nodes in MdlInfo. Drawn by view_core.h. */
#define NK_NODES 20
#define NK_TOP 1.72f    /* the height that is seen: room for a raised hand */
#define NK_CLIPS 13      /* 0: she waits; the others begin and end like it (13 - 19 are two frames long) */
#define NK_W 540         /* the shop's window */
#define NK_H 360
#define NK_PW 352        /* her own picture, in its middle */
#define NK_RW 592        /* the room's picture (nik_room.h): wider than the window, for the camera */
#define NK_EDGE ((NK_RW - NK_W) / 2)
#define NK_WALL 221      /* the row where the floor meets the far wall */
#define NK_ROWS 2        /* rows of the floor that are moved together */
#define NK_STRIPS (1 + (NK_H - NK_WALL + NK_ROWS - 1) / NK_ROWS)
#define NK_FOCAL (272.0f / 0.320330f * 4 / 3)   /* tan(0.31), and as large as the shop shows it on a wide screen (measured) */
#define NK_YAW 0.04f     /* how far the camera goes to each side (the shop: 0.25, with its whole room drawn) */
/* what she does, as the shop numbers it (824F0810): motion n is clip n - 1 */
enum { NK_WAIT = 1, NK_LOOK = 3, NK_THANKS, NK_WHAT, NK_HELLO, NK_DRAWN, NK_SURE, NK_BYE, NK_ENTER, NK_SOLD, NK_CANNOT };
typedef struct {
    Mv *m;
    BYTE *mot;           /* the motions' section */
    DWORD motN;
    MvVert *rest;        /* the vertices as the file has them, all buffers' after each other */
    float at[NK_NODES][3], bind[NK_NODES][3];   /* against the parent, and in all */
    short par[NK_NODES];
    float last[48], from[48];
    DWORD act, next, asked;   /* what she does and what follows (NK_*), the last wish that was heard */
    DWORD seed, quiet;   /* frames until she does something by herself */
    float time, fade;    /* in the motion, seconds; how much of `from` is left */
    BOOL posed;          /* `last` is a pose: before that there is nothing to fade from */
} Nikki;

static void NkFree(Nikki *k)
{
    if (!k) return;
    MvFree(k->m);
    CoreFree(k->mot), CoreFree(k->rest);
    CoreFree(k);
}

static const BYTE *NkClip(const Nikki *k, DWORD c, DWORD *frames)
{
    DWORD o = NGetB(k->mot + 0x1C + 4 * c), n;
    if (o > k->motN - 8) return NULL;
    n = NGetB(k->mot + o);
    if (!n || n > 2000 || NGetB(k->mot + o + 4) != 192 || n * 192 > k->motN - o - 8) return NULL;
    *frames = n;
    return k->mot + o + 8;
}

/* her nodes: the rest pose, from the package's "Hie" */
static BOOL NkNodes(Nikki *k, Src *s)
{
    MvHead h;
    BYTE top[16];
    DWORD i, j, res, hie = 0;
    BOOL ok = FALSE;
    if (!SrcRead(s, 0, top, 16) || (h.n = 0xC + NGetB(top + 4)) > 0x100000 || (h.b = (BYTE *)CoreAlloc(h.n)) == NULL) return FALSE;
    res = NGetB(top + 12);
    if (!SrcRead(s, 0, (void *)h.b, h.n) || res > 200 || 0x10 + res * 16 > h.n) goto end;
    for (i = 0; i < res; i++) {
        DWORD r = 0xC + NGetB(h.b + 0x14 + i * 16);
        if (r < h.n - 0x2C && !memcmp(h.b + r, "Hie", 4)) hie = r;
    }
    if (!hie || MvCount(&h, hie) != NK_NODES) goto end;
    for (i = 0; i < NK_NODES; i++) {
        DWORD c = MvChild(&h, hie, i);
        if (!c || c + 0x50 > h.n) goto end;
        k->par[i] = (short)((DWORD)h.b[c + 0x42] << 8 | h.b[c + 0x43]);
        if (i ? k->par[i] < 0 || k->par[i] >= NK_NODES : k->par[i] >= 0) goto end;
        for (j = 0; j < 3; j++) k->at[i][j] = MvF32(h.b + c + 0x30 + 4 * j);
    }
    for (i = 0; i < NK_NODES; i++)
        for (j = 0; j < 3; j++) {
            int n = (int)i, guard = 0;
            for (k->bind[i][j] = 0; n >= 0 && guard++ < NK_NODES; n = k->par[n]) k->bind[i][j] += k->at[n][j];
        }
    ok = TRUE;
end:
    CoreFree((void *)h.b);
    return ok;
}

static Nikki *NkLoad(void)
{
    Src s, none;
    Nikki *k = NULL;
    BYTE head[0x50];
    DWORD i, n = 0, model;
    MvVert *v;
    memset(&none, 0, sizeof none);
    if (!SrcGame("avt_nik.tdp", &s)) return NULL;
    if (!SrcRead(&s, 0, head, sizeof head) || memcmp(head, "AVATAR", 6) || NGetB(head + 0x18) < 6) goto fail;
    if ((k = (Nikki *)CoreAlloc(sizeof *k)) == NULL) goto fail;
    memset(k, 0, sizeof *k);
    i = NGetB(head + 0x38), k->motN = NGetB(head + 0x3C) - i, model = NGetB(head + 0x44);
    if (k->motN < 0x100 || k->motN > 0x100000 || model >= s.size) goto fail;
    k->mot = (BYTE *)CoreAlloc(k->motN), k->m = (Mv *)CoreAlloc(sizeof(Mv));
    if (!k->mot || !k->m) goto fail;
    memset(k->m, 0, sizeof(Mv));
    if (!SrcRead(&s, i, k->mot, k->motN)) goto fail;
    s.at += model, s.size -= model;
    k->m->skin = TRUE;
    if (!NkNodes(k, &s) || !MvAdd(k->m, 0, &s, &none)) goto fail;
    for (i = 0; i < k->m->part[0].nbuf; i++) n += k->m->part[0].buf[i].v ? k->m->part[0].buf[i].nv : 0;
    if (!n || (k->rest = v = (MvVert *)CoreAlloc(n * sizeof(MvVert))) == NULL) goto fail;
    for (i = 0; i < k->m->part[0].nbuf; i++) {
        const MvBuf *b = &k->m->part[0].buf[i];
        if (b->v) memcpy(v, b->v, b->nv * sizeof(MvVert)), v += b->nv;
    }
    k->m->lo[0] = -0.5f, k->m->hi[0] = 0.5f, k->m->lo[1] = -0.06f, k->m->hi[1] = NK_TOP;
    k->seed = GetTickCount(), k->quiet = 300, k->act = NK_WAIT;
    SrcClose(&s);
    return k;
fail:
    SrcClose(&s);
    NkFree(k);
    return NULL;
}

/* 1.3: Zack's room around her is one picture (nik_room.h, made by tools/test_modcore room out of hos_zak.tdp with the
 * shop's camera: 824C9330 with its steps at 82C3E900, 824C9880, 8231B678). The camera looks at (0, 0.8, 0) from 6.8 m
 * away and 0x182 / 65536 of a turn above, 0.62 wide in a picture of 544 pixels (821B5920), of which 824ED068 shows
 * 540 x 360; it sways in 1120 frames. She stands at 0, 0, 0. 1.2 drew the room (100000 points) from 41 places with
 * the processor: slow to come, and it jumped. The one picture is moved by the graphics chip: the wall by what is
 * 7.5 m behind her, each piece of the floor by its own distance, nothing at her feet */
static void NkCamera(Mv *m) { m->cam = TRUE, m->camY = 0.8f, m->camPitch = 0x182 * 6.2831853f / 65536, m->camFocal = NK_FOCAL; }
/* the camera's turn `frames` after the page came */
static float NkSway(DWORD frames)
{
    DWORD s = frames % 1120;
    s = s < 250 ? s : s < 310 ? 250 : s < 810 ? s - 60 : s < 870 ? 750 : s - 120;
    return NK_YAW * (float)sin(s * 0.0062831853f);
}
/* strip n of the room (0: the wall): its rows, and how far it is moved to the right */
static float NkStrip(DWORD n, float yaw, DWORD *y0, DWORD *y1)
{
    float down, z = -7.5f;
    *y0 = n ? NK_WALL + (n - 1) * NK_ROWS : 0, *y1 = n ? *y0 + NK_ROWS : NK_WALL;
    if (*y1 > NK_H) *y1 = NK_H;
    if (n) {
        down = ((*y0 + *y1) * 0.5f - NK_H * 0.5f) / NK_FOCAL + 0.0370f;
        z = 6.795f - 1.0517f / down;
        if (z < -7.5f) z = -7.5f;
    }
    return -z / (6.8f - z) * NK_FOCAL * yaw;
}

/* her picture: NK_PW * NK_H pixels, clear around her (tmp as MvSmooth's) */
static BOOL NkDraw(Nikki *k, DWORD *out, DWORD *tmp, float yaw, DWORD times)
{
    DWORD i;
    NkCamera(k->m);
    if (!MvSmooth(k->m, out, tmp, NK_PW, NK_H, yaw, 6.8f, 0.5f, 0, times)) return FALSE;
    if (times > 1)
        for (i = 0; i < NK_PW * NK_H; i++) {   /* the edges are her colour and a part of nothing */
            DWORD p = out[i], a = p >> 24, r, g, b;
            if (!a || a == 255) continue;
            r = (p >> 16 & 255) * 255 / a, g = (p >> 8 & 255) * 255 / a, b = (p & 255) * 255 / a;
            out[i] = a << 24 | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
        }
    return TRUE;
}

/* the page's wish (any thread): do `act`, then `next` (0: wait) */
static volatile DWORD s_nkAsk;
static void NkAsk(DWORD act, DWORD next) { s_nkAsk = ((s_nkAsk & 0xFFFF0000) + 0x10000) | next << 8 | act; }
static void NkAct(Nikki *k, DWORD act, DWORD next)
{
    k->act = act, k->next = next;
    k->time = 0, k->fade = 1;
    memcpy(k->from, k->last, sizeof k->from);
}

/* her pose dt seconds on. As in the shop (824F0810, 824F07B0): a wish is followed if it matters more than what she
 * is doing (821B58C8); when that ends comes what follows it, or she waits, and now and then looks around */
static void NkPose(Nikki *k, float dt)
{
    static const BYTE rank[NK_CLIPS + 1] = {0, 0, 8, 0x10, 0x80, 0x20, 0x20, 0x20, 0x70, 0xA0, 0x10, 0x80, 0x80, 0};
    const BYTE *c;
    float v[48], w[NK_NODES][16];
    DWORD n = 0, f, i, j, b, ask = s_nkAsk;
    const MvVert *r = k->rest;
    if (ask != k->asked) {
        k->asked = ask;
        if ((ask & 255) < NK_CLIPS && (ask >> 8 & 255) < NK_CLIPS && rank[ask & 255] > rank[k->act]) NkAct(k, ask & 255, ask >> 8 & 255);
    }
    i = (DWORD)(dt * 60 + 0.5f);
    if (k->quiet > i) k->quiet -= i;
    else {
        k->seed = k->seed * 1103515245 + 12345;
        k->quiet = 300 + (k->seed >> 16 & 0x7FFF) % 3300;
        if (rank[NK_LOOK] > rank[k->act]) NkAct(k, NK_LOOK, 0);
    }
    if ((c = NkClip(k, k->act - 1, &n)) == NULL && (c = NkClip(k, (k->act = NK_WAIT) - 1, &n)) == NULL) return;
    k->time += dt;
    f = (DWORD)(k->time * 60);
    if (f >= n - 1) {
        NkAct(k, k->next ? k->next : NK_WAIT, 0);
        f = 0;
        if ((c = NkClip(k, k->act - 1, &n)) == NULL) return;
    }
    {
        float x = k->time * 60 - f;
        if (!k->posed) k->fade = 0, k->posed = TRUE;
        for (i = 0; i < 48; i++) {
            float a = MvF32(c + f * 192 + i * 4), e = f + 1 < n ? MvF32(c + f * 192 + 192 + i * 4) : a;
            if (!MvOk(a) || !MvOk(e)) a = e = 0;
            if (e - a < 1 && a - e < 1) a += (e - a) * x;   /* (an angle that went round is not mixed) */
            if (k->fade > 0 && a - k->from[i] < 1.5f && k->from[i] - a < 1.5f) a += (k->from[i] - a) * k->fade;
            v[i] = a;
        }
        k->fade -= dt * 5;
        memcpy(k->last, v, sizeof v);
    }
    for (i = 0; i < NK_NODES; i++) {
        float *q = w[i];
        const float *a = v + 3 + 3 * i;
        memset(q, 0, 64);
        q[0] = q[5] = q[10] = q[15] = 1;
        if (i < 15) {
            float sx = (float)sin(a[0]), cx = (float)cos(a[0]), sy = (float)sin(a[1]), cy = (float)cos(a[1]), sz = (float)sin(a[2]), cz = (float)cos(a[2]);
            q[0] = cy * cz, q[1] = cy * sz, q[2] = -sy;
            q[4] = sx * sy * cz - cx * sz, q[5] = sx * sy * sz + cx * cz, q[6] = sx * cy;
            q[8] = cx * sy * cz + sx * sz, q[9] = cx * sy * sz - sx * cz, q[10] = cx * cy;
        }
        for (j = 0; j < 3; j++) q[12 + j] = i ? k->at[i][j] : v[j];
        if (i && k->par[i] < (short)i) MvMul(q, w[k->par[i]], q);
    }
    for (b = 0; b < k->m->part[0].nbuf; b++) {
        MvBuf *u = &k->m->part[0].buf[b];
        if (!u->v) continue;
        for (i = 0; i < u->nv; i++, r++) {
            float p[3] = {0, 0, 0}, o[3] = {0, 0, 0}, len;
            DWORD g, all = u->wt ? 4 : 1;
            for (g = 0; g < all; g++) {
                float t = u->wt ? u->wt[i * 4 + g] : 1, x, y, z;
                DWORD d = u->bone[g] < NK_NODES ? u->bone[g] : 0;
                const float *q = w[d];
                if (t <= 0) continue;
                x = r->p[0] - k->bind[d][0], y = r->p[1] - k->bind[d][1], z = r->p[2] - k->bind[d][2];
                for (j = 0; j < 3; j++) p[j] += t * (x * q[j] + y * q[4 + j] + z * q[8 + j] + q[12 + j]), o[j] += t * (r->n[0] * q[j] + r->n[1] * q[4 + j] + r->n[2] * q[8 + j]);
            }
            for (j = 0; j < 3; j++) u->v[i].p[j] = p[j];
            len = (float)sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
            if (len > 0.01f) for (j = 0; j < 3; j++) u->v[i].n[j] = (short)(o[j] * (MV_N - 1) / len);
        }
    }
}
