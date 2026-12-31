/* Zack's blue fire (doa4mods). Included by doa4mods.c.
 *
 * Zack's fourth costume of DOA2 Ultimate (his third one of DOA2 Hard*Core) burns with blue fire while he
 * taunts. DOA4 still reads that record of a costume (type 12: it checks it and prepares 16 flames), but its
 * list of what to draw every frame (82337DE8) has nothing for it. The plugin fills that entry. The flames move
 * as in DOA2 Ultimate and are drawn with the same call that DOA4 uses for the glow of his alien costume, which
 * is the entry of type 9 in the same list. */

typedef struct { float m[4][4]; } FireMtx;
typedef struct { BYTE on, pad[3]; float frame, alpha, size; float pos[4], vel[4]; } Flame;       /* 0x30 bytes */
typedef struct {                /* the game's note about the record, from +4 on */
    BYTE on, next; BYTE pad[2];
    float step, wait, every, rise, grow, fade, drag, unused, follow, last[3], pad2;
    BYTE *rec;
    Flame *flames;
    WORD *frames;
    DWORD player, side;
} FireNote;
typedef void (*DrawPieceFn)(DWORD model, DWORD piece, FireMtx at, float alpha, DWORD colour, DWORD pass);

static void FireTurn(const float *v, const FireMtx *m, float *out, BOOL move)
{
    int i;
    for (i = 0; i < 3; i++) out[i] = v[0] * m->m[0][i] + v[1] * m->m[1][i] + v[2] * m->m[2][i] + (move ? m->m[3][i] : 0);
}

/* flames stay out of the head and the body: a capsule along one axis of the joint {axis, x, y, radius, from, to} */
static void FireKeepOut(float *pos, const float *c, const FireMtx *m)
{
    static const BYTE AXES[3][3] = {{0, 2, 1}, {1, 0, 2}, {2, 0, 1}};
    const BYTE *a = AXES[(DWORD)c[0] < 3 ? (DWORD)c[0] : 0];
    float d[3], p[3], x, y, z = 0, far2, push;
    int i;
    for (i = 0; i < 3; i++) d[i] = pos[i] - m->m[3][i];
    for (i = 0; i < 3; i++) p[i] = d[0] * m->m[i][0] + d[1] * m->m[i][1] + d[2] * m->m[i][2];
    x = p[a[1]] - c[1], y = p[a[2]] - c[2];
    if (p[a[0]] > c[5]) z = p[a[0]] - c[5];
    else if (p[a[0]] < c[4]) z = p[a[0]] - c[4];
    far2 = sqrtf(x * x + y * y + z * z);
    if (far2 >= c[3]) return;
    push = far2 != 0 ? (c[3] - far2) / far2 : 1.0f;
    p[a[0]] += z * push, p[a[1]] += x * push, p[a[2]] += y * push;
    FireTurn(p, m, pos, TRUE);
}

/* Is this side's fighter in a taunt? Lists 26 and 27 of the fighter's moves are the taunt commands. A command is read backwards:
 * its number, then what belongs to it; 34 comes last and holds the move. */
static BOOL Taunting(DWORD side)
{
    static const BYTE ARGS[48] = {1, 1, 2, 2, 2, 2, 1, 2, 2, 1, 1, 1, 1, 2, 2, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 0, 0, 0, 0, 0, 2, 0,
                                  1, 0, 2, 0, 0, 0, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0};                             /* bytes after each */
    DWORD s = T(0x83033B40) + side * 0x9C, lists = G32(T(0x830AD874) + G8(s + 0x98) * 0x84), move = G16(s + 0x32), l, i, k;
    if (!move || !lists || !MmIsAddressValid((void *)lists)) return FALSE;
    for (l = 26; l < 28; l++) {
        const DWORD *q = (const DWORD *)G32(lists + l * 4);
        if (!q || !MmIsAddressValid((void *)q)) return FALSE;
        for (i = 0; i < 32 && q[i] && MmIsAddressValid((void *)q[i]); i++) {
            const BYTE *c = (const BYTE *)q[i];
            for (k = 0; k < 32 && *c != 34 && *c < 48; k++) c -= 1 + ARGS[*c];
            if (*c == 34 && (DWORD)(c[-1] << 8 | c[-2]) == move) return TRUE;
        }
    }
    return FALSE;
}

