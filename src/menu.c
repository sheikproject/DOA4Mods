/* Alpha-152 color editor (LB, 0.41) and material editor (RB, 0.54) of doa4mods, included by doa4mods.c after the select-screen
 * Alpha draw. Ported from 0.26 (archive_0.26/menu.c) to the three builds: every game
 * address goes through T(), every patched word is checked with CodeIs().
 *
 * On character select, LB on any costume of player 1 or 2 (its model loaded): the costume
 * is drawn with Alpha-152's look at once (an Alpha-look costume keeps its colors, any other
 * starts with Alpha's own), the select sprites are hidden, the right stick turns the camera,
 * LT / RT zoom, a panel on the right holds the colors. D-pad / left stick: rows and values
 * (hold to repeat), A: choose, B: close.
 *   Save         an Alpha-look costume of doa4lr.ini: its alpha_tint / alpha_aura lines;
 *                any other costume: a new costume section with an automatic name
 *   Save as      the system keyboard asks the name of the new costume section
 * A new section is a copy of the costume's own section (if it came from doa4lr.ini) or
 * char / model / extra of the game's costume, plus the colors; it is a new select slot from
 * the next start of the game.
 *
 * Drawing: the game's 2D sprites. The font is a 256x128 linear A8R8G8B8 texture in physical
 * memory, described by a 10-word record copied from a live 8_8_8_8 sprite texture; during
 * SPR_FlushQueue (823B9CC8, hooked) a sprite slot with no package (82C791B8 + slot * 8,
 * +4 == 0) is borrowed (handles 82C6DBA8, rects 82C77D08), the glyphs are built with
 * SPR_BuildSpriteCommand (823BF210) and queued with SPR_Queue (823B9C28).
 * Input: the game's XInputGetState (82792040, only called by the input update) is replaced;
 * keystrokes (82792068) are drained while the editor is open.
 * Camera: 8231D750 (copies camera n, 8320D110 + n * 0x10F0, into the frame's view) turns the
 * eye around the target for that copy only. */

#include "menu_font.h"
#include "game_font.h"
#include "lifebar_icons.h"
#define FONT_GAP 2
#define FONT_GAME_END (MENU_FONT_H + GAME_FONT_H + GAME_FONT_H / GAME_CELL * FONT_GAP)
#define FONT_TEX_H (FONT_GAME_END + LIFEBAR_TEX_H)  /* the plugin font, DOA4's small font, the lifebar pictures */

#define G_BACKBUFFER_W   T(0x8357D0D0)
#define G_SPR_SLOT_STATE T(0x82C791B8)  /* 8 bytes per slot: u16 count, +4 loaded package */
#define G_SPR_HANDLES    T(0x82C6DBA8)
#define G_SPR_RECTS      T(0x82C77D08)
#define G_SPR_QUEUE      T(0x82C6D9F8)
#define G_SPR_CMD_PTR    T(0x82C6DA18)  /* write pointer of the 2D command buffer */
#define G_SPR_CMD_BASE   T(0x82C6DA04)
#define G_SPR_CMD_SIZE   T(0x82C6DA10)
#define G_SPR_CLIP       T(0x830369E6)
#define G_CAMERAS        T(0x8320D110)  /* 5 x 0x10F0: +0xA8 eye, +0xB8 target, +0xEFC in use */
#define G_VIEW           T(0x8321B130)  /* 4x4 row-major view of the frame */
#define SPR_NUM_SLOTS    29
#define MENU_BLOCK       95             /* glyph index of the solid block */

DWORD MmGetPhysicalAddress(PVOID address);

typedef struct SprRectEntry { short u0, v0, u1, v1; DWORD sprite; } SprRectEntry;
typedef DWORD (*BuildCmdFn)(DWORD buf, void *node, DWORD no_anchor);
typedef DWORD (*SprQueueFn)(DWORD queue, DWORD packet, DWORD priority, DWORD size);
typedef DWORD (*KeystrokeFn)(DWORD user, DWORD reserved, void *keystroke);

/* the MODS page's pictures (mods_draw.c): the large one, 15 thumbnails, the costume window, Nikki's, then the
 * rects of Zack's Shop (ZS_ART pictures of its package) and two for its pattern's cut rows */
#define PIC_GLYPH (MENU_GLYPHS + GAME_GLYPHS + LIFEBAR_N)
#define ZS_GLYPH (PIC_GLYPH + 18)
#define ZS_RECTS 183
#define ZS_ART 9
#define ROOM_GLYPH (ZS_GLYPH + ZS_RECTS + 2)   /* the strips of Nikki's room (NK_STRIPS) */
#define ROOM_RECTS 71
#define NEWS_GLYPH (ROOM_GLYPH + ROOM_RECTS)   /* the pictures of the main menu's news */
#define NW_N 5
#include "base_ink.h"
#define BASE_GLYPH (NEWS_GLYPH + NW_N)         /* the game's menu font, only the lines with ink (BaseText) */
#define ALL_GLYPHS (BASE_GLYPH + BASE_LETTERS)
static SprRectEntry s_fontRects[ALL_GLYPHS];
static DWORD s_fontTex[10];
#define SP_BASE (10 + ZS_ART)
static DWORD s_fontHandles[(SP_BASE + 1) * 2];   /* the font's texture, the pictures' */
static DWORD *s_fontTexels;
static BOOL s_fontFailed;
static DWORD s_menuSlot;
static BOOL s_baseOwn;                  /* BaseText draws the letters of BASE_GLYPH */
static float s_menuScale = 1.0f;

/* ---- editor state (game thread) ---- */
enum { ED_VALUES = 7, ED_RESET = 7, ED_SAVE, ED_SAVE_NEW, ED_CLOSE, ED_ROWS };
static volatile BOOL s_menuOpen;
static DWORD s_menuOwner, s_edPlayer, s_edChr, s_edCos, s_edLook;  /* s_edLook: 1 + look, 0 none */
static BYTE s_edOldFlag;
static char s_edTitle[64];
static char s_edSection[48];   /* the costume's own section in doa4lr.ini, "" = a game costume */
static char s_edModel[24], s_edExtra[24];
static int s_menuRow;
static BOOL s_menuBlock[4];    /* pad held since the editor closed: still hidden from the game */
static WORD s_menuPrev[4];
static DWORD s_menuHeld, s_menuHoldFrames, s_menuUndrawn;
static float s_camYaw, s_camZoom = 1.0f, s_camLift;

/* ---- save request (plugin thread) ---- */
#define SAVE_LOOK 1                  /* alpha_tint / alpha_aura of the costume's own section */
#define SAVE_NEW  2                  /* a new costume section */
static volatile DWORD s_saveRequest;
static volatile DWORD s_saveResult;  /* 0 none, 1 saved, 2 failed, 3 new costume, 4 cancelled */
static float s_saveTint[3], s_saveAura[4];
static char s_saveSection[48], s_saveModel[24], s_saveExtra[24], s_saveBase[48];
static DWORD s_saveChr, s_saveCos;
/* a saved new costume becomes a select slot at once (game thread, EditorAddSlot) */
static volatile DWORD s_slotPending;
static char s_slotName[48];
static char s_saveNewName[48];
static char s_saveWantName[48];      /* typed on the keyboard, "" = automatic name */
static volatile DWORD s_kbState;     /* the keyboard: 1 asked (game thread), 2 showing */
static XOVERLAPPED s_kbOv;
static WCHAR s_kbText[40], s_kbDefault[48];
static DWORD s_saveShown;

/* ---- material editor (0.54): RB on character select ---- */
#define ED_ALPHA 0
#define ED_MAT   1
enum { MR_PART, MR_RED, MR_GREEN, MR_BLUE, MR_POWER, MR_RESET, MR_SAVE, MR_SAVE_NEW, MR_CLOSE, MR_ROWS };
#define SAVE_MAT      4              /* material lines of the costume's own section */
#define SAVE_MAT_NEW  8              /* a new section in the recolors of its character */
#define MAX_MAT_PARTS 1024
#define MAT_TOUCH     384
typedef struct MatPart { BYTE part, mesh; WORD obj; DWORD col; float base[4], start[4]; } MatPart;
typedef struct MatTouch { DWORD col; float orig[4], wrote[4]; BYTE keep; } MatTouch;
static DWORD s_edKind;
static MatPart *s_mp;  /* MAX_MAT_PARTS, allocated in MainThread */  /* every mesh of the costume (body, then extra part) */
static DWORD s_mpN, s_mpSel;
static DWORD s_flashCol, s_flashP, s_flashChr, s_flashCos;  /* the flashing mesh: its diffuse / ambient saved */
static float s_flashSave[8];
static MatTouch (*s_touch)[MAT_TOUCH];  /* [4], allocated in MainThread */  /* meshes material = lines changed, per player slot */
static DWORD s_touchN[4];
static volatile DWORD s_kbWhat = 2;     /* what the keyboard's name is for (SAVE_NEW / SAVE_MAT_NEW) */
static DWORD s_saveKind;
static MatLine *s_saveMat;  /* MAX_MAT_PARTS, allocated in MainThread */
static DWORD s_saveMatN;

#define FV(a) (*(volatile float *)(a))

/* ---- Options (0.56; 0.94: the BACK + LB panel is gone, the rows live in Settings > Others) ---- */
enum { OP_DEBRIS, OP_TAG, OP_HIDDEN, OP_ALPHA, OP_ROWS, OP_TRACE, OP_VMUSIC, OP_STORY, OP_TABOSS, OP_TABS, OP_INTRO, OP_WET, OP_DIRT, OP_MUSIC, OP_CLOSE, OP_ROWS_N };
static BOOL s_storyOk, s_taBossOk, s_setSe;
static DWORD s_opt_story, s_opt_taboss;
static void ApplyTaBoss(void);
static BOOL s_muOpen;                  /* the music page of the options panel */
static int s_muChar, s_muSong, s_muFocus, s_muCharTop, s_muSongTop;
static int s_muPlaying = -1;           /* the song the preview plays, -1 none */
static BOOL s_muFromMain;              /* opened from the main menu's MUSIC item */
static BOOL s_mmOn;                    /* the MUSIC and MODS items are in the main menu */
enum { SV_OFF, SV_GO, SV_WAIT, SV_SHOW, SV_LEAVE, SV_BACK };
static volatile int s_sv;               /* 1.8: a costume is shown on character select (sel_view.c) */
static DWORD s_svUser;
static BOOL s_svOk;
static void SvInput(DWORD user, XINPUT_GAMEPAD *pad);
static void SvDraw(void);
static void SvCamera(DWORD base);
static void SvInstall(void);
static volatile BOOL s_glOpen;         /* 1.32: the GALLERY page (gallery.c), the same way */
static BOOL s_mdOpen;                  /* 0.99: the MODS page (mods_page.c); it opens, slides and closes like the music page */
static BOOL s_upOpen;                  /* 1.9: the update window (update.c) */
static void UpdDraw(void);
static void UpdInput(WORD b, WORD pressed);
static BOOL UpdTick(WORD pressed);
static BOOL UpdSmallOn(void);
static BOOL UpdMenuOn(void);
static volatile BOOL s_nwOn;           /* 1.35: the pictures of the main menu's news (news.c) are there */
static void NewsDraw(BOOL pics);
static BOOL NewsInput(WORD pressed);
static void UpdSmall(void);
static void UpdReset(void);
static void ModsOpen(void);
static void ModsDraw(void);
static void ModsInput(WORD b, WORD pressed, const XINPUT_GAMEPAD *pad);
static void ModsService(void);
static volatile int s_muAnim;          /* 0.82: page transition, 0 (gone) .. MU_ANIM (shown) */
static volatile BOOL s_muClosing;      /* B / BACK from the main menu: the page slides out first */
#define MU_ANIM 14
static DWORD s_muResumeId;             /* what the game played when the page opened */
static BOOL s_bgmChanged;
static char s_saveBgm[BGM_ALL][48];
#define SAVE_OPTIONS 16
static volatile BOOL s_optOpen;
static DWORD s_optOwner, s_optUndrawn;
static int s_optRow;
static BOOL s_optChanged;
static BOOL s_saveOpt[9];
static DWORD s_saveOptRows;

/* a mesh's material record: +0 diffuse, +0x10 ambient, +0x20 specular rgba, +0x30 power */
static void MatGet(DWORD col, float *v) { v[0] = FV(col + 0x20), v[1] = FV(col + 0x24), v[2] = FV(col + 0x28), v[3] = FV(col + 0x30); }
static void MatPut(DWORD col, const float *v) { FV(col + 0x20) = v[0], FV(col + 0x24) = v[1], FV(col + 0x28) = v[2], FV(col + 0x30) = v[3]; }

/* the object table of the model in a player's slot (part 0, 830B5340 + p * 4) or of its extra
 * part (slot 4 + p): the holder -> package -> its header, MdlGeo chunk at +0x24 (8277F3D8):
 * +0x20 object count, +0x2C the objects */
static DWORD MatGeo(DWORD p, DWORD part, DWORD *n)
{
    DWORD h = G32(G_MODEL_RES + (part ? 4 + p : p) * 4), b, g, tbl;
    *n = 0;
    if (!h || !MmIsAddressValid((PVOID)h) || !(b = G32(h)) || !MmIsAddressValid((PVOID)b) || !(b = G32(b)) ||
        !MmIsAddressValid((PVOID)b))
        return 0;
    g = b + G32(b + 0x24);
    if (!MmIsAddressValid((PVOID)g)) return 0;
    tbl = G32(g + 0x2C);
    if (G32(g + 0x20) > 1024 || !tbl || !MmIsAddressValid((PVOID)tbl)) return 0;
    *n = G32(g + 0x20);
    return tbl;
}

/* object o: +0x14 mesh count, +0x20 the meshes (the draw loop 8234C838 reads them so) */
static DWORD MatMesh(DWORD tbl, DWORD o, DWORD m, DWORD *count)
{
    DWORD obj = G32(tbl + o * 4), mc, mt, mesh;
    if (count) *count = 0;
    if (!obj || !MmIsAddressValid((PVOID)obj)) return 0;
    mc = G32(obj + 0x14);
    mt = G32(obj + 0x20);
    if (mc > 256 || !mt || !MmIsAddressValid((PVOID)mt)) return 0;
    if (count) *count = mc;
    if (m >= mc) return 0;
    mesh = G32(mt + m * 4);
    return mesh && MmIsAddressValid((PVOID)mesh) ? mesh : 0;
}

static DWORD MatCol(DWORD mesh)
{
    DWORD off = G32(mesh + 0x20);
    return off && off < 0x1000 && MmIsAddressValid((PVOID)(mesh + off + 0x30)) ? mesh + off : 0;
}

static DWORD MatColors(DWORD p, DWORD part, DWORD o, DWORD m)
{
    DWORD n, tbl = MatGeo(p, part, &n), mesh;
    if (!tbl || o >= n) return 0;
    mesh = MatMesh(tbl, o, m, NULL);
    return mesh ? MatCol(mesh) : 0;
}

/* ------------------------------------------------------------------ font --- */

/* game thread, first time the editor is drawn: the texture memory belongs to the game */
/* the fighters' pictures: a byte of 8 marks, then for each 1 a byte as it is, for each 0 two bytes: 12 bits how far
 * back, 4 bits how many - 3 */
static __declspec(noinline) void LifebarUnpack(BYTE *out)
{
    const BYTE *p = LIFEBAR_PACK;
    DWORD n = 0, mark = 1;
    while (n < LIFEBAR_BYTES) {
        if (mark == 1) mark = 0x100 | *p++;
        if (mark & 0x80) out[n++] = *p++;
        else {
            DWORD v = (DWORD)p[0] << 8 | p[1], back = (v >> 4) + 1, k = (v & 15) + 3;
            p += 2;
            while (k-- && n < LIFEBAR_BYTES) out[n] = out[n - back], n++;
        }
        mark = mark & 0x8000 ? 1 : mark << 1;
    }
}

/* a live 8_8_8_8 sprite texture (a palette of an 8-bit sprite) as the template of our own ones */
static volatile BOOL s_picReady;      /* s_fontTex holds it */
/* a loaded picture of the game to copy the settings from */
static BOOL PicFind(void)
{
    DWORD s, k, i;
    if (s_picReady) return TRUE;
    for (s = 0; s < SPR_NUM_SLOTS; s++) {
        DWORD handles = G32(G_SPR_HANDLES + s * 4), count = G16(G_SPR_SLOT_STATE + s * 8);
        if (!G32(G_SPR_SLOT_STATE + s * 8 + 4) || !handles || !MmIsAddressValid((PVOID)handles)) continue;
        for (k = 0; k < count && k < 64; k++) {
            DWORD rec = G32(handles + k * 8 + 4);
            if (!rec || !MmIsAddressValid((PVOID)rec) || (G32(rec + 20) & 0x3F) != 6) continue;
            for (i = 0; i < 10; i++) s_fontTex[i] = G32(rec + i * 4);
            __lwsync();
            return s_picReady = TRUE;
        }
    }
    return FALSE;
}
static void PicTemplate(void)
{
    if (PicFind()) return;
    s_fontTex[0] = 0x00030001;    /* the words of an XPR2 palette record */
    s_fontTex[1] = 0;
    s_fontTex[2] = s_fontTex[3] = 0xFFFF0000;
    s_fontTex[5] = 0x86;
    s_fontTex[7] = 0x00000C14;
    s_fontTex[8] = 0;
    s_fontTex[9] = 0x00000200;
    __lwsync();
    s_picReady = TRUE;
}

