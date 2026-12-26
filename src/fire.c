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

static void FireFrame(FireNote *n, DWORD flags)
{
    const BYTE *r = n->rec;
    const float *f = (const float *)r;
    DWORD i, state, model, piece;
    FireMtx bone, view, at;
    float now[3], v[3], a, b, s, *q;
    BOOL first = FALSE;

    state = *(const BYTE *)(n->player + 0x38748);
    bone = r[0] < 0x80 ? *(const FireMtx *)(G32(n->player + 0x371B0 + 0x1550) + r[0] * 64)
                       : *(const FireMtx *)(n->player + 0x371B0 + (r[0] - 0x40) * 64);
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

    /* turned to the camera, or with the body */
    memset(&view, 0, sizeof view);
    if (r[1] == 2) view = bone;
    else {
        a = (float)(long)G32(T(0x83031414)) * 9.58738e-5f, b = -(float)(long)G32(T(0x83035CCC)) * 9.58738e-5f;
        view.m[0][0] = cosf(a), view.m[0][2] = -sinf(a);
        view.m[1][0] = sinf(b) * sinf(a), view.m[1][1] = cosf(b), view.m[1][2] = sinf(b) * cosf(a);
        view.m[2][0] = cosf(b) * sinf(a), view.m[2][1] = -sinf(b), view.m[2][2] = cosf(b) * cosf(a);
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