/* What the fighters with effects do, for the log ("trace = 1"): the first moves and every change of an effect */
typedef struct { BYTE slot, chr, kind, what; WORD move, frame; } FireLine;         /* what: 0 a move, 1 a taunt, 2 effects off, 3 on */
static volatile FireLine s_fireLine[96];
static volatile DWORD s_fireLines;
static DWORD s_fireSaid;
typedef struct { DWORD stamp; WORD move, count; short frame; } FireMove;           /* the move of each fighter, frames since it began */
static FireMove s_fireMove[4];

static void FireNoteLine(DWORD slot, DWORD kind, DWORD what, const FireMove *t)
{
    volatile FireLine *l = &s_fireLine[s_fireLines];
    if (s_fireLines >= 96 || !what && s_fireLines >= 48) return;
    l->slot = (BYTE)slot, l->chr = G8(T(0x8302BB36) + slot * 8), l->kind = (BYTE)kind, l->what = (BYTE)what, l->move = t->move, l->frame = t->count;
    __lwsync();
    s_fireLines++;
}

static void FireReport(void)            /* the plugin's thread */
{
    static const char *const WHAT[4] = {"move", "taunt", "effects off, move", "effects on, move"};
    for (; s_fireSaid < s_fireLines; s_fireSaid++) {
        volatile FireLine *l = &s_fireLine[s_fireSaid];
        if (s_opt_trace) Log("taunt effects: fighter %u (character %u) %s %u, kind %u, frame %u", l->slot, l->chr, WHAT[l->what & 3], l->move, l->kind, l->frame);
    }
}

/* An effect for attacks (1.32, the record's halfword 2E is 1): on from the start of a strike until its last frame that can hit, and
 * during a whole throw. Section 20 of the moves has the frames: first hit, how many, or a throw's length. */
static BOOL Attacking(DWORD s, const FireMove *t)
{
    DWORD k = G8(s + 0x37), list = G32(T(0x830AD870) + G8(s + 0x98) * 0x84 + 0x50), q = list + t->move * 16;
    if (!t->move || t->move >= 1024 || !list || !MmIsAddressValid((void *)q)) return FALSE;
    if (k == 2 || k == 3 || k == 16) return t->count <= G16(q) + G16(q + 2) + 2u;
    return (k == 4 || k == 6) && t->count <= G16(q);
}

/* The state of an effect: 0 off, 1 on, 3 on with the second picture. Taunt effects: for Zack it is the game's own, untouched. The game
 * has none for the others, so theirs follows his: each taunt turns it on or off, a little after it began as in his scripts, and when a
 * fight is decided the loser's goes out (8240B3B0). A hit turns it off, by the game's own test for the Spartan's camouflage (8240BA6C).
 * Kept in the last of the 12 bytes the game has for a fighter, which it does not use and clears for a new start: 1 on, 2 this taunt
 * is done. The 10 frames are counted here too, not only read from the move's script (1.32). */