static BOOL MenuFontInit(void)
{
    const BYTE *rle = MENU_FONT_RLE;
    DWORD i, n, p = 0, k, phys;
    WORD *life;
    if (s_fontTexels) return TRUE;
    if (s_fontFailed) return FALSE;
    s_fontTexels = (DWORD *)XPhysicalAlloc(MENU_FONT_W * FONT_TEX_H * 4, MAXULONG_PTR, 4096,
                                           PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!s_fontTexels) {
        s_fontFailed = TRUE;
        Trace(TRACE_MENU, 4, 0, 0, 0);
        return FALSE;
    }
    for (i = 0; i + 1 < sizeof MENU_FONT_RLE; i += 2)
        for (n = 0; n < rle[i] && p < MENU_FONT_W * MENU_FONT_H; n++)
            s_fontTexels[p++] = (DWORD)rle[i + 1] << 24 | 0x00FFFFFF;
    while (p < MENU_FONT_W * MENU_FONT_H) s_fontTexels[p++] = 0;
    /* DOA4's text font (spBase, the menu descriptions / subtitles) under it: 4-bit alpha runs */
    for (i = 0; i < sizeof GAME_FONT_RLE; i++)
        for (n = 0; n <= (DWORD)(GAME_FONT_RLE[i] >> 4) && p < MENU_FONT_W * FONT_GAME_END; n++) {
            s_fontTexels[p++] = (DWORD)((GAME_FONT_RLE[i] & 15) * 17) << 24 | 0x00FFFFFF;
            /* empty lines between the rows of letters: they touched, and a scaled letter showed a line of the one above */
            if ((p - MENU_FONT_W * MENU_FONT_H) % (MENU_FONT_W * (GAME_CELL + FONT_GAP)) == MENU_FONT_W * GAME_CELL)
                for (k = 0; k < MENU_FONT_W * FONT_GAP; k++) s_fontTexels[p++] = 0;
        }
    while (p < MENU_FONT_W * FONT_TEX_H) s_fontTexels[p++] = 0;
    /* the lifebar pictures (ARGB4444 -> 8888), LIFEBAR_PER_ROW side by side */
    life = (WORD *)MemAlloc(LIFEBAR_BYTES);
    if (life) LifebarUnpack((BYTE *)life);
    for (k = 0; life && k < LIFEBAR_N; k++) {
        DWORD ox = (k % LIFEBAR_PER_ROW) * LIFEBAR_W, oy = FONT_GAME_END + (k / LIFEBAR_PER_ROW) * LIFEBAR_H, x, y;
        const WORD *src = life + k * LIFEBAR_W * LIFEBAR_H;
        for (y = 0; y < LIFEBAR_H; y++)
            for (x = 0; x < LIFEBAR_W; x++) {
                DWORD c = src[y * LIFEBAR_W + x];
                s_fontTexels[(oy + y) * MENU_FONT_W + ox + x] =
                    ((c >> 12) & 15) * 0x11000000u | ((c >> 8) & 15) * 0x110000u | ((c >> 4) & 15) * 0x1100u | (c & 15) * 0x11u;
            }
    }
    MemFree(life);
    phys = MmGetPhysicalAddress(s_fontTexels);

    PicTemplate();
    s_fontTex[4] = (MENU_FONT_W / 32) << 22 | 2;                       /* linear, pitch */
    s_fontTex[5] = (phys & 0xFFFFF000) | (s_fontTex[5] & 0xFFF);        /* address */
    s_fontTex[6] = (MENU_FONT_W - 1) | (FONT_TEX_H - 1) << 13;         /* size */
    s_fontHandles[0] = (DWORD)s_fontTex;
    s_fontHandles[1] = 0;
    Trace(TRACE_MENU, 3, (DWORD)s_fontTexels, phys, 0);
    for (i = 0; i < MENU_GLYPHS; i++) {
        const MenuGlyph *g = &MENU_GLYPH[i];
        BOOL block = i == MENU_BLOCK;
        s_fontRects[i].u0 = (short)(g->x + (block ? 2 : 0));
        s_fontRects[i].v0 = (short)(g->y + (block ? 2 : 0));
        s_fontRects[i].u1 = (short)(g->x + (block ? 6 : g->w));
        s_fontRects[i].v1 = (short)(g->y + (block ? 6 : g->h));
    }
    for (i = 0; i < GAME_GLYPHS; i++) {
        s_fontRects[MENU_GLYPHS + i].u0 = GAME_GLYPH[i][0];
        s_fontRects[MENU_GLYPHS + i].v0 = (short)(MENU_FONT_H + GAME_GLYPH[i][1] + GAME_GLYPH[i][1] / GAME_CELL * FONT_GAP);
        s_fontRects[MENU_GLYPHS + i].u1 = (short)(GAME_GLYPH[i][0] + GAME_GLYPH[i][2]);
        s_fontRects[MENU_GLYPHS + i].v1 = (short)(s_fontRects[MENU_GLYPHS + i].v0 + GAME_CELL);
    }
    for (i = 0; i < LIFEBAR_N; i++) {
        SprRectEntry *r = &s_fontRects[MENU_GLYPHS + GAME_GLYPHS + i];
        r->u0 = (short)((i % LIFEBAR_PER_ROW) * LIFEBAR_W);
        r->v0 = (short)(FONT_GAME_END + (i / LIFEBAR_PER_ROW) * LIFEBAR_H);
        r->u1 = (short)(r->u0 + LIFEBAR_W);
        r->v1 = (short)(r->v0 + LIFEBAR_H);
    }
    return TRUE;
}

static DWORD MenuFreeSlot(void)
{
    DWORD s;
    for (s = SPR_NUM_SLOTS - 1; s > 0; s--)
        if (!G32(G_SPR_SLOT_STATE + s * 8 + 4)) return s;
    return 0;
}

static volatile BOOL s_ownQuad;  /* the plugin's own sprite is being built (Hook_SprCmd skips it) */

/* one sprite (slot << 16 | rect) at 1280x720 design coordinates */
static void SprQuadF(DWORD id, float x, float y, float sx, float sy, DWORD argb, DWORD flags)
{
    BYTE node[0x30];
    DWORD buf = G32(G_SPR_CMD_PTR);
    BOOL ok;
    if (!buf || buf + 0x40 > G32(G_SPR_CMD_BASE) + G32(G_SPR_CMD_SIZE)) return;
    memset(node, 0, sizeof node);
    *(DWORD *)(node + 0x04) = id;
    *(float *)(node + 0x0C) = x * s_menuScale;
    *(float *)(node + 0x10) = y * s_menuScale;
    *(float *)(node + 0x18) = sx * s_menuScale;
    *(float *)(node + 0x1C) = sy * s_menuScale;
    *(DWORD *)(node + 0x14) = flags;  /* 0x80: mirrored */
    *(DWORD *)(node + 0x20) = argb;
    s_ownQuad = TRUE;
    ok = ((BuildCmdFn)T(0x823BF210))(buf, node, 1) != 0;
    s_ownQuad = FALSE;
    if (!ok) return;
    ((SprQueueFn)T(0x823B9C28))(G_SPR_QUEUE, buf, 0, G32(buf) & 0xFFFF);
}

static void SprQuad(DWORD id, float x, float y, float sx, float sy, DWORD argb)
{
    SprQuadF(id, x, y, sx, sy, argb, 0);
}

/* one sprite of the plugin font */
static void MenuQuad(DWORD glyph, float x, float y, float sx, float sy, DWORD argb)
{
    SprQuad(s_menuSlot << 16 | glyph, x, y, sx, sy, argb);
}

/* spBase (sprite slot 0, always loaded): A B X Y buttons (rects 190-193, 46x46), the menu
 * bars (247: 1024x128, 249: 1024x64) */
#define BASE_BTN_A 190
#define BASE_BTN_B 191
#define BASE_BTN_X 192
#define BASE_BTN_Y 193
#define BASE_BAR_TOP 247
#define BASE_BAR_BOTTOM 249
#define BASE_BTN_RING 204     /* the dark ring under a button */
#define BASE_BOX_END 206      /* the description box (32x64; mirrored for the right end) */
#define BASE_BOX_MID 207      /* its middle (4x64, stretched) */
#define BASE_LOGO 298         /* DEAD OR ALIVE 4 of the bottom bar */
static BOOL BaseLoaded(void)
{
    return G32(G_SPR_SLOT_STATE + 4) != 0 && G32(G_SPR_RECTS) != 0;
}

static void MenuBox(float x, float y, float w, float h, DWORD argb)
{
    MenuQuad(MENU_BLOCK, x, y, w / 4.0f, h / 4.0f, argb);
}

static float MenuTextWidth(const char *s)
{
    float w = 0;
    for (; *s; s++) {
        BYTE c = (BYTE)*s;
        w += MENU_GLYPH[(c < 32 || c > 126) ? '?' - 32 : c - 32].adv;
    }
    return w;
}

static float MenuText(float x, float y, const char *s, DWORD argb)
{
    for (; *s; s++) {
        BYTE c = (BYTE)*s;
        const MenuGlyph *g;
        if (c < 32 || c > 126) c = '?';
        g = &MENU_GLYPH[c - 32];
        if (g->w) MenuQuad(c - 32, x + g->xoff, y + g->yoff, 1.0f, 1.0f, argb);
        x += g->adv;
    }
    return x;
}

/* DOA4's text font (the menu descriptions and subtitles), proportional. k: the old small font's
   scale, so 1.0 is about 12 pixels of capital height */
#define GAME_K 0.55f
#define GAME_GAP 2

static float GameTextWidth(const char *s, float k)
{
    float w = 0;
    for (; *s; s++) {
        DWORD g = *s == '_' ? 255 : GAME_OF_CHAR[(BYTE)*s];
        w += (g == 255 ? GAME_SPACE : GAME_GLYPH[g][2] + GAME_GAP) * k * GAME_K;
    }
    return w;
}

static float GameText(float x, float y, const char *s, DWORD argb, float k)
{
    float sc = k * GAME_K;
    y -= (GAME_CELL * sc - 12.0f * k) * 0.5f;  /* the cell is taller than the old 12-pixel glyphs */
    for (; *s; s++) {
        DWORD g = *s == '_' ? 255 : GAME_OF_CHAR[(BYTE)*s];
        if (g == 255) {  /* space, _ and anything the font lacks */
            x += GAME_SPACE * sc;
            continue;
        }
        MenuQuad(MENU_GLYPHS + g, x, y, sc, sc, argb);
        x += (GAME_GLYPH[g][2] + GAME_GAP) * sc;
    }
    return x;
}

/* ------------------------------------------------------------------ panel --- */

#define MENU_Y      70.0f
#define MENU_ROW    30.0f
#define COL_TEXT    0xFFFFFFFF
#define COL_DIM     0xFF8C8C8C
#define COL_SEL     0xFFFFD24A
#define COL_HEAD    0xFF9AD0FF

static float s_panelX, s_panelW;

static DWORD FloatToColor(float r, float g, float b)
{
    int c[3], i;
    float v[3];
    v[0] = r;
    v[1] = g;
    v[2] = b;
    for (i = 0; i < 3; i++) {
        float x = v[i] * 255.0f;
        c[i] = x < 0 ? 0 : x > 255 ? 255 : (int)x;
    }
    return 0xFF000000 | c[0] << 16 | c[1] << 8 | c[2];
}

/* "Save" (the costume's own colors) only for an Alpha-look costume of doa4lr.ini; any
 * other costume has just "Save as new costume" */
static BOOL EdSaveHidden(void) { return s_edKind == ED_MAT ? !s_edSection[0] : !(s_edLook && s_edSection[0]); }
static int EdRows(void) { return s_edKind == ED_MAT ? MR_ROWS : ED_ROWS; }
static int EdSaveRow(void) { return s_edKind == ED_MAT ? MR_SAVE : ED_SAVE; }

static void MenuRow(int row, const char *label, const char *value)
{
    int pos = row > EdSaveRow() && EdSaveHidden() ? row - 1 : row;
    float y = MENU_Y + 44 + pos * MENU_ROW;
    DWORD col = row == s_menuRow ? COL_SEL : COL_TEXT;
    if (row == s_menuRow) MenuBox(s_panelX + 8, y - 2, s_panelW - 16, MENU_ROW - 2, 0x40FFFFFF);
    MenuText(s_panelX + 20, y, label, col);
    if (value) MenuText(s_panelX + s_panelW - 24 - MenuTextWidth(value), y, value, col);
}

static void MenuSaveLine(float x, float y, const char *idle)
{
    char v[96];
    if (s_saveResult) {
        if (s_saveResult == 3) _snprintf(v, sizeof v, "New costume [%s] added as a new slot", s_saveNewName);
        else if (s_saveResult == 4) _snprintf(v, sizeof v, "Not saved (no name given)");
        else _snprintf(v, sizeof v, "%s", s_saveResult == 1 ? "Saved to doa4lr.ini" : "Could not save (see the log)");
        v[sizeof v - 1] = 0;
        MenuText(x, y, v, s_saveResult == 2 ? 0xFFFF7070 : 0xFF7CFC7C);
        if (++s_saveShown > 240) s_saveResult = 0, s_saveShown = 0;
    } else {
        MenuText(x, y, idle, COL_DIM);
    }
}

static void MatDraw(void)
{
    static const char *const lab[4] = {"Specular red", "Specular green", "Specular blue", "Specular power"};
    char v[64];
    int i;
    float sp[4];
    const MatPart *mp = &s_mp[s_mpSel < s_mpN ? s_mpSel : 0];
    float h = 44 + (MR_ROWS - (EdSaveHidden() ? 1 : 0)) * MENU_ROW + 8;
    s_panelW = 440.0f;
    s_panelX = 1280.0f - s_panelW - 50.0f;
    MenuBox(s_panelX, MENU_Y, s_panelW, h, 0xC0101018);
    MenuBox(s_panelX, MENU_Y, s_panelW, 36, 0xFF203048);
    MenuText(s_panelX + 16, MENU_Y + 6, s_edTitle, COL_HEAD);
    MatGet(mp->col, sp);
    _snprintf(v, sizeof v, "%s %u.%u  (%u / %u)", mp->part ? "extra" : "body", mp->obj, mp->mesh, s_mpSel + 1, s_mpN);
    v[sizeof v - 1] = 0;
    MenuRow(MR_PART, "Part", v);
    for (i = 0; i < 4; i++) {
        _snprintf(v, sizeof v, i == 3 ? "%.1f" : "%.2f", sp[i]);
        v[sizeof v - 1] = 0;
        MenuRow(MR_RED + i, lab[i], v);
    }
    MenuRow(MR_RESET, "Reset part to the game's", NULL);
    if (!EdSaveHidden()) MenuRow(MR_SAVE, "Save", NULL);
    MenuRow(MR_SAVE_NEW, "Save as new costume", NULL);
    MenuRow(MR_CLOSE, "Close", NULL);
    MenuBox(s_panelX - 56, MENU_Y + 44 + MENU_ROW, 44, 3 * MENU_ROW - 4, FloatToColor(sp[0], sp[1], sp[2]));
    MenuBox(60, 720 - 70, 1160, 34, 0xA0101018);
    MenuSaveLine(76, 720 - 66, "D-pad: choose / change   LB / RB: part   R-stick: turn   LT / RT: zoom   A: select   B: close");
}

/* the characters the music page lists (the select screen's ones; 22 = NPCs left out) */
static const BYTE MU_CHARS[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 24, 25, 26, 27, 28, 29,  /* 25-29: menu, demo, training, gallery, mods; 23 (a Kasumi copy) isn't a fighter */
    30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 54};  /* the remixes of The Crash Club */
#define MU_NCHARS (sizeof MU_CHARS)
#define MU_ROWS   16
static const char *const MU_NAME[BGM_ALL] = {
    "Zack", "Tina", "Jann Lee", "Ein", "Hayabusa", "Kasumi", "Gen Fu", "Helena", "Leon", "Bass", "Kokoro", "Hayate",
    "Lei Fang", "Ayane", "Eliot", "La Mariposa", "Alpha-152", "Tengu", "Spartan-458", "Brad Wong", "Christie",
    "Hitomi", "NPC", "Kasumi (Alpha)", "Bayman", "Main Menu", "Opening Demo", "Training", "Gallery", "Mods",
    "Zack: Remix", "Tina: Remix", "Jann Lee: Remix", "Ein: Remix", "Hayabusa: Remix", "Kasumi: Remix",
    "Gen Fu: Remix", "Helena: Remix", "Leon: Remix", "Bass: Remix", "Kokoro: Remix", "Hayate: Remix",
    "Lei Fang: Remix", "Ayane: Remix", "Eliot: Remix", "La Mariposa: Remix", "Alpha-152: Remix", "Tengu: Remix",
    "Spartan-458: Remix", "Brad Wong: Remix", "Christie: Remix", "Hitomi: Remix", "NPC: Remix", "Kasumi (Alpha): Remix",
    "Bayman: Remix"};

static const char *SongLabel(int i) { return i >= 0 && i < 61 && SongHidden((DWORD)i) ? GAME_TITLES[i] : SongTitle((DWORD)i); }

/* the song that the game itself plays there, -1: not known */
static int MuOwn(int c)
{
    DWORD id = s_bgmOrig[c];
    return s_bgmOrigOk && id >> 28 == 8 && (id & 0xFFFF) < 61 ? (int)(id & 0xFFFF) : -1;
}

/* what plays there now */
static int MuNow(int c) { return s_bgmPick[c] >= 0 ? s_bgmPick[c] : MuOwn(c); }

/* a hidden song is on the page all the same while it is the game's own choice for the name on the left */
static BOOL MuHidden(int i)
{
    int c = MU_CHARS[s_muChar];
    return SongHidden((DWORD)i) && i != MuOwn(c) && i != s_bgmPick[c];
}

/* the next song the page shows (names "-" are hidden), dir +1 / -1 */
static int MuStep(int cur, int dir)
{
    int n = (int)s_numSongs, k, i = cur;
    for (k = 0; k < n; k++) {
        i = (i + n + dir) % n;
        if (!MuHidden(i)) return i;
    }
    return cur;
}

/* preview: the game's own bgm player (it replaces what plays) */
static void MuPlay(DWORD id)
{
    if (s_playHooked) Hook_PlaySound(id, 0, 1.0f);
}

/* the song of MODS and GALLERY while they are open, then the menu's again */
static void GlSong(DWORD id)
{
    if (s_playHooked) Hook_PlaySound(id, 0, 1.0f);
    else if (CodeIs(0x82542038, 0x7D8802A6)) ((PlayFn)T(0x82542038))(id, 0, 1.0f);
}

static void PageSong(int slot)
{
    int menu = MuNow(BGM_CHARS), own = MuNow(slot);
    if (s_pageSong) return;     /* back from the model viewer */
    s_muResumeId = s_lastPlayId >> 28 == 8 ? s_lastPlayId : 0x80000000u | (DWORD)(menu >= 0 ? menu : 0x1F);
    s_pageSong = own >= 0 && (0x80000000u | (DWORD)own) != s_muResumeId ? 0x80000000u | (DWORD)own : 0;
    if (s_pageSong) GlSong(s_pageSong);
}

static void PageSongEnd(void)
{
    s_songHold = FALSE;
    if (s_pageSong) GlSong(s_muResumeId);
    s_pageSong = 0;
}

static void MuStopPreview(void)
{
    if (s_muPlaying >= 0 && (s_muResumeId >> 28) == 8) MuPlay(s_muResumeId);
    s_muPlaying = -1;
}

/* the character's fight lifebar picture (scaled to w wide) */
static void LifebarIcon(DWORD chr, float x, float y, float w, DWORD argb)
{
    if (chr < 25) MenuQuad(MENU_GLYPHS + GAME_GLYPHS + LIFEBAR_OF_CHAR[chr], x, y, w / LIFEBAR_W, w / LIFEBAR_W, argb);
}

#include "music_label.h"

/* the game's see-through black box (the description box of its menus), any size */
static void GameBox(float x, float y, float w, float h, DWORD a)
{
    DWORD c = a << 24 | 0xFFFFFF;
    float sy = h / 64.0f;
    SprQuadF(BASE_BOX_END, x, y, 0.5f, sy, c, 0);
    SprQuadF(BASE_BOX_MID, x + 16, y, (w - 32) / 4.0f, sy, c, 0);
    SprQuadF(BASE_BOX_END, x + w - 16, y, 0.5f, sy, c, 0x80);
}

/* the game's own menu font (spBase image 9, slot 0 rects: A-Z 5.., a-z 31.., 0-9 57.., . 69 : 72 ' 73 - 78), as
 * its descriptions and button prompts are drawn; returns the end */
