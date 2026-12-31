/* 1.9: updates (included by mods_page.c). A small window in the main menu says which version and installation
 * this is, and the list of changes slides up in it; Y opens the update window. The work is in upd_core.h. A
 * thread of its own asks GitHub once, when the main menu is on the screen; it never runs together with the one
 * of the MODS page (one connection at a time). Both windows are drawn with the game's own box, font and buttons. */
#define UPD_K 0.75f
#define UPD_WIDTH(s) BaseTextW(s, UPD_K)
#define UP_X 200.0f
#define UP_Y 96.0f
#define UP_W 880.0f
#define UP_H 520.0f
#define UP_ROWS 13
#define UP_ROW 28.0f
#define UP_BOX 0xE0
#define SM_X 806.0f      /* the small one */
#define SM_Y 104.0f
#define SM_W 420.0f
#define SM_H 246.0f
#define SM_K 0.65f
#define SM_ROW 23.0f
#define SM_TOP (SM_Y + 80)
#define SM_BOTTOM (SM_Y + SM_H - 50)
#define SM_LINES 600

/* each version of the plugin only runs in the installation it is made for */
#if defined DOA4_RECOMP
#define UPD_NAME "PC Recomp"
#define UPD_WHERE "the PC Recomp"
#define UPD_RESTART "Close the game and start it again to use it."
#elif defined DOA4_XENIA
#define UPD_NAME "Xenia"
#define UPD_WHERE "Xenia"
#define UPD_RESTART "Close the game and start it again to use it."
#elif defined DOA4_TITLE
#define UPD_NAME "No DashLaunch"
#define UPD_WHERE "consoles without DashLaunch"
#define UPD_RESTART "Close the game and start it again to use it."
#else
#define UPD_NAME "DashLaunch"
#define UPD_WHERE "DashLaunch"
#define UPD_RESTART "Restart your console to use it."
#endif

/* a path as the system names it; mode 0 read, 1 write as it is, 2 write anew */
static BOOL OsOpenPath(const char *path, DWORD mode, OsFile *f)
{
    HANDLE h;
    DM_IOSB io;
    DM_NETINFO net;
    if (RawOpenPath(path, mode ? 0x0003 : GENERIC_READ, mode == 2 ? 5 : 1, &h) < 0) return FALSE;
    f->h = h, f->size = 0;
    if (!mode) {
        memset(&net, 0, sizeof net);
        if (NtQueryInformationFile(h, &io, &net, sizeof net, 34) < 0 || net.EndOfFile.QuadPart >= 0x7FFFFFFF) {
            NtClose(h);
            return FALSE;
        }
        f->size = (DWORD)net.EndOfFile.QuadPart;
    }
    return TRUE;
}
static DWORD UpdPaths(char path[][160], DWORD most);
static BOOL UpdMe(DWORD *id);
#include "upd_core.h"

/* where the system read this plugin from (its loader entry: +0x24 the full name, wide), then the usual places */
static DWORD UpdPaths(char path[][UPD_PATH], DWORD most)
{
    DWORD n = 0, i;
    const BYTE *e = (const BYTE *)s_module;
    if (e && MmIsAddressValid((void *)e) && MmIsAddressValid((void *)(e + 0x2B))) {
        DWORD len = *(const WORD *)(e + 0x24) / 2;
        const WCHAR *w = *(const WCHAR *const *)(e + 0x28);
        if (len > 4 && len < UPD_PATH && w && MmIsAddressValid((void *)w) && MmIsAddressValid((void *)(w + len - 1))) {
            for (i = 0; i < len && w[i] >= 32 && w[i] < 127; i++) path[0][i] = (char)w[i];
            path[0][i] = 0;
            if (i == len) Log("update: the plugin was loaded from %s", path[n++]);
        }
    }
#ifdef DOA4_TITLE
    if (n < most) _snprintf(path[n++], UPD_PATH, "%sDOA4Mods\\doa4mods.xex", DRIVES[NUM_DRIVES - 1]);
#elif defined DOA4_XENIA
    if (n < most) _snprintf(path[n++], UPD_PATH, "%sdoa4mods.xex", DRIVES[0]);
#else
    for (i = 0; i < 2 && n < most; i++) _snprintf(path[n++], UPD_PATH, "%sdoa4mods.xex", DRIVES[i]);
#endif
    return n;
}