static DWORD FireState(const FireNote *n)
{
    DWORD slot = (n->player - T(0x8321FB80)) / 0x38760, side, s, k, hits, m, was;
    BYTE *keep;
    BOOL early, zack, attack = G16(n->rec + 0x2E) == 1;
    FireMove *t;
    short frame;
    if (slot >= 4) return 0;
    zack = G8(T(0x8302BB36) + slot * 8) == 0;
    if (zack && !attack) return *(const BYTE *)(n->player + 0x38748);
    keep = (BYTE *)(T(0x8302F040) + slot * 12 + 11), t = &s_fireMove[slot];
    for (side = 0; side < 2; side++) {
        s = T(0x83033B40) + side * 0x9C;
        if (G8(s + 0x21) != slot) continue;
        k = G8(s + 0x37), hits = T(0x83101918) + side * 0x250, m = G8(T(0x82FCC952)), was = *keep & 1;
        frame = (short)G16(T(0x830BB1C4) + side * 2);
        if (G16(s + 0x32) != t->move || frame < t->frame) {
            t->move = G16(s + 0x32), t->count = 0, *keep &= 1;
            if (t->move) FireNoteLine(slot, k, !zack && Taunting(side), t);
        }
        t->frame = frame;
        if (t->stamp != G32(n->player + 0x3871C)) {
            t->stamp = G32(n->player + 0x3871C);
            if (!G32(n->player + 0x38738) && t->count < 0xFFFF) t->count++;
        }
        if (attack) return Attacking(s, t);
        early = frame < 10 && t->count < 10;
        if (early || !Taunting(side)) *keep &= 1;
        else if (!(*keep & 2)) *keep ^= 3;
        if ((k == 8 || k == 9) && G8(hits + 0x61) || (k == 10 || k == 11) && G8(hits + 0x62) ||
            early && (m == 3 || m == 5) && side != G8(T(0x830366A5)))
            *keep &= 2;
        if ((*keep & 1) != was) FireNoteLine(slot, k, was ? 2 : 3, t);
        return *keep & 1;
    }
    return attack ? 0 : *keep & 1;
}

/* The light on the antenna of Zack's alien costume, at any joint (1.34): how = 3 in the record. The game's own (82342668, type 9)
 * only shines at the tenth link of the first chain. The same here: a bright ball whose size flickers, behind it the last 32 places at
 * half of it, smaller and paler every frame, and one more between each two of them, so that it looks like a beam. */
typedef struct { float pos[3], alpha, size; DWORD piece; } Glow;
typedef struct { const BYTE *rec; DWORD at; Glow g[32]; } Beam;
static Beam *s_beam;                    /* 4 fighters, 5 records each */

static void BeamDraw(const FireNote *n, const FireMtx *view, const Glow *a, const Glow *b)
{
    FireMtx at = *view;
    float *q = &at.m[0][0], s = (a->size + b->size) * *(const float *)(n->rec + 0x10), al = (a->alpha + b->alpha) * 0.5f;
    DWORD k;
    for (k = 0; k < 12; k++) q[k] *= s;
    for (k = 0; k < 3; k++) at.m[k][3] = 0, at.m[3][k] = (a->pos[k] + b->pos[k]) * 0.5f;
    at.m[3][3] = 1.0f;
    ((DrawPieceFn)T(0x82335418))(G32(n->player + 0x38708 + n->side * 4), a->piece, at, al, G32(n->player + 0x3872C),
                                 *(const BYTE *)(n->player + 0x38740));
}