static int BaseGlyph(char c)
{
    if (c >= 'A' && c <= 'Z') return 5 + c - 'A';
    if (c >= 'a' && c <= 'z') return 31 + c - 'a';
    if (c >= '0' && c <= '9') return 57 + c - '0';
    return c == ',' ? 68 : c == '.' ? 69 : c == ':' ? 72 : c == '\'' ? 73 : c == '-' ? 78 :
           c == ';' ? 71 : c == '"' ? 74 : c == '!' ? 75 : c == '?' ? 76 : c == '+' ? 77 : c == '/' ? 80 : c == '<' ? 85 : c == '>' ? 86 : c == '(' ? 83 : c == ')' ? 84 :
           c == '*' ? 79 : c == '=' ? 81 : c == '_' ? 82 : c == '%' ? 87 : c == '#' ? 88 : c == '&' ? 89 : c == '@' ? 90 : -1;
}

static float BaseTextW(const char *s, float k)
{
    const short *r = (const short *)G32(G_SPR_RECTS);
    float w = 0;
    for (; *s; s++) {
        int g = BaseGlyph(*s);
        w += g < 0 ? 8 * k : (r[g * 6 + 2] - r[g * 6]) * k;
    }
    return w;
}

static float BaseText(float x, float y, const char *s, DWORD argb, float k)
{
    const short *r = (const short *)G32(G_SPR_RECTS);
    for (; *s; s++) {
        int g = BaseGlyph(*s);
        if (g < 0) {
            x += 8 * k;
            continue;
        }
        if (s_baseOwn && g - BASE_FIRST < BASE_LETTERS) MenuQuad(BASE_GLYPH + g - BASE_FIRST, x, y + BASE_INK[g - BASE_FIRST][0] * k, k, k, argb);
        else SprQuad((DWORD)g, x, y, k, k, argb);
        x += (r[g * 6 + 2] - r[g * 6]) * k;
    }
    return x;
}

static DWORD Fade(DWORD argb, float t)
{
    return (DWORD)((argb >> 24) * t) << 24 | (argb & 0xFFFFFF);
}

/* text with the game's dark shadow (1 pixel up-left), returns the end */
static float ShadowText(float x, float y, const char *s, DWORD argb, float k, float t)
{
    GameText(x - 1, y - 1, s, Fade(0xFF202020, t), k);
    return GameText(x, y, s, Fade(argb, t), k);
}

/* the pages' bottom line: buttons like the game's (ring + button, text 65 to the right, white over a dark
 * shadow), right-aligned at 1200 and clear of the bar's logo (it ends at 460) */
typedef struct { DWORD btn; const char *what; } Foot;
static void FootDraw(const Foot *foot, DWORD n, float t)
{
    float k = 0.95f, off = 65, gap = 45, w = 0, fx, yy = 643 + 80 * (1 - t), gaps = n > 1 ? (float)(n - 1) : 1.0f;
    DWORD i;
    if (!BaseLoaded()) {
        fx = 84;
        for (i = 0; i < n; i++) {
            fx = GameText(fx, 652, foot[i].btn == BASE_BTN_A ? "A: " : foot[i].btn == BASE_BTN_B ? "B: " : foot[i].btn == BASE_BTN_X ? "X: " : foot[i].btn == BASE_BTN_Y ? "Y: " : foot[i].btn == 194 ? "LB: " : foot[i].btn == 195 ? "RB: " : "RT: ",
                          Fade(0xFFE0E0E0, t), 1.3f);
            fx = GameText(fx, 652, foot[i].what, Fade(0xFFE0E0E0, t), 1.3f) + 40;
        }
        return;
    }
    for (i = 0; i < n; i++) w += off + BaseTextW(foot[i].what, k);
    if (1200 - w - gaps * gap < 480) gap = (1200 - 480 - w) / gaps;
    if (gap < 24) {  /* four prompts (the game shows two): a bit smaller */
        k = 0.88f, off = 56, w = 0;
        for (i = 0; i < n; i++) w += off + BaseTextW(foot[i].what, k);
        gap = (1200 - 480 - w) / gaps;
        if (gap > 45) gap = 45;
        if (gap < 16) gap = 16;
    }
    fx = 1200 - w - (float)(n - 1) * gap;
    for (i = 0; i < n; i++) {
        if (foot[i].btn > BASE_BTN_Y) SprQuad(foot[i].btn, fx - (off > 60 ? 3 : 6), yy + 3, 0.72f, 0.72f, 0xFFFFFFFF);  /* LB RB LT RT: wide, no ring */
        else {
            SprQuad(BASE_BTN_RING, fx, yy, 0.902f, 0.902f, 0xFFFFFFFF);
            SprQuad(foot[i].btn, fx, yy, 0.902f, 0.902f, 0xFFFFFFFF);
        }
        BaseText(fx + off - 1, yy + 6 - 1, foot[i].what, 0xFF202020, k);
        fx = BaseText(fx + off, yy + 6, foot[i].what, 0xFFFFFFFF, k) + gap;
    }
}

/* BGM PLUS-like page: characters left, songs right, the character's song marked. 0.82: drawn like the
 * game's own pages (its bars, titles, see-through boxes, button glyphs), sliding in and out */
static float FitText(float x, float y, const char *s, float w, DWORD argb, float k);
static void MusicDraw(void)
{
    int i, chr = MU_CHARS[s_muChar];
    char v[96];
    float lx = 90, ly = 116, rx = 600, ry = 116, row = 30, t, sl;
    BOOL base = BaseLoaded();
    DWORD boxA = 0xA3;
    if (s_muClosing) {
        if (s_muAnim > 0) s_muAnim--;
    } else if (s_muAnim < MU_ANIM) {
        s_muAnim++;
    }
    t = (float)s_muAnim / MU_ANIM;
    sl = (1.0f - t) * (1.0f - t) * 120.0f;  /* slide distance, easing out */
    if (!base) {  /* no spBase (should not happen): the old flat page */
        MenuBox(0, 0, 1280, 720, Fade(0xB0000000, t));
        boxA = 0;
    } else if (!s_muFromMain) {  /* elsewhere (BACK + LB): dark the screen, the bars are the plugin's */
        MenuBox(0, 0, 1280, 720, Fade(0xB0000000, t));
        SprQuad(BASE_BAR_TOP, 0, -90 * (1 - t), 1, 1, 0xFFFFFFFF);
        SprQuad(BASE_BAR_TOP + 1, 1024, -90 * (1 - t), 1, 1, 0xFFFFFFFF);
        SprQuad(BASE_BAR_BOTTOM, 0, 641 + 80 * (1 - t), 1, 1, 0xFFFFFFFF);
        SprQuad(BASE_BAR_BOTTOM + 1, 1024, 641 + 80 * (1 - t), 1, 1, 0xFFFFFFFF);
        SprQuad(BASE_LOGO, 76, 668 + 80 * (1 - t), 1, 1, 0xFFFFFFFF);
    }  /* from the main menu its own bars stay (Hook_SprCmd hides the rest of it) */
    /* titles: the small one left (square + label), the chrome one right */
    if (s_mmOn) {
        SprQuad(4 << 16 | 100, 75 - sl, 51, 1, 1, Fade(0xFFFFFFFF, t));  /* square + MUSIC, like SETTINGS */
        SprQuad(4 << 16 | 99, 1197 - MUSIC_TITLE_W + sl, 50, 1, 1, Fade(0xFFFFFFFF, t));
    } else {
        GameText(110 - sl, 52, "MUSIC", Fade(0xFFFFFFFF, t), 2.0f);
    }
    /* characters */
    if (boxA) GameBox(lx - 24 - sl, ly - 16, 388, MU_ROWS * row + 26, (DWORD)(boxA * t));
    else MenuBox(lx - 20 - sl, ly - 14, 380, MU_ROWS * row + 24, Fade(0xA0000000, t));
    if (s_muChar < s_muCharTop) s_muCharTop = s_muChar;
    if (s_muChar >= s_muCharTop + MU_ROWS) s_muCharTop = s_muChar - MU_ROWS + 1;
    for (i = s_muCharTop; i < (int)MU_NCHARS && i < s_muCharTop + MU_ROWS; i++) {
        float y = ly + (i - s_muCharTop) * row, x = lx - sl;
        BOOL cur = i == s_muChar;
        if (cur) {
            MenuBox(x - 12, y - 4, 364, row - 2, Fade(s_muFocus == 0 ? 0x90FFFFFF : 0x40FFFFFF, t));
            if (MU_CHARS[i] < BGM_CHARS || MU_CHARS[i] >= BGM_SLOTS) LifebarIcon(MU_CHARS[i] % BGM_SLOTS, x + 362, y - 10, 96.0f, Fade(0xFFFFFFFF, t));
        }
        GameText(x, y, MU_NAME[MU_CHARS[i]], Fade(cur ? (s_muFocus == 0 ? 0xFF101010 : 0xFFFFFFFF) : 0xFFB8B8C8, t), 1.5f);
        if (s_bgmPick[MU_CHARS[i]] >= 0) GameText(x + 330, y, "*", Fade(0xFFFFD24A, t), 1.5f);
    }
    /* songs */
    if (boxA) GameBox(rx - 24 + sl, ry - 16, 628, MU_ROWS * row + 26, (DWORD)(boxA * t));
    else MenuBox(rx - 20 + sl, ry - 14, 620, MU_ROWS * row + 24, Fade(0xA0000000, t));
    {
        static int vis[MAX_SONGS];
        int nv = 0, pos = 0, k;
        float x = rx + sl;
        if (s_muFocus == 0 && MuNow(chr) >= 0) s_muSong = MuNow(chr);   /* the list shows the song of the name on the left */
        if (MuHidden(s_muSong)) s_muSong = MuStep(s_muSong, 1);
        for (k = 0; k < (int)s_numSongs; k++)
            if (!MuHidden(k)) {
                if (k == s_muSong) pos = nv;
                vis[nv++] = k;
            }
        if (pos < s_muSongTop) s_muSongTop = pos;
        if (pos >= s_muSongTop + MU_ROWS) s_muSongTop = pos - MU_ROWS + 1;
        if (s_muSongTop > nv - MU_ROWS) s_muSongTop = nv > MU_ROWS ? nv - MU_ROWS : 0;
        for (k = s_muSongTop; k < nv && k < s_muSongTop + MU_ROWS; k++) {
            float y = ry + (k - s_muSongTop) * row;
            int i2 = vis[k];
            BOOL cur = i2 == s_muSong, set = s_bgmPick[chr] == i2, orig = MuOwn(chr) == i2;
            if (cur) MenuBox(x - 12, y - 4, 604, row - 2, Fade(s_muFocus == 1 ? 0x90FFFFFF : 0x40FFFFFF, t));
            FitText(x, y, SongLabel(i2), i2 == s_muPlaying ? 430.0f : orig ? 462.0f : i2 >= 61 ? 505.0f : 580.0f,
                     Fade(cur && s_muFocus == 1 ? 0xFF101010 : set ? 0xFFFFD24A : orig ? 0xFF9AD0FF : 0xFFFFFFFF, t), 1.5f);
            if (orig) GameText(x + 478, y, "DEFAULT", Fade(cur && s_muFocus == 1 ? 0xFF101010 : 0xFF9AD0FF, t), 1.2f);
            else if (i2 >= 61) GameText(x + 530, y, "NEW", Fade(0xFF7CFC7C, t), 1.2f);
            if (i2 == s_muPlaying) GameText(x + 440, y, ">>", Fade(cur && s_muFocus == 1 ? 0xFF101010 : 0xFF7CFC7C, t), 1.2f);
        }
        if (s_muSongTop > 0) GameText(x + 290, ry - 34, "-", Fade(0xFFFFFFFF, t), 2.0f);
        if (s_muSongTop + MU_ROWS < nv) GameText(x + 290, ry + MU_ROWS * row - 6, "-", Fade(0xFFFFFFFF, t), 2.0f);
    }
    /* the description line: the character's song */
    if (MuNow(chr) < 0) _snprintf(v, sizeof v, "%s: Default", MU_NAME[chr]);
    else _snprintf(v, sizeof v, "%s: %s%s%s", MU_NAME[chr], SongLabel(MuNow(chr)), s_bgmPick[chr] < 0 ? " (Default)" : "", chr >= BGM_SLOTS ? ". It plays in The Crash Club" : "");
    v[sizeof v - 1] = 0;
    if (base) {
        GameBox(50, 604, 1180, 46, (DWORD)(boxA * t));
        BaseText(640 - BaseTextW(v, 0.9f) * 0.5f, 611, v, Fade(0xFFFFFFFF, t), 0.9f);
    } else {
        GameText(640 - GameTextWidth(v, 1.5f) * 0.5f, 615, v, Fade(0xFFFFFFFF, t), 1.5f);
    }
    {
        static const Foot foot[4] = {{BASE_BTN_A, "Set song"}, {BASE_BTN_Y, "Preview"}, {BASE_BTN_X, "Default"}, {BASE_BTN_B, "Back"}};
        FootDraw(foot, 4, t);
    }
}

static void GalleryOpen(void);
static void GalleryDraw(void);
static void GalleryClose(void);
static void GalleryInput(WORD b, WORD pressed, const XINPUT_GAMEPAD *pad);
static void OptionsDraw(void)  /* 0.94: only the music page (the BACK + LB panel is gone; its options are in Settings) */
{
    if (s_muOpen) MusicDraw();
    else if (s_mdOpen) ModsDraw();
    else if (s_glOpen) GalleryDraw();
    else if (s_upOpen) UpdDraw();
}

static void EditorDraw(void)
{
    static const char *const lab[7] = {"Tint red", "Tint green", "Tint blue", "Aura red", "Aura green", "Aura blue",
                                       "Aura strength"};
    char v[64];
    int i;
    float h = 44 + (ED_ROWS - (EdSaveHidden() ? 1 : 0)) * MENU_ROW + 8;
    if (s_edKind == ED_MAT) {
        MatDraw();
        return;
    }
    s_panelW = 420.0f;
    s_panelX = 1280.0f - s_panelW - 50.0f;
    MenuBox(s_panelX, MENU_Y, s_panelW, h, 0xC0101018);
    MenuBox(s_panelX, MENU_Y, s_panelW, 36, 0xFF203048);
    MenuText(s_panelX + 16, MENU_Y + 6, s_edTitle, COL_HEAD);
    for (i = 0; i < 7; i++) {
        float x = i < 3 ? s_edLiveTint[i] : s_edLiveAura[i - 3];
        _snprintf(v, sizeof v, i == 6 ? "%.1f" : "%.2f", x);
        v[sizeof v - 1] = 0;
        MenuRow(i, lab[i], v);
    }
    MenuRow(ED_RESET, "Reset to Alpha-152's colors", NULL);
    if (!EdSaveHidden()) MenuRow(ED_SAVE, "Save", NULL);
    MenuRow(ED_SAVE_NEW, "Save as new costume", NULL);
    MenuRow(ED_CLOSE, "Close", NULL);
    /* swatches left of the panel: the tint, and the aura as the shader adds it */
    MenuBox(s_panelX - 56, MENU_Y + 44, 44, 3 * MENU_ROW - 4, FloatToColor(s_edLiveTint[0], s_edLiveTint[1], s_edLiveTint[2]));
    MenuBox(s_panelX - 56, MENU_Y + 44 + 3 * MENU_ROW, 44, 4 * MENU_ROW - 4,
            FloatToColor(s_edLiveAura[0] * s_edLiveAura[3] / 10.0f, s_edLiveAura[1] * s_edLiveAura[3] / 10.0f,
                         s_edLiveAura[2] * s_edLiveAura[3] / 10.0f));
    MenuBox(60, 720 - 70, 1160, 34, 0xA0101018);
    MenuSaveLine(76, 720 - 66, "D-pad: choose / change   R-stick: turn   LT / RT: zoom   A: select   B: close");
}

/* -------------------------------------------------------------- behaviour --- */

static float Clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static void EditorAlphaColors(void)
{
    s_edLiveTint[0] = 0.9f, s_edLiveTint[1] = 1.0f, s_edLiveTint[2] = 1.0f, s_edLiveTint[3] = 1.0f;
    s_edLiveAura[0] = 0.1f, s_edLiveAura[1] = 0.4f, s_edLiveAura[2] = 0.3f, s_edLiveAura[3] = 10.0f;
}

/* the name of a game file without folder and extension (aya01 for D:\dat\char\aya01\aya01.tpr) */
static void FileBase(DWORD file, char *out, DWORD size)
{
    const char *name = file < NUM_GAME_FILES ? (const char *)G32(G_FILE_NAMES + file * 4)
                     : IsMod(file) ? s_files[file - MOD_FILE_BASE].name : NULL;
    const char *slash, *dot;
    DWORD n;
    out[0] = 0;
    if (!name || file == FILE_NONE) return;
    slash = strrchr(name, '\\');
    if (slash) name = slash + 1;
    dot = strrchr(name, '.');
    n = dot ? (DWORD)(dot - name) : (DWORD)strlen(name);
    if (n >= size) n = size - 1;
    memcpy(out, name, n);
    out[n] = 0;
}

/* the costume under player p is loaded and idle (the editor may open) */
static BOOL EditorReady(DWORD p)
{
    DWORD chr = G8(G_FIGHTER_SETUP + p * 0x9C + 0x41), cos = G8(G_FIGHTER_SETUP + p * 0x9C + 0x42);
    if (G8(G_FIGHTER_SETUP + p * 0x9C + 0x61) != p) return FALSE;
    if (G8(G_LOAD_STATE + p * 0x2C) != 0xFF || !G32(G_MODEL_RES + p * 4)) return FALSE;
    return chr < NUM_CHARS && cos < MAX_COSTUMES && G8(G_DRAWN_CHAR + p * 8) == chr &&
           G8(G_LOAD_STATE + p * 0x2C + 3) == chr && G8(G_LOAD_STATE + p * 0x2C + 4) == cos;
}

/* both editors: the costume under player p, its section / files; s_menuOpen stays FALSE */
static void EdOpenCommon(DWORD user, DWORD p, DWORD kind)
{
    DWORD chr = G8(G_FIGHTER_SETUP + p * 0x9C + 0x41), cos = G8(G_FIGHTER_SETUP + p * 0x9C + 0x42), list;
    s_edKind = kind;
    s_edPlayer = p;
    s_edChr = chr;
    s_edCos = cos;
    s_edLook = s_look_idx[chr][cos];
    /* the costume's own section, else the game's files (for a new section) */
    s_edSection[0] = s_edModel[0] = s_edExtra[0] = 0;
    if (s_entry_sec[chr][cos]) {
        strncpy(s_edSection, s_sec_names[s_entry_sec[chr][cos] - 1], sizeof s_edSection - 1);
        s_edSection[sizeof s_edSection - 1] = 0;
    }
    list = G32(G_CHAR_FILE_TABLE + chr * 8 + 4);
    if (list && MmIsAddressValid((PVOID)list)) {
        char et[24], ec[24];
        FileBase(G16(list + cos * 8), s_edModel, sizeof s_edModel);
        FileBase(G16(list + cos * 8 + 4), et, sizeof et);
        FileBase(G16(list + cos * 8 + 6), ec, sizeof ec);
        if (et[0]) _snprintf(s_edExtra, sizeof s_edExtra, "%s|%s", et, ec[0] ? ec : et);
        s_edExtra[sizeof s_edExtra - 1] = 0;
    }
    s_menuUndrawn = 0;
    s_menuOwner = user;
    s_menuRow = 0;
    s_menuBlock[user] = TRUE;
    s_camYaw = 0.0f;
    s_camZoom = 1.0f;
    s_camLift = 0.0f;
    Trace(TRACE_MENU, 6, user, chr, cos);
}