/* the .pe header is at the start of the loaded image; its numbers are lowest byte first */
extern const BYTE __ImageBase[];
static DWORD UpdLe(const BYTE *p) { return (DWORD)p[3] << 24 | (DWORD)p[2] << 16 | (DWORD)p[1] << 8 | p[0]; }
static BOOL UpdMe(DWORD *id)
{
    const BYTE *b = __ImageBase, *pe = b + UpdLe(b + 0x3C);
    if (b[0] != 'M' || b[1] != 'Z' || pe > b + 0x300 || pe[0] != 'P' || pe[1] != 'E') return FALSE;
    id[0] = (DWORD)b, id[1] = UpdLe(pe + 8);
    return TRUE;
}

enum { UP_NONE, UP_CHECK, UP_SHOW, UP_FAIL, UP_GET, UP_DONE, UP_BAD };
static volatile int s_upd;
static volatile DWORD s_updWant;     /* for the thread: 1 look, 2 install */
static volatile BOOL s_updRun, s_updSave;
static BOOL s_updHand;               /* asked for with Y */
static BOOL s_updNew;                /* there is a newer version */
static int s_updTop;
static DWORD s_updAge;               /* frames the window is there */
static UpdLine *s_smLine;            /* SM_LINES: the text of s_updLine again, in the small window's width */
static volatile DWORD s_smLines;
static volatile BOOL s_mdNet;
static BOOL MdThread(DWORD(WINAPI *fn)(LPVOID), DWORD stack, int prio, DWORD hw);
static volatile BOOL s_glNetRun;          /* gallery.c uses the connection */
static volatile BOOL s_nwRun, s_nwDone;   /* news.c */
static volatile DWORD s_nwSeen;
static DWORD s_nwTries;
static void NewsFetch(void);
static void NewsService(void);

/* where to cut s for the width w */
static DWORD UpdCut(const char *s, float w, float k)
{
    char line[120];
    DWORD i = 0, cut = 0;
    while (s[i] && i < sizeof line - 1) {
        line[i] = s[i], line[i + 1] = 0;
        if (BaseTextW(line, k) > w) break;
        i++;
        if (s[i] == ' ' || !s[i]) cut = i;
    }
    return cut ? cut : i ? i : 1;
}

static void UpdSmallLayout(void)
{
    DWORD i, n = 0;
    s_smLines = 0;
    if (!s_smLine) s_smLine = (UpdLine *)CoreAlloc(SM_LINES * sizeof *s_smLine);
    if (!s_smLine) return;
    for (i = 0; i < s_updLines; i++) {
        BYTE kind = s_updLine[i].kind;
        const char *q = s_updText + s_updLine[i].at;
        if (kind == 3 || (i && !kind && q[-1])) continue;     /* its first line has the whole text */
        while (*q && n < SM_LINES) {
            DWORD cut = UpdCut(q, SM_W - 48 - (kind >= 2 ? 18 : 0), SM_K);
            s_smLine[n].at = (WORD)(q - s_updText), s_smLine[n].n = (BYTE)cut, s_smLine[n].kind = kind, n++;
            if (kind == 2) kind = 3;
            q += cut;
            while (*q == ' ') q++;
        }
    }
    __lwsync();
    s_smLines = n;
}

static DWORD WINAPI UpdThread(LPVOID what)
{
    DWORD job = InterlockedExchange((volatile LONG *)&s_updWant, 0);
    BOOL ok;
    (void)what;
    s_netStop = FALSE;
    __sync();
    if (job == 1) {
        UpdStateRead();
        if (s_updOff && !s_updHand) s_upd = UP_FAIL, UpdFail("The check is turned off in " UPD_STATE);
        else {
            ok = UpdCheck(UP_W - 90);
            if (ok) {
                s_updNew = UpdNumber(s_updVer) > UpdNumber(PLUGIN_VERSION);
                UpdSmallLayout();
                Log("update: this is %s the newest version is %s", UPD_ME, s_updVer);
            } else Log("update: %s", s_updErr);
            __lwsync();
            s_upd = ok ? UP_SHOW : s_mdOpen ? UP_NONE : UP_FAIL;
        }
    } else if (job == 2) {
        ok = UpdInstall();
        Log("update to %s: %s", s_updVer, ok ? "installed" : s_updErr);
        __lwsync();
        s_upd = ok ? UP_DONE : s_netStop ? UP_SHOW : UP_BAD;
    } else if (job == 3) NewsFetch();
    s_updRun = FALSE;
    return 0;
}

/* plugin thread */
static void UpdService(void)
{
    if (s_mdOpen && s_updRun && s_upd == UP_CHECK) s_netStop = TRUE;   /* MODS needs the connection */
    NewsService();
    if (s_updSave) s_updSave = FALSE, UpdStateWrite();
    if (s_updWant && !s_updRun && !s_mdNet && !s_mdOpen && !s_glNetRun) {
        s_updRun = TRUE;
        if (!MdThread(UpdThread, 0x10000, THREAD_PRIORITY_NORMAL, 4)) {
            UpdFail("There is not enough free memory");
            s_updWant = 0, s_updRun = FALSE, s_upd = UP_FAIL;
        }
    }
}