static void BeamFrame(FireNote *n, DWORD flags, DWORD state, const FireMtx *bone, const FireMtx *view)
{
    static const float GROW[11] = {1.0f, 2.0f, 3.0f, 2.3f, 2.0f, 1.8f, 1.7f, 1.65f, 1.61f, 1.58f, 1.55f};       /* 82F69E10 */
    DWORD i, who = (n->player - T(0x8321FB80)) / 0x38760 * 5 + ((DWORD)n - 4 - n->player - 0x3FB0) / 0x50;
    BOOL on = state == 1 || state == 3;
    float al, size;
    Beam *m;
    Glow *g;
    if (who >= 20) return;
    if (!s_beam) {
        if ((s_beam = (Beam *)MemAlloc(20 * sizeof(Beam))) == NULL) return;
        memset(s_beam, 0, 20 * sizeof(Beam));
    }
    m = &s_beam[who];
    if ((flags & 8) || m->rec != n->rec) memset(m, 0, sizeof *m), m->rec = n->rec, n->on = 0;
    if (!G32(n->player + 0x38738)) {                    /* the fight is not paused */
        float step = (float)(short)G16(T(0x83029060) + *(const BYTE *)(n->player + 0x3873E) * 2) * (32.0f / 120.0f);
        step = 0.5f / (step < 1.0f ? 1.0f : step > 32.0f ? 32.0f : step);
        if (!on) n->on = 0;
        else if (n->on < 12) n->on++;
        g = &m->g[m->at];
        al = g->alpha * 0.8f, size = g->size * 0.8f;          /* the taunt is over: the ball goes out */
        g->alpha *= 0.5f, g->size *= 0.5f;
        for (i = 0; i < 32; i++) {
            if ((m->g[i].alpha -= step) < 0) m->g[i].alpha = 0;
            if ((m->g[i].size -= step) < 0) m->g[i].size = 0;
        }
        m->at = (m->at + 1) & 31, g = &m->g[m->at];
        FireTurn((const float *)(n->rec + 0x30), bone, g->pos, TRUE);
        g->alpha = on ? 0.999f : al < 0.001f ? 0 : al;
        g->size = !on ? size < 0.001f ? 0 : size : n->on < 12 ? GROW[n->on - 1] : 1.0f + Rand01() * 0.5f;
        if (on) g->piece = n->frames[state == 3 && n->rec[2] > 1 ? 1 : 0];
    }
    for (i = 0; i < 32; i++) {
        const Glow *a = &m->g[m->at - i & 31], *b = &m->g[m->at - i - 1 & 31];
        if (a->alpha <= 0 || a->size <= 0) continue;
        BeamDraw(n, view, a, a);
        if (i < 31) BeamDraw(n, view, a, b);
    }
}

static void FireFrame(FireNote *n, DWORD flags)
{
    const BYTE *r = n->rec;
    const float *f = (const float *)r;
    DWORD i, state, model, piece;
    FireMtx bone, view, at;
    float now[3], v[3], a, b, s, *q;
    BOOL first = FALSE;

    state = FireState(n);
    bone = r[0] < 0x80 ? *(const FireMtx *)(G32(n->player + 0x371B0 + 0x1550) + r[0] * 64)
                       : *(const FireMtx *)(n->player + 0x371B0 + (r[0] - 0x40) * 64);
    /* turned to the camera, or with the body */
    memset(&view, 0, sizeof view);
    if (r[1] == 2) view = bone;
    else {
        a = (float)(long)G32(T(0x83031414)) * 9.58738e-5f, b = -(float)(long)G32(T(0x83035CCC)) * 9.58738e-5f;
        view.m[0][0] = cosf(a), view.m[0][2] = -sinf(a);
        view.m[1][0] = sinf(b) * sinf(a), view.m[1][1] = cosf(b), view.m[1][2] = sinf(b) * cosf(a);
        view.m[2][0] = cosf(b) * sinf(a), view.m[2][1] = -sinf(b), view.m[2][2] = cosf(b) * cosf(a);
    }
    if (r[1] == 3) {
        BeamFrame(n, flags, state, &bone, &view);
        return;
    }
    if (flags & 8) {                                    /* the scene starts again */
        for (i = 0; i < 16; i++) n->flames[i].on = 0;
        n->on = 0;
    }
    if (state == 1 || state == 3) {
        if (!n->on) {
            n->wait = 0, first = TRUE;
            for (i = 0; i < 16; i++) n->flames[i].on = 0;
        }
        n->on = 1;
    } else n->on = 0;

    if (!G32(n->player + 0x38738)) {                    /* the fight is not paused */
        FireTurn(f + 12, &bone, now, TRUE);
        for (i = 0; i < 16; i++) {
            Flame *p = &n->flames[i];
            float len;
            if (!p->on) continue;
            p->frame += n->step;
            if (p->frame >= r[2]) {
                if (!r[3]) { p->on = 0; continue; }
                p->frame -= r[2];
            }
            p->alpha += n->fade;
            p->size += n->grow;
            if (p->alpha < 0 || p->size < 0) { p->on = 0; continue; }
            p->pos[0] += p->vel[0], p->pos[1] += p->vel[1], p->pos[2] += p->vel[2];
            FireKeepOut(p->pos, f + 17, &bone);
            p->vel[1] += n->rise;
            len = sqrtf(p->vel[0] * p->vel[0] + p->vel[1] * p->vel[1] + p->vel[2] * p->vel[2]);
            if (len != 0) {
                len = 1.0f - n->drag / len;
                if (len < 0) len = 0;
                p->vel[0] *= len, p->vel[1] *= len, p->vel[2] *= len;
            }
        }
        if (n->on && (n->wait += 1.0f) >= n->every) {
            Flame *p = &n->flames[n->next & 15];
            n->wait -= n->every;
            if (n->wait < 0) n->wait = 0;
            if (!p->on) {                               /* a new flame */
                const short *w = (const short *)(r + 0x28);
                p->on = 1, p->frame = 0, p->alpha = f[6], p->size = f[4];
                n->next = (BYTE)((n->next + 1) & 15);
                a = ((Rand01() - 0.5f) * (WORD)w[2] + w[0]) * 9.58738e-5f;
                b = ((Rand01() - 0.5f) * (WORD)w[2] + w[1]) * 9.58738e-5f;
                v[0] = cosf(a) * sinf(b) * f[8], v[1] = sinf(a) * f[8], v[2] = cosf(a) * cosf(b) * f[8];
                FireTurn(v, &bone, p->vel, FALSE);
                for (i = 0; i < 3; i++) {
                    p->pos[i] = now[i];
                    if (!first) p->vel[i] += (n->last[i] - now[i]) * n->follow;
                }
            }
        }
        n->last[0] = now[0], n->last[1] = now[1], n->last[2] = now[2];
    }

    model = G32(n->player + 0x38708 + n->side * 4);
    for (i = 0; i < 16; i++) {
        const Flame *p = &n->flames[i];
        DWORD k;
        if (!p->on || p->size <= 0 || p->alpha <= 0) continue;
        at = view, q = &at.m[0][0], s = p->size;
        for (k = 0; k < 12; k++) q[k] *= s;
        at.m[0][3] = at.m[1][3] = at.m[2][3] = 0;
        at.m[3][0] = p->pos[0], at.m[3][1] = p->pos[1], at.m[3][2] = p->pos[2], at.m[3][3] = 1.0f;
        k = (DWORD)p->frame;
        piece = n->frames[k < r[2] ? k : 0];
        ((DrawPieceFn)T(0x82335418))(model, piece, at, p->alpha < 1.0f ? p->alpha : 1.0f, G32(n->player + 0x3872C),
                                     *(const BYTE *)(n->player + 0x38740));
    }
}