static void EditorOpen(DWORD user, DWORD p)
{
    DWORD li;
    EdOpenCommon(user, p, ED_ALPHA);
    li = s_edLook;
    if (li) {
        memcpy(s_edLiveTint, s_look_tint[li - 1], sizeof s_edLiveTint);
        memcpy(s_edLiveAura, s_look_refract[li - 1], sizeof s_edLiveAura);
        s_edLiveTint[3] = 1.0f;
    } else {
        EditorAlphaColors();
    }
    _snprintf(s_edTitle, sizeof s_edTitle, "%s%s", s_edSection[0] ? s_edSection : s_edModel,
              li ? "" : "  (Alpha look)");
    s_edTitle[sizeof s_edTitle - 1] = 0;
    /* the Alpha look at once: the slot's flag (normal draw skips it, the select draw takes it) */
    s_edOldFlag = G8(G_SLOT_FLAGS + p * 8);
    if (s_edChr != ALPHA_CHAR) G8(G_SLOT_FLAGS + p * 8) = 1;
    s_edLivePlayer = p;
    s_menuOpen = TRUE;
}

/* the material editor: every mesh of the costume's model and extra part (shader 7, the
 * shadow meshes, left out); base = the game's values (before material = lines) */
static void MatEditorOpen(DWORD user, DWORD p)
{
    DWORD part, o, m, n, mc, tbl, i;
    s_mpN = s_mpSel = 0;
    for (part = 0; part < 2; part++) {
        if (!(tbl = MatGeo(p, part, &n))) continue;
        for (o = 0; o < n; o++) {
            MatMesh(tbl, o, 0, &mc);
            for (m = 0; m < mc && s_mpN < MAX_MAT_PARTS; m++) {
                DWORD mesh = MatMesh(tbl, o, m, NULL), col;
                MatPart *mp;
                if (!mesh || G32(mesh + 0x30) == 7 || !(col = MatCol(mesh))) continue;
                mp = &s_mp[s_mpN++];
                mp->part = (BYTE)part;
                mp->obj = (WORD)o;
                mp->mesh = (BYTE)m;
                mp->col = col;
                MatGet(col, mp->start);
                memcpy(mp->base, mp->start, sizeof mp->base);
                for (i = 0; i < s_touchN[p]; i++)
                    if (s_touch[p][i].col == col) memcpy(mp->base, s_touch[p][i].orig, sizeof mp->base);
            }
        }
    }
    if (!s_mpN) return;
    EdOpenCommon(user, p, ED_MAT);
    _snprintf(s_edTitle, sizeof s_edTitle, "%s  (materials)", s_edSection[0] ? s_edSection : s_edModel);
    s_edTitle[sizeof s_edTitle - 1] = 0;
    s_menuOpen = TRUE;
}

static void EditorClose(void)
{
    DWORD p = s_edPlayer;
    if (s_edKind == ED_MAT) {
        /* back to what the costume had (a Save is applied again by MatService) */
        DWORD ls = G_LOAD_STATE + p * 0x2C, i;
        s_menuOpen = FALSE;
        if (G8(ls) == 0xFF && G8(ls + 3) == s_edChr && G8(ls + 4) == s_edCos)
            for (i = 0; i < s_mpN; i++) MatPut(s_mp[i].col, s_mp[i].start);
        s_menuBlock[s_menuOwner] = TRUE;
        Trace(TRACE_MENU, 2, s_menuUndrawn, 0, 0);
        return;
    }
    s_menuOpen = FALSE;
    s_edLivePlayer = 0xFF;
    /* back to the costume's own look while that costume is still the one loaded */
    if (p < 2 && G8(G_DRAWN_CHAR + p * 8) == s_edChr && s_edChr != ALPHA_CHAR && !s_edLook)
        G8(G_SLOT_FLAGS + p * 8) = s_edOldFlag;
    s_menuBlock[s_menuOwner] = TRUE;
    Trace(TRACE_MENU, 2, s_menuUndrawn, 0, 0);
}

/* game thread: what the save on the plugin thread needs */
static void EditorRequestSave(DWORD what)
{
    s_saveKind = ED_ALPHA;
    s_kbWhat = SAVE_NEW;
    memcpy(s_saveTint, s_edLiveTint, sizeof s_saveTint);
    memcpy(s_saveAura, s_edLiveAura, sizeof s_saveAura);
    strcpy(s_saveSection, s_edSection);
    strcpy(s_saveModel, s_edModel);
    strcpy(s_saveExtra, s_edExtra);
    s_saveChr = s_edChr;
    s_saveCos = s_edCos;
    _snprintf(s_saveBase, sizeof s_saveBase, "%s_alpha", s_edSection[0] ? s_edSection : s_edModel[0] ? s_edModel : "costume");
    s_saveBase[sizeof s_saveBase - 1] = 0;
    if (what == SAVE_LOOK && s_edLook) {
        /* this session uses the new colors as well */
        memcpy(s_look_tint[s_edLook - 1], s_edLiveTint, sizeof s_edLiveTint);
        memcpy(s_look_refract[s_edLook - 1], s_edLiveAura, sizeof s_edLiveAura);
        s_look_colors[s_edLook - 1] = 1;
    }
    if (what == SAVE_NEW) {
        if (!s_kbState) s_kbState = 1;  /* the name first (KeyboardService) */
    } else {
        s_saveRequest |= what & SAVE_NEW ? SAVE_NEW : what;
    }
}

/* game thread: the changed meshes (live value != the game's) for the save */
static void MatRequestSave(DWORD what)
{
    DWORD i, n = 0, chr = s_edChr, sec, idx;
    for (i = 0; i < s_mpN && n < MAX_MAT_PARTS; i++) {
        float v[4];
        MatGet(s_mp[i].col, v);
        if (!memcmp(v, s_mp[i].base, sizeof v)) continue;
        s_saveMat[n].part = s_mp[i].part;
        s_saveMat[n].obj = s_mp[i].obj;
        s_saveMat[n].mesh = s_mp[i].mesh;
        memcpy(s_saveMat[n].spec, v, sizeof v);
        n++;
    }
    s_saveMatN = n;
    s_saveKind = ED_MAT;
    strcpy(s_saveSection, s_edSection);
    strcpy(s_saveModel, s_edModel);
    strcpy(s_saveExtra, s_edExtra);
    s_saveChr = s_edChr;
    s_saveCos = s_edCos;
    _snprintf(s_saveBase, sizeof s_saveBase, "%s_mat", s_edSection[0] ? s_edSection : s_edModel[0] ? s_edModel : "costume");
    s_saveBase[sizeof s_saveBase - 1] = 0;
    if (what == SAVE_MAT) {
        /* this session uses them as well: every list entry of the section (hair variants) */
        sec = s_entry_sec[chr][s_edCos];
        for (i = 0; i < s_num_mat;) {
            if (s_mat[i].chr == chr && s_entry_sec[chr][s_mat[i].idx] == sec) s_mat[i] = s_mat[--s_num_mat];
            else i++;
        }
        for (idx = 0; idx < MAX_COSTUMES; idx++)
            if (s_entry_sec[chr][idx] == sec)
                for (i = 0; i < n; i++) MatAdd(chr, idx, &s_saveMat[i]);
        /* the editor's start values are these now (Close keeps them) */
        for (i = 0; i < s_mpN; i++) MatGet(s_mp[i].col, s_mp[i].start);
        s_saveRequest |= SAVE_MAT;
    } else {
        s_kbWhat = SAVE_MAT_NEW;
        if (!s_kbState) s_kbState = 1;  /* the name first (KeyboardService) */
    }
}

static void MatAdjust(int dir, BOOL fast)
{
    MatPart *mp = &s_mp[s_mpSel < s_mpN ? s_mpSel : 0];
    if (!s_mpN) return;
    if (s_menuRow == MR_PART) {
        int n = (int)s_mpN, k = (int)s_mpSel + dir * (fast ? 10 : 1);
        while (k < 0) k += n;
        s_mpSel = (DWORD)(k % n);
    } else if (s_menuRow >= MR_RED && s_menuRow <= MR_POWER) {
        float v[4];
        int c = s_menuRow - MR_RED;
        MatGet(mp->col, v);
        if (c == 3) v[3] = Clamp(v[3] + dir * (fast ? 5.0f : 1.0f), 0.0f, 200.0f);
        else v[c] = Clamp(v[c] + dir * (fast ? 0.05f : 0.01f), 0.0f, 4.0f);
        MatPut(mp->col, v);
    }
}

static void MatChoose(void)
{
    if (s_menuRow == MR_RESET) {
        if (s_mpSel < s_mpN) MatPut(s_mp[s_mpSel].col, s_mp[s_mpSel].base);
    } else if (s_menuRow == MR_SAVE && !EdSaveHidden()) {
        MatRequestSave(SAVE_MAT);
    } else if (s_menuRow == MR_SAVE_NEW) {
        s_saveWantName[0] = 0;
        MatRequestSave(SAVE_MAT_NEW);
    } else if (s_menuRow == MR_CLOSE) {
        EditorClose();
    } else if (s_menuRow != MR_PART) {
        MatAdjust(1, FALSE);
    }
}

/* the flashing mesh: its diffuse / ambient go white every other 180 ms; given back when
 * another mesh is chosen or the editor closes (only while that costume is still loaded) */
static void MatFlashSet(DWORD col)
{
    DWORD k, ls = G_LOAD_STATE + s_flashP * 0x2C;
    if (s_flashCol == col) return;
    if (s_flashCol && G8(ls) == 0xFF && G8(ls + 3) == s_flashChr && G8(ls + 4) == s_flashCos &&
        MmIsAddressValid((PVOID)s_flashCol))
        for (k = 0; k < 8; k++) FV(s_flashCol + k * 4) = s_flashSave[k];
    s_flashCol = col;
    if (col) {
        s_flashP = s_edPlayer, s_flashChr = s_edChr, s_flashCos = s_edCos;
        for (k = 0; k < 8; k++) s_flashSave[k] = FV(col + k * 4);
    }
}

static void MatFlash(void)
{
    DWORD k;
    BOOL on;
    if (!s_menuOpen || s_edKind != ED_MAT || s_mpSel >= s_mpN) {
        MatFlashSet(0);
        return;
    }
    MatFlashSet(s_mp[s_mpSel].col);
    on = (GetTickCount() / 180) & 1;
    for (k = 0; k < 8; k++) FV(s_flashCol + k * 4) = on && (k & 3) != 3 ? 3.0f : s_flashSave[k];
}

/* every frame (EFF_Update hook): each player slot gets the material = lines of the costume it
 * has loaded; a mesh a line no longer covers (another costume with the same files) gets the
 * game's value back; a reloaded model (values not what was written) is left alone */
static void MatService(void)
{
    DWORD p, i, k;
    MatFlash();
    for (p = 0; p < 4; p++) {
        DWORD ls = G_LOAD_STATE + p * 0x2C, chr, idx, n = s_touchN[p];
        MatTouch *t = s_touch[p];
        if (!n && !s_num_mat) continue;
        if (s_menuOpen && s_edKind == ED_MAT && s_edPlayer == p) continue;
        for (i = 0; i < n;) {
            float cur[4];
            if (!MmIsAddressValid((PVOID)t[i].col)) {
                t[i] = t[--n];
                continue;
            }
            MatGet(t[i].col, cur);
            if (memcmp(cur, t[i].wrote, sizeof cur)) t[i] = t[--n];
            else t[i++].keep = 0;
        }
        s_touchN[p] = n;
        if (G8(ls) != 0xFF) continue;
        chr = G8(ls + 3);
        idx = G8(ls + 4);
        for (k = 0; k < s_num_mat; k++) {
            const MatEdit *e = &s_mat[k];
            DWORD col;
            if (e->chr != chr || e->idx != idx) continue;
            if (!(col = MatColors(p, e->m.part, e->m.obj, e->m.mesh))) continue;
            for (i = 0; i < n && t[i].col != col; i++) {}
            if (i == n) {
                if (n >= MAT_TOUCH) continue;
                t[i].col = col;
                MatGet(col, t[i].orig);
                n++;
            }
            MatPut(col, e->m.spec);
            memcpy(t[i].wrote, e->m.spec, sizeof t[i].wrote);
            t[i].keep = 1;
        }
        for (i = 0; i < n;) {
            if (!t[i].keep) {
                MatPut(t[i].col, t[i].orig);
                t[i] = t[--n];
            } else {
                i++;
            }
        }
        s_touchN[p] = n;
    }
}

static void MenuAdjust(int dir, BOOL fast)
{
    if (s_edKind == ED_MAT) {
        MatAdjust(dir, fast);
        return;
    }
    if (s_menuRow < ED_VALUES) {
        float step = s_menuRow == 6 ? (fast ? 2.0f : 0.5f) : (fast ? 0.05f : 0.01f);
        float *x = s_menuRow < 3 ? &s_edLiveTint[s_menuRow] : &s_edLiveAura[s_menuRow - 3];
        *x = Clamp(*x + dir * step, 0.0f, s_menuRow == 6 ? 40.0f : 2.0f);
    }
}

static void MenuChoose(void)
{
    if (s_edKind == ED_MAT) {
        MatChoose();
        return;
    }
    if (s_menuRow == ED_RESET) EditorAlphaColors();
    else if (s_menuRow == ED_SAVE && !EdSaveHidden()) {
        EditorRequestSave(SAVE_LOOK);  /* the costume's own alpha_tint / alpha_aura */
    } else if (s_menuRow == ED_SAVE_NEW) {
        s_saveWantName[0] = 0;
        EditorRequestSave(SAVE_NEW);
    }
    else if (s_menuRow == ED_CLOSE) EditorClose();
    else MenuAdjust(1, FALSE);
}

#define MENU_DIRS (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)

#include "photo.c"
#include "viewer.c"
#include "wet.c"

/* game thread: the costume just saved as a new section is a new select slot now. It uses
 * the files of the costume it was made from (the same list entry), so it fits the buffers
 * as that one does; it gets its own Alpha-look colors, the section name for later saves,
 * and the select screen's costume count (83103000 + player * 0x19 + char) goes up. */
#define G_SEL_COUNTS T(0x83103000)
static void EditorAddSlot(void)
{
    DWORD c = s_saveChr, cos = s_saveCos, src, idx, li, k;
    WORD entry[4];
    if (c >= NUM_CHARS || cos >= MAX_COSTUMES) return;
    src = G32(G_CHAR_FILE_TABLE + c * 8 + 4);
    if (!src || !MmIsAddressValid((PVOID)src)) return;
    for (k = 0; k < 4; k++) entry[k] = G16(src + cos * 8 + k * 2);
    CopyTables(c);
    if (s_list_len[c] >= MAX_COSTUMES || s_costumes[c] >= MAX_COSTUMES || s_map_len[c] >= MAX_COSTUME_MAP ||
        (s_saveKind != ED_MAT && s_num_looks >= MAX_LOOKS) || s_num_secs >= MAX_SECS) {
        Trace(TRACE_MENU, 8, c, 0, 0);
        return;
    }
    idx = s_list_len[c];
    for (k = 0; k < 4; k++) s_list[c][idx * 4 + k] = entry[k];
    s_map[c][s_map_len[c]++] = (BYTE)idx;
    s_hair[c][s_costumes[c]] = 1;
    if (s_saveKind == ED_MAT) {
        /* the source's Alpha look (if any) stays; its material lines are the saved ones */
        li = s_look_idx[c][cos];
        if (li) {
            s_look_idx[c][idx] = (WORD)li;
            if (c != ALPHA_CHAR) s_look_flag[(c << 8) + idx] = 1;
        }
        for (k = 0; k < s_saveMatN; k++) MatAdd(c, idx, &s_saveMat[k]);
    } else {
        li = s_num_looks++;
        memcpy(s_look_tint[li], s_saveTint, sizeof s_saveTint);
        s_look_tint[li][3] = 1.0f;
        memcpy(s_look_refract[li], s_saveAura, sizeof s_saveAura);
        s_look_colors[li] = 1;
        s_look_idx[c][idx] = (WORD)(li + 1);
        if (c != ALPHA_CHAR) s_look_flag[(c << 8) + idx] = 1;
    }
    strncpy(s_sec_names[s_num_secs], s_slotName, sizeof s_sec_names[0] - 1);
    s_entry_sec[c][idx] = (WORD)++s_num_secs;
    s_list_len[c]++;
    s_costumes[c]++;
    s_cosNew[c]++;                 /* last in the list for now: the cursors keep their costumes */
    /* the game reads the plugin's copies (also for a character that had none before) */
    ApplyVisible();
    for (k = 0; k < 4; k++) G8(G_SEL_COUNTS + k * 0x19 + c) = CosCount(c);
    Trace(TRACE_MENU, 7, c, idx, s_costumes[c]);
}


/* ---- MUSIC entry of the main menu (Rev 1) ----
 * The menu's items: 14 records of 0x1C bytes at 82C33428 {id, ?, 0x0004 label rect, 0x0005 picture x2,
 * description message, shown}, put in the menu object 831037A0 (+0 state, +0xC highlighted id, +0x14 items,
 * +0x18 count) by 8252DAB8. An id past 13 starts nothing (8252E058 gives -1), so A on MUSIC is the plugin's.
 * Label rects of sprite group 4: 98 x {x0, y0, x1, y1, group, image} via the pointer at 82C77D18. */
#define MM_ITEMS    0x82C33428
#define MM_OBJ      0x831037A0
#define MM_SCENES   0x8310B618  /* scene manager: byte 0 the scene, +0x44 its records (36 bytes, +4 update) */
#define MM_UPDATE   0x8252DE00
#define MM_RECTS    0x82C77D18
#define MM_MSGS     0x82F53BB8  /* messages: 32 bytes each (8 languages) */
#define MM_ID       14          /* MUSIC */
#define MM_ID_MODS  15          /* 0.99 */
#define MM_ID_GALLERY 16        /* 1.32 */
#define MM_OWN      3
#include "pause.c"
static DWORD s_mmItems[(14 + MM_OWN) * 7];
static WORD s_mmRects[108 * 6];  /* 98 MUSIC label, 99 title, 100 small title, 101 MODS label, 102, 103, 104 GALLERY label, 105, 106, 107 the small titles' square */
static DWORD s_mmMsgBuf[8 + 8 * MM_OWN];
static const WCHAR MM_DESC_EN[] = L"Choose the fight music of each character.";
static const WCHAR MM_DESC_FR[] = L"Choisissez la musique de combat de chaque personnage.";
static const WCHAR MM_DESC_DE[] = L"W\x00E4hle die Kampfmusik f\x00FCr jeden Charakter.";
static const WCHAR MM_DESC_IT[] = L"Scegli la musica di combattimento di ogni personaggio.";
static const WCHAR MM_DESC_ES[] = L"Elige la m\x00FAsica de combate de cada personaje.";

