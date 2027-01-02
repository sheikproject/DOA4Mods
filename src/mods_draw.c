/* 1.0: the MODS page in the clothes of Zack's Shop (included by mods_page.c). Its panels, tabs, scroll bar and
 * window are the shop's own pictures (spZshop.xpr, rect numbers as in the game's table 82C74FF0), placed as the
 * shop's code does (824EFA10, 824DEFD0, 824DF520, 824EDAB0, 824EE700). They, the thumbnails, the large picture
 * and the costume window are in the memory only while the page is open.
 * Three threads: the game's draws and reads the pads, "net" (as long as the page is open) does what needs
 * the network and fetches pictures when nothing else is asked for, "view" draws the costume window and Nikki
 * (view_core.h, nik_core.h) with three helpers. */

/* ---- pictures: sprites 1 - 4 and 5+ of the plugin's slot */
#define VW_SIZE 448
static volatile BOOL s_glRun;                   /* the gallery's thread (gallery.c), its pictures use the same places */
enum { SP_FONT, SP_PIC, SP_THUMB, SP_VIEW, SP_VIEW2, SP_VIEW3, SP_NIK, SP_NIK2, SP_ROOM, SP_NEWS, SP_ART };
#define ROOM_PITCH 608  /* NK_RW, a multiple of 32 */
#define PIC_THUMB (PIC_GLYPH + 1)
#define PIC_VIEW  (PIC_THUMB + TH_N)
#define PIC_NIK   (PIC_VIEW + 1)
static const BYTE ZS_WANT[ZS_ART] = {0, 1, 8, 9, 25, 27, 28, 29, 30};
static ArtRec s_zsRec[ZS_ART];
static DWORD s_picRec[8][10];
static void *s_zsMem;
static DWORD *s_nkTex[2], *s_roomTex;
static volatile BOOL s_nkOn;              /* Nikki is there to be drawn */
static volatile DWORD s_nkShow;
static volatile BOOL s_roomOn;
static volatile float s_nkYaw;           /* the camera in her room */
static DWORD s_nkFrames;
static volatile BOOL s_zsOn, s_picOn;     /* there to be drawn */
static volatile BOOL s_mdNet, s_vwRun;    /* the threads */
static float s_zsAnim;

/* ---- a costume to be shown (sel_view.c: on the character select screen) */
static volatile BOOL s_vwOpen;            /* the window that says it is being read */
static volatile int s_vwState;            /* 0 reading, 2 failed, 3 ready */
static char s_vwName[48], s_vwErr[120];
/* the heads it can wear, beside it (view_core.h: s_hd) */
static int s_hdRow, s_hdTop;
static DWORD s_hdWait;                    /* frames until the head under the cursor is shown */
static BOOL s_hdNew, s_hdAsk, s_hdFull;   /* to be saved; the costume was just installed without one; no more fit */
#define HD_ROWS 14

/* ---- what the page shows */
static BOOL s_mdShots;                    /* the screenshot viewer */
static int s_mdShot;
static volatile DWORD s_mdRest;           /* frames the cursor has been where it is */
static DWORD s_mdBad;                     /* the mod whose details could not be had in the background */

static void PicRec(DWORD *r, const void *texels, DWORD pitch, DWORD h)
{
    DWORD i;
    for (i = 0; i < 10; i++) r[i] = s_fontTex[i];
    r[4] = (pitch / 32) << 22 | 2;
    r[5] = (MmGetPhysicalAddress((void *)texels) & 0xFFFFF000) | (s_fontTex[5] & 0xFFF);
    r[6] = (pitch - 1) | (h - 1) << 13;
}
static DWORD *PicMem(DWORD w, DWORD h)
{
    DWORD *p = MemRoom(w * h * 4) ? (DWORD *)XPhysicalAlloc(w * h * 4, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE) : NULL;
    if (p) memset(p, 0, w * h * 4);
    return p;
}

static void PicsLoad(void)
{
    const short *r = (const short *)G32(G_SPR_RECTS + 22 * 4);
    DWORD i, k, t0 = GetTickCount();
    if (r && MmIsAddressValid((void *)r) && r[163 * 6 + 2] - r[163 * 6] == 274 && (s_zsMem = ArtLoad("spZshop.xpr", ZS_WANT, ZS_ART, s_zsRec)) != NULL) {
        for (i = 0; i < ZS_RECTS; i++) {
            SprRectEntry *e = &s_fontRects[ZS_GLYPH + i];
            DWORD pic = *(const DWORD *)(r + i * 6 + 4) & 0xFFFF;
            for (k = 0; k < ZS_ART && ZS_WANT[k] != pic; k++) {}
            memset(e, 0, sizeof *e);
            if (k < ZS_ART) memcpy(e, r + i * 6, 8), e->sprite = SP_ART + k;
        }
        for (k = 0; k < ZS_ART; k++) {
            s_fontHandles[(SP_ART + k) * 2] = (DWORD)s_zsRec[k].tex;
            s_fontHandles[(SP_ART + k) * 2 + 1] = s_zsRec[k].pal[0] ? (DWORD)s_zsRec[k].pal : 0;
        }
        __sync();
        s_zsOn = TRUE;
    }
    s_gbPicW = s_gbPicMod = 0;
    memset(s_th, 0, sizeof s_th);
    s_gbPic = PicMem(GB_PIC_W, GB_PIC_H);
    s_thPix = PicMem(TH_PITCH, 256);
    if (s_gbPic && s_thPix) {
        PicRec(s_picRec[0], s_gbPic, GB_PIC_W, GB_PIC_H), PicRec(s_picRec[1], s_thPix, TH_PITCH, 256);
        s_fontHandles[SP_PIC * 2] = (DWORD)s_picRec[0], s_fontHandles[SP_PIC * 2 + 1] = 0;
        s_fontHandles[SP_THUMB * 2] = (DWORD)s_picRec[1], s_fontHandles[SP_THUMB * 2 + 1] = 0;
        for (i = 0; i < TH_N; i++) {
            SprRectEntry *e = &s_fontRects[PIC_THUMB + i];
            e->u0 = (short)(i % TH_COLS * GB_TH_W), e->v0 = (short)(i / TH_COLS * GB_TH_H);
            e->u1 = (short)(e->u0 + GB_TH_W), e->v1 = (short)(e->v0 + GB_TH_H), e->sprite = SP_THUMB;
        }
        __sync();
        s_picOn = TRUE;
    }
    Log("mods: page pictures: shop %s, thumbnails %s, %u ms", s_zsOn ? "read" : "not read", s_picOn ? "on" : "off (memory)", GetTickCount() - t0);
}

static void PhysFree(void *p) { if (p) XPhysicalFree(p); }
static void PicsFree(void)
{
    s_zsOn = s_picOn = FALSE;
    __sync();
    Sleep(300);   /* the frames that still use them */
    PhysFree(s_zsMem), PhysFree(s_gbPic), PhysFree(s_thPix);
    s_zsMem = NULL, s_gbPic = s_thPix = NULL;
    s_gbPicW = 0;
}

/* ---- the "net" thread */
static const GbMod *ModAt(void)
{
    int r = s_mdRow[1];
    return s_mdTab == 1 && s_gb && r >= 0 && r < (int)s_gbN ? &s_gb[r] : NULL;
}

