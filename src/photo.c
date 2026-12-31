/* 1.32: START in Photo Mode takes a picture (included by menu.c): the finished 3D picture is copied into a texture of our own before
 * the 2D parts are drawn (the same call the game makes at the end of every frame, see SelDraw), so no HUD is in it. The plugin thread
 * writes it as DOA4Mods\Gallery\Photo 001.jpg and so on. */
#define G_SNAP_STATE 0x831013D8         /* the game's own snapshot: 0 none, 1 taking, 2 taken */
#define PH_MARK 0x5A17C3E9u             /* the memory holds this until the picture has come */
enum { PH_NONE, PH_ASKED, PH_MEMORY, PH_COPIED, PH_READY };
static volatile int s_ph;
static DWORD *volatile s_phMem;
#define PH_READ(at) s_phMem[at]
#include "photo_core.h"
static DWORD s_phTex[10], s_phFrames, s_phAt;
static BOOL s_phBad;
static char s_phText[100];

static void PhSay(BOOL bad, const char *text)
{
    _snprintf(s_phText, sizeof s_phText - 1, "%s", text);
    s_phBad = bad, s_phAt = GetTickCount() | 1;
}

/* game thread: START was pressed */
static void PhotoTake(void)
{
    DWORD tex = G32(G_FRONT_BUFFERS + G32(G_FRONT_INDEX) * 4), f;
    if (s_ph || !tex) return;
    memcpy(s_phTex, (void *)tex, sizeof s_phTex);
    f = s_phTex[5] & 63;
    PhSet(s_phTex[4], s_phTex[5], s_phTex[6]);
    if ((f != 6 && f != 7 && f != 54) || s_pic.w > 1920 || s_pic.h > 1088 || s_pic.pitch < s_pic.w || s_pic.pitch > 2048) {
        Log("photo: another kind of screen (%08X %08X %08X)", s_phTex[4], s_phTex[5], s_phTex[6]);
        PhSay(TRUE, "The picture could not be taken");
        return;
    }
    s_phAt = 0;
    ((void (*)(DWORD, float))T(0x82543010))(0xDE, 1.0f);    /* the game's shutter */
    __lwsync();
    s_ph = PH_ASKED;
}

static DWORD PhBytes(void) { return s_pic.pitch * ((s_pic.h + 31) & ~31u) * 4; }
#define PH_SPOTS 16
static DWORD PhSpot(DWORD k) { return PhAt((k * 7 % PH_SPOTS * 2 + 1) * s_pic.w / (PH_SPOTS * 2), (k * 2 + 1) * s_pic.h / (PH_SPOTS * 2)); }

/* game thread, before the 2D parts are drawn, every frame */
static void PhotoFrame(void)
{
    if (s_ph == PH_MEMORY) {
        __declspec(align(16)) DWORD color[8];
        s_phTex[5] = (MmGetPhysicalAddress(s_phMem) & 0xFFFFF000) | (s_phTex[5] & 0xFFF);
#ifdef DOA4_RECOMP
        if (!G32(G_SNAP_STATE)) G32(G_SNAP_STATE) = 3;      /* the PC Recomp gives pictures back only while the game takes one */
#endif
        ((Fn8)T(0x827655C0))((DWORD)color, G_RESOLVE_COLOR, 0, 0, 0, 0, 0, 0);
        ((ResolveFn)T(0x8274FDD8))(G32(G_DEVICE), 0, 0, (DWORD)s_phTex, 0, 0, 0, (DWORD)color, *(volatile float *)G_RESOLVE_Z, G32(G_RESOLVE_Z + 4), 0);
        s_phFrames = 0;
        s_ph = PH_COPIED;
    } else if (s_ph == PH_COPIED) {
        DWORD k;
        for (k = 0; k < PH_SPOTS && s_phMem[PhSpot(k)] != PH_MARK; k++) {}
        if (++s_phFrames < 4 || (k < PH_SPOTS && s_phFrames < 120)) return;
#ifdef DOA4_RECOMP
        if (G32(G_SNAP_STATE) == 3) G32(G_SNAP_STATE) = 0;
#endif
        s_phBad = k < PH_SPOTS;
        __lwsync();
        s_ph = PH_READY;
    }
}

#include "jpg_save.h"
/* the .jpg in out; returns its size, 0 if it has no room */
static DWORD PhMake(BYTE *out, DWORD cap, int quality, JpgWork *work, DWORD *lines)
{
#ifdef DOA4_RECOMP      /* the bridge does the same at once (plugin\recomp\web.h) */
    static DWORD (*xPhoto)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, int);
    HANDLE xam;
    if (!xPhoto && !XexGetModuleHandle("xam.xex", &xam)) XexGetProcedureAddress(xam, 0xD4010003, (PVOID *)&xPhoto);
    if (xPhoto) return xPhoto((DWORD)s_phMem, s_phTex[4], s_phTex[5], s_phTex[6], (DWORD)out, cap, quality);