__declspec(naked) static void FireEntry(void)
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
        li r3, 201   /* never runs; keeps the slots distinct */
        blr
    }
}

static void FireStart(void)
{
    static const DWORD LIST[9] = {0x82337E98, 0x82337E0C, 0x82337E1C, 0x82337E2C, 0x82337E7C, 0x82337E98, 0x82337E98, 0x82337E98, 0x82337E8C};
    DWORD to = (DWORD)FireEntry, i, w[10], n = 0;
    BOOL ok = CodeIs(0x82335418, 0x7D8802A6) && CodeIs(0x82337E0C, 0x7FC4F378) && CodeIs(0x82337E98, 0x88BD0006);
    for (i = 0; ok && i < 9; i++) ok = G32(T(0x82337DE8) + i * 4) == T(LIST[i]);
    if (!ok) {
        Log("Zack's blue fire: this build's code is different, left alone");
        return;
    }
    w[n++] = 0x387E0004;                                /* addi r3, r30, 4: the note */
    w[n++] = 0x7D445378;                                /* mr r4, r10: the flags */
    w[n++] = Lis(11, (DWORD)FireFrame), w[n++] = Ori(11, (DWORD)FireFrame), w[n++] = Mtctr(11), w[n++] = BCTRL;
    w[n++] = Lis(11, T(0x82337E98)), w[n++] = Ori(11, T(0x82337E98)), w[n++] = Mtctr(11), w[n++] = BCTR;
    for (i = 0; i < n; i++) WriteCode(to + i * 4, w[i]);
    WriteCode(T(0x82337DE8) + 6 * 4, to);
}