/* one picture (or the details of the mod looked at) that is missing; FALSE: nothing is */
static BOOL PicWork(void)
{
    const GbMod *m = ModAt();
    DWORD i, at;
    if (!m || !s_picOn) return FALSE;
    if (s_gfMod == m->id) {
        at = s_mdShots ? (DWORD)s_mdShot : GB_SMALL;
        if ((s_gbFirst[0] || s_gbShotN) && !(s_gbPicW && s_gbPicMod == m->id && s_gbPicAt == at) && s_gbPicBad != at + 1) {
            GbPicture(at);
            return TRUE;
        }
    }
    for (i = 0; i < GB_ROWS && s_mdTop[1] + i < s_gbN; i++)
        if (!GbThumbOf(s_gb[s_mdTop[1] + i].id)) {
            GbThumbGet(&s_gb[s_mdTop[1] + i]);
            return TRUE;
        }
    if (s_gfMod != m->id && s_mdRest > 20 && s_mdBad != m->id) {
        DWORD id = m->id;
        if (!GbDetails(id) && !s_netStop) s_mdBad = id;
        return TRUE;
    }
    return FALSE;
}

static DWORD WINAPI NetThread(LPVOID none)
{
    DWORD job;
    (void)none;
    while (s_mdOpen && !s_fontTexels) Sleep(20);
    if (s_mdOpen) PicsLoad();
    while (s_mdOpen || s_mdJob >= JOB_LIST) {
        DWORD i;
        s_netStop = s_packStop = FALSE;
        __sync();
        job = s_mdJob >= JOB_LIST ? InterlockedExchange((volatile LONG *)&s_mdJob, JOB_NONE) : 0;
        if (job) {
            ModsRun(job);
            s_mdBad = 0;
            continue;
        }
        if (s_mdBusy || !s_mdOpen || !PicWork()) Sleep(30);
        for (i = 0; i < TH_N; i++) {   /* the rows on the screen keep theirs */
            DWORD k;
            for (k = 0; s_gb && k < GB_ROWS && s_mdTop[1] + k < s_gbN; k++)
                if (s_th[i].state && s_th[i].id == s_gb[s_mdTop[1] + k].id) s_th[i].used = GetTickCount();
        }
    }
    while (s_vwRun) Sleep(20);
    PicsFree();
    s_mdNet = FALSE;
    return 0;
}

/* ---- the "view" thread and its helpers */
static BOOL MdThread(DWORD(WINAPI *fn)(LPVOID), DWORD stack, int prio, DWORD hw);
static volatile BOOL s_hpOn;
static volatile LONG s_hpN;
static DWORD WINAPI HelpThread(LPVOID none)
{
    (void)none;
    while (s_hpOn) if (!MvBands()) Sleep(s_mvBusy ? 0 : 1);
    InterlockedDecrement(&s_hpN);
    return 0;
}

/* a finished picture into the texture that is hidden the longest, once the GPU is surely done with it: two
 * frames after it was replaced (hid: when that was). With two textures that is never more than 29 pictures
 * a second, with three it is as many as there are frames */
static void ViewShow(DWORD *const *tex, DWORD n, volatile DWORD *show, DWORD *hid, const DWORD *px, DWORD w, DWORD h, DWORD pitch)
{
    DWORD old = *show, k = (old + 1) % n, i, t;
    if (!tex[k]) k = 0;
    if (k == old) k = 1;   /* (there was no memory for the third) */
    t = GetTickCount() - hid[k];
    if (t < 34) Sleep(34 - t);
    for (i = 0; i < h; i++) memcpy(tex[k] + i * pitch, px + i * w, w * 4);
    __sync();
    *show = k;
    hid[old] = GetTickCount();
}
/* how often a moving picture may be drawn for smooth edges when once takes ms */
static DWORD ViewTimes(float ms, float most) { return ms * 4 < most ? 4 : ms * 2 < most ? 2 : 1; }

/* the room behind her, unpacked for the GPU: a few milliseconds */
static void RoomLoad(void)
{
#ifdef NIK_HAS_ROOM
    const DWORD *b = NIK_ROOM;
    DWORD x, y, i, k, q[4];
    if ((s_roomTex = PicMem(ROOM_PITCH, NK_H)) == NULL) return;
    for (y = 0; y < NK_H; y += 4)
        for (x = 0; x < NK_RW; x += 4, b += 2) {
            for (i = 0; i < 2; i++) {
                DWORD c = i ? b[0] & 0xFFFF : b[0] >> 16;
                q[i] = 0xFF000000u | (c >> 11) * 255 / 31 << 16 | (c >> 5 & 63) * 255 / 63 << 8 | (c & 31) * 255 / 31;
            }
            for (i = 2; i < 4; i++)
                for (q[i] = 0xFF, k = 16; k < 24; k -= 8) q[i] = q[i] << 8 | (2 * (q[i - 2] >> k & 255) + (q[3 - i] >> k & 255)) / 3;
            for (i = 0; i < 16; i++) s_roomTex[(y + (i >> 2)) * ROOM_PITCH + x + (i & 3)] = q[b[1] >> ((3 - (i >> 2)) * 8 + (i & 3) * 2) & 3];
        }
    PicRec(s_picRec[6], s_roomTex, ROOM_PITCH, NK_H);
    s_fontHandles[SP_ROOM * 2] = (DWORD)s_picRec[6], s_fontHandles[SP_ROOM * 2 + 1] = 0;
    __sync();
    s_roomOn = TRUE;
#endif
}

static DWORD WINAPI ViewThread(LPVOID none)
{
    static const DWORD hw[3] = {5, 3, 2};
    const DWORD n = VW_SIZE * VW_SIZE;
    DWORD *px, i, last = GetTickCount(), nkHid[2] = {0, 0}, drawn = 0;
    Nikki *nk = NULL;
    DWORD nkNext = 0, nkTry = 0;     /* 1.33: when to try again to read her */
    float nkCost = 4;
    MEMORYSTATUS ms;
    (void)none;
    px = (DWORD *)MemAlloc(n * 12);
    s_hpOn = TRUE;
    for (i = 0; i < 3; i++) {
        InterlockedIncrement(&s_hpN);
        if (!MdThread(HelpThread, 0x8000, THREAD_PRIORITY_BELOW_NORMAL, hw[i])) InterlockedDecrement(&s_hpN);
    }
    RoomLoad();
    while (s_mdOpen) {
        DWORD now = GetTickCount(), t, times;
        float dt = (now - last) * 0.001f;
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        if (s_vwOpen || s_mdTab != 0 || !px || !s_zsOn) {
            Sleep(30);
            continue;
        }
        if (!nk && (!nkTry || (int)(now - nkNext) >= 0)) {
            GlobalMemoryStatus(&ms);
            if (ms.dwAvailPhys > 0x700000 && (nk = NkLoad()) != NULL) {
                for (i = 0; i < 2; i++)
                    if (!s_nkTex[i]) s_nkTex[i] = PicMem(NK_PW, NK_H);
                if (!s_nkTex[0] || !s_nkTex[1]) NkFree(nk), nk = NULL;
                else for (i = 0; i < 2; i++) {
                    PicRec(s_picRec[4 + i], s_nkTex[i], NK_PW, NK_H);
                    s_fontHandles[(SP_NIK + i) * 2] = (DWORD)s_picRec[4 + i], s_fontHandles[(SP_NIK + i) * 2 + 1] = 0;
                }
            }
            if (nk || ++nkTry == 1 || nkTry % 10 == 0)
                Log("mods: Nikki %s, %u ms, %u KB free", nk ? "is here" : "could not be read", GetTickCount() - now, ms.dwAvailPhys >> 10);
            last = GetTickCount(), nkNext = last + 2000;
            continue;
        }
        if (!nk) {
            Sleep(30);
            continue;
        }
        NkPose(nk, dt);
        times = ViewTimes(nkCost, 34);
        t = GetTickCount();
        if (!NkDraw(nk, px, px + n, s_nkYaw, times)) {
            NkFree(nk), nk = NULL;
            s_nkOn = FALSE;
            nkNext = GetTickCount() + 2000, nkTry++;
            continue;
        }
        nkCost += ((float)(GetTickCount() - t) / times - nkCost) * 0.2f;
        ViewShow(s_nkTex, 2, &s_nkShow, nkHid, px, NK_PW, NK_H, NK_PW);
        s_nkOn = TRUE;
        if (++drawn == 60) Log("mods: Nikki takes %u.%u ms, drawn %u times a picture", (DWORD)nkCost, (DWORD)(nkCost * 10) % 10, times);
    }
    s_nkOn = s_roomOn = FALSE;
    s_hpOn = FALSE;
    __sync();
    while (s_hpN > 0) Sleep(5);
    NkFree(nk), MemFree(px);
    Sleep(150);
    for (i = 0; i < 2; i++) PhysFree(s_nkTex[i]), s_nkTex[i] = NULL;
    PhysFree(s_roomTex), s_roomTex = NULL;
    s_vwRun = FALSE;
    return 0;
}