static void UpdAsk(DWORD job, int state)
{
    s_upd = state;
    __lwsync();
    s_updWant = job;
}

/* the main menu is on the screen and waits for a choice, and no page of the plugin is open */
static BOOL UpdMenuOn(void)
{
    return s_mmOn && !s_optOpen && !s_menuOpen && !s_viewOpen && !s_kbState && !s_sv && MainMenuScene() && G32(MM_OBJ) == 0 &&
           G32(MM_OBJ + 0x14) == (DWORD)s_mmItems && BaseLoaded();
}

/* game thread, no page is open: TRUE when the window opens */
static BOOL UpdTick(WORD pressed)
{
    static DWORD idle;
    if (!UpdMenuOn()) {
        idle = 0;
        return FALSE;
    }
    if (idle < 1000) idle++;
    if (s_upd == UP_NONE && !s_updWant && idle > 60) s_updHand = FALSE, UpdAsk(1, UP_CHECK);
    if ((s_upd == UP_SHOW || (s_upd == UP_FAIL && !s_updOff)) && !s_updWant && !s_updRun && !s_nwDone && s_nwTries < 3 && idle > 90) {
        s_nwSeen = GetTickCount();
        __lwsync();
        s_updWant = 3;
    }
    if (!(pressed & XINPUT_GAMEPAD_Y) || s_fontFailed) return FALSE;
    if (s_upd == UP_FAIL || s_upd == UP_NONE) s_updHand = TRUE, UpdAsk(1, UP_CHECK);
    s_updTop = 0, s_updAge = 0;
    return TRUE;
}

static void UpdReset(void)
{
    s_upOpen = FALSE;
    if (s_upd != UP_DONE && !s_updRun) s_upd = UP_NONE, s_updWant = 0;
}

static void UpdInput(WORD b, WORD pressed)
{
    static DWORD held;
    WORD dirs = (WORD)(b & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN));
    int most = (int)s_updLines - UP_ROWS;
    if (s_updAge < 20) return;      /* a button meant for the menu */
    held = dirs ? held + 1 : 0;
    if (s_upd == UP_SHOW && dirs && ((pressed & dirs) || (held > 18 && !(held & 3)))) {
        s_updTop += dirs == XINPUT_GAMEPAD_DPAD_UP ? -1 : dirs == XINPUT_GAMEPAD_DPAD_DOWN ? 1 : 0;
        if (s_updTop > most) s_updTop = most;
        if (s_updTop < 0) s_updTop = 0;
    }
    if (pressed & XINPUT_GAMEPAD_A) {
#ifndef DOA4_RECOMP
        if ((s_upd == UP_SHOW && s_updNew) || s_upd == UP_BAD) {
            s_netDone = s_netTotal = 0;
            UpdAsk(2, UP_GET);
            return;
        }
#endif
        if (s_upd == UP_FAIL) {
            s_updHand = TRUE;
            UpdAsk(1, UP_CHECK);
            return;
        }
    }
    if ((pressed & XINPUT_GAMEPAD_X) && s_upd == UP_SHOW && s_updNew) {
        strcpy(s_updSkip, s_updVer), strcpy(s_updSeen, PLUGIN_VERSION);
        s_updSave = TRUE;
        OptionsClose();
        return;
    }
    if (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_Y)) {
        if (s_upd == UP_GET) {      /* first the download stops, the window stays */
            s_netStop = TRUE;
            return;
        }
        OptionsClose();
    }
}

/* the game's text: white or colored over its dark shadow */
static void UpdText(float x, float y, const char *s, DWORD argb, float k)
{
    BaseText(x - 1, y - 1, s, Fade(0xFF202020, (argb >> 24) / 255.0f), k);
    BaseText(x, y, s, argb, k);
}
static void UpdMid(float y, const char *s, DWORD argb, float k) { UpdText(640 - BaseTextW(s, k) * 0.5f, y, s, argb, k); }

static void UpdLineOut(const UpdLine *l, char *line)
{
    DWORD n = l->n < 119 ? l->n : 119;
    memcpy(line, s_updText + l->at, n), line[n] = 0;
}

