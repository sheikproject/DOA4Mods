/* Wet fighters (option wet_fighters), included by menu.c after viewer.c. A fighter who touches water gets darker colours and a
 * stronger, sharper specular, then dries.
 * Water: each floor triangle of a stage has a material in the low 7 bits of its last byte (82553F30 = the floor object
 * 82E76500, vtable +0x40, reads it); 3 is water. Asked in Hook_PoseStep, where the game asks for the floor too.
 * The look: written into the material records of the loaded model right before the frame is drawn and taken out before the next
 * one, so material = lines, the editors and a model that loads again always see the real values. */
#define G_FLOOR       T(0x82E76500)
#define G_BODY_MTX    T(0x8302F090)      /* + player * 0x800: the bones; +0xB0 where the hips are */
#define WATER_FLOOR   3
#define WET_MESHES    1600
#define WET_LEGS      0.4f               /* standing in water */
#define WET_LIE       0.55f              /* hips lower than this over the floor: lying */
#define WET_JUMP      1.3f               /* higher: in the air */
#define WET_DRY       (1.0f / (60 * 60)) /* a frame: a minute from soaked to dry */
typedef struct WetMesh { DWORD col, layer, dry, wet; float was[10], put[10]; } WetMesh;   /* layer: of the specular texture, which is another one when wet */
static WetMesh *s_wetMesh;               /* WET_MESHES, allocated in MainThread */
static DWORD s_wetN;
static float s_wet[4];                   /* per model slot: 0 dry .. 1 soaked */
static volatile BYTE s_wetIn[4];         /* 1 stands in water, 2 lies in it: set by WetFeel, read once a frame */
static const BYTE WET_AT[10] = {0x00, 0x04, 0x08, 0x10, 0x14, 0x18, 0x20, 0x24, 0x28, 0x30};  /* colour, shade, specular, power */

#include "dirt.c"

typedef float (*FloorHighFn)(DWORD floor_, float x, float z, float near_);
typedef DWORD (*FloorKindFn)(DWORD floor_, float x, float z, float near_);

/* game thread, per fighter and frame */
static void WetFeel(DWORD p)
{
    DWORD vt, high, kind, hips = G_BODY_MTX + p * 0x800 + 0xB0;
    float x, y, z;
    if (!(s_opt_wet || s_opt_dirt) || p > 1 || s_on_select || s_viewOpen || !ViewerFighterOk(p)) return;
    vt = G32(G_FLOOR);
    if (vt < 0x82000000 || vt >= 0x83000000) return;
    high = G32(vt + 0x2C), kind = G32(vt + 0x40);
    if (high < 0x82000000 || high >= 0x83000000 || kind < 0x82000000 || kind >= 0x83000000) return;
    x = FGet(hips), y = FGet(hips + 4), z = FGet(hips + 8);
    y -= ((FloorHighFn)high)(G_FLOOR, x, z, 0.1f);
    high = G8(G_FIGHTER_SETUP + p * 0x9C + 0x61) & 3;
    kind = ((FloorKindFn)kind)(G_FLOOR, x, z, 0.1f) == WATER_FLOOR;
    DirtFeel(p, high, y, kind && y < WET_JUMP);
    if (kind && y < WET_JUMP) s_wetIn[high] = y < WET_LIE ? 2 : 1;
}

/* before the material = lines are looked at: the real values back. Values that are not what was written belong to a model that
 * was loaded meanwhile */
static void WetOff(void)
{
    DWORD i, k;
    for (i = 0; i < s_wetN; i++) {
        WetMesh *m = &s_wetMesh[i];
        if (!MmIsAddressValid((PVOID)m->col) || !MmIsAddressValid((PVOID)(m->col + 0x30))) continue;
        for (k = 0; k < 10 && G32(m->col + WET_AT[k]) == *(DWORD *)&m->put[k]; k++) {}
        if (k != 10) continue;
        for (k = 0; k < 10; k++) FV(m->col + WET_AT[k]) = m->was[k];
        if (m->layer && MmIsAddressValid((PVOID)m->layer) && G32(m->layer + 0xC) == m->wet) G32(m->layer + 0xC) = m->dry;
    }
    s_wetN = 0;
}