static BOOL MdThread(DWORD(WINAPI *fn)(LPVOID), DWORD stack, int prio, DWORD hw)
{
    HANDLE th;
    DWORD id;
    if (ExCreateThread(&th, stack, &id, (PVOID)XapiThreadStartup, fn, NULL, THREAD_FLAGS | CREATE_SUSPENDED) != 0) return FALSE;
    XSetThreadProcessor(th, hw);
    SetThreadPriority(th, prio);
    ResumeThread(th);
    CloseHandle(th);
    return TRUE;
}

/* the main menu's icons of MODS and GALLERY: Zack's Shop (spLvmodW.xpr, picture 26) and the gallery of DOA2 Ultimate (GlIcon), as two
 * more pictures of the main menu's icons (sprite slot 5; MainMenuInstall made room). The old ones stay if they cannot be read */
static BOOL GlIcon(DWORD *rec);
static void MenuIconLoad(void)
{
    static const BYTE want[1] = {26};
    static ArtRec rec[IC_OWN];
    static BOOL done;
    BOOL have[IC_OWN];
    DWORD k;
    if (done || !s_mmIcon || !s_picReady) return;
    done = TRUE;
    have[0] = ArtLoad("spLvmodW.xpr", want, 1, rec) != NULL && rec[0].pal[0];
    have[1] = GlIcon(rec[1].tex);
    for (k = 0; k < IC_OWN; k++) s_icHandles[(IC_SPRITES + k) * 2] = (DWORD)rec[k].tex, s_icHandles[(IC_SPRITES + k) * 2 + 1] = rec[k].pal[0] ? (DWORD)rec[k].pal : 0;
    __sync();
    for (k = 0; k < IC_OWN; k++) {      /* the menu may be on the screen already: its entries stay, only what they show changes */
        short *r = s_icRects + (IC_RECTS + k) * 6;
        if (have[k]) r[0] = r[1] = 0, r[2] = r[3] = 128, *(DWORD *)(r + 4) = 5 << 16 | (IC_SPRITES + k);
    }
    Log("main menu: the icons of MODS and GALLERY: %s, %s", have[0] ? "read" : "not read", have[1] ? "read" : "no memory");
}

/* plugin thread, every loop */
static void SvService(void);
static void GalleryService(void);
static void ModsService(void)
{
    DWORD job = s_mdJob;
    SvService();
    UpdService();
    if (job && job < JOB_LIST) {
        s_mdJob = JOB_NONE;
        ModsRun(job);
    }
    if (s_mdOpen && !s_mdNet && !s_updRun && !s_glRun) {
        s_mdNet = TRUE;
        if (!MdThread(NetThread, 0x10000, THREAD_PRIORITY_NORMAL, 4)) {
            Log("mods: no thread for the network");
            s_mdNet = FALSE, s_mdJob = JOB_NONE, s_mdBusy = JOB_NONE;
            Sleep(500);
        }
    }
    if (s_mdOpen && !s_vwRun && s_mdNet) {
        s_vwRun = TRUE;
        if (!MdThread(ViewThread, 0x10000, THREAD_PRIORITY_BELOW_NORMAL, 4)) s_vwRun = FALSE, s_vwOpen = FALSE;
    }
    GalleryService();
    MenuIconLoad();
}

/* ---- drawing */
static void ModsOpen(void)
{
    s_mdSure = FALSE;
    s_mdFocus = 0;
    s_mdMsgAge = 0;
    s_mdShots = FALSE;
    s_vwOpen = FALSE;
    s_zsAnim = 0;
    s_mdBad = 0;
    s_nkFrames = 0;
    NkAsk(NK_ENTER, NK_WHAT);
    PageSong(BGM_CHARS + 4);
    __lwsync();
    s_mdOpen = TRUE;
    ModsAsk(s_mdTab && !s_gbN ? JOB_LIST : JOB_LOAD);
}

/* text cut to w, with two dots */
static float FitText(float x, float y, const char *s, float w, DWORD argb, float k)
{
    char b[96];
    DWORD n;
    _snprintf(b, sizeof b, "%s", s);
    b[sizeof b - 1] = 0;
    for (n = (DWORD)strlen(b); n > 2 && GameTextWidth(b, k) > w;) {
        b[--n] = 0;
        b[n - 1] = b[n - 2] = '.';
    }
    return GameText(x, y, b, argb, k);
}
/* around x, cut to w, without a shadow */
static void BubbleText(float x, float y, const char *s, float w, DWORD argb, float k)
{
    float n = GameTextWidth(s, k);
    FitText(x - (n < w ? n : w) * 0.5f, y, s, w, argb, k);
}
/* the same with a dark shadow, for the coloured panels */
static float FitShade(float x, float y, const char *s, float w, DWORD argb, float k)
{
    FitText(x + 1.5f, y + 1.5f, s, w, (argb & 0xFF000000) | 0x101010, k);
    return FitText(x, y, s, w, argb, k);
}

/* words in lines of width w, at most n lines; returns the y after them */
static float WrapText(float x, float y, const char *s, float w, int n, DWORD argb, float k, float row)
{
    char line[128];
    while (*s && n--) {
        DWORD i = 0, cut = 0;
        while (s[i] && i < sizeof line - 1) {
            line[i] = s[i];
            line[i + 1] = 0;
            if (GameTextWidth(line, k) > w) break;
            i++;
            if (s[i] == ' ' || !s[i]) cut = i;
        }
        if (!cut) cut = i ? i : 1;
        line[cut] = 0;
        GameText(x + 1.5f, y + 1.5f, line, (argb & 0xFF000000) | 0x101010, k);
        GameText(x, y, line, argb, k);
        y += row;
        s += cut;
        while (*s == ' ') s++;
    }
    return y;
}

static void ModsList(DWORD n, int rows, int *row, int *top)
{
    int r = *row, t = *top;
    if (r >= (int)n) r = n ? (int)n - 1 : 0;
    if (t > (int)n - rows) t = (int)n - rows;
    if (r < t) t = r;
    if (r >= t + rows) t = r - rows + 1;
    if (t < 0) t = 0;
    *row = r, *top = t;
}