static void UpdButtons(const Foot *f, DWORD n)
{
    float x = UP_X + UP_W - 30, y = UP_Y + UP_H - 54;
    while (n--) {
        x -= BaseTextW(f[n].what, 0.8f);
        UpdText(x, y + 6, f[n].what, 0xFFFFFFFF, 0.8f);
        x -= 44;
        SprQuad(BASE_BTN_RING, x, y, 0.8f, 0.8f, 0xFFFFFFFF);
        SprQuad(f[n].btn, x, y, 0.8f, 0.8f, 0xFFFFFFFF);
        x -= 26;
    }
}

static BOOL UpdSmallOn(void) { return UpdMenuOn(); }

/* the small window: the version and installation, what the check found, the changes sliding up, and Y */
static void UpdSmall(void)
{
    static DWORD last, age;
    static float pos;
    DWORD now = GetTickCount(), dt = now - last, i, n = s_smLines, col = 0xFFB8C4C8;
    const float x = SM_X + 24, end = SM_X + SM_W - 24, h = SM_BOTTOM - SM_TOP;
    int state = s_upd;
    BOOL list = (state == UP_SHOW || state == UP_GET || state == UP_DONE || state == UP_BAD) && n;
    const char *what = "Looking for updates...", *go = "Open";
    char v[120];
    float t, tw;
    last = now;
    if (dt > 500) age = 0, pos = 0, dt = 0;     /* the main menu comes up again */
    age += dt;
    t = age < 600 ? 0 : age < 900 ? (age - 600) / 300.0f : 1.0f;     /* after the menu's own pictures */
    if (t <= 0) return;
    GameBox(SM_X, SM_Y, SM_W, SM_H, (DWORD)(0xC0 * t));
    UpdText(x, SM_Y + 16, "doa4mods " PLUGIN_VERSION, Fade(COL_SEL, t), 0.8f);
    UpdText(end - BaseTextW(UPD_NAME, 0.65f), SM_Y + 19, UPD_NAME, Fade(0xFFFFFFFF, t), 0.65f);
    if (state == UP_DONE) {
        _snprintf(v, sizeof v, "%s is installed. Please restart", s_updVer);
        what = v, col = 0xFF7CFC7C;
    } else if (list && s_updNew) {
        _snprintf(v, sizeof v, "New version: %s", s_updVer);
        what = v, col = strcmp(s_updSkip, s_updVer) ? COL_SEL : 0xFFB8C4C8, 
#ifdef DOA4_RECOMP
            go = "Open";
#else
            go = "Update";
#endif
    } else if (list) what = "You have the newest version", col = 0xFF7CFC7C;
    else if (state == UP_FAIL) what = s_updOff && !s_updHand ? "The update check is turned off" : "Could not look for updates", go = "Check again";
    v[sizeof v - 1] = 0;
    UpdText(x, SM_Y + 44, what, Fade(col, t), SM_K);
    if (list) {
        float all = n * SM_ROW + 40;
        if (age > 3500 && all - 40 > h) pos += dt * 0.018f;     /* 18 pixels a second */
        while (pos >= all) pos -= all;
        for (i = 0; i < 2 * n; i++) {       /* the list, and again after it */
            const UpdLine *l = &s_smLine[i % n];
            float y = SM_TOP + (i % n) * SM_ROW + (i >= n ? all : 0) - pos, a = 1;
            if (i >= n && all - 40 <= h) break;
            if (y > SM_BOTTOM) break;
            if (y < SM_TOP - SM_ROW) continue;
            if (y < SM_TOP) a = 1 - (SM_TOP - y) / 14;      /* fades at both ends */
            if (y > SM_BOTTOM - SM_ROW) a = (SM_BOTTOM - 7 - y) / 14;
            a = (a > 1 ? 1 : a) * t;
            if (a <= 0) continue;
            UpdLineOut(l, v);
            if (l->kind == 2) SprQuad(PM_ARROW + 3, x - 3, y + 1, 0.5f, 0.5f, Fade(COL_SEL, a));
            BaseText(l->kind >= 2 ? x + 18 : x, y, v, Fade(l->kind == 1 ? COL_SEL : 0xFFFFFFFF, a), SM_K);
        }
    }
    tw = BaseTextW(go, 0.75f);
    SprQuad(BASE_BTN_RING, end - tw - 40, SM_Y + SM_H - 46, 0.7f, 0.7f, Fade(0xFFFFFFFF, t));
    SprQuad(BASE_BTN_Y, end - tw - 40, SM_Y + SM_H - 46, 0.7f, 0.7f, Fade(0xFFFFFFFF, t));
    UpdText(end - tw, SM_Y + SM_H - 41, go, Fade(0xFFFFFFFF, t), 0.75f);
}

