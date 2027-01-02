/* 1.32: GALLERY of the main menu (included by mods_page.c): the .jpg and .bmp pictures of DOA4Mods\Gallery, made like the CG Gallery of
 * DOA2 Ultimate (its code: page 000A30F0, 000A3F20, one picture 000A3DC0, slideshow 000A37B0, pads 0013DE90): pages of 12 over its moving
 * tiles, pictures chosen for the slideshow, zoom. LT and RT: the pictures of the folder "gallery" of the repo on GitHub (list.txt and small/
 * are made there, .github/workflows/gallery.yml); BACK sends one's own picture to the address in gallery/upload.txt (gallery-server/). Own music (the entry "gallery" of the music page). A thread reads the pictures; the
 * memory for them is only taken while the page is open. */
#include "gallery_art.h"
#define GL_MOST   500
#define GL_NAME   64
#define GL_COLS   4
#define GL_ROWS   3
#define GL_CELLS  (GL_COLS * GL_ROWS)
#define GL_W      256
#define GL_H      144
#define GL_SHOW   360          /* frames a picture of the slideshow stays */
#define GL_FADE   (1 / 30.0f)
#define GL_TILE   384          /* 256 texels: the old game's 480 lines are 720 here */
typedef struct { char name[GL_NAME]; DWORD size, small; } GlPic;
static GlPic *s_gl;
static volatile DWORD s_glN;
static volatile int s_glList;                   /* 0 being read, 1 there, 2 no memory, 3 no connection (s_glErr) */
static DWORD *s_glSmall, *s_glBig[2];
static DWORD s_glRec[4][10];
static volatile DWORD s_glHas[GL_CELLS];        /* picture + 1 in that place of the small ones; the top bit: it cannot be shown */
static WORD s_glSize[GL_CELLS][2], s_glBigSize[2][2];
static volatile DWORD s_glBigHas[2], s_glShow;  /* the same for the two large ones, and which one is drawn */
static volatile DWORD s_glSwap;                 /* when it changed */
static volatile int s_glRow, s_glTop;           /* the picture under the cursor, the first row */
static volatile BOOL s_glView, s_glSlides;
static volatile BYTE s_glIn[GL_MOST];           /* in the slideshow; all of them when the page opens */
static BOOL s_glHide, s_glLeave;                /* the lines under a large picture are hidden; the slide goes */
static DWORD s_glSince, s_glTiles;              /* frames the slide is there; how far the tiles are */
static float s_glFade;
static DWORD *s_glTile;
static volatile BOOL s_glTilesOn;
static int s_glMove, s_glKeep;                  /* the page goes: 1 / -1 to the next or the one before, 2 / -2 the new one comes; the cursor before the slideshow */
static float s_glAway[GL_CELLS];                /* how far out each picture is, 0 - 1 */
static BYTE s_glWait[GL_CELLS];
static float s_glZoom, s_glX, s_glY;            /* 1 = the whole picture; its middle, 0 - 1 */
#define GL_BAD 0x80000000u
#define GL_UP_MOST (4 << 20)                    /* bytes of a picture to send */
static volatile BOOL s_glNet;                   /* the page shows the pictures online */
static BOOL s_glNow;                            /* what the thread has read */
static const char *volatile s_glErr = "";
static volatile int s_glUp, s_glUpPic;          /* the window: 1 asks, 2 sends, 3 says how it went; 4 upload or remove, 5 asks, 6 removes */
static char s_glUpText[2][100];

LONG NTAPI NtQueryDirectoryFile(HANDLE, HANDLE, PVOID, PVOID, DM_IOSB *, void *, DWORD, DM_STRING *, DWORD);

static BOOL GlKind(const char *name)
{
    const char *e = strrchr(name, '.');
    return e && (!_stricmp(e, ".jpg") || !_stricmp(e, ".jpeg") || !_stricmp(e, ".bmp"));
}

/* a picture's name as it is shown: without .jpg and .bmp */
static const char *GlLabel(DWORD i)
{
    static char v[GL_NAME];
    char *p;
    _snprintf(v, sizeof v, "%s", s_gl[i].name);
    v[sizeof v - 1] = 0;
    if ((p = strrchr(v, '.')) != NULL) *p = 0;
    if (s_glNow) for (p = v; *p; p++) if (*p == '_') *p = ' ';
    return v;
}

/* the pictures of one folder, in the order of their names */
static void GlFolder(const char *dir)
{
    static DWORD buf[0x150 / 4];
    char path[128];
    DM_STRING s, all = {1, 2, "*"};
    DM_OBJATTR oa;
    DM_IOSB io;
    HANDLE h;
    DWORD n = s_glN, i, len;
    BOOL first = TRUE;
    _snprintf(path, sizeof path, "%sGallery\\", dir);
    path[sizeof path - 1] = 0;
    s.Buffer = path, s.Length = (USHORT)strlen(path), s.MaximumLength = s.Length + 1;
    oa.RootDirectory = NULL, oa.ObjectName = &s, oa.Attributes = 0x40;
    if (NtCreateFile(&h, 0x00100001 /* list, synchronize */, &oa, &io, NULL, 0, 3, 1 /* FILE_OPEN */, 0x4021 /* a folder */) < 0) return;
    while (n < GL_MOST && s_glOpen) {
        GlPic p;
        memset(buf, 0, sizeof buf);
        if (NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, buf, 0x148, first ? &all : NULL, 0) < 0) break;
        first = FALSE;     /* (the emulators begin again when they are given the "*" again) */
        len = buf[15];
        if ((buf[14] & 0x10) || !len || len >= GL_NAME) continue;       /* a folder, or a name too long for the page */
        memset(&p, 0, sizeof p);
        memcpy(p.name, buf + 16, len);
        p.size = buf[10] ? 0 : buf[11];
        if (!GlKind(p.name) || !p.size || p.size > 16 << 20) continue;
        for (i = 0; i < n && _stricmp(s_gl[i].name, p.name); i++) {}
        if (i < n) continue;
        for (i = n++; i && _stricmp(s_gl[i - 1].name, p.name) > 0; i--) s_gl[i] = s_gl[i - 1];
        s_gl[i] = p;
    }
    NtClose(h);
    s_glN = n;
}