static void ShopPic(DWORD rect, float x, float y, float w, float h, DWORD argb)
{
    const SprRectEntry *e = &s_fontRects[ZS_GLYPH + rect];
    MenuQuad(ZS_GLYPH + rect, x, y, w / (e->u1 - e->u0), h / (e->v1 - e->v0), argb);
}
/* nine pieces from rect r on (rows of three): the corners as they are (times k), the rest stretched */
static void ShopPic9(DWORD r, float x, float y, float w, float h, float k, DWORD argb)
{
    const SprRectEntry *e = &s_fontRects[ZS_GLYPH + r];
    float cx[4], cy[4];
    int i, j;
    cx[0] = x, cx[1] = x + (e[0].u1 - e[0].u0) * k, cx[2] = x + w - (e[2].u1 - e[2].u0) * k, cx[3] = x + w;
    cy[0] = y, cy[1] = y + (e[0].v1 - e[0].v0) * k, cy[2] = y + h - (e[6].v1 - e[6].v0) * k, cy[3] = y + h;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++)
            if (cx[j + 1] > cx[j] && cy[i + 1] > cy[i]) ShopPic(r + i * 3 + j, cx[j], cy[i], cx[j + 1] - cx[j], cy[i + 1] - cy[i], argb);
}

#define PX 64.0f     /* the left panel */
#define PW 570.0f
#define PY 92.0f
#define PH 508.0f
#define TABW 230.0f
#define RX 656.0f    /* the right one */
#define RW 560.0f

/* the shop's folder: two tabs, the open one's panel */
static void ShopFolder(int tab, float sl, float t)
{
    DWORD c = tab ? 16 : 0, o = tab ? 0 : 16, argb = Fade(0xFFFFFFFF, t), dim = Fade(0xFF909090, t);
    float x = PX - sl, sy = PY + 43, by = sy + 60, bh = PH - 43 - 60 - 15, ot = x + (tab ? 0 : TABW), at = x + (tab ? TABW : 0);
    ShopPic(o, ot, PY, 24, 43, dim), ShopPic(o + 1, ot + 24, PY, TABW - 48, 43, dim), ShopPic(o + 2, ot + TABW - 24, PY, 24, 43, dim);
    ShopPic(c, at, PY, 24, 43, argb), ShopPic(c + 1, at + 24, PY, TABW - 48, 43, argb), ShopPic(c + 2, at + TABW - 24, PY, 24, 43, argb);
    if (!tab) {
        ShopPic(3, x, sy, 24, 60, argb), ShopPic(6, x + 24, sy, TABW - 36, 60, argb), ShopPic(7, x + TABW - 12, sy, 24, 60, argb);
        ShopPic(8, x + TABW + 12, sy, PW - TABW - 36, 60, argb), ShopPic(9, x + PW - 24, sy, 24, 60, argb);
    } else {
        ShopPic(19, x, sy, 24, 60, argb), ShopPic(20, x + 24, sy, TABW - 36, 60, argb), ShopPic(21, x + TABW - 12, sy, 24, 60, argb);
        ShopPic(22, x + TABW + 12, sy, TABW - 24, 60, argb), ShopPic(23, x + 2 * TABW - 12, sy, 24, 60, argb);
        ShopPic(24, x + 2 * TABW + 12, sy, PW - 2 * TABW - 36, 60, argb), ShopPic(25, x + PW - 24, sy, 24, 60, argb);
    }
    ShopPic(c + 10, x, by, 324, bh, argb), ShopPic(c + 11, x + 324, by, PW - 388, bh, argb), ShopPic(c + 12, x + PW - 64, by, 64, bh, argb);
    ShopPic(c + 13, x, by + bh, 324, 15, argb), ShopPic(c + 14, x + 324, by + bh, PW - 388, 15, argb), ShopPic(c + 15, x + PW - 64, by + bh, 64, 15, argb);
}

static void ShopScroll(float x, float y, float h, int n, int rows, int top, float t)
{
    DWORD argb = Fade(0xFFFFFFFF, t);
    float in = h - 40, th = n > 0 ? in * rows / n : in, ty;
    if (n <= rows) return;
    if (th < 24) th = 24;
    ty = y + 20 + (in - th) * top / (n - rows);
    if (!s_zsOn) {
        MenuBox(x, y, 6, h, Fade(0x50FFFFFF, t)), MenuBox(x, ty, 6, th, Fade(0xC0FFFFFF, t));
        return;
    }
    ShopPic(145, x, y, 13, 20, argb), ShopPic(146, x, y + 20, 13, h - 40, argb), ShopPic(147, x, y + h - 20, 13, 20, argb);
    ShopPic(148, x + 2, ty, 9.5f, 10, argb), ShopPic(149, x + 2, ty + 10, 9.5f, th - 20, argb), ShopPic(150, x + 2, ty + th - 10, 9.5f, 10, argb);
}

/* the large picture's texture in a box, as large as fits */
static void PicBig(float x, float y, float w, float h, DWORD argb)
{
    SprRectEntry *r = &s_fontRects[PIC_GLYPH];
    float pw = (float)s_gbPicW, ph = (float)s_gbPicH, k;
    if (!s_picOn || pw < 1 || ph < 1) return;
    r->u0 = r->v0 = 0, r->u1 = (short)pw, r->v1 = (short)ph;
    r->sprite = s_menuSlot << 16 | SP_PIC;
    k = w / pw < h / ph ? w / pw : h / ph;
    MenuQuad(PIC_GLYPH, x + (w - pw * k) * 0.5f, y + (h - ph * k) * 0.5f, k, k, argb);
}
static BOOL PicThumb(DWORD id, float x, float y, float w, DWORD argb)
{
    const GbThumb *th = s_picOn ? GbThumbOf(id) : NULL;
    if (!th || th->state != 1) return FALSE;
    MenuQuad(PIC_THUMB + (DWORD)(th - s_th), x, y, w / GB_TH_W, w / GB_TH_W, argb);
    return TRUE;
}
static void Waiting(float x, float y, const char *what, DWORD argb)   /* centred on x, with moving dots */
{
    char v[64];
    _snprintf(v, sizeof v, "%s%.*s", what, (int)((GetTickCount() >> 8) & 3), "...");
    v[sizeof v - 1] = 0;
    GameText(x - GameTextWidth(what, 1.4f) * 0.5f, y, v, argb, 1.4f);
}

/* the shop's pattern, moving along the diagonal, between the bars */
static void ShopBack(float t)
{
    const float a = 100, y0 = 84, y1 = 642;
    float d = (float)((GetTickCount() / 40) % 100), x, y;
    MenuBox(0, y0, 1280, y1 - y0, Fade(0xFF8C7038, t));
    for (y = y0 - d; y < y1; y += a)
        for (x = -d; x < 1280; x += a) {
            SprRectEntry *e = &s_fontRects[ZS_GLYPH + 113];
            float top = y < y0 ? y0 - y : 0, bot = y + a > y1 ? y + a - y1 : 0;
            if (top == 0 && bot == 0) ShopPic(113, x, y, a + 0.5f, a + 0.5f, Fade(0xFFFFFFFF, t));
            else {   /* the first and last rows are cut: two rects of the plugin's own */
                SprRectEntry *c = &s_fontRects[ZS_GLYPH + ZS_RECTS + (top > 0 ? 0 : 1)];
                *c = *e;
                c->v0 = (short)(e->v0 + top * 1.11f), c->v1 = (short)(e->v1 - bot * 1.11f);
                if (c->v1 > c->v0 + 1)
                    ShopPic(ZS_RECTS + (top > 0 ? 0 : 1), x, y + top, a + 0.5f, a - top - bot + 0.5f, Fade(0xFFFFFFFF, t));
            }
        }
}