static void UpdDraw(void)
{
    static const Foot get[] = {{BASE_BTN_A, "Update now"}, {BASE_BTN_X, "Skip this version"}, {BASE_BTN_B, "Later"}};
    static const Foot again[] = {{BASE_BTN_A, "Try again"}, {BASE_BTN_B, "Close"}}, stop[] = {{BASE_BTN_B, "Cancel"}};
    int state = s_upd;
    const float x = UP_X + 34, w = UP_W - 68;
    float t, y = UP_Y + 78;
    char v[120];
    DWORD i, n = s_updLines;
    s_updAge++;
    t = s_updAge < 10 ? s_updAge * 0.1f : 1.0f;
    MenuBox(0, 0, 1280, 720, Fade(0x90000000, t));
    GameBox(UP_X, UP_Y, UP_W, UP_H, (DWORD)(UP_BOX * t));
    if (t < 1) return;
    UpdText(x, UP_Y + 24, state == UP_SHOW && !s_updNew ? "What's new" : "doa4mods update", COL_SEL, 1.0f);
    if (state == UP_SHOW || state == UP_GET) {
        _snprintf(v, sizeof v, s_updNew ? "Version %s is out. You have %s" : "You have the newest version, %s", s_updNew ? s_updVer : PLUGIN_VERSION, PLUGIN_VERSION);
        v[sizeof v - 1] = 0;
        UpdText(x + w - BaseTextW(v, 0.75f), UP_Y + 29, v, s_updNew ? 0xFFFFFFFF : 0xFF7CFC7C, 0.75f);
    }
    if (state == UP_SHOW) {
        for (i = (DWORD)s_updTop; i < n && i < (DWORD)s_updTop + UP_ROWS; i++, y += UP_ROW) {
            const UpdLine *l = &s_updLine[i];
            UpdLineOut(l, v);
            if (l->kind == 2) SprQuad(PM_ARROW + 3, x, y + 1, 0.6f, 0.6f, COL_SEL);
            BaseText(l->kind >= 2 ? x + 24 : x, y, v, l->kind == 1 ? COL_SEL : 0xFFFFFFFF, UPD_K);
        }
        if (s_updTop > 0) SprQuad(PM_ARROW + 1, UP_X + UP_W - 40, UP_Y + 76, 0.8f, 0.8f, 0xFFFFFFFF);
        if (s_updTop + UP_ROWS < (int)n) SprQuad(PM_ARROW, UP_X + UP_W - 40, UP_Y + 76 + (UP_ROWS - 1) * UP_ROW, 0.8f, 0.8f, 0xFFFFFFFF);
#ifdef DOA4_RECOMP
        if (s_updNew) UpdText(x, UP_Y + UP_H - 44, "Install it with the Mod Manager.", 0xFFFFFFFF, 0.75f);
#else
        if (s_updNew) UpdButtons(get, 3);
#endif
        else UpdButtons(again + 1, 1);
        return;
    }
    y = UP_Y + 180;
    if (state == UP_CHECK || state == UP_NONE) {
        UpdMid(y, "Looking for updates...", 0xFFFFFFFF, 0.9f);
        UpdButtons(again + 1, 1);
    } else if (state == UP_GET) {
        float k = s_netTotal ? (float)s_netDone / s_netTotal : 0;
        BOOL put = s_netTotal && s_netDone >= s_netTotal;
        UpdMid(y, put ? "Installing..." : "Downloading the version for " UPD_WHERE "...", 0xFFFFFFFF, 0.9f);
        MenuBox(340, y + 50, 600, 16, 0xFF1E282C);
        MenuBox(340, y + 50, 600 * (k > 1 ? 1 : k), 16, 0xFF3C9646);
        UpdMid(y + 90, "Do not turn off the console or leave the game", 0xFFB8C4C8, 0.75f);
        if (!put) UpdButtons(stop, 1);
    } else if (state == UP_DONE) {
        _snprintf(v, sizeof v, "Version %s is installed", s_updVer);
        v[sizeof v - 1] = 0;
        UpdMid(y, v, 0xFF7CFC7C, 1.0f);
        UpdMid(y + 44, UPD_RESTART, 0xFFFFFFFF, 0.8f);
        UpdButtons(again + 1, 1);
    } else {
        const char *q = s_updErr;
        UpdMid(y, state == UP_BAD ? "The update was not installed" : "Could not look for updates", 0xFFFF9080, 1.0f);
        for (i = 0, y += 50; *q && i < 3; i++, y += 28) {
            DWORD cut = UpdCut(q, w - 80, 0.8f);
            memcpy(v, q, cut), v[cut] = 0;
            UpdMid(y, v, 0xFFFFFFFF, 0.8f);
            q += cut;
            while (*q == ' ') q++;
        }
        UpdButtons(again, 2);
    }
}