/* Texture animations (1.35): pictures that follow each other in a costume, each a texture of its own (the atom on the chest of Zack's
 * alien costumes). The game never uses the last word of a mesh's layer; there the file says F1, how many pictures, how many frames
 * each of them stays. Layer +8 is the number of the first picture, +0xC the one the game draws with (82783400 reads it for every
 * draw): only that changes. */
#define PICTURE_MARK(v) ((v) >> 24 == 0xF1 && ((v) >> 16 & 0xFF) > 1 && ((v) >> 8 & 0xFF))
static struct { DWORD base, end, n, layer[24]; } s_moving[8];      /* the models of the 4 slots, then their extra parts */

static BOOL PictureIn(DWORD k, DWORD at, DWORD size)
{
    return !(at & 3) && at >= s_moving[k].base && at + size > at && at + size <= s_moving[k].end;
}

static void PictureFind(DWORD k, DWORD base)
{
    DWORD g, t, n, o, m, mt, mc, i, lc, at;
    s_moving[k].base = base, s_moving[k].end = base + 0xC + G32(base + 4), s_moving[k].n = 0;
    if (G32(base) != 0x58505232 || G32(base + 4) > 0x800000) return;
    g = base + G32(base + 0x24);
    if (!PictureIn(k, g, 0x30)) return;
    n = G32(g + 0x20), t = G32(g + 0x2C);
    if (n > 1024 || !PictureIn(k, t, n * 4)) return;
    for (o = 0; o < n; o++) {
        DWORD obj = G32(t + o * 4);
        if (!PictureIn(k, obj, 0x24)) continue;
        mc = G32(obj + 0x14), mt = G32(obj + 0x20);
        if (mc > 256 || !PictureIn(k, mt, mc * 4)) continue;
        for (m = 0; m < mc; m++) {
            DWORD mesh = G32(mt + m * 4);
            if (!PictureIn(k, mesh, 0xC0)) continue;
            lc = G32(mesh + 0x18), at = mesh + G32(mesh + 0x1C);
            if (lc > 8 || !PictureIn(k, at, lc * 0x40)) continue;
            for (i = 0; i < lc; i++, at += 0x40)
                if (PICTURE_MARK(G32(at + 0x3C)) && s_moving[k].n < 24) s_moving[k].layer[s_moving[k].n++] = at;
        }
    }
}

/* game thread, every frame */
static void PictureStep(void)
{
    static DWORD tick;
    DWORD k, i;
    tick++;
    for (k = 0; k < 8; k++) {
        DWORD h = G32(G_MODEL_RES + k * 4), base, user, first, count;
        if (G8(G_LOAD_STATE + (k & 3) * 0x2C) != 0xFF || !h || !MmIsAddressValid((PVOID)h) || !(base = G32(h)) ||
            !MmIsAddressValid((PVOID)base) || !(base = G32(base)) || !MmIsAddressValid((PVOID)base)) {
            s_moving[k].base = 0;       /* a file is being read: look again when it is there */
            continue;
        }
        if (s_moving[k].base != base) PictureFind(k, base);
        if (!s_moving[k].n) continue;
        user = base + G32(base + 0x14);
        if (!PictureIn(k, user, 0x1C)) continue;
        count = G32(user + 0x14), first = G32(user + 0x18);
        for (i = 0; i < s_moving[k].n; i++) {
            DWORD l = s_moving[k].layer[i], v = G32(l + 0x3C), pic, e;
            if (!PICTURE_MARK(v) || !G32(l + 0xC)) continue;
            pic = G32(l + 8) + tick / (v >> 8 & 0xFF) % (v >> 16 & 0xFF);
            e = base + 0x10 + (first + pic) * 16;
            if (pic >= count || !PictureIn(k, e, 16) || !PictureIn(k, e = base + G32(e + 4) + 0xC, 0x28)) continue;
            G32(l + 0xC) = e;
        }
    }
}