static const WCHAR MD_DESC_EN[] = L"Turn mods on and off, and download new ones.";
static const WCHAR MD_DESC_FR[] = L"Activez les mods et t\x00E9l\x00E9" L"chargez-en de nouveaux.";
static const WCHAR MD_DESC_DE[] = L"Mods ein- und ausschalten und neue herunterladen.";
static const WCHAR MD_DESC_IT[] = L"Attiva i mod e scaricane di nuovi.";
static const WCHAR MD_DESC_ES[] = L"Activa los mods y descarga otros nuevos.";
static const WCHAR GL_DESC_EN[] = L"Look at your pictures.";
static const WCHAR GL_DESC_FR[] = L"Regardez vos images.";
static const WCHAR GL_DESC_DE[] = L"Sieh dir deine Bilder an.";
static const WCHAR GL_DESC_IT[] = L"Guarda le tue immagini.";
static const WCHAR GL_DESC_ES[] = L"Mira tus im\x00E1" L"genes.";
static const WCHAR *const MM_DESC[MM_OWN][5] = {{MM_DESC_EN, MM_DESC_FR, MM_DESC_DE, MM_DESC_IT, MM_DESC_ES},
                                                {MD_DESC_EN, MD_DESC_FR, MD_DESC_DE, MD_DESC_IT, MD_DESC_ES},
                                                {GL_DESC_EN, GL_DESC_FR, GL_DESC_DE, GL_DESC_IT, GL_DESC_ES}};

/* 0.81-0.82: the sprite builder hook (it logged the main menu layout; now it hides the main menu
 * under the music page) */
__declspec(naked) static void Tramp_SprCmd(void)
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
        li r3, 117  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_SetPick(void)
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
        li r3, 122  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_MenuInit(void)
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
        li r3, 123  /* never runs; keeps the slots distinct */
        blr
    }
}

typedef DWORD (*SprCmdFn)(DWORD buf, void *node, DWORD no_anchor);

static BOOL MainMenuScene(void)
{
    signed char scene = *(volatile signed char *)MM_SCENES;
    DWORD recs = G32(MM_SCENES + 0x44);
    return scene >= 0 && MmIsAddressValid((void *)(recs + scene * 36 + 4)) && G32(recs + scene * 36 + 4) == MM_UPDATE;
}

/* 0.82: under the music page (opened from the main menu) the main menu's own sprites are not drawn,
 * but for its bars and logo (the game's callers skip a sprite this returns 0 for) */
static DWORD Hook_SprCmd(DWORD buf, void *node, DWORD no_anchor)
{
    DWORD id = ((const DWORD *)node)[1];
    if (!s_ownQuad && (s_muOpen || s_mdOpen || s_glOpen) && s_muFromMain && s_muAnim * 2 >= MU_ANIM && id != BASE_LOGO &&
        (id < BASE_BAR_TOP || id > BASE_BAR_BOTTOM + 1) && MainMenuScene())
        return 0;
    return ((SprCmdFn)Tramp_SprCmd)(buf, node, no_anchor);
}

/* 1.0: room for two more icons in the main menu's sprite slot 5: longer copies of its rects and handles
 * (MenuIconLoad, mods_draw.c, brings the picture) */
#define IC_RECTS 23      /* 82C70580 - 82C70694 */
#define IC_SPRITES 18
#define IC_OWN 2
static short s_icRects[(IC_RECTS + IC_OWN) * 6];
static DWORD s_icHandles[(IC_SPRITES + IC_OWN) * 2];
static BOOL s_mmIcon;
static void MenuIconInstall(void)
{
    DWORD h = G32(G_SPR_HANDLES + 5 * 4), k;
    short *r = s_icRects + IC_RECTS * 6;
    if (G32(G_SPR_RECTS + 5 * 4) != 0x82C70580 || h != 0x83048D48 || G16(G_SPR_SLOT_STATE + 5 * 8) != IC_SPRITES) {
        Log("main menu: other icon tables than expected, MODS and GALLERY keep the tools");
        return;
    }
    memcpy(s_icRects, (void *)0x82C70580, IC_RECTS * 12);
    memcpy(s_icHandles, (void *)h, IC_SPRITES * 8);
    /* until MenuIconLoad has the pictures they look like SETTINGS */
    for (k = 0; k < IC_OWN; k++, r += 6) {
        DWORD *it = s_mmItems + (15 + k) * 7, was = it[3] & 0xFFFF;
        memcpy(r, s_icRects + was % IC_RECTS * 6, 12);
        it[3] = it[4] = 5 << 16 | (IC_RECTS + k);
    }
    G32(G_SPR_HANDLES + 5 * 4) = (DWORD)s_icHandles;
    G32(G_SPR_RECTS + 5 * 4) = (DWORD)s_icRects;
    __dcbst(0, (void *)(G_SPR_HANDLES + 5 * 4)), __dcbst(0, (void *)(G_SPR_RECTS + 5 * 4));
    s_mmIcon = TRUE;
}

static void MainMenuInstall(void)
{
    DWORD *msg, k, n;
    if (g_build != BUILD_REV1 || !CodeIs(0x8252DAD4, 0x3D6082C3) || !CodeIs(0x8252DAD8, 0x392B3428) ||
        !CodeIs(0x8252DB64, 0x3960000E) || G32(MM_RECTS) != 0x82C700E8) {
        Log("main menu: no MUSIC entry (only on Rev 1)");
        return;
    }
    memcpy(s_mmItems, (void *)MM_ITEMS, 14 * 0x1C);
    memcpy(s_mmRects, (void *)0x82C700E8, 98 * 12);
    for (n = 0; n < MM_OWN * 3 + 1; n++) {
        static const WORD place[MM_OWN * 3 + 1][5] = {   /* x, y, w, h, image */
            {MUSIC_LABEL_X, MUSIC_LABEL_Y, MUSIC_LABEL_W, LABEL_H, 3}, {MUSIC_TITLE_X, MUSIC_TITLE_Y, MUSIC_TITLE_W, TITLE_H, 2},
            {MUSIC_HEAD_X, MUSIC_HEAD_Y, MUSIC_HEAD_W, HEAD_H, 5},
            {MODS_LABEL_X, MODS_LABEL_Y, MODS_LABEL_W, LABEL_H, 3}, {MODS_TITLE_X, MODS_TITLE_Y, MODS_TITLE_W, TITLE_H, 2},
            {MODS_HEAD_X, MODS_HEAD_Y, MODS_HEAD_W, HEAD_H, 5},
            {GALLERY_LABEL_X, GALLERY_LABEL_Y, GALLERY_LABEL_W, LABEL_H, 3}, {GALLERY_TITLE_X, GALLERY_TITLE_Y, GALLERY_TITLE_W, TITLE_H, 2},
            {114, 6 * HEAD_H, 198, HEAD_H, 5}, {0, 6 * HEAD_H, 41, HEAD_H, 5}};    /* the game's own CG GALLERY */
        WORD *q = s_mmRects + (98 + n) * 6;
        q[0] = place[n][0], q[1] = place[n][1];
        q[2] = (WORD)(place[n][0] + place[n][2]), q[3] = (WORD)(place[n][1] + place[n][3]);
        q[4] = 4, q[5] = place[n][4];
    }
    /* message entries the game's lookup (82388170: table + (id * 8 + language) * 4) reaches */
    k = ((DWORD)s_mmMsgBuf & ~31u) + (MM_MSGS & 31);
    if (k < (DWORD)s_mmMsgBuf) k += 32;
    for (n = 0; n < MM_OWN; n++) {
        DWORD *it = s_mmItems + (14 + n) * 7;
        msg = (DWORD *)k + n * 8;
        msg[0] = msg[1] = msg[6] = msg[7] = (DWORD)MM_DESC[n][0];
        msg[2] = (DWORD)MM_DESC[n][1], msg[3] = (DWORD)MM_DESC[n][2], msg[4] = (DWORD)MM_DESC[n][3], msg[5] = (DWORD)MM_DESC[n][4];
        memcpy(it, (void *)(MM_ITEMS + 6 * 0x1C), 0x1C);  /* like SETTINGS */
        it[0] = MM_ID + n;
        it[1] = 0x02020000;
        it[2] = 0x00040000 | (98 + n * 3);
        it[5] = (k + n * 32 - MM_MSGS) >> 5;
        it[6] = 0;
    }
    G32(MM_RECTS) = (DWORD)s_mmRects;
    __dcbst(0, (void *)MM_RECTS);
    k = (DWORD)s_mmItems;
    WriteCode(0x8252DAD4, 0x3D600000 | (((k + 0x8000) >> 16) & 0xFFFF));
    WriteCode(0x8252DAD8, 0x392B0000 | (k & 0xFFFF));
    WriteCode(0x8252DB64, 0x39600000 | (14 + MM_OWN));
    s_mmOn = TRUE;
    MenuIconInstall();
    if (CodeIs(0x823BF210, 0x7D8802A6) && CodeIs(0x823BF21C, 0x7C9E2378))
        InstallHook(T(0x823BF210), (DWORD)Hook_SprCmd, (DWORD)Tramp_SprCmd);
    Log("main menu: MUSIC and MODS entries added (items %u, %u), GALLERY (%u)", MM_ID, MM_ID_MODS, MM_ID_GALLERY);
}

/* the main menu runs and MUSIC is highlighted */
static BOOL MainMenuOn(DWORD id)
{
    signed char scene;
    DWORD recs;
    if (!s_mmOn) return FALSE;
    scene = *(volatile signed char *)MM_SCENES;
    recs = G32(MM_SCENES + 0x44);
    if (scene < 0 || !MmIsAddressValid((void *)(recs + scene * 36 + 4))) return FALSE;
    return G32(recs + scene * 36 + 4) == MM_UPDATE && G32(MM_OBJ) == 0 && G32(MM_OBJ + 0x14) == (DWORD)s_mmItems &&
           G32(MM_OBJ + 0xC) == id;
}

/* Xenos tiled texel index (8-bit texels) */
static DWORD TiledOff8(DWORD x, DWORD y, DWORD width)
{
    DWORD aligned = (width + 31) & ~31u, macro, micro, off;
    macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << 7;
    micro = (x & 7) + ((y & 6) << 2);
    off = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << 3) + ((y & 1) << 4);
    return ((off & ~511u) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6);
}

/* plugin thread: once the label picture is read, the MUSIC letters go in its free corner (again if the
 * read was still going); stops checking after some passes */
static BOOL LabelDone(const BYTE *t, DWORD pitch, DWORD x, DWORD y, BYTE v) { return t[TiledOff8(x, y, pitch)] == v; }
static void LabelCopy(BYTE *t, DWORD pitch, DWORD h, DWORD dx, DWORD dy, const LabelPiece *p, DWORD n)
{
    DWORD x, y;
    for (; n--; dx += p->w, p++)
        for (y = 0; y < h; y++)
            for (x = 0; x < p->w; x++)
                t[TiledOff8(dx + x, dy + y, pitch)] = p->sy == 0xFFFF ? 0 : t[TiledOff8(p->sx + x, p->sy + y, pitch)];
}
#define LABEL_DONE(n, k, t) LabelDone(t, k##_PITCH, n##_##k##_DONE_X, n##_##k##_DONE_Y, n##_##k##_DONE_V)
#define LABEL_COPY(n, k, t) LabelCopy(t, k##_PITCH, k##_H, n##_##k##_X, n##_##k##_Y, n##_##k, sizeof n##_##k / sizeof n##_##k[0])
static void MusicLabelService(void)
{
    BYTE *t, *t2, *t5;
    DWORD o;
    if (!s_mmOn || !s_selcmn) return;
    t = (BYTE *)s_selcmn + LABEL_TEXELS;
    if (++s_selcmnPasses > 2000 || !MmIsAddressValid(t) || !MmIsAddressValid(t + 0x3FFFF)) {
        s_selcmn = 0;
        return;
    }
    if (t[LABEL_CHECK] != LABEL_CHECK_V) return;
    t2 = (BYTE *)s_selcmn + TITLE_TEXELS;  /* image 2 (before image 3 in the file: read too) */
    t5 = (BYTE *)s_selcmn + HEAD_TEXELS;   /* image 5 (after it: its own check) */
    if (!MmIsAddressValid(t5 + 0x3FFFF) || t5[HEAD_CHECK] != HEAD_CHECK_V) return;
    if (LABEL_DONE(MUSIC, LABEL, t) && LABEL_DONE(MUSIC, TITLE, t2) && LABEL_DONE(MUSIC, HEAD, t5) &&
        LABEL_DONE(MODS, LABEL, t) && LABEL_DONE(MODS, TITLE, t2) && LABEL_DONE(MODS, HEAD, t5) &&
        LABEL_DONE(GALLERY, LABEL, t) && LABEL_DONE(GALLERY, TITLE, t2))
        return;
    LABEL_COPY(MUSIC, LABEL, t), LABEL_COPY(MUSIC, TITLE, t2), LABEL_COPY(MUSIC, HEAD, t5);
    LABEL_COPY(MODS, LABEL, t), LABEL_COPY(MODS, TITLE, t2), LABEL_COPY(MODS, HEAD, t5);
    LABEL_COPY(GALLERY, LABEL, t), LABEL_COPY(GALLERY, TITLE, t2);
    for (o = 0; o < 0x40000; o += 128) __dcbst(0, t + o), __dcbst(0, t2 + o), __dcbst(0, t5 + o);
    __sync();
}

static void OptionsClose(void)
{
    DWORD c;
    s_optOpen = FALSE;
    s_muFromMain = FALSE;
    s_muClosing = FALSE;
    if (s_sv && s_pageSong && s_playHooked) s_songHold = TRUE;     /* to the model viewer: the song goes on */
    else if (s_mdOpen || s_glOpen) PageSongEnd();
    if (s_muOpen) MuStopPreview();
    if (s_glOpen) GalleryClose();
    s_muOpen = FALSE;
    s_mdOpen = FALSE;
    s_upOpen = FALSE;
    s_menuBlock[s_optOwner] = TRUE;
    if (s_bgmChanged) {
        for (c = 0; c < BGM_ALL; c++)
            _snprintf(s_saveBgm[c], sizeof s_saveBgm[c], "%s", s_bgmPick[c] >= 0 ? s_songs[s_bgmPick[c]] : "default");
        s_bgmChanged = FALSE;
        s_optChanged = TRUE;
    }
    if (s_optChanged) {
        /* saved by the plugin thread */
        s_saveOpt[0] = s_opt_debris, s_saveOpt[1] = s_opt_tag_stages, s_saveOpt[2] = s_opt_hidden;
        s_saveOpt[3] = s_opt_alpha, s_saveOpt[4] = s_opt_trace;
        s_saveOpt[5] = s_opt_tabs, s_saveOpt[6] = s_opt_intro, s_saveOpt[7] = s_opt_wet, s_saveOpt[8] = s_opt_dirt;
        s_saveOptRows = s_opt_cos_rows;
        s_saveRequest |= SAVE_OPTIONS;
        s_optChanged = FALSE;
    }
}

/* one option one step (dir -1 / +1; A = +1) */
static void OptionsChange(int dir)
{
    switch (s_optRow) {
    case OP_DEBRIS:
        if (!s_debrisOk) return;
        s_opt_debris = !s_opt_debris;
        SetDebris(s_opt_debris);
        break;
    case OP_TAG:
        if (!s_stage_list_on) return;
        s_opt_tag_stages = !s_opt_tag_stages;
        ApplyTagStages();
        break;
    case OP_HIDDEN:
        s_opt_hidden = !s_opt_hidden;
        s_vis_dirty = TRUE;
        if (!s_on_select) ApplyVisible();
        break;
    case OP_ALPHA:
        if (!s_alphaGridOk) return;
        s_opt_alpha = !s_opt_alpha;
        if (!s_on_select) ApplyAlphaGrid();
        break;
    case OP_ROWS:
        s_opt_cos_rows = (DWORD)((int)s_opt_cos_rows + dir < 1 ? 10 : (int)s_opt_cos_rows + dir > 10 ? 1 : (int)s_opt_cos_rows + dir);
        break;
    case OP_TRACE:
        s_opt_trace = !s_opt_trace;
        break;
    case OP_VMUSIC:
        s_opt_vmusic = (s_opt_vmusic + VM_COUNT + (dir < 0 ? -1 : 1)) % VM_COUNT;
        break;
    case OP_STORY:
        s_opt_story = (s_opt_story + 9 + (dir < 0 ? -1 : 1)) % 9;
        return;                                 /* not saved: this session only */
    case OP_TABOSS:
        if (!s_taBossOk) return;
        s_opt_taboss = (s_opt_taboss + 3 + (dir < 0 ? -1 : 1)) % 3;
        ApplyTaBoss();
        s_setSe = TRUE;
        return;
    case OP_TABS:
        s_opt_tabs = !s_opt_tabs;
        s_vis_dirty = TRUE;
        if (!s_on_select) ApplyVisible();
        break;
    case OP_INTRO:
        if (!s_introOk) return;
        s_opt_intro = !s_opt_intro;
        break;
    case OP_WET:
        s_opt_wet = !s_opt_wet;
        break;
    case OP_DIRT:
        s_opt_dirt = !s_opt_dirt;
        break;
    case OP_MUSIC:
        if (dir > 0) {
            s_muOpen = TRUE;
            s_muFocus = 0;
            s_muPlaying = -1;
            s_muResumeId = s_lastPlayId;
            s_muSong = MuNow(MU_CHARS[s_muChar]) >= 0 ? MuNow(MU_CHARS[s_muChar]) : 0;
        }
        return;
    case OP_CLOSE:
        if (dir > 0) OptionsClose();
        return;
    }
    s_optChanged = TRUE;
}

/* ---- 0.93: the options in the game's Settings > Others page ----
 * The page's rows are a table of {item id, label message} (82C34FC8: System Voice, Your Age,
 * Default), read by the item-id getter 82520EC8 (lis/addi at 82520F88/F90) and the label getter
 * 825208D8 (82520AF0/AF8). Row count: getter 82520DA8, jump-table entry 13 at 82520E00. The
 * page's input 8251E1C8 passes the count as li r4,3 (cursor 8251C2D0, back 8251CA28, Default
 * 8251D0D0 = A on the last row). Descriptions: {B1, B2, B4}[row] built at 823A2538. Values:
 * 1.20: 14 rows do not fit at the game's 26 lines a row, the last two were under the description: this page
 * uses less (1.32: 19 for 16 rows). Boxes: +0xC of the page's record 82C7A5C8; labels: mulli r11,r31,26 at 823A16C0; values: addi
 * r25,r25,26 at 823A1A38. The last two are shared with the other pages, so they are
 * smaller only while this page draws (s_setPitch, read by the two stubs of SetPitchInstall).
 * 825208D8(value, item id - 1) from the page draw 823A3200. The plugin's rows get item ids 1..7
 * (nothing in the page acts on them) and their value text while the page draws. */