/* over the page while the costume is read in */
static void ViewDraw(float t)
{
    const float w = 516, h = 210, x = 640 - w * 0.5f, y = 240;
    float n = GameTextWidth(s_vwName, 1.8f);
    MenuBox(0, 0, 1280, 642, Fade(0x90000000, t));
    MenuBox(x + 10, y + 10, w - 20, h - 20, Fade(0xF0181C10, t));
    if (s_zsOn) ShopPic9(104, x, y, w, h, 1, Fade(0xFFFFFFFF, t));
    else GameBox(x, y, w, h, (DWORD)(0xE0 * t));
    FitShade(n < 440 ? 640 - n * 0.5f : x + 38, y + 32, s_vwName, 440, 0xFFFFFFFF, 1.8f);
    if (s_vwState == 2) {
        WrapText(x + 40, y + 78, "This model cannot be shown:", w - 80, 1, 0xFFFFFFFF, 1.5f, 28);
        WrapText(x + 40, y + 106, s_vwErr, w - 80, 3, 0xFFFF9080, 1.4f, 26);
    } else Waiting(640, y + 100, "Loading the model", 0xFFFFFFFF);
}

static void HeadsDraw(float t)
{
    const float x = 44, y = 48, w = 336, h = 600, row = 30, ly = y + 142;
    int k;
    DWORD i;
    if (!s_hdN) return;
    MenuBox(x + 10, y + 10, w - 20, h - 20, Fade(0xF0181C10, t));
    if (s_zsOn) ShopPic9(104, x, y, w, h, 1, Fade(0xFFFFFFFF, t));
    else GameBox(x, y, w, h, (DWORD)(0xE0 * t));
    FitShade(x + 34, y + 32, "Heads", w - 68, 0xFFFFFFFF, 1.8f);
    WrapText(x + 34, y + 64, s_hdFull ? "This costume cannot have more heads." : s_hdAsk ? "This costume came without a head. Pick one or more, or No head." :
             "Pick one or more. Number 1 is used first. The others are extra hairstyles.", w - 64, 3, s_hdFull ? 0xFFFF9080 : 0xFFE8E8E8, 1.25f, 22);
    for (k = s_hdTop; k < (int)s_hdN && k < s_hdTop + HD_ROWS; k++) {
        const float yy = ly + (k - s_hdTop) * row;
        BOOL cur = k == s_hdRow;
        char v[48], *dot;
        for (i = 0; i < s_hdOnN && s_hdOn[i] != k; i++) {}
        if (cur) MenuBox(x + 28, yy - 4, w - 62, row - 1, 0xD0FFFFFF);
        MenuBox(x + 34, yy - 1, 22, 22, i < s_hdOnN || (!k && !s_hdOnN) ? 0xFF28963C : 0x90000000);
        if (i < s_hdOnN) {
            _snprintf(v, sizeof v, "%u", i + 1);
            GameText(x + 45 - GameTextWidth(v, 1.3f) * 0.5f, yy + 1, v, 0xFFFFFFFF, 1.3f);
        }
        _snprintf(v, sizeof v, "%.47s", k ? s_hd[k] : "No head");
        if ((dot = strchr(v, '.')) != NULL) *dot = 0;   /* a mod's: my.tpr/my.cat */
        FitText(x + 66, yy + 1, v, w - 106, cur ? 0xFF101010 : dot ? 0xFFFFD24A : 0xFFFFFFFF, 1.45f);
    }
    ShopScroll(x + w - 30, ly - 4, HD_ROWS * row, (int)s_hdN, HD_ROWS, s_hdTop, t);
}

/* all pictures of a mod, one at a time */
static void ShotsDraw(const GbMod *m, float t)
{
    const float x = 194, y = 46, w = 892, h = 600;
    char v[120];
    float n;
    MenuBox(0, 0, 1280, 642, Fade(0xA0000000, t));
    MenuBox(x + 10, y + 10, w - 20, h - 20, Fade(0xF0181C10, t));
    if (s_zsOn) ShopPic9(163, x, y, w, h, 1, Fade(0xFFFFFFFF, t));
    else GameBox(x, y, w, h, (DWORD)(0xE0 * t));
    MenuBox(x + 30, y + 30, GB_PIC_W, GB_PIC_H, Fade(0xC0000000, t));
    if (s_gbPicW && s_gbPicMod == m->id && s_gbPicAt == (DWORD)s_mdShot) PicBig(x + 30, y + 30, GB_PIC_W, GB_PIC_H, Fade(0xFFFFFFFF, t));
    else if (s_gbPicBad == (DWORD)s_mdShot + 1) {
        _snprintf(v, sizeof v, "Cannot show the picture: %s", s_gbPicErr);
        v[sizeof v - 1] = 0;
        GameText(640 - GameTextWidth(v, 1.4f) * 0.5f, y + 250, v, 0xFFFF9080, 1.4f);
    } else Waiting(640, y + 250, "Loading the picture", 0xFFFFFFFF);
    _snprintf(v, sizeof v, "%d of %u", s_mdShot + 1, s_gbShotN);
    n = GameTextWidth(v, 1.6f);
    FitShade(x + w - 40 - n, y + 520, v, 200, 0xFFFFD24A, 1.6f);
    FitShade(x + 40, y + 520, m->name, w - 120 - n, 0xFFFFFFFF, 1.6f);
}

/* Zack's room in the window, moved as the camera goes; every frame (nik_core.h) */
static void RoomDraw(float wx, float wy, DWORD argb)
{
    DWORD i, y0, y1;
    float yaw = NkSway(s_nkFrames++);
    s_nkYaw = yaw;
    for (i = 0; i < NK_STRIPS; i++) {
        SprRectEntry *r = &s_fontRects[ROOM_GLYPH + i];
        float from = NK_EDGE - NkStrip(i, yaw, &y0, &y1);   /* the first column that is seen, and a part */
        int u = (int)from + 1;
        r->u0 = (short)u, r->u1 = (short)(u + NK_W - 1), r->v0 = (short)y0, r->v1 = (short)y1;
        r->sprite = s_menuSlot << 16 | SP_ROOM;
        MenuQuad(ROOM_GLYPH + i, wx + u - from, wy + y0, 1, 1, argb);
    }
    MenuBox(wx - 1, wy, 2, NK_H, (argb & 0xFF000000) | 0x181C10), MenuBox(wx + NK_W - 1, wy, 2, NK_H, (argb & 0xFF000000) | 0x181C10);
}

/* the installed mods one fighter at a time, D-pad left and right: s_mdWho -1 all, a character, WHO_STAGES */
#define WHO_STAGES 100
static int s_mdWho = -1;
static WORD s_mdView[MGR_MAX];
static DWORD s_mdViewN;

static int WhoOf(const MmItem *q) { return q->stage ? WHO_STAGES : q->chr; }

static void ModsView(void)
{
    DWORD i;
    for (;;) {
        for (i = s_mdViewN = 0; s_mm && i < s_mmN && s_mdViewN < MGR_MAX; i++)
            if (s_mdWho < 0 || WhoOf(&s_mm[i]) == s_mdWho) s_mdView[s_mdViewN++] = (WORD)i;
        if (s_mdViewN || s_mdWho < 0 || s_mdBusy) return;   /* the list is empty for a moment while it is read again */
        s_mdWho = -1;           /* the last one of this fighter was removed */
    }
}

/* the next fighter that has mods (in the order of the numbers), all of them in between */
static void ModsWho(int dir)
{
    int best = -1, k, edge = -1;
    DWORD i;
    for (i = 0; s_mm && i < s_mmN; i++) {
        k = WhoOf(&s_mm[i]);
        if (s_mdWho >= 0 ? (dir > 0 ? k > s_mdWho && (best < 0 || k < best) : k < s_mdWho && k > best) : (edge < 0 || (dir > 0 ? k < edge : k > edge))) {
            if (s_mdWho >= 0) best = k;
            else edge = k;
        }
    }
    s_mdWho = s_mdWho >= 0 ? best : edge;
    s_mdRow[0] = s_mdTop[0] = 0, s_mdRest = 0;
}