static DWORD GlLe(const BYTE *p) { return p[0] | p[1] << 8 | p[2] << 16 | (DWORD)p[3] << 24; }

/* a .bmp with 24 or 32 bits, fitted into the box like JpgFit does it */
static BOOL GlBmp(const BYTE *p, DWORD n, DWORD *out, DWORD pitch, DWORD boxW, DWORD boxH, DWORD *w, DWORD *h)
{
    DWORD at, sw, sh, bytes, row, x, y;
    long high;
    BOOL up = TRUE;
    *w = *h = 0;
    if (n < 54 || p[0] != 'B' || p[1] != 'M') return FALSE;
    at = GlLe(p + 10), sw = GlLe(p + 18), high = (long)GlLe(p + 22), bytes = (p[28] | p[29] << 8) / 8;
    if (high < 0) up = FALSE, high = -high;
    sh = (DWORD)high;
    if ((bytes != 3 && bytes != 4) || (GlLe(p + 30) != 0 && GlLe(p + 30) != 3) || !sw || !sh || sw > 4096 || sh > 4096) return FALSE;
    row = (sw * bytes + 3) & ~3u;
    if (at > n || (n - at) / row < sh) return FALSE;
    *w = boxW, *h = (sh * boxW + sw / 2) / sw;
    if (*h > boxH) *h = boxH, *w = (sw * boxH + sh / 2) / sh;
    if (*w > sw) *w = sw, *h = sh;
    if (!*w) *w = 1;
    if (!*h) *h = 1;
    for (y = 0; y < *h; y++)
        for (x = 0; x < *w; x++) {
            DWORD x0 = x * sw / *w, x1 = (x + 1) * sw / *w, y0 = y * sh / *h, y1 = (y + 1) * sh / *h, u, v, c[3] = {0, 0, 0}, k;
            if (x1 == x0) x1++;
            if (y1 == y0) y1++;
            for (v = y0; v < y1; v++) {
                const BYTE *q = p + at + (up ? sh - 1 - v : v) * row + x0 * bytes;
                for (u = x0; u < x1; u++, q += bytes) c[0] += q[0], c[1] += q[1], c[2] += q[2];
            }
            k = (x1 - x0) * (y1 - y0);
            out[y * pitch + x] = 0xFF000000u | c[2] / k << 16 | c[1] / k << 8 | c[0] / k;
        }
    return TRUE;
}

/* TRUE: the connection is ours */
static BOOL GlTake(void)
{
    s_glNetRun = TRUE;
    __sync();
    while (s_glOpen && (s_updRun || s_nwRun || s_mdNet)) Sleep(50);
    s_netStop = FALSE;
    __sync();
    if (s_glOpen && (s_glNet == s_glNow || s_glUp == 2)) return TRUE;
    s_glNetRun = FALSE;
    return FALSE;
}

/* a file of the repo's folder "gallery"; its size */
static DWORD GlGet(const char *name, BYTE *p, DWORD most)
{
    char url[200];
    UpdMem m;
    BOOL ok;
    if (!GlTake()) return 0;
    m.b = (char *)p, m.n = 0, m.most = most;
    _snprintf(url, sizeof url, UPD_SITE "gallery/%s", name);
    url[sizeof url - 1] = 0;
    ok = HttpGet(url, UpdSinkMem, &m);
    s_glNetRun = FALSE;
    return ok ? m.n : 0;
}