#define SET_FIRST   2                       /* System Voice, Your Age, then the plugin's rows */
#define SET_N       13                      /* OP_DEBRIS .. OP_DIRT */
#define SET_ROWS    (SET_FIRST + SET_N + 1) /* and Default */
#define SET_CURSOR  0x83101F84              /* cursor per menu depth (u16), depth at 831A649C */
#define SET_DEPTH   0x831A649C
static DWORD s_setTbl[SET_ROWS * 2], s_setDesc[SET_ROWS];
static DWORD s_setMsgBuf[(SET_N * 2 + 1) * 8];
static volatile LONG s_setPressed;
static volatile LONG s_setDrawing;
#define SET_PITCH   19
#define SET_PAGE_KIND 12                    /* 825208D8 gives this page's labels for it, so no row can have it (item id 13) */
#define SET_STUB 0x8288E840                 /* in the unused function 8288E558, between the look stubs and APART_REV1 */
static volatile DWORD s_setPitch = 26;      /* lines a row; only the game's draw thread uses it */
/* 1.33: the two places read s_setPitch. Before, their code was changed for each picture: Xenia keeps the first
 * version of code it has run, so the text stayed at 26 lines and missed the boxes */
static void SetPitchInstall(void)
{
    DWORD w[8], k, v = (DWORD)&s_setPitch;
    w[0] = 0x3D600000 | (((v + 0x8000) >> 16) & 0xFFFF);  /* lis r11 */
    w[1] = 0x816B0000 | (v & 0xFFFF);                     /* lwz r11 */
    w[2] = 0x7D7F59D6;                                    /* mullw r11, r31, r11 */
    w[3] = Branch(SET_STUB + 12, 0x823A16C4);
    w[4] = 0x3D800000 | (((v + 0x8000) >> 16) & 0xFFFF);  /* lis r12 */
    w[5] = 0x818C0000 | (v & 0xFFFF);                     /* lwz r12 */
    w[6] = 0x7F396214;                                    /* add r25, r25, r12 */
    w[7] = Branch(SET_STUB + 28, 0x823A1A3C);
    for (k = 0; k < 8; k++) WriteCode(SET_STUB + k * 4, w[k]);
    WriteCode(0x823A16C0, Branch(0x823A16C0, SET_STUB));
    WriteCode(0x823A1A38, Branch(0x823A1A38, SET_STUB + 16));
}
static DWORD s_setLastTick;
static WCHAR s_setNum[4];
static const WCHAR *const SET_LABEL[SET_N] = {L"Keep Stage Debris", L"All Stages in Tag/Team", L"Unplayable Costumes",
                                              L"Enable Alpha-152", L"Costume Rows per Panel", L"Log Trace",
                                              L"Versus Music", L"Story Chapter", L"Time Attack Challenger",
                                              L"Sort Costumes by Game", L"Skip Intro Movie",
                                              L"Wet Fighters", L"Dirty Fighters"};
static const WCHAR *const SET_DESC[SET_N] = {
    L"Broken stage pieces stay on the floor.",
    L"All stages can be picked in tag and team battles.",
    L"Enables the unplayable costumes from story mode/opening.",
    L"Put Alpha-152 on the character select (Except Story Mode).",
    L"How many rows of costumes character select shows at once.",
    L"Enable the log file (doa4mods_log.txt).",
    L"Choose whose music plays in versus and other modes.",
    L"Story mode starts at this chapter until you turn the game off.",
    L"Choose who appears in the extra Time Attack fight, once unlocked.",
    L"Each game has its own costume list. Press left or right to change it.",
    L"The game starts without the Team Ninja movie.",
    L"Water makes fighters shiny and darker until they dry.",
    L"Falls leave dirt on clothes and bruises on skin. Water washes dirt off."};
static const WCHAR *const SET_VM[VM_COUNT] = {L"Default", L"Player 1's Character", L"Player 2's Character",
                                              L"Random Song"};

__declspec(naked) static void Pad_SetCount(void)
{
    __asm {
        nop
        nop
        li r3, 118  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_SetStr(void)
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
        li r3, 119
        blr
    }
}

__declspec(naked) static void Tramp_SetDraw(void)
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
        li r3, 120
        blr
    }
}

__declspec(naked) static void Tramp_SetInput(void)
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
        li r3, 121
        blr
    }
}

typedef const WCHAR *(*SetStrFn)(DWORD a, DWORD kind);
typedef DWORD (*SetDrawFn)(DWORD obj, DWORD state);
typedef void (*SetInputFn)(void);
typedef DWORD (*SeVolFn)(DWORD id, float vol);

static const WCHAR *SetOnOff(BOOL ok, BOOL on)
{
    if (!ok) return L"N/A";
    return ((SetStrFn)0x82388170)(on ? 0x2EF : 0x2F0, 0xFF);  /* the game's On / Off */
}

/* value text: the plugin's rows (item ids 1..7) while the Others page draws */
static const WCHAR *Hook_SetStr(DWORD a, DWORD kind)
{
    if (s_setDrawing && kind != SET_PAGE_KIND && kind <= SET_N) {
        switch (kind > SET_PAGE_KIND ? kind - 1 : kind) {
        case OP_DEBRIS: return SetOnOff(s_debrisOk, s_opt_debris);
        case OP_TAG: return SetOnOff(s_stage_list_on, s_opt_tag_stages);
        case OP_HIDDEN: return SetOnOff(TRUE, s_opt_hidden);
        case OP_ALPHA: return SetOnOff(s_alphaGridOk, s_opt_alpha);
        case OP_TRACE: return SetOnOff(TRUE, s_opt_trace);
        case OP_TABS: return SetOnOff(TRUE, s_opt_tabs);
        case OP_INTRO: return SetOnOff(s_introOk, s_opt_intro);
        case OP_WET: return SetOnOff(TRUE, s_opt_wet);
        case OP_DIRT: return SetOnOff(TRUE, s_opt_dirt);
        case OP_VMUSIC: return SET_VM[s_opt_vmusic % VM_COUNT];
        case OP_STORY:
            if (!s_storyOk) return L"N/A";
            if (!s_opt_story) return L"Default";
            s_setNum[0] = (WCHAR)(L'0' + s_opt_story), s_setNum[1] = 0;
            return s_setNum;
        case OP_TABOSS:
            if (!s_taBossOk) return L"N/A";
            return s_opt_taboss == 1 ? L"Spartan-458" : s_opt_taboss == 2 ? L"Tengu" : L"Random";
        case OP_ROWS:
            if (s_opt_cos_rows >= 10) s_setNum[0] = L'1', s_setNum[1] = L'0', s_setNum[2] = 0;
            else s_setNum[0] = (WCHAR)(L'0' + s_opt_cos_rows), s_setNum[1] = 0;
            return s_setNum;
        }
    }
    return ((SetStrFn)Tramp_SetStr)(a, kind);
}

static DWORD Hook_SetDraw(DWORD obj, DWORD state)
{
    DWORD r;
    InterlockedIncrement(&s_setDrawing);
    s_setPitch = SET_PITCH;
    r = ((SetDrawFn)Tramp_SetDraw)(obj, state);
    s_setPitch = 26;
    InterlockedDecrement(&s_setDrawing);
    return r;
}

static void OptionsSave(void)
{
    /* saved by the plugin thread */
    s_saveOpt[0] = s_opt_debris, s_saveOpt[1] = s_opt_tag_stages, s_saveOpt[2] = s_opt_hidden;
    s_saveOpt[3] = s_opt_alpha, s_saveOpt[4] = s_opt_trace;
    s_saveOpt[5] = s_opt_tabs, s_saveOpt[6] = s_opt_intro, s_saveOpt[7] = s_opt_wet, s_saveOpt[8] = s_opt_dirt;
    s_saveOptRows = s_opt_cos_rows;
    s_saveRequest |= SAVE_OPTIONS;
    s_optChanged = FALSE;
}

/* the page's input ran: left / right / A on a plugin row changes it (saved at once) */
static void Hook_SetInput(void)
{
    DWORD now = GetTickCount(), row;
    WORD p;
    ((SetInputFn)Tramp_SetInput)();
    p = (WORD)InterlockedExchange(&s_setPressed, 0);
    if (now - s_setLastTick > 200) p = 0;  /* presses from before the page */
    s_setLastTick = now;
    row = G16(SET_CURSOR + 2 * (DWORD)(short)G16(SET_DEPTH));
    if (row < SET_FIRST || row >= SET_FIRST + SET_N ||
        !(p & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A)))
        return;
    {
        int keep = s_optRow;
        s_optRow = (int)(row - SET_FIRST);
        s_optChanged = FALSE;
        if (row - SET_FIRST == OP_STORY) s_setSe = TRUE;
        OptionsChange(p & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : 1);
        s_optRow = keep;
    }
    if (s_optChanged || s_setSe) {
        ((SeVolFn)0x82543010)(9, 1.0f);  /* the cursor sound */
        if (s_optChanged) OptionsSave();
        s_setSe = FALSE;
    }
}


/* ---- 0.96: Story chapter and the Time Attack challenger ----
 * Story = menu scene 3 (83035CC0). The fight number 82FCCC43 indexes the story's fight table
 * 830AD460 (20 bytes a fight; count at 830ACF8E), built by 823F22A0 from the character's story
 * script (82C63B60[82C59FF8[char]]) inside 823F1338, slot 2 of the fight-mode table 82C63278.
 * The plugin hooks 823F22A0 (once per run) and then sets the chosen chapter.
 * Time Attack (823F5ED0): rand % 8 == 0 puts Spartan-458 (0x12, once unlocked, not against
 * himself) at fight count-2, == 1 Tengu (0x11): 823F6238 cmpwi r11,0 / 823F623C bne -> the Tengu
 * test. Spartan: li r11,0 + nop; Tengu: li r11,1 + b to the Tengu test. ---- */
#define STORY_BUILD 0x823F22A0
__declspec(naked) static void Tramp_StoryBuild(void)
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
    }
}

/* 823F22A0 runs once per run (830ACFC2 set), before 823F1338 reads the fight number */
static void Hook_StoryBuild(void)
{
    ((void (*)(void))Tramp_StoryBuild)();
    if (s_opt_story && G8(0x83035CC0) == 3) {
        DWORD n = G8(0x830ACF8E), ch = s_opt_story - 1;
        if (n && ch >= n) ch = n - 1;
        G8(0x82FCCC43) = (BYTE)ch;
        Log("story: starts at chapter %u (of %u)", ch + 1, n);
    }
}

static void ApplyTaBoss(void)
{
    if (!s_taBossOk) return;
    WriteCode(0x823F6238, s_opt_taboss == 1 ? 0x39600000 : s_opt_taboss == 2 ? 0x39600001 : 0x2F0B0000);
    WriteCode(0x823F623C, s_opt_taboss == 1 ? 0x60000000 : s_opt_taboss == 2 ? 0x480000DC : 0x409A00DC);
}

static void StoryInstall(void)
{
    s_storyOk = g_build == BUILD_REV1 && CodeIs(STORY_BUILD, 0x7D8802A6) && CodeIs(0x823F13D8, 0x48000EC9) &&
                CodeIs(STORY_BUILD + 0x10, 0x896B5CC0);
    if (s_storyOk) InstallHook(T(0x823F22A0), (DWORD)Hook_StoryBuild, (DWORD)Tramp_StoryBuild);
    s_taBossOk = g_build == BUILD_REV1 && CodeIs(0x823F6238, 0x2F0B0000) && CodeIs(0x823F623C, 0x409A00DC) && CodeIs(0x823F626C, 0x38C00012);
    Log("story chapter pick %s, Time Attack challenger %s", s_storyOk ? "on" : "off", s_taBossOk ? "on" : "off");
}

static DWORD SetMsg(DWORD k, const WCHAR *s)
{
    DWORD *m, base = ((DWORD)s_setMsgBuf & ~31u) + (MM_MSGS & 31), i;
    if (base < (DWORD)s_setMsgBuf) base += 32;
    m = (DWORD *)(base + k * 32);
    for (i = 0; i < 8; i++) m[i] = (DWORD)s;
    return ((DWORD)m - MM_MSGS) >> 5;
}

static void SettingsInstall(void)
{
    static const DWORD desc_old[10] = {0x7FE40734, 0x394000B1, 0x392000B2, 0x390000B4, 0x38610050,
                                       0x548B103A, 0x91410050, 0x91210054, 0x91010058, 0x7F4B182E};
    DWORD k, t = (DWORD)s_setTbl, d = (DWORD)s_setDesc, c = (DWORD)Pad_SetCount;
    BOOL ok = g_build == BUILD_REV1 && CodeIs(0x82520F88, 0x3D6082C3) && CodeIs(0x82520F90, 0x396B4FC8) &&
              CodeIs(0x82520AF0, 0x3D4082C3) && CodeIs(0x82520AF8, 0x394A4FC8) && G32(0x82520E00) == 0x82520E34 &&
              CodeIs(0x8251E1D8, 0x38800003) && CodeIs(0x8251E204, 0x38800003) && CodeIs(0x8251E250, 0x38800003) &&
              CodeIs(0x825208D8, 0x7D8802A6) && CodeIs(0x823A3200, 0x7D8802A6) && CodeIs(0x8251E1C8, 0x7D8802A6) &&
              G32(0x82C34FC8) == 0x18 && G32(0x82C34FD8) == 0x1D &&
              CodeIs(0x823A16C0, 0x1D7F001A) && CodeIs(0x823A1A38, 0x3B39001A) &&
              CodeIs(SET_STUB, 0x40820008) && CodeIs(SET_STUB + 28, 0x7FC3F378) &&
              G32(0x82C7A5C8) == 13 && G16(0x82C7A5D4) == 26;
    for (k = 0; k < 10 && ok; k++) ok = CodeIs(0x823A2538 + k * 4, desc_old[k]);
    if (!ok) {
        Log("settings: no plugin options in Others (only on Rev 1)");
        return;
    }
    s_setTbl[0] = 0x18, s_setTbl[1] = 0x2A6, s_setTbl[2] = 0x19, s_setTbl[3] = 0x2B4;
    s_setDesc[0] = 0xB1, s_setDesc[1] = 0xB2, s_setDesc[SET_ROWS - 1] = 0xB4;
    for (k = 0; k < SET_N; k++) {
        s_setTbl[(SET_FIRST + k) * 2] = k + 1 + (k >= SET_PAGE_KIND);
        s_setTbl[(SET_FIRST + k) * 2 + 1] = SetMsg(k * 2, SET_LABEL[k]);
        s_setDesc[SET_FIRST + k] = SetMsg(k * 2 + 1, SET_DESC[k]);
    }
    s_setTbl[(SET_ROWS - 1) * 2] = 0x1D, s_setTbl[(SET_ROWS - 1) * 2 + 1] = 0x2A7;
    __dcbst(0, s_setTbl), __dcbst(0, (BYTE *)s_setTbl + 64), __dcbst(0, (BYTE *)s_setTbl + sizeof s_setTbl - 1);
    /* row count of the page: li r11,N; extsh r3,r11; blr */
    WriteCode(c, 0x39600000 | SET_ROWS);
    WriteCode(c + 4, 0x7D630734);
    WriteCode(c + 8, 0x4E800020);
    InstallHook(T(0x825208D8), (DWORD)Hook_SetStr, (DWORD)Tramp_SetStr);
    InstallHook(T(0x823A3200), (DWORD)Hook_SetDraw, (DWORD)Tramp_SetDraw);
    InstallHook(T(0x8251E1C8), (DWORD)Hook_SetInput, (DWORD)Tramp_SetInput);
    WriteCode(0x82520F88, 0x3D600000 | (((t + 0x8000) >> 16) & 0xFFFF));
    WriteCode(0x82520F90, 0x396B0000 | (t & 0xFFFF));
    WriteCode(0x82520AF0, 0x3D400000 | (((t + 0x8000) >> 16) & 0xFFFF));
    WriteCode(0x82520AF8, 0x394A0000 | (t & 0xFFFF));
    for (k = 0; k < 3; k++) WriteCode(0x8251E1D8 + (k == 1 ? 0x2C : k == 2 ? 0x78 : 0), 0x38800000 | SET_ROWS);
    /* descriptions: extsh r4,r31; lis r3; addi r3; slwi r11,r4,2; lwzx r26,r11,r3; 5 nops */
    WriteCode(0x823A253C, 0x3C600000 | (((d + 0x8000) >> 16) & 0xFFFF));
    WriteCode(0x823A2540, 0x38630000 | (d & 0xFFFF));
    WriteCode(0x823A2544, 0x548B103A);
    WriteCode(0x823A2548, 0x7F4B182E);
    for (k = 0; k < 5; k++) WriteCode(0x823A254C + k * 4, 0x60000000);
    SetPitchInstall();
    G16(0x82C7A5D4) = SET_PITCH;
    c = (DWORD)Pad_SetCount;
    G32(0x82520E00) = c;
    FlushLine(0x82520E00);
    Log("settings: %u plugin options in Settings > Game > Others", SET_N);
    StoryInstall();
}