static void ModsDraw(void)
{
    static const char *const tabs[2] = {"INSTALLED", "GAMEBANANA"};
    const DWORD white = 0xFFFFFFFF, grey = 0xFFC8C8D0, gold = 0xFFFFD24A, green = 0xFF7CFC7C, black = 0xFF101010, dull = 0xFF9C949C;
    float t, sl, x, y, zt;
    DWORD busy = s_mdBusy, i, box, on = 0;
    int k;
    char v[200];
    Foot foot[5];
    DWORD nf = 0;
    BOOL base = BaseLoaded(), shop = s_zsOn;
    const GbMod *m = NULL;
    const MmItem *it = NULL;
    if (s_muClosing) {
        if (s_muAnim > 0) s_muAnim--;
    } else if (s_muAnim < MU_ANIM) s_muAnim++;
    t = (float)s_muAnim / MU_ANIM;
    sl = (1.0f - t) * (1.0f - t) * 120.0f;
    box = (DWORD)(0xA3 * t);
    s_zsAnim = shop ? (s_zsAnim < 1 ? s_zsAnim + 1.0f / 12 : 1) : 0;
    if (s_zsAnim > 1) s_zsAnim = 1;
    zt = t * s_zsAnim;
    s_mdRest++;
    if (!base) MenuBox(0, 0, 1280, 720, Fade(0xB0000000, t));
    if (shop) ShopBack(zt);
    SprQuad(4 << 16 | 103, 75 - sl, 51, 1, 1, Fade(white, t));
    SprQuad(4 << 16 | 102, 1197 - MODS_TITLE_W + sl, 50, 1, 1, Fade(white, t));
    if (shop) {
        ShopFolder(s_mdTab, sl, zt);
        ShopPic9(163, RX + sl, PY, RW, PH, 1, Fade(white, zt));
    } else {
        GameBox(PX - sl, PY + 43, PW, PH - 43, box);
        GameBox(RX + sl, PY, RW, PH, box);
    }
    /* the tabs' names, between LB and RB */
    for (k = 0; k < 2; k++) {
        float w = GameTextWidth(tabs[k], 1.5f);
        FitShade(PX - sl + TABW * k + (TABW - w) * 0.5f, PY + 16, tabs[k], TABW, Fade(k == s_mdTab ? white : dull, t), 1.5f);
    }
    if (base) {
        SprQuad(194, PX - sl + 2 * TABW + 16, PY + 10, 0.5f, 0.5f, Fade(white, t));
        SprQuad(195, PX - sl + 2 * TABW + 62, PY + 10, 0.5f, 0.5f, Fade(white, t));
    }
    v[0] = 0;
    if (s_mdTab == 0) {
        const float row = 37, ly = PY + 112;
        ModsView();
        if (!busy) ModsList(s_mdViewN, MD_ROWS, &s_mdRow[0], &s_mdTop[0]);
        for (i = 0; i < s_mdViewN; i++) on += !s_mm[s_mdView[i]].off;
        for (k = s_mdTop[0]; k < (int)s_mdViewN && k < s_mdTop[0] + MD_ROWS; k++) {
            const MmItem *q = &s_mm[s_mdView[k]];
            BOOL cur = k == s_mdRow[0];
            DWORD c = cur ? black : q->off ? dull : white;
            y = ly + (k - s_mdTop[0]) * row, x = PX + 34 - sl;
            if (cur) MenuBox(x - 10, y - 5, 488, row - 1, Fade(0xD0FFFFFF, t));
            GameText(x, y + 5, q->off ? "OFF" : "ON", Fade(cur ? black : q->off ? dull : green, t), 1.45f);
            if (!q->stage && q->chr < 25) LifebarIcon(q->chr, x + 60, y - 3, 74, Fade(q->off ? 0xFF808080 : white, t));
            else FitText(x + 62, y + 5, q->stage ? "Stage" : "?", 80, Fade(cur ? c : q->off ? dull : grey, t), 1.45f);
            FitText(x + 150, y + 5, q->name, 322, Fade(c, t), 1.55f);
        }
        ShopScroll(PX + PW - 34 - sl, ly - 4, MD_ROWS * row, (int)s_mdViewN, MD_ROWS, s_mdTop[0], t);
        if (!s_mmN && !busy) GameText(PX + 34 - sl, ly, "No mods installed yet", Fade(grey, t), 1.5f);
        _snprintf(v, sizeof v, s_mdWho < 0 ? "%u of %u mods are on" : "%u of %u on", on, s_mdViewN);
        v[sizeof v - 1] = 0;
        x = PX + 34 - sl, y = PY + 66;
        if (s_mmN) {            /* whose mods: < face name >, how many on the right */
            float w = GameTextWidth(v, 1.35f), nx = x + 24;
            FitShade(x, y, "<", 30, Fade(gold, t), 1.6f);
            if (s_mdWho >= 0 && s_mdWho < 25) LifebarIcon((DWORD)s_mdWho, nx, y - 7, 84, Fade(white, t)), nx += 94;
            FitShade(nx, y, s_mdWho < 0 ? "All" : s_mdWho == WHO_STAGES ? "Stages" : s_mdWho < MD_CHARS ? MD_NAME[s_mdWho] : "?", 440 - w - 30 - (nx - x), Fade(white, t), 1.5f);
            FitShade(x + 440 - w, y + 2, v, 300, Fade(grey, t), 1.35f);
            FitShade(x + 456, y, ">", 30, Fade(gold, t), 1.6f);
        }
        it = s_mdRow[0] < (int)s_mdViewN ? &s_mm[s_mdView[s_mdRow[0]]] : NULL;
        if (it) {
            const float tw = RW - 80;
            char kind[64];
            if (it->stage) _snprintf(kind, sizeof kind, "Stage%s", it->off ? ", off" : "");
            else {
                const char *who = it->chr < MD_CHARS ? MD_NAME[it->chr] : "?";
                _snprintf(kind, sizeof kind, "%s's Costume%s", who, it->off ? ", off" : "");
            }
            kind[sizeof kind - 1] = 0;
            if (shop) {   /* what Nikki says: the shop's bubble (160097 - 160099) */
                const float bx = RX + (RW - NK_W) * 0.5f + sl, by = PY + 381, bh = 120;
                ShopPic(151, bx, by, 64, bh, Fade(white, zt)), ShopPic(152, bx + 64, by, 406, bh, Fade(white, zt)), ShopPic(153, bx + 470, by, 70, bh, Fade(white, zt));
                BubbleText(bx + 270, by + 22, it->name, 400, Fade(black, zt), 1.65f);
                BubbleText(bx + 270, by + 50, kind, 400, Fade(0xFFB04800, zt), 1.4f);
                BubbleText(bx + 270, by + 74, it->what, 400, Fade(0xFF404040, zt), 1.3f);
            } else {
                x = RX + 34 + sl, y = PY + 34;
                y = WrapText(x, y, it->name, tw, 3, Fade(white, t), 1.7f, 32) + 8;
                y = WrapText(x, y, kind, tw, 2, Fade(gold, t), 1.45f, 28) + 8;
                y = WrapText(x, y, it->what, tw, 6, Fade(white, t), 1.35f, 26) + 12;
                WrapText(x, y, it->off ? "This mod is off. The game will not load it." : it->stage ? "" : "Choose Model to see what it looks like.", tw, 4, Fade(grey, t), 1.25f, 24);
            }
        }
        if (shop) {   /* Nikki in Zack's room, where the shop has its window: 10 below the panel's edge */
            const float wx = RX + (RW - NK_W) * 0.5f + sl, wy = PY + 10;
            MenuBox(wx, wy, NK_W, NK_H, Fade(0xB0181C10, zt));
            if (s_roomOn) RoomDraw(wx, wy, Fade(white, zt));
            if (s_nkOn) {
                SprRectEntry *r = &s_fontRects[PIC_NIK];
                r->u0 = r->v0 = 0, r->u1 = NK_PW, r->v1 = NK_H;
                r->sprite = s_menuSlot << 16 | (SP_NIK + s_nkShow);
                MenuQuad(PIC_NIK, wx + (NK_W - NK_PW) / 2, wy, 1, 1, Fade(white, zt));
            }
        }
        _snprintf(v, sizeof v, "Changes appear after you restart the game");
        if (s_mdSure && it) _snprintf(v, sizeof v, "Press Y again to remove %s and delete its files", it->name);
        if (it) {
            foot[nf].btn = BASE_BTN_A, foot[nf++].what = it->off ? "On" : "Off";
            foot[nf].btn = BASE_BTN_X, foot[nf++].what = "Move Up";
            foot[nf].btn = BASE_BTN_Y, foot[nf++].what = "Remove";
            if (!it->stage) foot[nf].btn = 197, foot[nf++].what = "Model";
        }
    } else {
        const float row = 94, ly = PY + 108;
        if (!busy) ModsList(s_gbN, GB_ROWS, &s_mdRow[1], &s_mdTop[1]);
        for (k = s_mdTop[1]; s_gb && k < (int)s_gbN && k < s_mdTop[1] + GB_ROWS; k++) {
            const GbMod *q = &s_gb[k];
            BOOL cur = k == s_mdRow[1];
            y = ly + (k - s_mdTop[1]) * row, x = PX + 30 - sl;
            if (shop) ShopPic9(154, x - 6, y - 5, 504, 92, 0.6f, Fade(cur ? (s_mdFocus ? 0xB0FFFFFF : white) : 0x38FFFFFF, zt));
            else if (cur) MenuBox(x - 6, y - 5, 504, 92, Fade(s_mdFocus ? 0x40FFFFFF : 0x90FFFFFF, t));
            MenuBox(x, y, GB_TH_W, GB_TH_H, Fade(0x80000000, t));
            if (!PicThumb(q->id, x, y, GB_TH_W, Fade(white, t))) {
                const GbThumb *th = GbThumbOf(q->id);
                if (th && th->state == 2) GameText(x + 30, y + 32, "No picture", Fade(grey, t), 1.2f);
                else Waiting(x + 72, y + 32, "", Fade(grey, t));
            }
            FitText(x + GB_TH_W + 14, y + 8, q->name, 324, Fade(cur ? black : white, t), 1.55f);
            _snprintf(v, sizeof v, "by %s", q->by);
            FitText(x + GB_TH_W + 14, y + 34, v, 324, Fade(cur ? 0xFF383838 : grey, t), 1.3f);
            _snprintf(v, sizeof v, "%u like%s%s", q->likes, q->likes == 1 ? "" : "s", q->installed ? "     Installed" : "");
            FitText(x + GB_TH_W + 14, y + 57, v, 324, Fade(cur ? 0xFF5A4000 : gold, t), 1.3f);
        }
        ShopScroll(PX + PW - 34 - sl, ly - 5, GB_ROWS * row, (int)s_gbN, GB_ROWS, s_mdTop[1], t);
        FitShade(PX + 34 - sl, PY + 66, "Dead or Alive 4 mods", 440, Fade(white, t), 1.5f);
        m = ModAt();
        if (m) {
            const float pw = 464, ph = 261, px = RX + (RW - 464) * 0.5f + sl;
            BOOL full = s_gfMod == m->id;
            x = RX + 34 + sl, y = PY + 20;
            MenuBox(px - 3, y - 3, pw + 6, ph + 6, Fade(0x90101010, t));
            if (full && s_gbPicW && s_gbPicMod == m->id) PicBig(px, y, pw, ph, Fade(white, t));
            else if (!PicThumb(m->id, px, y, pw, Fade(0xFFB0B0B0, t))) Waiting(px + pw * 0.5f, y + 120, "", Fade(grey, t));
            y += ph + 14;
            FitShade(x, y, m->name, RW - 68, Fade(white, t), 1.75f);
            y += 29;
            if (full && s_gbShotN) _snprintf(v, sizeof v, "by %s     %u like%s     %u pictures", m->by, m->likes, m->likes == 1 ? "" : "s", s_gbShotN);
            else _snprintf(v, sizeof v, "by %s     %u like%s", m->by, m->likes, m->likes == 1 ? "" : "s");
            FitShade(x, y, v, RW - 68, Fade(gold, t), 1.3f);
            y += 25;
            if (full) {
                int top = s_mdFileRow > 2 ? s_mdFileRow - 2 : 0;
                int files = s_gfN > 3 ? 3 : s_gfN ? (int)s_gfN : 1;
                const float fy = PY + PH - 24 - 27 * files;     /* the files stand at the bottom, the text gets the lines above them */
                WrapText(x, y, s_gbText, RW - 68, (int)((fy - 10 - y) / 23), Fade(white, t), 1.25f, 23);
                y = fy;
                for (i = (DWORD)top; i < s_gfN && i < (DWORD)top + 3; i++, y += 27) {
                    BOOL cur = s_mdFocus && (int)i == s_mdFileRow;
                    MenuBox(x - 8, y - 4, RW - 52, 25, Fade(cur ? 0xE0FFFFFF : 0x50000000, t));
                    FitText(x, y, s_gf[i].name, RW - 170, Fade(cur ? black : s_gf[i].bad ? 0xFFFF7060 : white, t), 1.4f);
                    _snprintf(v, sizeof v, "%u.%u MB", s_gf[i].size >> 20, ((s_gf[i].size & 0xFFFFF) * 10) >> 20);
                    GameText(x + RW - 148, y, v, Fade(cur ? black : grey, t), 1.4f);
                }
                if (!s_gfN) GameText(x, y, "No files", Fade(grey, t), 1.4f);
            } else if (s_mdBad != m->id) Waiting(RX + RW * 0.5f + sl, y + 40, "Asking GameBanana", Fade(grey, t));
        }
        _snprintf(v, sizeof v, "Choose a mod to see its details and download it");
        if (s_mdSure && m) _snprintf(v, sizeof v, "Press X again to remove %s", m->name);
        if (m) {
            foot[nf].btn = BASE_BTN_A, foot[nf++].what = s_mdFocus ? "Install" : "Open";
            if (m->installed) foot[nf].btn = BASE_BTN_X, foot[nf++].what = "Remove";
            if (s_gfMod == m->id && s_gbShotN) foot[nf].btn = 197, foot[nf++].what = "Pictures";
        }
        foot[nf].btn = BASE_BTN_Y, foot[nf++].what = "Refresh";
    }
    v[sizeof v - 1] = 0;
    if (busy > JOB_CUT) {
        DWORD done = s_packTotal ? s_packDone : s_netDone, all = s_packTotal ? s_packTotal : s_netTotal;
        if (busy == JOB_INSTALL) {
            float f = all ? (float)done / all : 0;
            if (f > 1) f = 1;
            if (s_mdJob) f = 0;
            if (!s_mdJob && (s_packDone || s_packTotal)) _snprintf(v, sizeof v, "Unpacking");
            else if (!done || s_mdJob) _snprintf(v, sizeof v, "Starting the download");
            else _snprintf(v, sizeof v, "Downloading: %u.%u of %u.%u MB", done >> 20, ((done & 0xFFFFF) * 10) >> 20, all >> 20, ((all & 0xFFFFF) * 10) >> 20);
            MenuBox(66, 601, 1148, 5, Fade(0x90000000, t));
            MenuBox(66, 601, 1148 * f, 5, Fade(gold, t));
        } else if (busy == JOB_REMOVE) _snprintf(v, sizeof v, "Removing");
        else _snprintf(v, sizeof v, "Loading from GameBanana%.*s", (int)((GetTickCount() >> 8) & 3), "...");
        nf = 0;
    } else if (s_mdMsgAge) {
        s_mdMsgAge--;
        if (!s_mdSure) _snprintf(v, sizeof v, "%s", s_mdMsg);
    }
    v[sizeof v - 1] = 0;
    if (s_vwOpen || (s_mdShots && m)) {   /* (this text is drawn over everything) */
    } else if (base) {
        float k2 = 0.85f, w = BaseTextW(v, k2);
        if (w > 1130) k2 *= 1130 / w, w = 1130;
        GameBox(50, 606, 1180, 38, shop ? (DWORD)(0xD0 * t) : box);
        BaseText(640 - w * 0.5f, 610, v, Fade(s_mdMsgAge && s_mdMsgBad && !busy ? 0xFFFF9080 : white, t), k2);
    } else GameText(84, 615, v, Fade(white, t), 1.4f);
    /* windows over it */
    if (s_vwOpen) {
        ViewDraw(t);
        nf = 0;
    } else if (s_mdShots && m) {
        ShotsDraw(m, t);
        nf = 0;
        foot[nf].btn = 194, foot[nf++].what = "Previous";
        foot[nf].btn = 195, foot[nf++].what = "Next";
    }
    foot[nf].btn = BASE_BTN_B, foot[nf++].what = busy > JOB_CUT ? "Stop" : s_vwOpen || s_mdShots ? "Close" : "Back";
    FootDraw(foot, nf, t);
}