/* list.txt: "bytes bytes-of-the-small-one name" */
static BOOL GlOnline(void)
{
    static const DWORD most = 48 << 10;
    char *b = (char *)MemAlloc(most + 1), *p;
    DWORD n = 0, k;
    if (!b) return FALSE;
    s_glErr = "";
    k = GlGet("list.txt", (BYTE *)b, most);
    b[k] = 0;
    if (!k && !strstr(s_netErr, "(404)")) s_glErr = s_netErr;       /* (no folder with pictures yet: there are none) */
    for (p = b; *p && n < GL_MOST; p += k, p += strspn(p, "\r\n")) {
        GlPic g;
        char *q;
        DWORD len;
        k = (DWORD)strcspn(p, "\r\n");
        memset(&g, 0, sizeof g);
        g.size = strtoul(p, &q, 10), g.small = strtoul(q, &q, 10);
        while (*q == ' ') q++;
        len = (DWORD)(p + k - q);
        if (q > p + k || !len || len >= GL_NAME || !g.size || g.size > 16 << 20 || !g.small || g.small > 1 << 20) continue;
        memcpy(g.name, q, len);
        if (strspn(g.name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != len || !GlKind(g.name)) continue;
        s_gl[n++] = g;
    }
    MemFree(b);
    s_glN = n;
    return n || !s_glErr[0];
}

/* a .jpg without what cameras and phones write into it (the place, the time, the phone): only what is needed to show it stays */
static DWORD GlStrip(BYTE *p, DWORD n)
{
    DWORD i = 2, o = 2, len;
    if (n < 4 || p[0] != 0xFF || p[1] != 0xD8) return n;
    while (i + 4 <= n && p[i] == 0xFF && p[i + 1] != 0xDA) {
        BYTE m = p[i + 1];
        if (m == 0xFF) { i++; continue; }
        len = ((DWORD)p[i + 2] << 8 | p[i + 3]) + 2;
        if (i + len > n) return 0;
        if (!((m >= 0xE1 && m <= 0xEF && m != 0xEE) || m == 0xFE)) memmove(p + o, p + i, len), o += len;
        i += len;
    }
    if (i + 4 > n || p[i] != 0xFF) return 0;
    memmove(p + o, p + i, n - i);
    return o + n - i;
}

/* sends picture i of the own ones */
static void GlUpload(DWORD i)
{
    static const char HEX[] = "0123456789ABCDEF";
    char host[80], url[300], name[GL_NAME + 16], answer[100];
    const char *s, *no = NULL;
    BYTE *p = NULL;
    DWORD n = s_gl[i].size, k, u;
    UpdMem m;
    s_glUpText[0][0] = s_glUpText[1][0] = 0;
    k = GlGet("upload.txt", (BYTE *)host, sizeof host - 1);
    host[k] = 0;
    host[strcspn(host, "\r\n ")] = 0;
    if (!host[0]) no = s_netErr[0] && !strstr(s_netErr, "404") ? s_netErr : "Uploads are not open yet. Try again another day.";
    else if (n > GL_UP_MOST) no = "The picture is too big. The most is 4 MB.";
    else if ((p = (BYTE *)MemAlloc(n)) == NULL) no = "There is not enough memory.";
    else {
        _snprintf(name, sizeof name, "Gallery\\%s", s_gl[i].name);
        if (ReadWhole(name, p, n) != n || (p[0] != 'B' && (n = GlStrip(p, n)) == 0)) no = "The picture cannot be read.";
    }
    if (!no) {
        u = (DWORD)_snprintf(url, 120, "https://%s/upload?name=", host);
        for (s = GlLabel(i); *s && u < sizeof url - 4; s++) {
            if (isalnum((BYTE)*s) || *s == '-' || *s == '_') url[u++] = *s;
            else url[u++] = '%', url[u++] = HEX[(BYTE)*s >> 4], url[u++] = HEX[*s & 15];
        }
        url[u] = 0;
        m.b = answer, m.n = 0, m.most = sizeof answer - 1;
        no = "It was stopped.";
        if (GlTake()) {
            s_netBody = p, s_netBodyN = n;
            if (!HttpGet(url, UpdSinkMem, &m)) no = s_netErr;
            else {
                answer[m.n] = 0;
                answer[strcspn(answer, "\r\n")] = 0;
                for (k = 0; answer[k]; k++) if ((BYTE)answer[k] < 32 || (BYTE)answer[k] > 126) answer[k] = ' ';
                no = strcmp(answer, "ok") ? answer : NULL;
            }
            s_netBody = NULL, s_netBodyN = 0;
            s_glNetRun = FALSE;
        }
    }
    MemFree(p);
    Log("gallery: %s sent: %s", s_gl[i].name, no ? no : "ok");
    _snprintf(s_glUpText[0], 99, "%s", no ? "The picture was not uploaded." : "Your picture was uploaded. Thank you!");
    _snprintf(s_glUpText[1], 99, "%s", no ? no : "It shows up online after somebody has checked it.");
}

/* picture i into out */
static BOOL GlRead(DWORD i, DWORD *out, DWORD pitch, DWORD boxW, DWORD boxH, WORD size[2])
{
    char path[GL_NAME + 16], *e;
    BOOL small = s_glNow && boxW <= GL_W;
    DWORD n = small ? s_gl[i].small : s_gl[i].size, w = 0, h = 0, t0 = GetTickCount();
    BYTE *p = (BYTE *)CoreAlloc(n);
    BOOL ok = FALSE;
    _snprintf(path, sizeof path, s_glNow ? small ? "small/%s" : "%s" : "Gallery\\%s", s_gl[i].name);
    if (small && (e = strrchr(path, '.')) != NULL) strcpy(e, ".jpg");
    if (p && (s_glNow ? GlGet(path, p, n) : ReadWhole(path, p, n)) == n)
        ok = p[0] == 'B' ? GlBmp(p, n, out, pitch, boxW, boxH, &w, &h) : JpgFit(p, n, out, pitch, boxW, boxH, &w, &h);
    MemFree(p);
    if (!ok) Log("gallery: %s cannot be shown %s", s_gl[i].name, s_glNow ? s_netErr : "");
    else if (boxW > GL_W) Log("gallery: %s, %u x %u, %u ms", s_gl[i].name, w, h, GetTickCount() - t0);
    size[0] = (WORD)w, size[1] = (WORD)h;
    return ok;
}

/* deletes picture i and takes it out of the list; FALSE: it is still there */
static BOOL GlRemove(DWORD i)
{
    char path[GL_NAME + 16];
    DWORD c, n = s_glN;
    if (i >= n || s_glNow) return TRUE;
    _snprintf(path, sizeof path, "Gallery\\%s", s_gl[i].name);
    OsDelete(path);
    if (OsExists(path)) OsDelete(path);         /* Xenia: the same name in the other folder */
    if (OsExists(path)) {
        Log("gallery: %s cannot be removed", s_gl[i].name);
        return FALSE;
    }
    Log("gallery: %s removed", s_gl[i].name);
    for (c = 0; c < GL_CELLS; c++) if ((s_glHas[c] & ~GL_BAD) > i) s_glHas[c] = 0;
    s_glBigHas[0] = s_glBigHas[1] = 0;
    if (n == 1) s_glView = FALSE;
    if ((DWORD)s_glRow == n - 1 && s_glRow) s_glRow--;
    s_glTop = s_glRow / GL_CELLS * GL_ROWS;
    s_glZoom = 1, s_glX = s_glY = 0.5f;
    __sync();
    s_glN = n - 1;
    memmove(s_gl + i, s_gl + i + 1, (n - 1 - i) * sizeof *s_gl);
    memmove((void *)(s_glIn + i), (void *)(s_glIn + i + 1), n - 1 - i);
    return TRUE;
}

/* the picture after i that is in the slideshow (i itself when it is the only one), -1: none */
static int GlNext(int i, int n)
{
    int k;
    for (k = 1; k <= n; k++) if (s_glIn[(i + k) % n]) return (i + k) % n;
    return -1;
}

/* the packed pictures of gallery_art.h (tools/gen_gallery_art.py) */
static void GlUnpack(const BYTE *p, DWORD n, const DWORD *pal, DWORD *out, DWORD most)
{
    const BYTE *end = p + n;
    BYTE *px = (BYTE *)MemAlloc(most);
    DWORD at = 0, k, far_;
    if (!px) return;
    while (p < end) {
        k = *p++;
        if (k < 128) for (k++; k && at < most; k--) px[at++] = *p++;
        else for (far_ = p[0] << 8 | p[1], p += 2, k -= 124; k && at < most; k--, at++) px[at] = px[at - far_];
    }
    for (k = 0; k < at; k++) out[k] = pal[px[k]];
    MemFree(px);
}

/* the picture of GALLERY in the main menu (MenuIconLoad, mods_draw.c) */
static BOOL GlIcon(DWORD *rec)
{
    DWORD *t = PicMem(128, 128);
    if (!t) return FALSE;
    GlUnpack(GL_ICON, sizeof GL_ICON, GL_ICON_PAL, t, 128 * 128);
    PicRec(rec, t, 128, 128);
    return TRUE;
}

/* what is looked at first; FALSE: everything is there */
static BOOL GlWork(void)
{
    DWORD i, n = s_glN, want = (DWORD)s_glRow, top = (DWORD)s_glTop * GL_COLS;
    if (s_glView) {
        DWORD back = 1 - s_glShow;
        if (want >= n) return FALSE;
        if ((s_glBigHas[s_glShow] & ~GL_BAD) == want + 1) {
            DWORD next = s_glSlides ? (DWORD)GlNext((int)want, (int)n) : (want + 1) % n;    /* the next one meanwhile */
            if (next >= n || (s_glBigHas[back] & ~GL_BAD) == next + 1 || next == want) return FALSE;
            want = next;
        } else if ((s_glBigHas[back] & ~GL_BAD) == want + 1) {
            s_glShow = back, s_glSwap = GetTickCount();
            return TRUE;
        }
        if (GetTickCount() - s_glSwap < 150) return FALSE;          /* frames that still show it */
        s_glBigHas[back] = 0;
        __lwsync();
        i = GlRead(want, s_glBig[back], 1280, 1280, 720, s_glBigSize[back]) ? 0 : GL_BAD;
        if (i && s_glNow && s_netStop) return TRUE;                 /* stopped, not bad */
        __lwsync();
        s_glBigHas[back] = (want + 1) | i;
        return TRUE;
    }
    for (i = top; i < n && i < top + GL_CELLS; i++) {
        DWORD c = i % GL_CELLS, bad;
        if ((s_glHas[c] & ~GL_BAD) == i + 1) continue;
        s_glHas[c] = 0;
        Sleep(60);                                                  /* frames that still show the old one */
        bad = GlRead(i, s_glSmall + c / GL_COLS * GL_H * GL_COLS * GL_W + c % GL_COLS * GL_W, GL_COLS * GL_W, GL_W, GL_H, s_glSize[c]) ? 0 : GL_BAD;
        if (bad && s_glNow && s_netStop) return TRUE;
        __lwsync();
        s_glHas[c] = (i + 1) | bad;
        return TRUE;
    }
    return FALSE;
}

/* the list of the page that is wanted */
static void GlLoad(void)
{
    BOOL net = s_glNet;
    DWORD i;
    s_glList = 0;
    s_glNow = net;
    __sync();
    if (s_glSmall) Sleep(60);       /* frames that still show the old ones */
    s_glN = 0, s_glShow = 0, s_glSwap = 0;
    for (i = 0; i < GL_CELLS; i++) s_glHas[i] = 0;
    s_glBigHas[0] = s_glBigHas[1] = 0;
    i = 1;
    if (net) i = GlOnline() ? 1 : 3;
#ifdef DOA4_XENIA
    else GlFolder(SAVE_DIR), GlFolder(GAME_DIR);
#else
    else GlFolder(g_modsDir);
#endif
    {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        Log("gallery: %u pictures %s %s, %u KB free", s_glN, net ? "online" : "in the folder", net ? s_glErr : "", (DWORD)ms.dwAvailPhys >> 10);
    }
    if (net != s_glNet) return;
    for (net = 0; net < GL_MOST; net++) s_glIn[net] = (DWORD)net < s_glN;
    __sync();
    s_glList = (int)i;
}

static DWORD WINAPI GlThread(LPVOID none)
{
    DWORD i;
    (void)none;
    while (s_glOpen && (!s_fontTexels || s_nwRun)) Sleep(20);       /* the news of the main menu reads pictures too: one at a time */
    s_glN = 0, s_glShow = 0, s_glSwap = 0;
    for (i = 0; i < GL_CELLS; i++) s_glHas[i] = 0;
    s_glBigHas[0] = s_glBigHas[1] = 0;
    s_gl = (GlPic *)MemAlloc(GL_MOST * sizeof(GlPic));
    s_glSmall = PicMem(GL_COLS * GL_W, GL_ROWS * GL_H), s_glBig[0] = PicMem(1280, 720), s_glBig[1] = PicMem(1280, 720), s_glTile = PicMem(256, 256);
    if (s_gl && s_glSmall && s_glBig[0] && s_glBig[1] && s_glTile) {
        PicRec(s_glRec[0], s_glSmall, GL_COLS * GL_W, GL_ROWS * GL_H);
        for (i = 0; i < 2; i++) PicRec(s_glRec[1 + i], s_glBig[i], 1280, 720);
        GlUnpack(GL_TILES, sizeof GL_TILES, GL_TILES_PAL, s_glTile, 256 * 256);
        PicRec(s_glRec[3], s_glTile, 256, 256);
        s_fontHandles[SP_NIK * 2] = (DWORD)s_glRec[3], s_fontHandles[SP_NIK * 2 + 1] = 0;
        __sync();
        s_glTilesOn = TRUE;
        s_fontHandles[SP_THUMB * 2] = (DWORD)s_glRec[0], s_fontHandles[SP_THUMB * 2 + 1] = 0;
        s_fontHandles[SP_PIC * 2] = (DWORD)s_glRec[1], s_fontHandles[SP_PIC * 2 + 1] = 0;
        s_fontHandles[SP_VIEW * 2] = (DWORD)s_glRec[2], s_fontHandles[SP_VIEW * 2 + 1] = 0;
        GlLoad();
    } else {
        Log("gallery: not enough memory");
        s_glList = 2;
    }
    while (s_glOpen) {
        if (s_glList != 2 && s_glNow != s_glNet) GlLoad();
        else if (s_glUp == 2) {
            GlUpload((DWORD)s_glUpPic);
            __lwsync();
            s_glUp = 3;
        } else if (s_glUp == 6) {
            BOOL ok = GlRemove((DWORD)s_glUpPic);
            strcpy(s_glUpText[0], "The picture could not be removed.");
            strcpy(s_glUpText[1], "Delete it from the folder DOA4Mods\\Gallery on your PC.");
            __lwsync();
            s_glUp = ok ? 0 : 3;
        } else if (s_glList != 1 || !GlWork()) Sleep(30);
    }
    s_glList = 0, s_glTilesOn = FALSE;
    __sync();
    Sleep(300);     /* the frames that still use them */
    PhysFree(s_glSmall), PhysFree(s_glBig[0]), PhysFree(s_glBig[1]), PhysFree(s_glTile);
    s_glSmall = s_glTile = s_glBig[0] = s_glBig[1] = NULL;
    MemFree(s_gl), s_gl = NULL;
    s_glRun = FALSE;
    return 0;
}

/* plugin thread, every loop */
static void GalleryService(void)
{
    if (!s_glOpen || s_glRun || s_mdNet || s_vwRun) return;
    s_glRun = TRUE;
    if (!MdThread(GlThread, 0x10000, THREAD_PRIORITY_BELOW_NORMAL, 4)) s_glRun = FALSE;
}

/* ---- game thread */
static void GalleryOpen(void)
{
    s_glView = s_glSlides = s_glHide = s_glNet = FALSE;
    s_glUp = 0;
    s_glRow = s_glTop = s_glMove = 0, s_glTiles = 0;
    memset(s_glAway, 0, sizeof s_glAway);
    PageSong(BGM_CHARS + 3);
    __lwsync();
    s_glOpen = TRUE;
}
static void GalleryClose(void)
{
    s_glOpen = FALSE;
    if (s_glNetRun) s_netStop = TRUE;
}

static void GlPick(int i);
static void GlFit(DWORD glyph, DWORD sprite, float u, float v, float uw, float vh, float x, float y, float w, float h, DWORD argb)
{
    SprRectEntry *r = &s_fontRects[glyph];
    if (uw < 1 || vh < 1) return;
    r->u0 = (short)u, r->v0 = (short)v, r->u1 = (short)(u + uw), r->v1 = (short)(v + vh);
    r->sprite = s_menuSlot << 16 | sprite;
    MenuQuad(glyph, x, y, w / (float)(r->u1 - r->u0), h / (float)(r->v1 - r->v0), argb);
}

/* the moving tiles behind the pages: 7 x 7 from the middle, one line a frame, down and to the right */
static void GlTiles(float t)
{
    SprRectEntry *r = &s_fontRects[ZS_GLYPH];
    float move = (float)(s_glTiles % 256) * GL_TILE / 256.0f, x, y;
    s_glTiles++;
    MenuBox(0, 0, 1280, 720, Fade(0xFF101014, t));
    if (!s_glTilesOn) return;
    r->u0 = r->v0 = 0, r->u1 = r->v1 = 256, r->sprite = s_menuSlot << 16 | SP_NIK;
    for (y = move - GL_TILE; y < 720; y += GL_TILE)
        for (x = move - GL_TILE; x < 1280; x += GL_TILE)
            MenuQuad(ZS_GLYPH, x, y, GL_TILE / 256.0f, GL_TILE / 256.0f, Fade(0xFFFFFFFF, t));
}

/* one picture on the whole screen; of the slideshow: it comes and goes slowly, and a tall one fills the screen and moves along */
static void GlBigDraw(void)
{
    DWORD k = s_glShow, has = s_glBigHas[k], want = (DWORD)s_glRow + 1, stay = GL_SHOW;
    BOOL there = (has & ~GL_BAD) == want;
    float a = s_glSlides ? s_glFade : 1;
    char v[120];
    MenuBox(0, 0, 1280, 720, 0xFF000000);
    if (has && !(has & GL_BAD) && (there || !s_glSlides)) {     /* the one before stays until the next one is read */
        float pw = s_glBigSize[k][0], ph = s_glBigSize[k][1], fit = 1280 / pw < 720 / ph ? 1280 / pw : 720 / ph, w, h, uw = pw, vh = ph, u, t;
        BOOL tall = s_glSlides && ph > pw;
        if (tall) fit = 1280 / pw;
        w = pw * fit * s_glZoom, h = ph * fit * s_glZoom;
        if (tall && h > 720) stay = (DWORD)((h - 720) / 1.5f) + 170;
        if (w > 1280) uw = pw * 1280 / w, w = 1280;
        if (h > 720) vh = ph * 720 / h, h = 720;
        if (tall) {
            float way = (float)s_glSince * 1.5f / (ph * fit);           /* one line of the old game a frame, up or down */
            s_glY = s_glRow & 1 ? 1 - way : way;
        }
        s_glX = Clamp(s_glX, uw / pw * 0.5f, 1 - uw / pw * 0.5f), s_glY = Clamp(s_glY, vh / ph * 0.5f, 1 - vh / ph * 0.5f);
        u = s_glX * pw - uw * 0.5f, t = s_glY * ph - vh * 0.5f;
        GlFit(PIC_GLYPH, k ? SP_VIEW : SP_PIC, u, t, uw, vh, (1280 - w) * 0.5f, (720 - h) * 0.5f, w, h, Fade(0xFFFFFFFF, a));
    }
    if (has == (want | GL_BAD)) GameText(640 - GameTextWidth("This picture cannot be shown", 1.6f) * 0.5f, 340, "This picture cannot be shown", Fade(0xFFFF9080, a), 1.6f);
    else if (!there && !s_glSlides) Waiting(640, 340, "Loading", 0xFFFFFFFF);
    if (s_glSlides) {
        if (!there) s_glFade = 0, s_glSince = 0;                        /* its time starts when it is there */
        else if (s_glLeave) {
            s_glFade -= GL_FADE;
            if (s_glFade <= 0) {
                int next = GlNext(s_glRow, (int)s_glN);
                s_glFade = 0, s_glLeave = FALSE;
                if (next >= 0) GlPick(next);
            }
        } else {
            s_glFade = s_glFade + GL_FADE > 1 ? 1 : s_glFade + GL_FADE;
            if (++s_glSince > stay && GlNext(s_glRow, (int)s_glN) != s_glRow) s_glLeave = TRUE;
        }
        return;
    }
    if (!s_glHide) {
        static const Foot foot[4] = {{BASE_BTN_A, "Zoom in"}, {BASE_BTN_X, "Zoom out"}, {BASE_BTN_Y, "Hide"}, {BASE_BTN_B, "Back"}};
        MenuBox(0, 632, 1280, 88, 0xB0000000);
        _snprintf(v, sizeof v, "%d of %u", s_glRow + 1, s_glN);
        v[sizeof v - 1] = 0;
        GameText(76, 642, v, 0xFFFFD24A, 1.5f);
        if (s_gl) FitText(76, 670, GlLabel((DWORD)s_glRow), 390, 0xFFFFFFFF, 1.3f);
        if (!s_glNet) GameText(76, 696, "Press BACK to upload or remove", 0xFFB8B8C8, 1.1f);
        if (!s_glUp) FootDraw(foot, 4, 1);
    }
}

/* the pictures of a page go one column after the other, then the new ones come from the other side */
static void GlMoving(void)
{
    DWORD c, busy = 0;
    if (!s_glMove) return;
    for (c = 0; c < GL_CELLS; c++) {
        BOOL going = s_glMove == 1 || s_glMove == -1;
        if (s_glWait[c]) s_glWait[c]--;
        else if (going) s_glAway[c] = s_glAway[c] * 1.15f + 0.046f > 1 ? 1 : s_glAway[c] * 1.15f + 0.046f;
        else s_glAway[c] = (s_glAway[c] - 0.04f) * 0.85f < 0 ? 0 : (s_glAway[c] - 0.04f) * 0.85f;
        if (going ? s_glAway[c] < 1 : s_glAway[c] > 0) busy = 1;
    }
    if (busy) return;
    if (s_glMove == 2 || s_glMove == -2) {
        s_glMove = 0;
        return;
    }
    s_glMove *= 2;
    s_glTop = s_glRow / GL_CELLS * GL_ROWS;
    for (c = 0; c < GL_CELLS; c++) s_glAway[c] = 1, s_glWait[c] = (BYTE)((s_glMove > 0 ? c % GL_COLS : GL_COLS - 1 - c % GL_COLS) * 5);
}
static void GlPage(int row, int way)
{
    DWORD c;
    s_glRow = row, s_glMove = way;
    for (c = 0; c < GL_CELLS; c++) s_glAway[c] = 0, s_glWait[c] = (BYTE)((way > 0 ? c % GL_COLS : GL_COLS - 1 - c % GL_COLS) * 5);
}

/* the place c of the page */
static void GlCell(DWORD c, float t, float sl)
{
    DWORD i = (DWORD)s_glTop * GL_COLS + c, has = s_glHas[c];
    BOOL here = i == (DWORD)s_glRow && !s_glMove;
    float k = here ? 1.15f : 1, w = GL_W * k, h = GL_H * k, a = t * (s_glIn[i] ? 1 : 0.6f), off = s_glAway[c] * (s_glMove == 1 || s_glMove == -2 ? -1.0f : 1.0f);
    float x = 220 + (float)(c % GL_COLS) * 280 - w * 0.5f + off * 1280 - sl, y = 180 + (float)(c / GL_COLS) * 164 - h * 0.5f;
    a *= 1 - s_glAway[c];
    if (s_glAway[c] >= 1) return;
    if (has == i + 1) {
        float pw = s_glSize[c][0], ph = s_glSize[c][1], f = w / pw < h / ph ? w / pw : h / ph;
        float px = x + (w - pw * f) * 0.5f, py = y + (h - ph * f) * 0.5f;
        if (here) MenuBox(px - 5, py - 5, pw * f + 10, ph * f + 10, Fade(0xFFFFD24A, t));
        GlFit(PIC_THUMB + c, SP_THUMB, (float)(c % GL_COLS * GL_W), (float)(c / GL_COLS * GL_H), pw, ph, px, py, pw * f, ph * f, Fade(0xFFFFFFFF, here ? t : a));
        if (here && !s_glIn[i]) MenuBox(px, py, pw * f, ph * f, Fade(0x66000000, t));
        return;
    }
    if (here) MenuBox(x - 5, y - 5, w + 10, h + 10, Fade(0xFFFFD24A, t));
    MenuBox(x, y, w, h, Fade(0xFF101014, here ? t : a));
    if (has == (i + 1 | GL_BAD)) GameText(x + w * 0.5f - GameTextWidth("Cannot be shown", 1.2f) * 0.5f, y + h * 0.5f - 10, "Cannot be shown", Fade(0xFFFF9080, a), 1.2f);
    else Waiting(x + w * 0.5f, y + h * 0.5f - 10, "Loading", Fade(0xFFB8B8C8, a));
}

static BOOL GlAny(void)
{
    DWORD i;
    for (i = 0; i < s_glN; i++) if (s_glIn[i]) return TRUE;
    return FALSE;
}

/* the window for a picture: upload or remove */
static void GlUpDraw(float t)
{
    static const char *const ASK[4] = {"Upload this picture?", "Everybody who has doa4mods can see it after it is approved.",
        "Only upload your own pictures, and nothing for adults.", "Do not upload pictures with your name or other private things."};
    static const Foot foot[2] = {{BASE_BTN_A, "Upload"}, {BASE_BTN_B, "Cancel"}}, done[1] = {{BASE_BTN_B, "Close"}}, stop[1] = {{BASE_BTN_B, "Stop"}},
        which[3] = {{BASE_BTN_A, "Upload"}, {BASE_BTN_X, "Remove"}, {BASE_BTN_B, "Cancel"}}, yes[2] = {{BASE_BTN_A, "Remove"}, {BASE_BTN_B, "Cancel"}};
    int i, up = s_glUp;
    MenuBox(0, 0, 1280, 720, Fade(0xA0000000, t));
    MenuBox(236, 238, 808, 244, 0xFFFFD24A);
    MenuBox(238, 240, 804, 240, 0xFF14141C);
    if (up == 1) {
        for (i = 0; i < 4; i++) GameText(270, i ? 306 + 32.0f * i : 262, ASK[i], i ? 0xFFFFFFFF : 0xFFFFD24A, i ? 1.3f : 1.8f);
        if (s_gl) FitText(270, 300, GlLabel((DWORD)s_glUpPic), 740, 0xFFB8B8C8, 1.3f);
    } else if (up == 2) {
        Waiting(640, 340, "Uploading", 0xFFFFFFFF);
    } else if (up == 6) {
        Waiting(640, 340, "Removing", 0xFFFFFFFF);
    } else if (up == 4 || up == 5) {
        GameText(270, 262, up == 4 ? "What do you want to do with this picture?" : "Remove this picture?", 0xFFFFD24A, 1.8f);
        if (s_gl) FitText(270, 300, GlLabel((DWORD)s_glUpPic), 740, 0xFFB8B8C8, 1.3f);
        GameText(270, 354, up == 4 ? "A: Upload it to the online Gallery" : "The file is deleted. You cannot undo this.", 0xFFFFFFFF, 1.3f);
        if (up == 4) GameText(270, 386, "X: Remove it from the Gallery", 0xFFFFFFFF, 1.3f);
    } else {
        for (i = 0; i < 2; i++) FitText(270, 300 + 50.0f * i, s_glUpText[i], 740, i ? 0xFFFFFFFF : 0xFFFFD24A, i ? 1.3f : 1.7f);
    }
    if (up != 6) FootDraw(up == 1 ? foot : up == 2 ? stop : up == 4 ? which : up == 5 ? yes : done, up == 4 ? 3 : up == 1 || up == 5 ? 2 : 1, t);
}

static void GalleryDraw(void)
{
    static const char START[] = "Press START to begin the slideshow.", SEND[] = "Press START to begin the slideshow, or BACK to upload or remove this picture.", ONE[] = "Press BACK to upload or remove this picture.";
    static const char *const TAB[2] = {"My Pictures", "Online"};
    float t, sl;
    DWORD i, n = s_glList == 1 ? s_glN : 0, top = (DWORD)s_glTop * GL_COLS;
    char v[40];
    if (s_muClosing) {
        if (s_muAnim > 0) s_muAnim--;
    } else if (s_muAnim < MU_ANIM) {
        s_muAnim++;
    }
    if (s_glView && s_glList == 1) {
        GlBigDraw();
        if (s_glUp) GlUpDraw(1);
        return;
    }
    t = (float)s_muAnim / MU_ANIM;
    sl = (1.0f - t) * (1.0f - t) * 120.0f;
    GlTiles(t);
    if (n) {
        GlMoving();
        top = (DWORD)s_glTop * GL_COLS;
        for (i = top; i < n && i < top + GL_CELLS; i++) if (i != (DWORD)s_glRow || s_glMove) GlCell(i - top, t, sl);
        if (!s_glMove) GlCell((DWORD)s_glRow - top, t, sl);         /* the chosen one over the others */
    }
    MenuBox(0, 0, 1280, 84, Fade(0xB0000000, t));
    SprQuad(4 << 16 | 107, 75 - sl, 43, 1, 1, Fade(0xFFFFFFFF, t));
    SprQuad(4 << 16 | 106, 116 - sl, 43, 1, 1, Fade(0xFFFFFFFF, t));
    for (i = 0; i < 2; i++) BaseText(690 + 200.0f * i - BaseTextW(TAB[i], 1.0f) * 0.5f, 38, TAB[i], Fade((BOOL)i == s_glNet ? 0xFFFFD24A : 0xFF909098, t), 1.0f);
    if (BaseLoaded()) {
        SprQuad(196, 540, 34, 0.72f, 0.72f, Fade(0xFFFFFFFF, t));
        SprQuad(197, 966, 34, 0.72f, 0.72f, Fade(0xFFFFFFFF, t));
    }
    MenuBox(0, 606, 1280, 114, Fade(0xB0000000, t));
    if (!n) {
        static const char *const NO[2] = {"There are no pictures yet.", "Put .jpg or .bmp pictures in the folder DOA4Mods\\Gallery."};
        MenuBox(0, 290, 1280, 100, Fade(0xB0000000, t));
        if (s_glList == 0) Waiting(640, 330, "Looking for pictures", Fade(0xFFFFFFFF, t));
        else if (s_glList == 3) {
            GameText(640 - GameTextWidth("The pictures could not be loaded.", 1.6f) * 0.5f, 310, "The pictures could not be loaded.", Fade(0xFFFF9080, t), 1.6f);
            GameText(640 - GameTextWidth(s_glErr, 1.3f) * 0.5f, 346, s_glErr, Fade(0xFFFFFFFF, t), 1.3f);
        } else if (s_glNet) GameText(640 - GameTextWidth("There are no pictures online yet.", 1.6f) * 0.5f, 330, "There are no pictures online yet.", Fade(0xFFFFFFFF, t), 1.6f);
        else if (s_glList == 2) GameText(640 - GameTextWidth("There is not enough memory for the pictures.", 1.6f) * 0.5f, 330, "There is not enough memory for the pictures.", Fade(0xFFFF9080, t), 1.6f);
        else for (i = 0; i < 2; i++) GameText(640 - GameTextWidth(NO[i], 1.6f) * 0.5f, 310 + 34.0f * i, NO[i], Fade(0xFFFFFFFF, t), 1.6f);
    } else {
        _snprintf(v, sizeof v, "%d / %u", s_glRow / GL_CELLS + 1, (n + GL_CELLS - 1) / GL_CELLS);
        v[sizeof v - 1] = 0;
        BaseText(1204 - BaseTextW(v, 1.0f) + sl, 38, v, Fade(0xFFFFFFFF, t), 1.0f);
        if (n > GL_CELLS && BaseLoaded()) {
            SprQuad(194, 14 - sl, 326, 0.72f, 0.72f, Fade(0xFFFFFFFF, t));
            SprQuad(195, 1220 + sl, 326, 0.72f, 0.72f, Fade(0xFFFFFFFF, t));
        }
        {
            const char *say = GlAny() ? s_glNet ? START : SEND : s_glNet ? "" : ONE;
            BaseText(640 - BaseTextW(say, 0.9f) * 0.5f, 611, say, Fade(0xFFFFFFFF, t), 0.9f);
        }
    }
    {
        Foot foot[4] = {{BASE_BTN_A, "View"}, {BASE_BTN_X, ""}, {BASE_BTN_Y, ""}, {BASE_BTN_B, "Back"}};
        foot[1].what = n && s_glIn[s_glRow] ? "Delete from slideshow" : "Add to slideshow";
        foot[2].what = GlAny() ? "Delete all from slideshow" : "Add all to slideshow";
        if (!s_glUp) FootDraw(n ? foot : foot + 3, n ? 4 : 1, t);
    }
    if (s_glUp) GlUpDraw(t);
}

static void GlPick(int i)
{
    s_glRow = i;
    s_glZoom = 1, s_glX = s_glY = 0.5f;
    s_glSince = 0;
}

/* back to the page with the cursor on picture i */
static void GlBack(int i)
{
    s_glRow = i, s_glTop = i / GL_CELLS * GL_ROWS, s_glMove = 0;
    memset(s_glAway, 0, sizeof s_glAway);
    __lwsync();
    s_glView = s_glSlides = FALSE;
}

/* the page has the pads */
static void GalleryInput(WORD b, WORD pressed, const XINPUT_GAMEPAD *pad)
{
    static DWORD held;
    static BYTE lt0, rt0;
    int n = s_glList == 1 ? (int)s_glN : 0, i = s_glRow, page = i / GL_CELLS, pages = (n + GL_CELLS - 1) / GL_CELLS, turn = 0, to;
    BOOL lt = pad->bLeftTrigger > 60, rt = pad->bRightTrigger > 60, tabs[2], left = (lt && !lt0) || (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER), right = (rt && !rt0) || (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER);
    WORD dirs = (WORD)(b & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)), act;
    tabs[0] = lt && !lt0, tabs[1] = rt && !rt0;
    if (!s_glView) left = (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0, right = (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
    lt0 = (BYTE)lt, rt0 = (BYTE)rt;
    held = dirs ? held + 1 : 0;
    act = (WORD)(held > 18 && !(held & 3) ? dirs : dirs & pressed);
    if (s_glUp) {
        if (s_glUp == 1 && pressed & XINPUT_GAMEPAD_A) s_glUp = 2;
        else if (s_glUp == 2 && pressed & XINPUT_GAMEPAD_B && s_glNetRun) s_netStop = TRUE;
        else if (s_glUp == 4 && pressed & XINPUT_GAMEPAD_A) s_glUp = 1;
        else if (s_glUp == 4 && pressed & XINPUT_GAMEPAD_X) s_glUp = 5;
        else if (s_glUp == 5 && pressed & XINPUT_GAMEPAD_A) s_glUp = 6;
        else if (s_glUp != 2 && s_glUp != 6 && pressed & (XINPUT_GAMEPAD_B | (s_glUp == 3 ? XINPUT_GAMEPAD_A : 0))) s_glUp = 0;
        return;
    }
    if (s_glSlides) {
        if (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) GlBack(s_glKeep);
        else if (pressed & XINPUT_GAMEPAD_A && s_glFade >= 1 && GlNext(i, n) != i) s_glLeave = TRUE;
        return;
    }
    if (s_glView) {
        float x = pad->sThumbLX / 32767.0f, y = pad->sThumbLY / 32767.0f;
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) x = -1;
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) x = 1;
        if (b & XINPUT_GAMEPAD_DPAD_UP) y = 1;
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) y = -1;
        if (pressed & XINPUT_GAMEPAD_B || (pressed & XINPUT_GAMEPAD_BACK && s_glNet)) {
            GlBack(i);
            return;
        }
        if (pressed & XINPUT_GAMEPAD_BACK) {
            s_glUpPic = i, s_glUp = 4;
            return;
        }
        if (pressed & XINPUT_GAMEPAD_Y) s_glHide = !s_glHide;
        if (left != right) GlPick((i + n + (right ? 1 : -1)) % n);
        if (b & XINPUT_GAMEPAD_A) s_glZoom = Clamp(s_glZoom + 0.02f, 1, 4);
        else if (b & XINPUT_GAMEPAD_X) s_glZoom = Clamp(s_glZoom - 0.02f, 1, 4);
        if (s_glZoom > 1) {
            if (x > 0.25f || x < -0.25f) s_glX += x * 0.015f / s_glZoom;
            if (y > 0.25f || y < -0.25f) s_glY -= y * 0.015f / s_glZoom;
        }
        return;
    }
    if (pressed & XINPUT_GAMEPAD_B) {
        s_muClosing = TRUE;
        return;
    }
    if (s_glMove || s_glList == 2) return;
    if (tabs[0] != tabs[1] && tabs[1] != s_glNet) {     /* the other page */
        s_glRow = s_glTop = 0;
        s_glList = 0;
        __sync();
        s_glNet = !s_glNet;
        if (s_glNetRun) s_netStop = TRUE;
        return;
    }
    if (!n) return;
    if (pressed & XINPUT_GAMEPAD_BACK && !s_glNet) {
        s_glUpPic = i, s_glUp = s_glHas[i % GL_CELLS] & GL_BAD ? 5 : 4;
        return;
    }
    if (pressed & XINPUT_GAMEPAD_START) {
        to = GlNext(n - 1, n);
        if (to < 0) return;
        s_glKeep = i;
        GlPick(to);
        s_glFade = 0, s_glLeave = FALSE;
        s_glSlides = TRUE;
        __lwsync();
        s_glView = TRUE;
        return;
    }
    if (pressed & XINPUT_GAMEPAD_A) {
        GlPick(i);
        s_glView = TRUE;
        return;
    }
    if (pressed & XINPUT_GAMEPAD_X) s_glIn[i] = !s_glIn[i];
    if (pressed & XINPUT_GAMEPAD_Y) memset((void *)s_glIn, !GlAny(), n);
    if (act & XINPUT_GAMEPAD_DPAD_UP && i % GL_CELLS >= GL_COLS) i -= GL_COLS;
    if (act & XINPUT_GAMEPAD_DPAD_DOWN && i % GL_CELLS < GL_CELLS - GL_COLS && i + GL_COLS < n) i += GL_COLS;
    if (act & XINPUT_GAMEPAD_DPAD_LEFT) {
        if (i % GL_COLS) i--;
        else turn = -1, i += GL_COLS - 1;
    } else if (act & XINPUT_GAMEPAD_DPAD_RIGHT) {
        if (i % GL_COLS < GL_COLS - 1 && i + 1 < n) i++;
        else turn = 1, i -= i % GL_COLS;
    } else if (left != right) {
        turn = right ? 1 : -1;
    }
    if (!turn) {
        s_glRow = i;
        return;
    }
    to = (page + pages + turn) % pages * GL_CELLS + i % GL_CELLS;       /* the same row of the next page, or its last picture */
    if (to >= n) to = n - 1;
    if (pages > 1) GlPage(to, turn);
    else s_glRow = to;
}