/* game thread: TRUE when the options panel has the pads. Hold BACK and press LB to open */
static BOOL OptionsPad(DWORD user, XINPUT_GAMEPAD *pad)
{
    static WORD prev[4];
    WORD b = pad->wButtons, pressed;
    BOOL mods = FALSE, pics = FALSE;
    if (pad->sThumbLY > 16000) b |= XINPUT_GAMEPAD_DPAD_UP;
    if (pad->sThumbLY < -16000) b |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (pad->sThumbLX < -16000) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (pad->sThumbLX > 16000) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    pressed = (WORD)(b & ~prev[user]);
    prev[user] = b;
    if (!s_optOpen) {
        if (UpdTick(pressed)) {
            s_optOpen = s_upOpen = TRUE;
            s_optOwner = user;
            s_optUndrawn = 0;
            s_menuBlock[user] = TRUE;
            return TRUE;
        }
        if (UpdMenuOn() && NewsInput(pressed) && !s_fontFailed) mods = TRUE;
        if ((mods || (pressed & XINPUT_GAMEPAD_A)) && !s_menuOpen && !s_viewOpen && !s_fontFailed && !s_kbState &&
            (mods || MainMenuOn(MM_ID) || (mods = MainMenuOn(MM_ID_MODS)) || (pics = MainMenuOn(MM_ID_GALLERY)))) {
            s_optOpen = TRUE;
            s_optOwner = user;
            s_optRow = 0;
            s_optUndrawn = 0;
            s_menuBlock[user] = TRUE;
            s_muFromMain = TRUE;
            s_muAnim = 0;
            s_muClosing = FALSE;
            if (mods) {
                ModsOpen();
                return TRUE;
            }
            if (pics) {
                GalleryOpen();
                return TRUE;
            }
            s_muOpen = TRUE;
            s_muFocus = 0;
            s_muPlaying = -1;
            s_muResumeId = s_lastPlayId;
            s_muSong = MuNow(MU_CHARS[s_muChar]) >= 0 ? MuNow(MU_CHARS[s_muChar]) : 0;
            return TRUE;
        }
        return FALSE;
    }
    if (s_upOpen) s_optOwner = user;   /* any controller */
    if (user != s_optOwner) return TRUE;
    if (++s_optUndrawn > 90) {  /* nothing drawn (no 2D pass here): never a hidden pad-eater */
        OptionsClose();
        return TRUE;
    }
    if ((s_muOpen || s_mdOpen || s_glOpen) && s_muClosing) {  /* sliding out: closes once the page is gone */
        if (s_muAnim <= 0) OptionsClose();
        return TRUE;
    }
    if (s_muOpen) {
        int chr = MU_CHARS[s_muChar];
        int *cur = s_muFocus ? &s_muSong : &s_muChar, n = s_muFocus ? (int)s_numSongs : (int)MU_NCHARS;
        static DWORD held;
        WORD dirs = (WORD)(b & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN));
        held = dirs ? held + 1 : 0;
        if ((pressed & XINPUT_GAMEPAD_DPAD_UP) || (dirs == XINPUT_GAMEPAD_DPAD_UP && held > 18 && !(held & 3)))
            *cur = s_muFocus ? MuStep(*cur, -1) : (*cur + n - 1) % n;
        if ((pressed & XINPUT_GAMEPAD_DPAD_DOWN) || (dirs == XINPUT_GAMEPAD_DPAD_DOWN && held > 18 && !(held & 3)))
            *cur = s_muFocus ? MuStep(*cur, 1) : (*cur + 1) % n;
        if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) s_muFocus = 0;
        if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) {
            s_muFocus = 1;
            if (MuNow(chr) >= 0) s_muSong = MuNow(chr);
        }
        if (pressed & XINPUT_GAMEPAD_A) {
            if (s_muFocus == 0) {
                s_muFocus = 1;
                if (MuNow(chr) >= 0) s_muSong = MuNow(chr);
            } else {
                s_bgmPick[chr] = s_muSong == MuOwn(chr) ? -1 : s_muSong, s_bgmSet[chr] = TRUE;
                ApplyBgm();
                s_bgmChanged = TRUE;
            }
        }
        if (pressed & XINPUT_GAMEPAD_Y) {  /* preview: the highlighted song (or the name's song); again to stop */
            int song = s_muFocus ? s_muSong : MuNow(chr);
            if (song >= 0 && song != s_muPlaying) MuPlay(0x80000000u | (DWORD)song), s_muPlaying = song;
            else MuStopPreview();
        }
        if (pressed & XINPUT_GAMEPAD_X) {
            s_bgmPick[chr] = -1, s_bgmSet[chr] = TRUE;
            ApplyBgm();
            s_bgmChanged = TRUE;
        }
        if (pressed & XINPUT_GAMEPAD_B) {
            if (s_muFocus) s_muFocus = 0;
            else if (s_muFromMain) s_muClosing = TRUE, MuStopPreview();
            else s_muOpen = FALSE, MuStopPreview();
        }
        if (pressed & XINPUT_GAMEPAD_BACK) {
            if (s_muFromMain) s_muClosing = TRUE, MuStopPreview();
            else OptionsClose();
        }
        return TRUE;
    }
    if (s_mdOpen) {
        ModsInput(b, pressed, pad);
        return TRUE;
    }
    if (s_glOpen) {
        GalleryInput(b, pressed, pad);
        return TRUE;
    }
    if (s_upOpen) {
        UpdInput(b, pressed);
        return TRUE;
    }
    OptionsClose();
    return TRUE;
}

static BOOL OptionsInput(DWORD user, XINPUT_GAMEPAD *pad);

/* the game's character select screen runs: its record (821B4E40) is the scene manager's current one. s_on_select alone is
 * not enough: whoever backs out to the main menu reads no file that ends it, and LB / RB opened the editors there */
static BOOL SelectScene(void)
{
    DWORD m = T(0x8310B618), recs;
    signed char scene = *(volatile signed char *)m;
    recs = G32(m + 0x44);
    return scene >= 0 && MmIsAddressValid((void *)(recs + scene * 36 + 4)) && G32(recs + scene * 36 + 4) == T(0x82522950);
}

/* game thread, once per pad per frame */
static void MenuInput(DWORD user, XINPUT_GAMEPAD *pad)
{
    WORD b = pad->wButtons, pressed;
    if (s_sv) {
        SvInput(user, pad);
        return;
    }
    if (s_slotPending) {
        s_slotPending = 0;
        EditorAddSlot();
    }
    if (OptionsInput(user, pad)) {  /* the options panel has the pads */
        pad->wButtons = 0;
        pad->bLeftTrigger = pad->bRightTrigger = 0;
        pad->sThumbLX = pad->sThumbLY = pad->sThumbRX = pad->sThumbRY = 0;
        return;
    }
    if (ViewerInput(user, pad)) {  /* the viewer has the pads */
        pad->wButtons = 0;
        pad->bLeftTrigger = pad->bRightTrigger = 0;
        pad->sThumbLX = pad->sThumbLY = pad->sThumbRX = pad->sThumbRY = 0;
        return;
    }
    if (pad->sThumbLY > 16000) b |= XINPUT_GAMEPAD_DPAD_UP;
    if (pad->sThumbLY < -16000) b |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (pad->sThumbLX < -16000) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (pad->sThumbLX > 16000) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    pressed = (WORD)(b & ~s_menuPrev[user]);
    s_menuPrev[user] = b;
    if (pressed) InterlockedOr(&s_setPressed, pressed);

    if (!s_menuOpen) {
        /* on character select, for the costume under that player's cursor: LB the Alpha-look
         * editor, RB the material editor */
        if (s_on_select && s_sel_on && (pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) &&
            !(pad->wButtons & XINPUT_GAMEPAD_BACK) && !s_fontFailed && !s_kbState && SelectScene()) {
            DWORD p = user < 2 ? user : 0;
            if (EditorReady(p)) {
                if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) EditorOpen(user, p);
                else MatEditorOpen(user, p);
            }
        }
    } else if (user == s_menuOwner) {
        DWORD dirs = b & MENU_DIRS, act = 0;
        /* never an invisible editor holding the pad (no 2D pass, no font, no free sprite
         * slot: closed after about 1.5 s); closed as well when the cursor's costume changes
         * or character select ends */
        if (++s_menuUndrawn > 90 || !s_on_select || !SelectScene() || G8(G_FIGHTER_SETUP + s_edPlayer * 0x9C + 0x41) != s_edChr ||
            G8(G_FIGHTER_SETUP + s_edPlayer * 0x9C + 0x42) != s_edCos) {
            EditorClose();
        } else if (!s_kbState) {
            if (dirs && dirs == s_menuHeld) {
                s_menuHoldFrames++;
                if (s_menuHoldFrames > 18 && (s_menuHoldFrames & 3) == 0) act = dirs;
            } else {
                s_menuHoldFrames = 0;
                act = dirs & pressed;
            }
            s_menuHeld = dirs;
            if (act & XINPUT_GAMEPAD_DPAD_UP) {
                s_menuRow = (s_menuRow + EdRows() - 1) % EdRows();
                if (s_menuRow == EdSaveRow() && EdSaveHidden()) s_menuRow--;
            }
            if (act & XINPUT_GAMEPAD_DPAD_DOWN) {
                s_menuRow = (s_menuRow + 1) % EdRows();
                if (s_menuRow == EdSaveRow() && EdSaveHidden()) s_menuRow++;
            }
            /* material editor: LB / RB the previous / next part from any row */
            if (s_edKind == ED_MAT && (pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))) {
                int row = s_menuRow;
                s_menuRow = MR_PART;
                MatAdjust((pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : -1, FALSE);
                s_menuRow = row;
            }
            if (act & XINPUT_GAMEPAD_DPAD_LEFT) MenuAdjust(-1, s_menuHoldFrames > 60);
            if (act & XINPUT_GAMEPAD_DPAD_RIGHT) MenuAdjust(1, s_menuHoldFrames > 60);
            if (pressed & XINPUT_GAMEPAD_A) MenuChoose();
            /* the camera: right stick turns (x) and raises (y), LT / RT zoom out / in */
            if (pad->sThumbRX > 8000 || pad->sThumbRX < -8000) s_camYaw += (float)pad->sThumbRX / 32768.0f * 0.05f;
            if (pad->sThumbRY > 8000 || pad->sThumbRY < -8000)
                s_camLift = Clamp(s_camLift + (float)pad->sThumbRY / 32768.0f * 0.03f, -1.5f, 2.5f);
            if (pad->bLeftTrigger > 30) s_camZoom = Clamp(s_camZoom * (1.0f + pad->bLeftTrigger / 255.0f * 0.03f), 0.3f, 3.0f);
            if (pad->bRightTrigger > 30) s_camZoom = Clamp(s_camZoom / (1.0f + pad->bRightTrigger / 255.0f * 0.03f), 0.3f, 3.0f);
            if (pressed & XINPUT_GAMEPAD_B) EditorClose();
        }
    }
    if (s_menuBlock[user] && !s_menuOpen && !s_optOpen && !(pad->wButtons | pad->bLeftTrigger | pad->bRightTrigger))
        s_menuBlock[user] = FALSE;
    if (s_menuOpen || s_menuBlock[user]) {
        pad->wButtons = 0;
        pad->bLeftTrigger = pad->bRightTrigger = 0;
        pad->sThumbLX = pad->sThumbLY = pad->sThumbRX = pad->sThumbRY = 0;
    }
}

/* 82792040, the game's XInputGetState (replaced, no trampoline): the game calls
 * XamInputGetState(user, 0, state); XInputGetState of the plugin's own XAPI does the same */
static DWORD Hook_GetState(DWORD user, XINPUT_STATE *state)
{
    DWORD r = XInputGetState(user, state);
    if (r == 0 && user < 4) MenuInput(user, &state->Gamepad);
    return r;
}

/* 82792068, the game's XInputGetKeystroke: nothing while the editor is open */
static DWORD Hook_Keystroke(DWORD user, DWORD reserved, void *keystroke)
{
    if (s_menuOpen || s_optOpen || s_sv || s_menuBlock[0] || s_menuBlock[1] || s_menuBlock[2] || s_menuBlock[3]) {
        int n;
        for (n = 0; n < 16 && ((KeystrokeFn)Tramp_Keystroke)(user, reserved, keystroke) == 0; n++) {}
        return 0x10D2;  /* ERROR_EMPTY */
    }
    return ((KeystrokeFn)Tramp_Keystroke)(user, reserved, keystroke);
}

/* every queued sprite packet (type 0x10) is unlinked except the select background (slot 7,
 * spChrBG). The queue (82C6D9F8): +0 buckets (8 bytes, +0 first node), +4 the per-bucket
 * tail (the link the next node goes into), +0x10 bucket count; a node is {next, packet}; a
 * sprite packet has its sprite id (slot << 16 | n) at +0x1C. Callbacks (the fighters) stay. */
static void MenuHideGameSprites(void)
{
    DWORD buckets = G32(G_SPR_QUEUE), tails = G32(G_SPR_QUEUE + 4), n = G32(G_SPR_QUEUE + 0x10), b;
    if (!buckets || !tails || n > 64) return;
    for (b = 0; b < n; b++) {
        DWORD link = buckets + b * 8, node = G32(link), guard = 0;
        while (node && guard++ < 8192) {
            DWORD next = G32(node), pkt = G32(node + 4);
            if (pkt && G8(pkt) == 0x10 && (G32(pkt + 0x1C) >> 16) != 7) G32(link) = next;
            else link = node;
            node = next;
        }
        G32(tails + b * 4) = link;
    }
}

/* the viewer: every packet the game queued goes (the fight HUD is not only sprites) */
static void MenuHideAllSprites(void)
{
    DWORD buckets = G32(G_SPR_QUEUE), tails = G32(G_SPR_QUEUE + 4), n = G32(G_SPR_QUEUE + 0x10), b;
    if (!buckets || !tails || n > 64) return;
    for (b = 0; b < n; b++) {
        G32(buckets + b * 8) = 0;
        G32(tails + b * 4) = buckets + b * 8;
    }
}

/* 8231D750(camera): copies camera n (8320D110 + n * 0x10F0) into the frame's camera: its
 * precomputed view matrix (+0x190) goes to 8321B130, which 8231DCD8 then gives the GPU.
 * (0.41 moved the camera's eye vector, which nothing reads after the matrix is built: no
 * effect.) In the editor the copied view is turned around the camera's target (+0xB8),
 * scaled about it (zoom) and raised, for this copy only:
 *   view' = M * view,  p' = ((p - t) R) k + t - (0, lift, 0) */
/* the view turned around point t, scaled about it and raised (in place) */
static void ApplyOrbit(volatile float *view, const float *t)
{
    float m[16], v[16], co = cosf(s_camYaw), si = sinf(s_camYaw), k = 1.0f / s_camZoom;
    DWORD i, j;
    m[0] = k * co, m[1] = 0, m[2] = -k * si, m[3] = 0;
    m[4] = 0, m[5] = k, m[6] = 0, m[7] = 0;
    m[8] = k * si, m[9] = 0, m[10] = k * co, m[11] = 0;
    m[12] = t[0] - (t[0] * m[0] + t[2] * m[8]);
    m[13] = t[1] - t[1] * k - s_camLift;
    m[14] = t[2] - (t[0] * m[2] + t[2] * m[10]);
    m[15] = 1;
    for (i = 0; i < 16; i++) v[i] = view[i];
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            view[i * 4 + j] = m[i * 4] * v[j] + m[i * 4 + 1] * v[4 + j] + m[i * 4 + 2] * v[8 + j] + m[i * 4 + 3] * v[12 + j];
}

static DWORD Hook_CamApply(DWORD cam, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r = ((Fn8)Tramp_CamApply)(cam, b, c, d, e, f, g, h), base;
    if ((!s_menuOpen && s_sv != SV_SHOW) || cam >= 5) return r;
    base = G_CAMERAS + cam * 0x10F0;
    if (!G8(base + 0xEFC)) return r;
    if (!s_menuOpen) SvCamera(base);
    ApplyOrbit((volatile float *)G_VIEW, (const float *)(base + 0xB8));
    return r;
}

/* 8231DCD8: gives the frame's view (8321B130) and projection (8321B0B0) to the GPU; the
 * viewer's camera goes in here (fight cameras do not all come through 8231D750). */
static void Hook_ViewApply(void)
{
    /* (0.48 put the viewer's view in here; 0.51 sets the camera's eye / target before the
     * game builds its matrices and frustum: Hook_CamBuild in viewer.c) */
    ((VoidFn)Tramp_ViewApply)();
}

/* 823B9CC8 SPR_FlushQueue: the editor goes in front of everything the game queued */
static BOOL TabsOn(void);
static void TabsDraw(void);
static void Hook_FlushQueue(void)
{
    DWORD slot = 0, saved_handles = 0, saved_rects = 0, i;
    DWORD pale = NsPale();
    BOOL news, full, small;
    PhotoFrame();
    if (s_mmIcon) PicFind();        /* for the icons of the main menu (MenuIconLoad) */
    news = s_nwOn && UpdSmallOn();
    full = s_menuOpen || s_viewOpen || s_optOpen || s_sv || pale;
    small = UpdSmallOn() || TabsOn();
    if ((full || news || small) && MenuFontInit() && (slot = MenuFreeSlot()) != 0) {
        const DWORD *base = (const DWORD *)G32(G_SPR_HANDLES);
        const short *r = (const short *)G32(G_SPR_RECTS);
        s_menuSlot = slot;
        s_menuScale = G32(G_BACKBUFFER_W) ? (float)G32(G_BACKBUFFER_W) / 1280.0f : 1.0f;
        for (i = 0; i < MENU_GLYPHS + GAME_GLYPHS + LIFEBAR_N; i++) s_fontRects[i].sprite = slot << 16;
        for (; i < BASE_GLYPH; i++) s_fontRects[i].sprite = slot << 16 | (s_fontRects[i].sprite & 0xFFFF);
        s_baseOwn = BaseLoaded() && base && r && r[BASE_FIRST * 6 + 5] == 9;      /* all its letters are in picture 9 */
        if (s_baseOwn) {
            s_fontHandles[SP_BASE * 2] = base[9 * 2], s_fontHandles[SP_BASE * 2 + 1] = base[9 * 2 + 1];
            for (i = 0; i < BASE_LETTERS; i++) {
                SprRectEntry *e = &s_fontRects[BASE_GLYPH + i];
                const short *q = r + (BASE_FIRST + i) * 6;
                e->u0 = q[0], e->u1 = q[2], e->v0 = (short)(q[1] + BASE_INK[i][0]), e->v1 = (short)(q[1] + BASE_INK[i][1]);
                e->sprite = slot << 16 | SP_BASE;
            }
        }
        saved_handles = G32(G_SPR_HANDLES + slot * 4);
        saved_rects = G32(G_SPR_RECTS + slot * 4);
        G32(G_SPR_HANDLES + slot * 4) = (DWORD)s_fontHandles;
        G32(G_SPR_RECTS + slot * 4) = (DWORD)s_fontRects;
    }
    if (slot && (full || news)) {
        BYTE clip = G8(G_SPR_CLIP);
        G8(G_SPR_CLIP) = 0;
        if (pale) MenuBox(0, 0, 1280, 720, pale << 24 | 0x9DC5FF);   /* 1.13: the end of a breaking floor */
        if (s_optOpen) {
            OptionsDraw();  /* over the game's screen */
            s_optUndrawn = 0;
        } else if (s_sv) {
            SvDraw();
        } else if (s_viewOpen) {
            if (s_viewHud != 2) MenuHideAllSprites();
            ViewerDraw();
            s_viewUndrawn = 0;
        } else if (s_menuOpen) {
            MenuHideGameSprites();
            EditorDraw();
            s_menuUndrawn = 0;
        } else if (news) {
            UpdSmall();
            NewsDraw(TRUE);
        }
        G8(G_SPR_CLIP) = clip;
    } else if (UpdSmallOn()) {  /* 1.9: the small window of the main menu, only pictures of spBase */
        BYTE clip = G8(G_SPR_CLIP);
        s_menuScale = G32(G_BACKBUFFER_W) ? (float)G32(G_BACKBUFFER_W) / 1280.0f : 1.0f;
        G8(G_SPR_CLIP) = 0;
        UpdSmall();
        NewsDraw(FALSE);
        G8(G_SPR_CLIP) = clip;
    } else if (TabsOn()) {  /* 1.19: the names of the costume lists on character select; only pictures of spBase */
        BYTE clip = G8(G_SPR_CLIP);
        s_menuScale = G32(G_BACKBUFFER_W) ? (float)G32(G_BACKBUFFER_W) / 1280.0f : 1.0f;
        G8(G_SPR_CLIP) = 0;
        TabsDraw();
        G8(G_SPR_CLIP) = clip;
    }
    s_baseOwn = FALSE;
    ((VoidFn)Tramp_FlushQueue)();
    if (slot) {
        G32(G_SPR_HANDLES + slot * 4) = saved_handles;
        G32(G_SPR_RECTS + slot * 4) = saved_rects;
    }
}