/* the model's own specular texture for wet clothes and skin (ModelExtra) */
static void WetPicture(WetMesh *m, DWORD base, DWORD mesh)
{
    DWORD l = mesh + G32(mesh + 0x1C), sh = G32(mesh + 0x30), k = sh == 0x28 ? 1 : sh == 0x3C || sh == 0x40 ? 3 : 0, e;
    if (!k || G32(mesh + 0x18) <= k || !base || !(e = ModelExtra(base, G32(l + 8), 3))) return;
    m->layer = l + k * 0x40, m->dry = G32(m->layer + 0xC), m->wet = e;
    G32(m->layer + 0xC) = e;
}

static void WetMeshPut(DWORD col, float w, DWORD base, DWORD mesh)
{
    WetMesh *m = &s_wetMesh[s_wetN];
    DWORD k;
    m->col = col, m->layer = 0;
    for (k = 0; k < 10; k++) {
        m->was[k] = FV(col + WET_AT[k]);
        if (!(m->was[k] >= 0)) return;
    }
    if (m->was[9] <= 0) return;                        /* the eyes: no specular of their own */
    for (k = 0; k < 6; k++) m->put[k] = m->was[k] * (1 - 0.25f * w);
    for (; k < 9; k++) {                               /* white stockings (0.8) glowed with 1.6: what shines already gets little more */
        m->put[k] = m->was[k] * (1 + 0.6f * w) + 0.3f * w;
        if (m->put[k] > 0.9f) m->put[k] = m->was[k] > 0.9f ? m->was[k] : 0.9f;
    }
    m->put[9] = m->was[9] < 30 ? m->was[9] + (30 - m->was[9]) * w : m->was[9];
    for (k = 0; k < 10; k++) FV(col + WET_AT[k]) = m->put[k];
    if (w > 0.05f) WetPicture(m, base, mesh);
    s_wetN++;
}

/* game thread, every frame, after the material = lines */
static void WetOn(void)
{
    DWORD p, part, o, m, n, mc, tbl, mesh, col, done[8], nd = 0, k, base;
    DirtStep();
    for (p = 0; p < 4; p++) {
        BYTE in = s_wetIn[p];
        s_wetIn[p] = 0;
        if (!s_opt_wet || !s_wetMesh || s_on_select || G8(G_LOAD_STATE + p * 0x2C) != 0xFF || !(ViewerFighterOk(0) || ViewerFighterOk(1))) {
            s_wet[p] = 0;
            continue;
        }
        if (in == 2) s_wet[p] = s_wet[p] + 0.05f < 1 ? s_wet[p] + 0.05f : 1;
        else if (in && s_wet[p] < WET_LEGS) s_wet[p] += 0.005f;
        else if (!s_viewOpen) s_wet[p] = s_wet[p] > WET_DRY ? s_wet[p] - WET_DRY : 0;
        if (s_wet[p] <= 0) continue;
        for (part = 0; part < 2; part++) {
            tbl = MatGeo(p, part, &n);
            for (k = 0; k < nd && done[k] != tbl; k++) {}
            if (!tbl || k < nd) continue;
            done[nd++] = tbl;
            base = G32(G_MODEL_RES + (part ? 4 + p : p) * 4), base = base && MmIsAddressValid((PVOID)base) ? G32(base) : 0;
            base = base && MmIsAddressValid((PVOID)base) ? G32(base) : 0;
            if (base && (!MmIsAddressValid((PVOID)base) || G32(base) != 0x58505232)) base = 0;
            for (o = 0; o < n; o++) {
                mc = 1;
                for (m = 0; m < mc && s_wetN < WET_MESHES; m++)
                    if ((mesh = MatMesh(tbl, o, m, &mc)) != 0 && (col = MatCol(mesh)) != 0)
                        WetMeshPut(col, s_wet[p] * PartAmount(mesh, FALSE) / 10, base, mesh);
            }
        }
    }
}