#endif
    return JpgMake(out, cap, s_pic.w, s_pic.h, quality, PhLine, work, lines);
}

/* the next free number */
static BOOL PhWrite(const BYTE *data, DWORD size)
{
    static DWORD s_next = 1;
#ifdef DOA4_XENIA
    const char *dir = SAVE_DIR;
#else
    const char *dir = g_modsDir;
#endif
    char path[128], name[32];
    DM_STRING s;
    DM_OBJATTR oa;
    DM_IOSB io;
    LARGE_INTEGER at;
    HANDLE h;
    LONG st;
    BOOL ok;
    _snprintf(path, sizeof path - 1, "%sGallery\\", dir), path[sizeof path - 1] = 0;
    s.Buffer = path, s.Length = (USHORT)strlen(path), s.MaximumLength = s.Length + 1;
    oa.RootDirectory = NULL, oa.ObjectName = &s, oa.Attributes = 0x40;
    st = NtCreateFile(&h, 0x00100001, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, 3, 3 /* FILE_OPEN_IF */, 0x4021 /* a folder */);
    if (st >= 0) NtClose(h);
    for (;; s_next++) {
        _snprintf(name, sizeof name, "Gallery\\Photo %03u.jpg", s_next);
        st = DirOpen(dir, name, 0x0002 /* FILE_WRITE_DATA */, 2 /* FILE_CREATE: only a new one */, &h);
        if (st != (LONG)0xC0000035 || s_next >= 9999) break;
    }
    if (st < 0) {
        Log("photo: cannot write %s%s (status %08X)", dir, name, st);
        return FALSE;
    }
    at.QuadPart = 0;
    st = NtWriteFile(h, NULL, NULL, NULL, &io, (PVOID)data, size, &at);
    ok = st >= 0 && io.Information == size;
    NtClose(h);
    Log("photo: %s%s, %u x %u, %u bytes, status %08X", dir, name, s_pic.w, s_pic.h, size, st);
    if (ok) {
        char v[80];
        _snprintf(v, sizeof v, "Photo %03u is in the Gallery", s_next++);
        PhSay(FALSE, v);
    }
    return ok;
}

/* plugin thread, every loop */
static void PhotoService(void)
{
    DWORD k;
    if (s_ph == PH_ASKED) {
        s_phMem = (DWORD *)XPhysicalAlloc(PhBytes(), MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE);
        if (!s_phMem) {
            PhSay(TRUE, "There is not enough memory for a picture here"), s_ph = PH_NONE;
            return;
        }
        for (k = 0; k < PH_SPOTS; k++) s_phMem[PhSpot(k)] = PH_MARK;
        __sync();
        s_ph = PH_MEMORY;
    } else if (s_ph == PH_READY) {
        const DWORD most = 0x300000;
        BYTE *out = NULL;
        DWORD t0 = GetTickCount();
        JpgWork *work = NULL;
        DWORD *lines = NULL, n = 0;
        if (s_phBad) {
            Log("photo: the picture did not come (%08X %08X %08X)", s_phTex[4], s_phTex[5], s_phTex[6]);
#ifdef DOA4_XENIA
            PhSay(TRUE, "Set readback_resolve to fast in the emulator's settings to take pictures");
#else
            PhSay(TRUE, "The picture could not be taken");
#endif
        } else {
            out = (BYTE *)XPhysicalAlloc(most, MAXULONG_PTR, 4096, PAGE_READWRITE);
            work = (JpgWork *)MemAlloc(sizeof *work), lines = (DWORD *)MemAlloc(s_pic.w * 32);
            if (!out || !work || !lines) PhSay(TRUE, "There is not enough memory for a picture here");
            else {
                n = PhMake(out, most, 98, work, lines);
                if (!n) n = PhMake(out, most, 90, work, lines);
                if (!n || !PhWrite(out, n)) PhSay(TRUE, "The picture could not be saved");
            }
            MemFree(lines), MemFree(work);
            if (out) XPhysicalFree(out);
            Log("photo: made in %u ms", GetTickCount() - t0);
        }
        XPhysicalFree(s_phMem);
        s_phMem = NULL;
        s_ph = PH_NONE;
    }
}

/* what became of the picture, for 3 seconds */
static void GameBox(float x, float y, float w, float h, DWORD a);
static float BaseTextW(const char *s, float k);
static float BaseText(float x, float y, const char *s, DWORD argb, float k);
static void PhotoDraw(void)
{
    float w, x;
    if (!s_phAt || GetTickCount() - s_phAt > 3000) return;
    w = BaseTextW(s_phText, 0.75f), x = 640 - w * 0.5f;
    GameBox(x - 30, 84, w + 60, 44, 0xC0);
    BaseText(x - 1, 95, s_phText, 0xFF202020, 0.75f);
    BaseText(x, 96, s_phText, s_phBad ? 0xFFFF9C7C : 0xFFFFFFFF, 0.75f);
}