/* ---- the pads (game thread, the page has them) */
static float PadStick(SHORT v)
{
    float f = v / 32767.0f;
    if (f > -0.25f && f < 0.25f) return 0;
    return f > 0 ? (f - 0.25f) / 0.75f : (f + 0.25f) / 0.75f;
}

#include "sel_view.c"

static void ModsInput(WORD b, WORD pressed, const XINPUT_GAMEPAD *pad)
{
    static DWORD held;
    static BOOL trig;
    WORD dirs = (WORD)(b & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN));
    int step = 0, *row = &s_mdRow[s_mdTab], n;
    BOOL sure = s_mdSure, rt = pad->bRightTrigger > 100, more = rt && !trig;
    trig = rt;
    if (s_vwOpen) {
        if (s_vwState == 3 && !s_svJob) SvGo();
        else if ((pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK)) && !s_svJob) s_vwOpen = FALSE, SvDrop(), NkAsk(NK_WHAT, 0);
        return;
    }
    if (s_svWear && !s_mdBusy) {   /* back from character select with other heads */
        s_svWear = FALSE;
        strcpy(s_mdArg, s_vwName);
        ModsAsk(JOB_WEAR);
        return;
    }
    if (s_mmAskN && !s_mdBusy && s_svOk) {   /* installed without a head: which should it wear? */
        ViewOpen(s_mmAsk[--s_mmAskN], TRUE);
        return;
    }
    if (s_mdBusy) {
        if (s_mdBusy > JOB_CUT && (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK))) {
            if (InterlockedExchange((volatile LONG *)&s_mdJob, JOB_NONE)) s_mdBusy = JOB_NONE;   /* not begun yet */
            else s_netStop = s_packStop = TRUE;
        }
        return;
    }
    held = dirs ? held + 1 : 0;
    if (s_mdShots) {
        int by = (pressed & (XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A)) || more ? 1 : pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 0;
        if (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK) || !s_gbShotN) s_mdShots = FALSE, s_netStop = TRUE, s_gbPicBad = 0;
        else if (by && s_gbShotN > 1) s_mdShot = (s_mdShot + by + (int)s_gbShotN) % (int)s_gbShotN, s_netStop = TRUE, s_gbPicBad = 0;
        return;
    }
    if (pressed || more) {
        if (sure && !(pressed & XINPUT_GAMEPAD_Y)) NkAsk(NK_WHAT, 0);
        s_mdSure = FALSE;
    }
    if (dirs && ((pressed & dirs) || (held > 18 && !(held & 3)))) step = dirs == XINPUT_GAMEPAD_DPAD_UP ? -1 : dirs == XINPUT_GAMEPAD_DPAD_DOWN ? 1 : 0;
    if (pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) {
        s_mdTab = !s_mdTab, s_mdFocus = 0, s_mdRest = 0;
        if (s_mdTab && !s_gbN) ModsAsk(JOB_LIST);
        else if (!s_mdTab) ModsAsk(JOB_LOAD);
        if (!s_mdTab) NkAsk(NK_WHAT, 0);
        return;
    }
    if (pressed & XINPUT_GAMEPAD_BACK) {
        s_muClosing = TRUE;
        return;
    }
    if (pressed & XINPUT_GAMEPAD_B) {
        if (s_mdFocus) s_mdFocus = 0;
        else s_muClosing = TRUE;
        return;
    }
    if (s_mdFocus) row = &s_mdFileRow;
    ModsView();
    if (!s_mdTab && (pressed & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT))) {
        ModsWho(pressed & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : -1);
        return;
    }
    n = s_mdFocus ? (int)s_gfN : s_mdTab ? (int)s_gbN : (int)s_mdViewN;
    if (n && step) {
        *row = (*row + step + n) % n;
        if (!s_mdFocus) s_mdRest = 0;
        if (s_mdTab && !s_mdFocus) s_netStop = TRUE;   /* the picture being fetched is of the mod before */
    }
    if (*row >= n) *row = 0;
    if (s_mdTab == 0) {
        const MmItem *m, *up;
        if (!s_mm || !n) return;
        m = &s_mm[s_mdView[*row]];
        up = *row > 0 ? &s_mm[s_mdView[*row - 1]] : NULL;      /* the one shown above it */
        strcpy(s_mdArg, m->name);
        if (more && !m->stage && s_svOk) {
            ViewOpen(m->name, FALSE);
        } else if (pressed & XINPUT_GAMEPAD_A) ModsAsk(JOB_TOGGLE);
        else if ((pressed & XINPUT_GAMEPAD_X) && up && up->chr == m->chr && up->stage == m->stage) {
            strcpy(s_mdArg2, up->name);
            --*row;
            ModsAsk(JOB_UP);
        } else if (pressed & XINPUT_GAMEPAD_Y) {
            if (sure) ModsAsk(JOB_CUT);
            else s_mdSure = TRUE, NkAsk(NK_SURE, 0);
        }
        return;
    }
    if (pressed & XINPUT_GAMEPAD_Y) {
        s_mdFocus = 0, s_gfMod = 0;
        ModsAsk(JOB_LIST);
        return;
    }
    if (!s_gb || !s_gbN || s_mdRow[1] >= (int)s_gbN) return;
    s_mdMod = s_gb[s_mdRow[1]].id;
    if (more && s_gfMod == s_mdMod && s_gbShotN) {
        s_mdShot = 0, s_mdShots = TRUE;
        s_netStop = TRUE;
    } else if ((pressed & XINPUT_GAMEPAD_X) && s_gb[s_mdRow[1]].installed) {
        if (sure) ModsAsk(JOB_REMOVE);
        else s_mdSure = TRUE;
    } else if (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_RIGHT)) {
        if (s_gfMod != s_mdMod) ModsAsk(JOB_DETAILS);
        else if (!s_mdFocus) {
            if (s_gfN) s_mdFocus = 1, s_mdFileRow = 0;
        } else if (pressed & XINPUT_GAMEPAD_A) {
            s_mdFile = (DWORD)s_mdFileRow;
            ModsAsk(JOB_INSTALL);
        }
    } else if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) s_mdFocus = 0;
}