/* ------------------------------------------------------------ saving (plugin thread) --- */

static BOOL s_iniBackedUp;

static BOOL WriteWhole(const char *name, const void *data, DWORD size)
{
    HANDLE h;
    DM_IOSB io;
    LARGE_INTEGER at;
    BOOL ok;
    LONG st = RawOpen(name, 0x0002 /* FILE_WRITE_DATA */, 5 /* FILE_OVERWRITE_IF */, &h);
    if (st < 0) {
#ifdef DOA4_XENIA
        Log("cannot write %s%s (status %08X): is the file or its folder read-only in Windows?", SAVE_DIR, name, st);
#else
        Log("cannot write %s%s (status %08X)", g_modsDir, name, st);
#endif
        return FALSE;
    }
    at.QuadPart = 0;
    ok = NtWriteFile(h, NULL, NULL, NULL, &io, (PVOID)data, size, &at) >= 0 && io.Information == size;
    NtClose(h);
    return ok;
}

#define INI_ALLOC(n) MemAlloc(n)
#define INI_FREE(p)  MemFree(p)
#ifndef DOA4_TITLE   /* (see mods_page.c) */
#pragma optimize("s", on)
#endif
#include "ini_edit.h"
#include "mods_page.c"
#pragma optimize("s", on)   /* small: a menu, and writing the settings */
#include "tabs.c"

/* what the open page shows, to know when a button did something */
static DWORD PageMark(void)
{
    DWORD m = 0;
#define MARK(v) m = m * 31 + (DWORD)(v)
    if (s_muOpen) MARK(s_muChar), MARK(s_muFocus), MARK(s_muFocus ? s_muSong : 0), MARK(s_bgmPick[MU_CHARS[s_muChar]]), MARK(s_muPlaying);
    if (s_mdOpen) MARK(s_mdTab), MARK(s_mdRow[0]), MARK(s_mdRow[1]), MARK(s_mdFocus), MARK(s_mdFileRow), MARK(s_mdSure), MARK(s_mdShots),
                  MARK(s_mdShot), MARK(s_vwOpen), MARK(s_mdWho), MARK(s_hdRow);
    if (s_glOpen) MARK(s_glRow), MARK(s_glView), MARK(s_glSlides), MARK(s_glNet), MARK(s_glUp), MARK(s_glHide);
#undef MARK
    return m;
}

/* the pages with the game's own sounds: 9 the cursor, 0x3C chosen, 5 back */
static BOOL OptionsInput(DWORD user, XINPUT_GAMEPAD *pad)
{
    static WORD last[4];
    WORD b = pad->wButtons, pressed = (WORD)(b & ~last[user]);
    BOOL was = s_muOpen || s_mdOpen || s_glOpen, shut = s_muClosing, busy = s_mdBusy != 0, r;
    DWORD mark = PageMark();
    int se = 0;
    last[user] = b;
    r = OptionsPad(user, pad);
    if (!was) se = s_muOpen || s_mdOpen || s_glOpen ? 0x3C : 0;
    else if (user == s_optOwner && !shut) {
        if (s_muClosing || !s_optOpen) se = s_sv ? 0 : 5;
        else if (PageMark() != mark || (!busy && s_mdBusy))
            se = pressed & XINPUT_GAMEPAD_B ? 5 : pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK) ? 0x3C :
                 b || pad->sThumbLX > 16000 || pad->sThumbLX < -16000 || pad->sThumbLY > 16000 || pad->sThumbLY < -16000 || pad->bLeftTrigger > 60 || pad->bRightTrigger > 60 ? 9 : 0;
    }
    if (se) ((SeVolFn)0x82543010)(se, 1.0f);
    return r;
}

static BOOL WriteNewIni(void) { return WriteWhole(g_ini, INI_NEW, sizeof INI_NEW - 1); }

static void SaveIni(DWORD what)
{
    DWORD size, len, cap;
    const char *eol;
    char t[96], a[96], *buf;
    BOOL ok = TRUE;
    if (!FileSize(g_ini, &size) && !(WriteNewIni() && FileSize(g_ini, &size))) {
        Log("editor: cannot save, %s is missing", g_ini);
        s_saveResult = 2;
        return;
    }
    /* the file and room for what goes in (a new section copies at most the file) */
    cap = size * 2 + s_saveMatN * 72 + 8192;
    if ((buf = (char *)MemAlloc(cap)) == NULL) {
        Log("editor: cannot save, no memory for %u bytes", cap);
        s_saveResult = 2;
        return;
    }
    len = ReadWhole(g_ini, buf, size);
    buf[len] = 0;
    if (!s_iniBackedUp) {
        if (!WriteWhole("doa4lr.bak", buf, len)) Log("editor: could not write doa4lr.bak");
        s_iniBackedUp = TRUE;
    }
    eol = strstr(buf, "\r\n") ? "\r\n" : "\n";
    _snprintf(t, sizeof t, "%.3f %.3f %.3f", s_saveTint[0], s_saveTint[1], s_saveTint[2]);
    t[sizeof t - 1] = 0;
    _snprintf(a, sizeof a, "%.3f %.3f %.3f %.1f", s_saveAura[0], s_saveAura[1], s_saveAura[2], s_saveAura[3]);
    a[sizeof a - 1] = 0;
    if (what & SAVE_OPTIONS) {
        static const char *const key[9] = {"keep_debris", "tag_all_stages", "hidden_costumes", "alpha_select", "trace",
                                          "costume_tabs", "skip_intro", "wet_fighters", "dirty_fighters"};
        char v[16];
        DWORD i;
        for (i = 0; i < 9 && ok; i++) ok = IniSet(buf, cap, "options", key[i], NULL, s_saveOpt[i] ? "1" : "0", eol);
        _snprintf(v, sizeof v, "%u", s_saveOptRows);
        v[sizeof v - 1] = 0;
        if (ok) ok = IniSet(buf, cap, "options", "costume_rows", NULL, v, eol);
        if (ok) ok = IniSet(buf, cap, "options", "versus_music", NULL, VM_NAME[s_opt_vmusic % VM_COUNT], eol);
        for (i = 0; i < BGM_ALL && ok; i++)
            if (s_saveBgm[i][0] && i != 22 && (i < BGM_SLOTS || s_bgmSet[i])) ok = IniSet(buf, cap, "bgm", BGM_KEY[i], NULL, s_saveBgm[i], eol);
    } else if (what & (SAVE_MAT | SAVE_MAT_NEW)) {
        DWORD i, n = 0, lsize = s_saveMatN * 72 + 1;
        char *lines = (char *)MemAlloc(lsize);
        if (!lines) lsize = 0;
        for (i = 0; lines && i < s_saveMatN && n + 72 < lsize; i++) {
            const MatLine *m = &s_saveMat[i];
            int w = _snprintf(lines + n, lsize - n, "material = %s %u %u %.3f %.3f %.3f %.1f%s", m->part ? "extra" : "body",
                              m->obj, m->mesh, m->spec[0], m->spec[1], m->spec[2], m->spec[3], eol);
            if (w > 0) n += (DWORD)w;
        }
        if (lines) lines[n] = 0;
        if (!lines) ok = FALSE;
        else if (what & SAVE_MAT_NEW)
            ok = IniNewCostumeEx(buf, cap, s_saveSection, s_saveWantName[0] ? s_saveWantName : s_saveBase,
                                 s_saveChr, s_saveModel, s_saveExtra, lines, TRUE, eol,
                                 s_saveNewName, sizeof s_saveNewName);
        else
            ok = IniSetLines(buf, cap, s_saveSection, "material", lines);
        MemFree(lines);
    } else if (what & SAVE_NEW) {
        ok = IniNewCostume(buf, cap, s_saveSection, s_saveWantName[0] ? s_saveWantName : s_saveBase,
                           s_saveChr, s_saveModel, s_saveExtra, t, a, eol, s_saveNewName,
                           sizeof s_saveNewName);
    } else if (what & SAVE_LOOK) {
        ok = IniSet(buf, cap, s_saveSection, "alpha_tint", NULL, t, eol) &&
             IniSet(buf, cap, s_saveSection, "alpha_aura", "alpha_refract", a, eol);
    }
    if (ok) ok = WriteWhole(g_ini, buf, (DWORD)strlen(buf));
    MemFree(buf);
    {
        BOOL made = (what & (SAVE_NEW | SAVE_MAT_NEW)) != 0;
        Log("editor: %s %s%s%s", ok ? "saved" : "could not save", g_ini, made ? ", new costume " : "", made ? s_saveNewName : "");
        if (ok && made) {
            strcpy(s_slotName, s_saveNewName);
            s_slotPending = 1;  /* the game thread adds the slot */
        }
        s_saveResult = !ok ? 2 : made ? 3 : 1;
    }
    s_saveShown = 0;
}
#pragma optimize("", on)

/* plugin thread: the system keyboard for a new costume's name */
static void KeyboardService(void)
{
    if (s_kbState == 1) {
        DWORD i, r;
        char def[48];
        _snprintf(def, sizeof def, "%s", s_saveBase);
        def[sizeof def - 1] = 0;
        for (i = 0; def[i] && i < 47; i++) s_kbDefault[i] = (WCHAR)(BYTE)def[i];
        s_kbDefault[i] = 0;
        memset(&s_kbOv, 0, sizeof s_kbOv);
        memset(s_kbText, 0, sizeof s_kbText);
        r = XShowKeyboardUI(s_menuOwner, 0, s_kbDefault, L"New costume", L"Name of the new costume in doa4lr.ini",
                            s_kbText, 32, &s_kbOv);
        if (r == ERROR_IO_PENDING || r == ERROR_SUCCESS) {
            s_kbState = 2;
        } else {
            Log("editor: no keyboard (%08X), automatic name", r);
            s_saveWantName[0] = 0;
            s_saveRequest |= s_kbWhat;
            s_kbState = 0;
        }
    } else if (s_kbState == 2 && XHasOverlappedIoCompleted(&s_kbOv)) {
        DWORD r = XGetOverlappedResult(&s_kbOv, NULL, FALSE), i, n = 0;
        /* letters, digits, _ and -; spaces become _ */
        for (i = 0; r == ERROR_SUCCESS && s_kbText[i] && n < 40; i++) {
            WCHAR c = s_kbText[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
                s_saveWantName[n++] = (char)c;
            else if (c == ' ' && n)
                s_saveWantName[n++] = '_';
        }
        s_saveWantName[n] = 0;
        if (r == ERROR_SUCCESS && n) s_saveRequest |= s_kbWhat;
        else s_saveResult = 4, s_saveShown = 0;
        s_kbState = 0;
    }
}

/* plugin thread, every loop */
static void MenuService(void)
{
    DWORD what;
    KeyboardService();
    PhotoService();
    MusicLabelService();
    ModsService();
    what = s_saveRequest;
    if (what && !s_mdBusy) {  /* one writer of doa4lr.ini at a time */
        s_saveRequest = 0;
        if (what & SAVE_OPTIONS) SaveIni(SAVE_OPTIONS);
        if (what & ~SAVE_OPTIONS) SaveIni(what & ~SAVE_OPTIONS);
    }
}

/* plugin thread, PatchGame */
static void MenuInstall(void)
{
    /* 82792040: mr r5,r4; li r4,0; b XamInputGetState; then a padding word */
    static const DWORD get_state[4] = {0x7C852378, 0x38800000, 0x483CC1B4, 0x00000000};
    static const DWORD keystroke[4] = {0x7D8802A6, 0x9181FFF8, 0x9421FFA0, 0x90610074};
    static const DWORD flush[4] = {0x7D8802A6, 0x486490F5, 0xDBC1FF58, 0xDBE1FF60};
    static const DWORD cam[4] = {0x7D8802A6, 0x486E569D, 0xDBA1FFB0, 0xDBC1FFB8};
    DWORD k, gs = T(0x82792040);
    BOOL ok = TRUE, cok = TRUE;
    if (!s_sel_on) Log("editor: off (the select screen's Alpha draw is off); options and viewer still on");
    MainMenuInstall();
    SettingsInstall();
    for (k = 0; k < 4; k++) {
        if (!CodeIs(0x82792040 + k * 4, get_state[k]) || !CodeIs(0x82792068 + k * 4, keystroke[k]) ||
            !CodeIs(0x823B9CC8 + k * 4, flush[k]))
            ok = FALSE;
        if (!CodeIs(0x8231D750 + k * 4, cam[k])) cok = FALSE;
    }
    if (!ok) {
        Log("editor: input or sprite code differs, no editor");
        return;
    }
    if (cok) InstallHook(T(0x8231D750), (DWORD)Hook_CamApply, (DWORD)Tramp_CamApply);
    else Log("editor: camera code differs, the editor can't turn the model");
    if (cok && s_sel_on) SvInstall();
    {
        static const DWORD view[4] = {0x7D8802A6, 0x9181FFF8, 0xFBC1FFE8, 0xFBE1FFF0};
        BOOL vok = TRUE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x8231DCD8 + k * 4, view[k])) vok = FALSE;
        if (vok) InstallHook(T(0x8231DCD8), (DWORD)Hook_ViewApply, (DWORD)Tramp_ViewApply);
        else Log("photo mode: camera code differs, the viewer can't turn the camera");
    }
    if (g_build == BUILD_REV1 && CodeIs(0x82308A10, 0x7D8802A6) && CodeIs(0x82308A18, 0x9421FE50) && CodeIs(0x82453430, 0x7D8802A6) && CodeIs(0x82453438, 0x9421FF80))
        InstallHook(0x82308A10, (DWORD)Hook_LensNext, (DWORD)Tramp_LensNext), s_lensHook = TRUE;
    PauseInstall();
    {
        static const DWORD pose[4] = {0x7D8802A6, 0x485EC809, 0xDBC1FFD0, 0xDBE1FFD8};
        BOOL pok = TRUE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x824165F0 + k * 4, pose[k])) pok = FALSE;
        if (pok) InstallHook(T(0x824165F0), (DWORD)Hook_PoseStep, (DWORD)Tramp_PoseStep);
        else Log("photo mode: fighter code differs, paused fighters can't play");
        if (g_build == BUILD_REV1 && CodeIs(0x82371DC0, 0x7D8802A6) && CodeIs(0x82371DD0, 0x9421FF90))
            InstallHook(T(0x82371DC0), (DWORD)Hook_FaceUpd, (DWORD)Tramp_FaceUpd);
        if (CodeIs(0x8241BF48, 0x3D408303) && CodeIs(0x8241BF4C, 0x3D6082FD) && CodeIs(0x8241BF50, 0x394A3B40) && CodeIs(0x8241BF54, 0x1D23009C))
            InstallHook(T(0x8241BF48), (DWORD)Hook_HeadWay, (DWORD)Tramp_HeadWay), s_headOk = TRUE;
        else Log("photo mode: head code differs, the head keeps its direction");
    }
    {
        static const DWORD camb[4] = {0x7D8802A6, 0x486E8911, 0x9421FF70, 0x7C7F1B78};
        static const DWORD phys[4] = {0x7D8802A6, 0x486CB6B5, 0x9421FDD0, 0x3D608358};
        BOOL ok1 = TRUE, ok2 = TRUE;
        for (k = 0; k < 4; k++) {
            if (!CodeIs(0x8231A4D8 + k * 4, camb[k])) ok1 = FALSE;
            if (!CodeIs(0x82337708 + k * 4, phys[k])) ok2 = FALSE;
        }
        if (ok1) InstallHook(T(0x8231A4D8), (DWORD)Hook_CamBuild, (DWORD)Tramp_CamBuild);
        else Log("photo mode: camera build differs, no free camera");
        if (ok2) InstallHook(T(0x82337708), (DWORD)Hook_PhysFrame, (DWORD)Tramp_PhysFrame);
        else Log("photo mode: physics code differs, physics stand while frozen");
    }
    {
        static const DWORD root[4] = {0x7D8802A6, 0x485EC651, 0xDBC1FF80, 0xDBE1FF88};
        static const DWORD roty[4] = {0x7D8802A6, 0x9181FFF8, 0xFBE1FFF0, 0x9421FF50};
        BOOL ok1 = TRUE, ok2 = TRUE;
        for (k = 0; k < 4; k++) {
            if (!CodeIs(0x82416780 + k * 4, root[k])) ok1 = FALSE;
            if (!CodeIs(0x82731DA0 + k * 4, roty[k])) ok2 = FALSE;
        }
        if (ok1 && ok2 && CodeIs(0x82416B18, 0x4831B289)) {
            InstallHook(T(0x82416780), (DWORD)Hook_PoseRoot, (DWORD)Tramp_PoseRoot);
            InstallHook(T(0x82731DA0), (DWORD)Hook_RotY, (DWORD)Tramp_RotY);
        } else Log("photo mode: fighter root code differs, no tilt");
        /* MULTI_CLOTH's own freeze read: lbz rD, -0x33C1(rA) */
        if (CodeIs(0x82370290, 0x894ACC3F) && (*(volatile DWORD *)T(0x82370290) >> 26) == 34)
            s_clothWord = *(volatile DWORD *)T(0x82370290);
        else Log("photo mode: cloth code differs, MULTI_CLOTH stands while frozen");
    }
    InstallHook(T(0x823B9CC8), (DWORD)Hook_FlushQueue, (DWORD)Tramp_FlushQueue);
    InstallHook(T(0x82792068), (DWORD)Hook_Keystroke, (DWORD)Tramp_Keystroke);
    /* replaced outright: the entry jump covers the three instructions and the padding */
    WriteCode(gs + 12, BCTR);
    WriteCode(gs + 8, Mtctr(11));
    WriteCode(gs + 4, Ori(11, (DWORD)Hook_GetState));
    WriteCode(gs + 0, Lis(11, (DWORD)Hook_GetState));
    Log("editor: on (LB Alpha look, RB materials on character select); photo mode: on (click both sticks in a match); "
        "options: Settings > Game > Others");
}

/* title exit: the font texture went with the game's memory */
static void MenuReset(void)
{
    s_menuOpen = FALSE;
    s_viewOpen = FALSE;
    s_viewPlay[0] = s_viewPlay[1] = 0;
    s_edLivePlayer = 0xFF;
    s_fontTexels = NULL;
    s_fontFailed = FALSE;
    memset(s_menuBlock, 0, sizeof s_menuBlock);
    memset(s_menuPrev, 0, sizeof s_menuPrev);
    s_saveRequest = 0;
    s_saveResult = 0;
    s_iniBackedUp = FALSE;
    s_kbState = 0;
    s_edKind = ED_ALPHA;
    s_optOpen = FALSE;
    s_optChanged = FALSE;
    s_muOpen = FALSE;
    s_mdOpen = FALSE;
    s_glOpen = FALSE;
    UpdReset();
    s_sv = SV_OFF;
    s_netStop = s_packStop = TRUE;  /* a download still running ends */
    s_bgmChanged = FALSE;
    s_flashCol = 0;
    memset(s_touchN, 0, sizeof s_touchN);
}
