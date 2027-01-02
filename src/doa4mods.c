/* doa4mods - DashLaunch plugin that adds custom costumes to Dead or Alive 4 (Rev 1).
 * Design and every address: docs/custom_costumes.md. PC prototype: src/file/mod_files.c.
 * Built like the DDR plugin (ddrplug), whose console-tested patterns this follows:
 * system thread via XapiThreadStartup, toast notifications (xam 656), trampolines that
 * jump back through r0 (not r11), file I/O only on the plugin's own thread.
 *
 * When title 544307D1 runs, the plugin:
 *   1. checks the code and tables it touches against expected.h (else does nothing);
 *   2. reads Hdd:\DOA4Mods\doa4lr.ini (or costumes.ini) and checks every file against the game's buffers
 *      (any problem: does nothing);
 *   3. copies the costume list and the select-screen tables of each modded character,
 *      appends the new costumes and points the game at the copies;
 *   4. hooks the five functions that index g_FileMap, so file numbers from 0x1000 up are
 *      read from the mod folder (by the plugin thread, while the game polls), and
 *      82525E80, so the new costumes are unlocked once the retail ones are. The save is
 *      never written and 82C34888 (the limit the unlock code writes the save against) is
 *      left alone.
 * Mod folder: Hdd:\DOA4Mods\ or Usb:\DOA4Mods\. Log: doa4mods_log.txt at the root of the HDD (else
 * USB), rewritten at every game start. */
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

#include "expected.h"
#include "story_sites.h"

#define PLUGIN_VERSION  "1.34"
/* DOA4_TITLE: the game module build (build\title\doa4mods.xex), loaded by the patched
 * default.xex while DOA4 runs; else the DashLaunch plugin (a system DLL, always loaded) */
#ifdef DOA4_XENIA
/* DOA4_XENIA: Xenia's own plugin loader (plugins\544307D1\plugins.toml) loads it and holds
 * the game's main thread until DllMain returns. Never for a console. */
#ifdef DOA4_RECOMP       /* the same, run inside the PC Recomp (plugin\recomp): own way to the internet, no update of itself */
#define LOADED_BY "PC Recomp"
#define UPD_KIND "recomp"
#else
#define LOADED_BY "Xenia plugin"
#define UPD_KIND "xenia"
#endif
#define THREAD_FLAGS 0
#elif defined(DOA4_TITLE)
#define LOADED_BY "loaded by the patched default.xex"
#define UPD_KIND "no_dashlaunch"
#define THREAD_FLAGS 0          /* the game's thread: it ends with the game */
#else
#define LOADED_BY "DashLaunch plugin"
#define UPD_KIND "dashlaunch"
#define THREAD_FLAGS 2          /* system thread, so it keeps running across title changes */
#endif
#define DOA4_TITLE_ID   0x544307D1
#define MOD_FILE_BASE   0x1000
#define MAX_MOD_FILES   2048
#define NUM_CHARS       25
#define NUM_SAVE_CHARS  23
#define NUM_GAME_FILES  1640
#define MAX_COSTUMES    250   /* list entries of a fighter, one for each hairstyle (1.32, was 96). The game keeps the number in a byte, FF = none */
#define MAX_COSTUME_MAP 250
#define SECTOR          2048
#define FILE_NONE       0xFFFF
#define READ_MARKER     0xD0A40001u   /* stored where the CRI handle goes */

/* game addresses (docs/custom_costumes.md) */
#define G_READ_SLOT       T(0x830B677C)  /* FileReadSlot, 0x24 bytes */
#define G_FILE_NAMES      T(0x82C5BC10)  /* char *[1640] */
#define G_CHAR_FILE_TABLE T(0x82C5E738)  /* {program, costumes} x 25 */
#define G_MAIN_BUDGET     T(0x82C5E800)  /* {model, cat} x 25 */
#define G_COSTUME_LIMIT   T(0x82C34888)  /* u8 x 25 */
#define G_MAP_COUNT       T(0x82C348A4)  /* u8 x 25 */
#define G_MAP             T(0x82C348C0)  /* u8 * x 25 */
#define G_HAIR_COUNTS     T(0x82C34928)  /* u8 * x 25 */
#define G_CHAR_TO_SAVE    T(0x82C59FF8)
#define G_SAVE_TO_CHAR    T(0x82C5A014)
#define MODEL_BUFFER      0x1400000u
#define CAT_BUFFER        0x400000u
/* 0.91: a pair over MODEL_BUFFER: the part goes into memory of its own (PartMem) */
#define PART_MEM          0x600000u   /* per player, only once needed */
#define PART_MAX          0x500000u   /* the rest: room for the vertex copies after the file */
#define BODY_MAX          0x1380000u
#define PART_MEM_LEAVE    0x400000u   /* free memory the game keeps */

#define G8(a)  (*(volatile BYTE *)(a))
#define G16(a) (*(volatile WORD *)(a))
#define G32(a) (*(volatile DWORD *)(a))

/* --- the DOA4 builds ---------------------------------------------------------------
 * The source names Rev 1 (default.xex v0.0.0.9) addresses. On the other builds of the
 * same title (the original release v0.0.0.6, and the original with Title Update #1,
 * v0.0.1.6) T() turns each into its counterpart (addr_v1.h / addr_tu.h, made by
 * tools/gen_v1_tables.py from the builds' images) and CodeIs() compares that build's own
 * instruction words; an address missing from the table gives a scratch buffer, never a
 * wrong game address. */
#include "addr_v1.h"
#include "addr_tu.h"
enum { BUILD_REV1, BUILD_ORIGINAL, BUILD_TU, NUM_BUILDS };
static const char *const BUILD_NAME[NUM_BUILDS] = {
    "Rev 1 (default.xex v0.0.0.9)", "original release (default.xex v0.0.0.6)",
    "original + Title Update #1 (default.xex v0.0.1.6)"};
static DWORD g_build;               /* BUILD_*: which game is running */
static const AddrPair *s_map_tbl, *s_chk_tbl;   /* s_chk_tbl: runs {first address, index in s_chk_words} */
static const DWORD *s_chk_words;
static DWORD s_map_n, s_chk_n;
static DWORD s_scratch[64], s_t_missing;

static void SetBuild(DWORD b)
{
    g_build = b;
    if (b == BUILD_ORIGINAL) {
        s_map_tbl = ADDR_V1, s_map_n = sizeof ADDR_V1 / sizeof ADDR_V1[0];
        s_chk_tbl = V1_RUNS, s_chk_n = sizeof V1_RUNS / sizeof V1_RUNS[0] - 1, s_chk_words = V1_WORDS;
    } else if (b == BUILD_TU) {
        s_map_tbl = ADDR_TU, s_map_n = sizeof ADDR_TU / sizeof ADDR_TU[0];
        s_chk_tbl = TU_RUNS, s_chk_n = sizeof TU_RUNS / sizeof TU_RUNS[0] - 1, s_chk_words = TU_WORDS;
    } else {
        s_map_tbl = s_chk_tbl = NULL, s_map_n = s_chk_n = 0;
    }
}

static DWORD T(DWORD a)
{
    long lo = 0, hi = (long)s_map_n - 1, best = -1;
    if (g_build == BUILD_REV1) return a;
    while (lo <= hi) {
        long m = (lo + hi) / 2;
        if (s_map_tbl[m].rev1 <= a) best = m, lo = m + 1;
        else hi = m - 1;
    }
    if (best >= 0 && a - s_map_tbl[best].rev1 < 0x40) return s_map_tbl[best].v1 + (a - s_map_tbl[best].rev1);
    s_t_missing = a;
    return (DWORD)s_scratch;
}

/* the word at code address a (Rev 1 numbering) is what the running build has there */
static BOOL CodeIs(DWORD a, DWORD rev1_word)
{
    long lo = 0, hi = (long)s_chk_n - 1, best = -1;
    DWORD k;
    if (g_build == BUILD_REV1) return G32(a) == rev1_word;
    while (lo <= hi) {
        long m = (lo + hi) / 2;
        if (s_chk_tbl[m].rev1 <= a) best = m, lo = m + 1;
        else hi = m - 1;
    }
    if (best < 0) return FALSE;
    k = s_chk_tbl[best].v1 + (a - s_chk_tbl[best].rev1) / 4;
    return k < s_chk_tbl[best + 1].v1 && G32(T(a)) == s_chk_words[k];
}

/* ---- kernel / xam imports that the public headers don't declare (as in ddrplug) ---- */
typedef struct { USHORT Length; USHORT MaximumLength; PCHAR Buffer; } DM_STRING;
typedef struct { LONG Status; DWORD Information; } DM_IOSB;
typedef struct { HANDLE RootDirectory; DM_STRING *ObjectName; DWORD Attributes; } DM_OBJATTR;
typedef struct { LARGE_INTEGER AllocationSize, EndOfFile; DWORD NumberOfLinks; BOOLEAN DeletePending, Directory; } DM_STDINFO;
typedef struct {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime, AllocationSize, EndOfFile;
    DWORD FileAttributes, Pad;
} DM_NETINFO;
LONG  NtCreateFile(PHANDLE handle, DWORD access, DM_OBJATTR *attrs, DM_IOSB *io, PLARGE_INTEGER allocSize,
                   DWORD fileAttributes, DWORD share, DWORD disposition, DWORD options);
LONG  NtReadFile(HANDLE handle, HANDLE event, PVOID apc, PVOID apcContext, DM_IOSB *io,
                 PVOID buffer, DWORD length, PLARGE_INTEGER offset);
LONG  NtFlushBuffersFile(HANDLE handle, DM_IOSB *io);
LONG  NtWriteFile(HANDLE handle, HANDLE event, PVOID apc, PVOID apcContext, DM_IOSB *io,
                  PVOID buffer, DWORD length, PLARGE_INTEGER offset);
LONG  NtQueryInformationFile(HANDLE handle, DM_IOSB *io, PVOID info, DWORD length, DWORD infoClass);
LONG  NtClose(HANDLE handle);
BOOL  MmIsAddressValid(PVOID address);
ULONG DbgPrint(PCSTR format, ...);
DWORD ExCreateThread(PHANDLE handle, DWORD stackSize, LPDWORD threadId, PVOID apiStartup,
                     LPTHREAD_START_ROUTINE start, LPVOID param, DWORD flags);
VOID  XapiThreadStartup(VOID (__cdecl *start)(VOID *), VOID *param, DWORD flags);
DWORD XamGetCurrentTitleId(VOID);
LONG  XexGetModuleHandle(PCSTR moduleName, PHANDLE module);
LONG  XexGetProcedureAddress(HANDLE module, DWORD ordinal, PVOID *address);

/* xam ordinal 656: the system toast notification (same call as ddrplug) */
typedef VOID (*XNOTIFYQUEUEUI)(DWORD type, DWORD userIndex, ULONGLONG areas, PWCHAR text, PVOID context);

static void Notify(const char *text)
{
    static XNOTIFYQUEUEUI fn = NULL;
    WCHAR w[128];
    int i;
    if (!fn) {
        HANDLE xam;
        if (XexGetModuleHandle("xam.xex", &xam) != 0 || XexGetProcedureAddress(xam, 656, (PVOID *)&fn) != 0) fn = NULL;
        if (!fn) return;
    }
    for (i = 0; text[i] && i < 127; i++) w[i] = (WCHAR)(unsigned char)text[i];
    w[i] = 0;
    fn(14, 0xFF, 2, w, NULL);
}

/* --------------------------------------------------------------------- files --- */
/* Only the plugin thread opens files (ddrplug found game threads can't rely on it). */

/* where the mod folder and the log may be: HDD first, then USB (ddrplug's two paths) */
/* 0.92: the game folder too (default.xex patched by tools/patch_xex.py loads doa4mods from it) */
#ifdef DOA4_XENIA
/* plugins: is Xenia's plugins\544307D1 folder (writable: log, saved options); game: is read-only */
static const char *const DRIVES[] = { "plugins:\\", "game:\\" };
static const char *const DRIVE_NAMES[] = { "Plugins", "Game" };
#define NUM_DRIVES 2
#else
static const char *const DRIVES[] = { "\\Device\\Harddisk0\\Partition1\\", "\\Device\\Mass0\\", "\\??\\D:\\" };
static const char *const DRIVE_NAMES[] = { "Hdd", "Usb", "Game" };
#define NUM_DRIVES 3
#endif
static HANDLE s_module;     /* this plugin (DllMain) */
static char g_modsDir[64];  /* "<drive>DOA4Mods\", chosen by FindModsDir */

static LONG RawOpenPath(const char *path, DWORD access, DWORD disposition, HANDLE *h)
{
    DM_STRING s;
    DM_OBJATTR oa;
    DM_IOSB io;
    s.Buffer = (PCHAR)path;
    s.Length = (USHORT)strlen(path);
    s.MaximumLength = s.Length + 1;
    oa.RootDirectory = NULL;
    oa.ObjectName = &s;
    oa.Attributes = 0x40;  /* case-insensitive */
    return NtCreateFile(h, access | 0x00100000 /* SYNCHRONIZE */, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                        7 /* share read/write/delete */, disposition, 0x20 | 0x40 /* sync I/O, not a dir */);
}

static LONG DirOpen(const char *dir, const char *name, DWORD access, DWORD disposition, HANDLE *h)
{
    char path[200];
    _snprintf(path, sizeof path, "%s%s", dir, name);
    path[sizeof path - 1] = 0;
    return RawOpenPath(path, access, disposition, h);
}

/* the manifest: doa4lr.ini (DOA4 Last Round mod); costumes.ini, its older name, still works */
static const char *g_ini = "doa4lr.ini";

/* a file in the mod folder */
#ifdef DOA4_XENIA
/* Xenia gives a plugin the game's folder read-only: mods there can be read, but doa4lr.ini could never be
 * saved. So everything is written to plugins\544307D1\DOA4Mods, and read from there first, then from the
 * game folder's DOA4Mods. doa4lr.ini: the newer of the two (FindModsDir). */
static const char SAVE_DIR[] = "plugins:\\DOA4Mods\\", GAME_DIR[] = "game:\\DOA4Mods\\";
static BOOL s_iniGame;           /* the game folder's doa4lr.ini is the newer one */
static LONG RawOpen(const char *name, DWORD access, DWORD disposition, HANDLE *h)
{
    LONG st;
    BOOL ini = !_stricmp(name, g_ini);
    if (access != GENERIC_READ || disposition != 1) {
        st = DirOpen(SAVE_DIR, name, access, disposition, h);
        if (st >= 0 && ini) s_iniGame = FALSE;
        return st;
    }
    if (ini && s_iniGame) return DirOpen(GAME_DIR, name, access, disposition, h);
    st = DirOpen(SAVE_DIR, name, access, disposition, h);
    return st >= 0 ? st : DirOpen(GAME_DIR, name, access, disposition, h);
}
#else
static LONG RawOpen(const char *name, DWORD access, DWORD disposition, HANDLE *h)
{
    return DirOpen(g_modsDir, name, access, disposition, h);
}
#endif

static void Log(const char *fmt, ...);
static void KeepCrashFilter(void);

/* Tries FileNetworkOpenInformation (34, what XAPI's GetFileSize uses) and then
 * FileStandardInformation (5); 0.1 used only 5 and failed on the console. Failures are
 * logged with their NTSTATUS. */
static BOOL FileSize(const char *name, DWORD *size)
{
    HANDLE h;
    DM_IOSB io;
    DM_NETINFO net;
    DM_STDINFO std;
    LONGLONG end = -1;
    LONG st, st34, st5 = 0;
    st = RawOpen(name, GENERIC_READ, 1 /* FILE_OPEN */, &h);
    if (st < 0) {
        Log("cannot open %s%s (status %08X%s)", g_modsDir, name, st,
            st == (LONG)0xC0000034 ? ": no such file" : st == (LONG)0xC000003A ? ": no such folder" : "");
        return FALSE;
    }
    memset(&net, 0, sizeof net);
    st34 = NtQueryInformationFile(h, &io, &net, sizeof net, 34 /* FileNetworkOpenInformation */);
    if (st34 >= 0) {
        end = net.EndOfFile.QuadPart;
    } else {
        memset(&std, 0, sizeof std);
        st5 = NtQueryInformationFile(h, &io, &std, sizeof std, 5 /* FileStandardInformation */);
        if (st5 >= 0) end = std.EndOfFile.QuadPart;
    }
    NtClose(h);
    if (end <= 0 || end >= 0x10000000) {
        Log("cannot read the size of %s (status %08X / %08X, size %d)", name, st34, st5, (long)end);
        return FALSE;
    }
    *size = (DWORD)end;
    return TRUE;
}

/* kernel pool: the manifest, the editor's saves and the plugin's growing tables */
PVOID ExAllocatePool(ULONG size);
void ExFreePool(PVOID p);
static void *MemAlloc(DWORD size) { return ExAllocatePool(size ? size : 4); }
static void MemFree(void *p) { if (p) ExFreePool(p); }
UCHAR KeGetCurrentProcessType(void);
/* 2 = system: made on the plugin's own thread; anything else may belong to the game and go with it */
static BOOL SysAlloc(void) { return KeGetCurrentProcessType() == 2; }

static DWORD ReadWhole(const char *name, void *dest, DWORD size)
{
    HANDLE h;
    DM_IOSB io;
    LARGE_INTEGER at;
    DWORD got = 0;
    if (RawOpen(name, GENERIC_READ, 1 /* FILE_OPEN */, &h) < 0) return 0;
    at.QuadPart = 0;
    if (NtReadFile(h, NULL, NULL, NULL, &io, dest, size, &at) >= 0) got = io.Information;
    NtClose(h);
    return got;
}

/* ----------------------------------------------------------------------- log --- */

/* The log sits at the drive root (like ddrplug's), so it is written even when the mod
 * folder is missing. g_lastLine keeps the last message for the notification. */
static char g_logPath[64];
static DWORD g_logPos;
static volatile LONG s_logBusy;
#define LOG_RING 0x10000
static char *s_ring;             /* heap: the image size limit */
static volatile DWORD s_ringW, s_ringR, s_logThread;
static void LogFlush(void);
static char g_lastLine[120];

static void Log(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = _vsnprintf(line, sizeof line - 2, fmt, ap);
    va_end(ap);
    if (n < 0) n = sizeof line - 2;
    line[n] = 0;
    strncpy(g_lastLine, line, sizeof g_lastLine - 1);
    g_lastLine[sizeof g_lastLine - 1] = 0;
    line[n++] = '\r';
    line[n++] = '\n';
#ifdef DOA4_XENIA
    DbgPrint("[doa4mods] %.*s", n, line);   /* not on a console: it is called from the game's threads */
#endif
    if (!g_logPath[0]) return;
    /* 0.95: game threads (hooks) only queue the line; the plugin's own thread writes the file
     * (no file I/O and no long waits on game threads; a stuck queue drops the line) */
    {
        DWORD tries = 0, w, k;
        while (InterlockedCompareExchange(&s_logBusy, 1, 0))
            if (++tries > 200000) return;
        w = s_ringW;
        if (w + n - s_ringR <= LOG_RING) {
            for (k = 0; k < (DWORD)n; k++) s_ring[(w + k) & (LOG_RING - 1)] = line[k];
            __lwsync();
            s_ringW = w + n;
        }
        InterlockedExchange(&s_logBusy, 0);
    }
    if (GetCurrentThreadId() == s_logThread) LogFlush();
}

/* the plugin's thread (and the crash filter): writes what the queue holds */
static void LogFlush(void)
{
    static volatile LONG busy;
    HANDLE h;
    DM_IOSB io;
    LARGE_INTEGER at;
    DWORD r, w, len, first;
    if (!g_logPath[0] || InterlockedCompareExchange(&busy, 1, 0)) return;
    r = s_ringR, w = s_ringW;
    __lwsync();
    if (w != r && RawOpenPath(g_logPath, 0x0002 /* FILE_WRITE_DATA */, 3 /* FILE_OPEN_IF */, &h) >= 0) {
        len = w - r;
        first = LOG_RING - (r & (LOG_RING - 1));
        if (first > len) first = len;
        /* write at an explicit offset: ddrplug found appends landing at offset 0 */
        at.QuadPart = g_logPos;
        if (NtWriteFile(h, NULL, NULL, NULL, &io, s_ring + (r & (LOG_RING - 1)), first, &at) >= 0) g_logPos += first;
        if (len > first) {
            at.QuadPart = g_logPos;
            if (NtWriteFile(h, NULL, NULL, NULL, &io, s_ring, len - first, &at) >= 0) g_logPos += len - first;
        }
        NtFlushBuffersFile(h, &io);      /* 1.25: on the disk now: after a hard crash the last lines were missing */
        NtClose(h);
        s_ringR = w;
    }
    InterlockedExchange(&busy, 0);
}

/* the end of the last session's log to doa4mods_log_last.txt: a crash is often seen only after the next start.
 * s_ring is the buffer (nothing is logged yet) */
static void LogKeepLast(const char *drive)
{
    char path[80];
    HANDLE h;
    DM_IOSB io;
    DM_NETINFO net;
    LARGE_INTEGER at;
    DWORD n;
    if (RawOpenPath(g_logPath, GENERIC_READ, 1 /* FILE_OPEN */, &h) < 0) return;
    memset(&net, 0, sizeof net);
    at.QuadPart = 0, n = 0;
    if (NtQueryInformationFile(h, &io, &net, sizeof net, 34) >= 0 && net.EndOfFile.QuadPart > 0) {
        n = net.EndOfFile.QuadPart > LOG_RING ? LOG_RING : (DWORD)net.EndOfFile.QuadPart;
        at.QuadPart = net.EndOfFile.QuadPart - n;
        if (NtReadFile(h, NULL, NULL, NULL, &io, s_ring, n, &at) < 0) n = 0;
        else n = (DWORD)io.Information;
    }
    NtClose(h);
    _snprintf(path, sizeof path, "%sdoa4mods_log_last.txt", drive);
    path[sizeof path - 1] = 0;
    if (!n || n > LOG_RING || RawOpenPath(path, 0x0002, 5 /* FILE_OVERWRITE_IF */, &h) < 0) return;
    at.QuadPart = 0;
    NtWriteFile(h, NULL, NULL, NULL, &io, s_ring, n, &at);
    NtClose(h);
}

/* returns the drive name the log is on, or NULL */
static const char *LogStart(void)
{
    int i;
    g_logPos = 0;
    s_ringR = s_ringW = 0;
    if (!s_ring) s_ring = (char *)MemAlloc(LOG_RING);
    if (!s_ring) return NULL;
#ifdef DOA4_TITLE
    for (i = NUM_DRIVES - 1; i < NUM_DRIVES; i++) {     /* loaded by the game: the game folder only */
#else
    for (i = 0; i < NUM_DRIVES; i++) {
#endif
        HANDLE h;
        _snprintf(g_logPath, sizeof g_logPath, "%sdoa4mods_log.txt", DRIVES[i]);
        g_logPath[sizeof g_logPath - 1] = 0;
        LogKeepLast(DRIVES[i]);
        if (RawOpenPath(g_logPath, 0x0002, 5 /* FILE_OVERWRITE_IF */, &h) >= 0) {
            NtClose(h);
            return DRIVE_NAMES[i];
        }
    }
    g_logPath[0] = 0;
    return NULL;
}

static BOOL WriteWhole(const char *name, const void *data, DWORD size);
static BOOL WriteNewIni(void);

/* makes "<drive>DOA4Mods" (dir: with the backslash at its end) */
static LONG MakeDir(const char *dir)
{
    char path[64];
    DM_STRING s;
    DM_OBJATTR oa;
    DM_IOSB io;
    HANDLE h;
    LONG st;
    _snprintf(path, sizeof path, "%s", dir);
    path[strlen(path) - 1] = 0;
    s.Buffer = path, s.Length = (USHORT)strlen(path), s.MaximumLength = s.Length + 1;
    oa.RootDirectory = NULL, oa.ObjectName = &s, oa.Attributes = 0x40;
    st = NtCreateFile(&h, 0x00100001 /* SYNCHRONIZE, FILE_LIST_DIRECTORY */, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                      3 /* share read/write */, 3 /* FILE_OPEN_IF */, 0x4021 /* a directory, sync I/O, for backup */);
    if (st >= 0) NtClose(h);
    return st;
}

/* a new doa4lr.ini in g_modsDir */
static BOOL NewIni(const char *drive)
{
    LONG st;
    g_ini = "doa4lr.ini";
    st = MakeDir(g_modsDir);
    if (st < 0 || !WriteNewIni()) {
        Log("%s:\\DOA4Mods: no doa4lr.ini could be made there (folder: status %08X)", drive, st);
        return FALSE;
    }
    Log("%s:\\DOA4Mods had no doa4lr.ini: a new one was made", drive);
    return TRUE;
}

#ifdef DOA4_XENIA
/* the file's time of change, 0: not there (1: no time) */
static ULONGLONG IniTime(const char *dir, const char *name)
{
    HANDLE h;
    DM_IOSB io;
    DM_NETINFO net;
    ULONGLONG t = 1;
    if (DirOpen(dir, name, GENERIC_READ, 1, &h) < 0) return 0;
    memset(&net, 0, sizeof net);
    if (NtQueryInformationFile(h, &io, &net, sizeof net, 34) >= 0 && net.LastWriteTime.QuadPart > 0) t = net.LastWriteTime.QuadPart;
    NtClose(h);
    return t;
}

static BOOL FindModsDir(void)
{
    static const char *const names[2] = {"doa4lr.ini", "costumes.ini"};
    ULONGLONG own, game;
    int k;
    strcpy(g_modsDir, SAVE_DIR);
    for (k = 0; k < 2; k++) {
        own = IniTime(SAVE_DIR, names[k]), game = IniTime(GAME_DIR, names[k]);
        if (!own && !game) continue;
        g_ini = names[k];
        s_iniGame = game > own;
        Log("mods folders: plugins\\544307D1\\DOA4Mods, then the game folder's DOA4Mods; %s from %s%s", g_ini, s_iniGame ? "the game folder" : "plugins",
            own && game ? " (the newer of two)" : "");
        if (s_iniGame) {
            Log("the game folder is read-only for Xenia: changes are saved to plugins\\544307D1\\DOA4Mods\\%s", g_ini);
            if (MakeDir(SAVE_DIR) < 0) Log("plugins\\544307D1\\DOA4Mods could not be made: nothing can be saved");
            if (own) {   /* the older one with the in-game changes is kept */
                HANDLE h;
                DM_IOSB io;
                LARGE_INTEGER at;
                char *b = (char *)MemAlloc(0x40000);
                at.QuadPart = 0;
                if (b && DirOpen(SAVE_DIR, g_ini, GENERIC_READ, 1, &h) >= 0) {
                    BOOL ok = NtReadFile(h, NULL, NULL, NULL, &io, b, 0x40000, &at) >= 0;
                    NtClose(h);
                    if (ok && io.Information) WriteWhole("doa4lr_old.ini", b, io.Information);
                }
                MemFree(b);
            }
        }
        return TRUE;
    }
    s_iniGame = FALSE;
    return NewIni("plugins");
}
#else
/* picks the first drive whose DOA4Mods folder has a doa4lr.ini (or an older costumes.ini); with none a new
 * one is made in the first DOA4Mods folder there is, else in a new one */
static BOOL FindModsDir(void)
{
    static const char *const names[2] = {"doa4lr.ini", "costumes.ini"};
    int i, k, folder = -1;
    for (i = 0; i < NUM_DRIVES; i++) {
        _snprintf(g_modsDir, sizeof g_modsDir, "%sDOA4Mods\\", DRIVES[i]);
        g_modsDir[sizeof g_modsDir - 1] = 0;
        for (k = 0; k < 2; k++) {
            HANDLE h;
            LONG st = RawOpen(names[k], GENERIC_READ, 1 /* FILE_OPEN */, &h);
            if (st >= 0) {
                NtClose(h);
                g_ini = names[k];
                Log("mods folder: %s:\\DOA4Mods, manifest %s%s", DRIVE_NAMES[i], g_ini,
                    k ? " (old name: rename it to doa4lr.ini)" : "");
                return TRUE;
            }
            if (k == 0)
                Log("%s:\\DOA4Mods\\doa4lr.ini: status %08X%s", DRIVE_NAMES[i], st,
                    st == (LONG)0xC0000034 ? " (no such file)" : st == (LONG)0xC000003A ? " (no such folder)" : "");
            if (st == (LONG)0xC0000034 && folder < 0) folder = i;
        }
    }
    for (i = folder < 0 ? 0 : folder; i < NUM_DRIVES; i++) {
        _snprintf(g_modsDir, sizeof g_modsDir, "%sDOA4Mods\\", DRIVES[i]);
        g_modsDir[sizeof g_modsDir - 1] = 0;
        if (NewIni(DRIVE_NAMES[i])) return TRUE;
    }
    return FALSE;
}
#endif

/* ------------------------------------------------------------------ mod state --- */

typedef struct ModFile {
    char name[64];
    DWORD size;  /* bytes on disk */
} ModFile;

static ModFile *s_files;  /* MAX_MOD_FILES, allocated in MainThread (0.73: keeps the image small) */
static DWORD s_num_files;

/* per character: copies of the game's tables with the new costumes appended */
static WORD (*s_list)[MAX_COSTUMES * 4];  /* NUM_CHARS each, with s_look_idx, s_entry_sec and s_look_flag allocated in MainThread (the image size limit) */
static BYTE s_map[NUM_CHARS][MAX_COSTUME_MAP];
static BYTE s_hair[NUM_CHARS][MAX_COSTUMES];
static BYTE s_list_len[NUM_CHARS], s_map_len[NUM_CHARS], s_costumes[NUM_CHARS];
static BYTE s_retail_costumes[NUM_CHARS];  /* 82C34888 */
/* what the game reads: the tables above, without the disc's hidden costumes while
 * hidden_costumes is off (they are always added, right after the retail ones, so the menu
 * can switch them; ApplyVisible) */
static BYTE v_map[NUM_CHARS][MAX_COSTUME_MAP];
static BYTE v_hair[NUM_CHARS][MAX_COSTUMES];
static BYTE v_map_len[NUM_CHARS], v_costumes[NUM_CHARS];
static BYTE CosCount(DWORD c) { return v_costumes[c]; }
static BYTE s_cosNew[NUM_CHARS];   /* costumes saved during this character select: last until the next one */
#ifdef DOA4_TITLE
#define HAS_NET                    /* the online mode (online.c) */
static BOOL s_netIn;                 /* in a room of DOA ONLINE: the game's own lists are in */
static BOOL s_netAlpha;            /* its host allows Alpha-152 */
static DWORD s_ret_map[NUM_CHARS], s_ret_hair[NUM_CHARS];   /* the game's own lists */
static BYTE s_ret_len[NUM_CHARS];
static void NetFrame(void);
static BOOL NetInput(DWORD user, WORD pressed, WORD *buttons);
static BOOL NetOn(void);
static void NetDraw(void);
static void NetService(void);
static void NetPanel(DWORD player, DWORD chr);
#else
#define s_netIn FALSE
#define s_netAlpha FALSE
#endif
static BOOL s_opt_tabs = TRUE;     /* costume_tabs = 1: the costumes sorted by game on character select */
static BOOL s_opt_intro;           /* skip_intro = 1: no movie when the game starts */
static BOOL s_opt_dirt;            /* dirty_fighters = 1: falls make them dirty (dirt.c) */
static BOOL s_opt_wet;             /* wet_fighters = 1: water makes fighters wet (wet.c) */
static BYTE s_hid_cos[NUM_CHARS], s_hid_map[NUM_CHARS], s_hid_n[NUM_CHARS];  /* first select costume, first map entry, count */
static volatile BOOL s_vis_dirty;
static BYTE s_modded[NUM_CHARS];

/* the one read request (the game has one read slot); served by the plugin thread */
#define REQ_IDLE    0
#define REQ_PENDING 1
#define REQ_DONE    2
#define REQ_FAILED  3   /* a file of the game's archives could not be read: the game reads it itself */
static volatile DWORD s_req_state, s_req_file, s_req_dest, s_req_size;
static volatile BOOL s_req_cancel;

static DWORD RoundSector(DWORD n) { return (n + SECTOR - 1) & ~(DWORD)(SECTOR - 1); }

static BOOL IsMod(DWORD file) { return file >= MOD_FILE_BASE && file - MOD_FILE_BASE < s_num_files; }

/* the costume list ends where the next one starts; g_CharFileTable follows the last */
static DWORD ListLength(DWORD c)
{
    DWORD start = G32(G_CHAR_FILE_TABLE + c * 8 + 4), end = G_CHAR_FILE_TABLE, o;
    for (o = 0; o < NUM_CHARS; o++) {
        DWORD s = G32(G_CHAR_FILE_TABLE + o * 8 + 4);
        if (s > start && s < end) end = s;
    }
    return (end - start) / 8;
}

static void CopyTables(DWORD c)
{
    DWORD i;
    if (s_modded[c]) return;
    s_modded[c] = 1;
    s_list_len[c] = (BYTE)ListLength(c);
    s_map_len[c] = G8(G_MAP_COUNT + c);
#ifdef HAS_NET
    s_ret_map[c] = G32(G_MAP + c * 4), s_ret_hair[c] = G32(G_HAIR_COUNTS + c * 4), s_ret_len[c] = s_map_len[c];
#endif
    s_costumes[c] = s_retail_costumes[c] = G8(G_COSTUME_LIMIT + c);
    for (i = 0; i < (DWORD)s_list_len[c] * 4; i++) s_list[c][i] = G16(G32(G_CHAR_FILE_TABLE + c * 8 + 4) + i * 2);
    for (i = 0; i < s_map_len[c]; i++) s_map[c][i] = G8(G32(G_MAP + c * 4) + i);
    for (i = 0; i < s_costumes[c]; i++) s_hair[c][i] = G8(G32(G_HAIR_COUNTS + c * 4) + i);
}

/* -------------------------------------------------------------------- manifest --- */

/* material = body|extra OBJECT MESH r g b power: the specular of one mesh (material record)
 * of the costume's model (body) or its extra part, set when that costume is loaded */
typedef struct MatLine { BYTE part, mesh; WORD obj; float spec[4]; } MatLine;
typedef struct MatEdit { BYTE chr, idx; WORD pad; MatLine m; } MatEdit;
static MatEdit *s_mat;              /* grows as needed (no fixed count) */
static DWORD s_num_mat, s_cap_mat;
static BOOL s_matSys;
static MatLine *s_cur_mat;          /* the section being read: its material lines */
static DWORD s_cap_cur_mat;

static void MatAdd(DWORD chr, DWORD idx, const MatLine *m)
{
    if (s_num_mat >= s_cap_mat) {
        /* a bigger table; the old one is not freed: the frame code may be reading it */
        DWORD cap = s_cap_mat ? s_cap_mat * 2 : 512;
        MatEdit *n = (MatEdit *)MemAlloc(cap * sizeof *n);
        if (!n) return;
        if (s_num_mat) memcpy(n, s_mat, s_num_mat * sizeof *n);
        s_mat = n;
        s_cap_mat = cap;
        s_matSys = SysAlloc();
    }
    s_mat[s_num_mat].chr = (BYTE)chr;
    s_mat[s_num_mat].idx = (BYTE)idx;
    s_mat[s_num_mat].m = *m;
    s_num_mat++;
}

typedef struct Costume {
    char name[48];
    long char_id;
    char tpr[64], cat[64], extra_tpr[64], extra_cat[64], extra_part[16];
    char model_part[16];  /* model = alp01: the game's own costume files instead of tpr/cat */
    char hair[256];       /* hair = kasAA, kasBA, helAA/helAB, my.tpr/my.cat: one select hair each */
    BOOL alpha_look;      /* alpha_look = 1: drawn with Alpha-152's refraction pass */
    BOOL has_tint, has_refract;
    float tint[3];        /* alpha_tint = r g b: RefractColor (c28) */
    float refract[4];     /* alpha_aura = r g b [strength]: the glow's Color (c30 of the final pass);
                           * alpha_refract (0.4-0.6) is the old name of the same thing */
    char stage[8];        /* a [stage] section: stage = MK2 */
    char picture[8];      /*                    picture = MK */
    BOOL stage_tag;       /*                    tag = 1 */
    long stage_variant;   /*                    variant = N (-1: the stage's own) */
    long hel_event;       /*                    hel_event = 1 | 2 (HEL story events) */
    long story_set, story_step;  /*             story = SET STEP (-1 none) */
    char dat[64];         /*                    dat = sWAL_dat.bin (with tpr = stage_WAL.tpr) */
    char coll[160];       /*                    collision = offset nv nt ne x0 z0 cell nx nz height */
    char coll2[96];       /*                    collision2 = nv2 nt2 ne2 height2 (0.56: second mesh) */
    char move[16][48];    /*                    move = obj radius yamp period_xz period_y phase (0.57) */
    DWORD move_n;
    char fence[30][128];  /*                    fence = bit obj x1 z1 x2 z2 [broken ox oy oz ax az nx nz] (0.57 / 0.88) */
    DWORD fence_n;
    char water[160];         /*                    water = (0.89) */
    char debris[32][48];  /*                    debris = obj ox oy oz (0.88: pieces a broken fence throws) */
    DWORD debris_n;
    DWORD mat_n;          /* material = ... lines (in s_cur_mat) */
} Costume;

/* Alpha-152's look per (char, costume list index). Her shaders output
 * (background * c30.y + c30.z) * c28.rgb, with the background sample shifted by c30.x.
 * s_look_idx[char][costume] = 1 + index into s_look_*, 0 = none. */
#define ALPHA_CHAR 16
#define MAX_LOOKS  1024
static WORD (*s_look_idx)[MAX_COSTUMES];
static DWORD s_num_looks;
static BYTE s_look_colors[MAX_LOOKS];  /* 1: own tint/refract, 0: Alpha's retail values */
static float (*s_look_tint)[4], (*s_look_refract)[4];  /* MAX_LOOKS, on the heap (the image size limit) */
/* read by the CHR_CostumeSetup stub: [(char << 8) + costume] = 1 when a costume of another
 * character is drawn with her pass (Alpha herself is recognised by her char id) */
static BYTE *s_look_flag;
#define LOOK_FLAGS (32 * 256)
/* the section of doa4lr.ini a list entry came from (the color editor copies it):
 * s_entry_sec[char][list index] = 1 + index into s_sec_names, 0 = a game costume */
#define MAX_SECS 2048
static WORD (*s_entry_sec)[MAX_COSTUMES];
static char (*s_sec_names)[48];  /* MAX_SECS, on the heap (the image size limit) */
static DWORD s_num_secs;
static BOOL s_look_other;

static BOOL ParseFloats(const char *val, float *out, int n)
{
    int i;
    char *end;
    for (i = 0; i < n; i++) {
        double v = strtod(val, &end);
        if (end == val) return FALSE;
        out[i] = (float)v;
        val = end;
        while (*val == ' ' || *val == '\t' || *val == ',') val++;
    }
    return *val == 0;
}

static volatile DWORD s_svThread;  /* the thread that reads a costume in while the game runs (sel_view.c) */

static BOOL AddModFile(const char *name, WORD *out)
{
    ModFile *m;
    if (s_svThread && s_svThread == GetCurrentThreadId()) {   /* the viewer: the same file again is no new one */
        DWORD i, size;
        if (!FileSize(name, &size)) return FALSE;
        for (i = 0; i < s_num_files; i++)
            if (s_files[i].size == size && !_stricmp(s_files[i].name, name)) return *out = (WORD)(MOD_FILE_BASE + i), TRUE;
    }
    if (s_num_files >= MAX_MOD_FILES) return Log("more than %d files", MAX_MOD_FILES), FALSE;
    m = &s_files[s_num_files];
    strncpy(m->name, name, sizeof m->name - 1);
    m->name[sizeof m->name - 1] = 0;
    if (!FileSize(name, &m->size)) return FALSE;  /* FileSize logged why */
    *out = (WORD)(MOD_FILE_BASE + s_num_files++);
    return TRUE;
}

static BOOL EndsWithI(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && !_stricmp(s + a - b, suffix);
}

static BOOL Fits(WORD file, DWORD limit)
{
    const ModFile *m;
    if (!IsMod(file)) return TRUE;
    m = &s_files[file - MOD_FILE_BASE];
    if (RoundSector(m->size) <= limit) return TRUE;
    Log("%s is %u bytes, the game's buffer for it holds %u", m->name, m->size, limit);
    return FALSE;
}

/* A body and its extra part share one buffer (CHR_LoadUpdate 823FE150: model 0x1400000, cat
 * 0x400000), the part right after the body at the character's split (82C5E800). The game's
 * split is fixed per character; the plugin moves it per load to fit the part being loaded
 * (Hook_LoadUpdate), so a pair only has to fit the buffer together. */
typedef DWORD (*FileSizeFn)(DWORD file);
static BYTE s_split_char[NUM_CHARS];  /* a costume of this character needs a moved split */

/* the game's own file sizes only once its hooks are in (it is running then); while the
 * manifest is read at start-up a game file counts as size unknown (0.51 asked the game
 * there and the title no longer started) */
static BOOL s_game_sizes_ok;

static DWORD PartSize(WORD file)
{
    if (file == FILE_NONE) return 0;
    if (IsMod(file)) return RoundSector(s_files[file - MOD_FILE_BASE].size);
    if (!s_game_sizes_ok || (s_svThread && s_svThread == GetCurrentThreadId())) return 0;
    return ((FileSizeFn)T(0x824029F0))(file);  /* the game's size (sectors) */
}

/* both parts from the mods folder: they must fit together; with a part of the game the
 * sizes are checked when the costume loads (Hook_LoadUpdate) */
static BOOL PairFits(const char *name, WORD body, WORD part, DWORD total, const char *what)
{
    DWORD a = PartSize(body), b = PartSize(part);
    if (a + b <= total && a <= ((total - b) & ~0xFFFFu)) return TRUE;
    if (total == MODEL_BUFFER && a <= BODY_MAX && b <= PART_MAX) return TRUE;  /* the part gets its own memory */
    Log("[%s] %s: body %u + extra part %u bytes, the game's buffer holds %u for both", name, what, a, b, total);
    return FALSE;
}

static char *Trim(char *s);

/* costume folders whose .tpr and .cat are 16-byte placeholders on the disc (filled with
 * 0x77): DLC and unused slots. Loading one crashes the game, so they are refused. */
static BOOL IsPlaceholderPart(const char *part)
{
    static const char *const empty[] = {
        "boy01", "bra00", "cri02", "cri03", "ein04", "gen04", "hak01", "hak02", "hak09", "hak13",
        "hak14", "hak15", "hak16", "hak17", "hak18", "hak19", "hel04", "hyt04", "jan04", "kas07",
        "kas08", "kas09", "kas99", "kor04", "lei00", "lei03", "lei04", "lei07", "lei08", "lei09",
        "spa07", "tng01", "zac03"};
    DWORD i;
    for (i = 0; i < sizeof empty / sizeof empty[0]; i++)
        if (!_stricmp(part, empty[i])) return TRUE;
    return FALSE;
}

/* one file of the game by its folder name and extension: ("helAB", ".cat") */
static WORD FindGameFile(const char *part, const char *ext)
{
    char want[40];
    DWORD n;
    WORD found = FILE_NONE;
    _snprintf(want, sizeof want, "\\%s\\%s%s", part, part, ext);
    want[sizeof want - 1] = 0;
    for (n = 0; n < NUM_GAME_FILES; n++)
        if (EndsWithI((const char *)G32(G_FILE_NAMES + n * 4), want)) found = (WORD)n;
    return found;
}

/* a file in the mods folder, without logging when it is missing */
static BOOL ModFileExists(const char *name)
{
    HANDLE h;
    if (RawOpen(name, GENERIC_READ, 1 /* FILE_OPEN */, &h) < 0) return FALSE;
    NtClose(h);
    return TRUE;
}

/* a costume part by its game name ("kas07", ext ".tpr"): the mods folder's kas07.tpr or
 * kas07\kas07.tpr first, else the game's file. Empty disc slots need the mods-folder file. */
static BOOL ResolvePart(const char *who, const char *part, const char *ext, WORD *out)
{
    char name[64];
    _snprintf(name, sizeof name, "%s%s", part, ext);
    name[sizeof name - 1] = 0;
    if (ModFileExists(name)) return AddModFile(name, out);
    _snprintf(name, sizeof name, "%s\\%s%s", part, part, ext);
    name[sizeof name - 1] = 0;
    if (ModFileExists(name)) return AddModFile(name, out);
    if (IsPlaceholderPart(part))
        return Log("[%s] %s%s is an empty slot on the disc and not in the mods folder (%s%s or %s\\%s%s)", who, part,
                   ext, part, ext, part, part, ext), FALSE;
    *out = FindGameFile(part, ext);
    if (*out == FILE_NONE) return Log("[%s] the game has no %s%s", who, part, ext), FALSE;
    return TRUE;
}

/* one side of a hair item: a game part name ("kasAA") or a file in the mod folder
 * ("myhair.tpr", recognised by the dot) */
static BOOL ResolveHairFile(const Costume *c, const char *spec, const char *ext, WORD *out)
{
    if (strchr(spec, '.')) return AddModFile(spec, out);
    return ResolvePart(c->name, spec, ext, out);
}

/* "kasBA" | "helAA/helAB" | "myhair.tpr/myhair.cat" -> extra tpr + extra cat */
static BOOL ResolveHairItem(const Costume *c, char *item, WORD out[2])
{
    char *slash = strchr(item, '/');
    if (!slash) {
        if (strchr(item, '.')) return Log("[%s] hair: %s needs tpr/cat (e.g. hair.tpr/hair.cat)", c->name, item), FALSE;
        return ResolveHairFile(c, item, ".tpr", &out[0]) && ResolveHairFile(c, item, ".cat", &out[1]);
    }
    *slash = 0;
    return ResolveHairFile(c, Trim(item), ".tpr", &out[0]) && ResolveHairFile(c, Trim(slash + 1), ".cat", &out[1]);
}

#define MAX_HAIR 16

#pragma optimize("s", on)   /* small: runs once, when the game starts */
static BOOL AddCostume(const Costume *c)
{
    DWORD m;
    DWORD sec = 0;  /* 1 + index into s_sec_names */
    WORD main[2], extra[MAX_HAIR][2];
    DWORD id = (DWORD)c->char_id, save, budget_model, budget_cat, nhair = 0, k, li = 0;
    BOOL look;
    if (c->char_id < 0 || id >= NUM_CHARS) return Log("[%s] needs char = 0-24", c->name), FALSE;
    save = G8(G_CHAR_TO_SAVE + id);
    if (save >= NUM_SAVE_CHARS || G8(G_SAVE_TO_CHAR + save) != id)
        return Log("[%s] char %u has no select-screen slot", c->name, id), FALSE;
    if (c->model_part[0] && (c->tpr[0] || c->cat[0]))
        return Log("[%s] use model or tpr/cat, not both", c->name), FALSE;
    if (!c->model_part[0] && (!c->tpr[0] || !c->cat[0])) return Log("[%s] needs tpr and cat (or model)", c->name), FALSE;
    if ((c->extra_part[0] != 0) + (c->extra_tpr[0] || c->extra_cat[0]) + (c->hair[0] != 0) > 1)
        return Log("[%s] use only one of extra, extra_tpr/extra_cat, hair", c->name), FALSE;
    if ((c->extra_tpr[0] != 0) != (c->extra_cat[0] != 0))
        return Log("[%s] needs both extra_tpr and extra_cat", c->name), FALSE;

    main[0] = main[1] = FILE_NONE;
    if (c->model_part[0]) {
        if (!ResolvePart(c->name, c->model_part, ".tpr", &main[0]) ||
            !ResolvePart(c->name, c->model_part, ".cat", &main[1]))
            return FALSE;
        if (IsMod(main[0]) || IsMod(main[1]))
            Log("[%s] model %s: %s from the mods folder", c->name, c->model_part,
                IsMod(main[0]) && IsMod(main[1]) ? "tpr and cat" : IsMod(main[0]) ? "tpr" : "cat");
    } else if (!AddModFile(c->tpr, &main[0]) || !AddModFile(c->cat, &main[1])) {
        return FALSE;
    }

    /* the extra parts: none, one (extra / extra_tpr+extra_cat) or one per hair variant */
    if (c->hair[0]) {
        char list[sizeof c->hair], *item = list, *comma;
        strcpy(list, c->hair);
        for (;;) {
            comma = strchr(item, ',');
            if (comma) *comma = 0;
            item = Trim(item);
            if (*item) {
                if (nhair >= MAX_HAIR) return Log("[%s] more than %d hair variants", c->name, MAX_HAIR), FALSE;
                if (!ResolveHairItem(c, item, extra[nhair])) return FALSE;
                nhair++;
            }
            if (!comma) break;
            item = comma + 1;
        }
        if (!nhair) return Log("[%s] hair lists nothing", c->name), FALSE;
    } else {
        nhair = 1;
        extra[0][0] = extra[0][1] = FILE_NONE;
        if (c->extra_tpr[0] && (!AddModFile(c->extra_tpr, &extra[0][0]) || !AddModFile(c->extra_cat, &extra[0][1])))
            return FALSE;
        if (c->extra_part[0]) {
            if (!ResolvePart(c->name, c->extra_part, ".tpr", &extra[0][0]) ||
                !ResolvePart(c->name, c->extra_part, ".cat", &extra[0][1]))
                return FALSE;
        }
    }

    /* buffer rules of CHR_LoadUpdate (823FE150) */
    budget_model = G32(G_MAIN_BUDGET + id * 8);
    budget_cat = G32(G_MAIN_BUDGET + id * 8 + 4);
    for (k = 0; k < nhair; k++) {
        if (extra[k][0] == FILE_NONE) {
            if (!Fits(main[0], MODEL_BUFFER) || !Fits(main[1], CAT_BUFFER)) return FALSE;
        } else {
            if (!budget_model || !budget_cat) return Log("[%s] char %u has no extra-part buffers", c->name, id), FALSE;
            if (!PairFits(c->name, main[0], extra[k][0], MODEL_BUFFER, "model") ||
                !PairFits(c->name, main[1], extra[k][1], CAT_BUFFER, "cat"))
                return FALSE;
            /* the game's split is not enough: for this character the split follows the part */
            if (PartSize(main[0]) > budget_model || PartSize(extra[k][0]) > MODEL_BUFFER - budget_model ||
                PartSize(main[1]) > budget_cat || PartSize(extra[k][1]) > CAT_BUFFER - budget_cat) {
                if (!s_split_char[id]) Log("[%s] char %u: the body / extra-part split follows the part being loaded", c->name, id);
                s_split_char[id] = 1;
            }
        }
    }

    CopyTables(id);
    if (s_list_len[id] + nhair > MAX_COSTUMES || s_costumes[id] >= MAX_COSTUMES ||
        s_map_len[id] + nhair > MAX_COSTUME_MAP)
        return Log("[%s] tables of char %u are full", c->name, id), FALSE;

    /* Alpha-152's pass: her own costumes always have it; others with alpha_look / colors */
    look = c->has_tint || c->has_refract || (c->alpha_look && id != ALPHA_CHAR);
    if (look) {
        /* her retail values: body tint as built in 8245C270, aura 82F6A330 (rgb * strength) */
        float tint[3] = {0.9f, 1.0f, 1.0f}, aura[4] = {0.1f, 0.4f, 0.3f, 10.0f};
        if (s_num_looks >= MAX_LOOKS) return Log("[%s] more than %d Alpha-look costumes", c->name, MAX_LOOKS), FALSE;
        li = s_num_looks++;
        if (c->has_tint) memcpy(tint, c->tint, sizeof tint);
        if (c->has_refract) memcpy(aura, c->refract, sizeof aura);
        s_look_colors[li] = (BYTE)(c->has_tint || c->has_refract);
        memcpy(s_look_tint[li], tint, sizeof tint);
        s_look_tint[li][3] = 1.0f;
        memcpy(s_look_refract[li], aura, sizeof aura);
        Log("[%s] Alpha-152 look: body tint %.3f %.3f %.3f, aura %.3f %.3f %.3f x %.1f", c->name, tint[0], tint[1],
            tint[2], aura[0], aura[1], aura[2], aura[3]);
    }
    if (s_num_secs < MAX_SECS) {
        strncpy(s_sec_names[s_num_secs], c->name, sizeof s_sec_names[0] - 1);
        sec = ++s_num_secs;
    }
    s_hair[id][s_costumes[id]] = (BYTE)nhair;
    for (k = 0; k < nhair; k++) {
        DWORD idx = s_list_len[id];
        WORD *e = &s_list[id][idx * 4];
        e[0] = main[0];
        e[1] = main[1];
        e[2] = extra[k][0];
        e[3] = extra[k][1];
        s_map[id][s_map_len[id]++] = (BYTE)idx;
        Log("[%s] char %u: list index %u, select costume %u hair %u, files %04X %04X %04X %04X", c->name, id, idx,
            s_costumes[id], k, e[0], e[1], e[2], e[3]);
        if (sec) s_entry_sec[id][idx] = (WORD)sec;
        for (m = 0; m < c->mat_n; m++) MatAdd(id, idx, &s_cur_mat[m]);
        if (look) {
            s_look_idx[id][idx] = (WORD)(li + 1);
            if (id != ALPHA_CHAR) {
                s_look_flag[(id << 8) + idx] = 1;
                s_look_other = TRUE;
            }
        }
        s_list_len[id]++;
    }
    if (c->mat_n) Log("[%s] %u material line(s)", c->name, c->mat_n);
    s_costumes[id]++;
    return TRUE;
}
#pragma optimize("", on)

/* Costumes on the disc that the select screen never offers (list entries missing from
 * the costume map; 16-byte placeholder files left out). hidden_costumes = 1 adds them
 * after each character's retail costumes, before the manifest's. */
typedef struct HiddenCostume { BYTE char_id, list_index; const char *what; } HiddenCostume;
static const HiddenCostume HIDDEN_COSTUMES[] = {
    {7, 3, "Helena hel03 (opera dress)"},
    {10, 3, "Kokoro hak03 (kimono)"},
    {10, 8, "Kokoro hak08 (kimono)"},
    {10, 12, "Kokoro hak12"},
    {20, 5, "Christie cri05 (cutscene)"},
};

static void AddHiddenCostumes(void)
{
    DWORD i;
    for (i = 0; i < sizeof HIDDEN_COSTUMES / sizeof HIDDEN_COSTUMES[0]; i++) {
        const HiddenCostume *h = &HIDDEN_COSTUMES[i];
        DWORD id = h->char_id;
        CopyTables(id);
        if (h->list_index >= s_list_len[id] || s_costumes[id] >= MAX_COSTUMES || s_map_len[id] >= MAX_COSTUME_MAP)
            continue;
        if (!s_hid_n[id]) s_hid_cos[id] = s_costumes[id], s_hid_map[id] = s_map_len[id];
        s_hid_n[id]++;
        s_hair[id][s_costumes[id]] = 1;
        s_map[id][s_map_len[id]++] = h->list_index;
        Log("hidden costume: %s -> select costume %u", h->what, s_costumes[id]);
        s_costumes[id]++;
    }
}

static char *Trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t' || *s == '\r') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

typedef void (*VoidFn)(void);

/* --- stages ---------------------------------------------------------------------------
 * The stage-select list (82C32AF8) is 17 entries of 16 bytes:
 *   +0 stage id, +1 shown in tag/team (1), +2 ?, +3 0, +4 {u16 bank, u16 picture} x 2,
 *   +0xC u32 state, written when the select screen opens (3 = selectable).
 * 82537458 points 8310B728 at it with count 0x11 and, in tag/team modes, hides every
 * entry whose +1 is 0 (only HEL, PRO, RAY have it). RANDOM (825382A8) picks from the same
 * static list with a hard-coded 17. The plugin copies the list, appends the manifest's
 * [stage] entries and points both functions at the copy. */
#define G_STAGE_LIST      T(0x82C32AF8)
#define RETAIL_STAGES     17
#define MAX_STAGES        48
#define G_STAGE_FILES     T(0x82C5D6A8)  /* stage id -> {u16 tpr, u16 dat} file numbers */
#define G_STAGE_VARIANT   T(0x82FCC8E7)
#define G_STAGE_CUR_SLOT  T(0x82FCC967)
#define G_STAGE_IN_SLOT   T(0x83035CC4)

static BYTE s_stage_list[MAX_STAGES * 16];
static BYTE s_stage_variant[MAX_STAGES];  /* 0xFF: the stage's own variant */
static BYTE s_stage_event[MAX_STAGES];    /* HEL story event 1 / 2, 0 = none */
static BYTE s_stage_story[MAX_STAGES][2]; /* {story set, ladder step}, 0xFF = none */
static BOOL s_any_story;
/* copies of the story state read by HEL's / TC's code (see PatchStoryReads) */
/* 64 bytes, 64-aligned: a lis's high half fits every byte of its target */
typedef struct StoryShadow { BYTE mode[16], set[16], ladder[16], pad[16]; } StoryShadow;
static __declspec(align(64)) StoryShadow s_story[2];  /* 0 = HEL, 1 = TC */
static BOOL s_story_on;
static BOOL s_any_event;
static BOOL s_any_variant;
static volatile DWORD s_pending_stage = 0xFF, s_pending_variant;  /* the variant entry picked */
static DWORD s_preview_key = 0xFFFFFFFF;  /* version of the stage in the select preview */
static void ClearPending(void);
static void UpdateStoryShadows(void);
static volatile DWORD s_pending_event;                            /* its HEL event, 0 = none */
static volatile DWORD s_pending_story_set = 0xFF, s_pending_story_step;  /* its story state */
static DWORD s_num_stages;
static BOOL s_opt_tag_stages;  /* tag_all_stages = 1 */
/* [bgm] of doa4lr.ini: each character's fight music (the music menu sets it live). The game
 * plays the theme table 821E4388 (u32 per char id: 0x80000000 | the song's place in the
 * bank's cue names sorted by name); a song is kept by its cue name. */
#define BGM_CHARS  25
#define BGM_EXTRA  5                         /* main_menu, demo, training, gallery, mods (after the characters) */
#define BGM_SLOTS  (BGM_CHARS + BGM_EXTRA)
#define BGM_ALL    (BGM_SLOTS + BGM_CHARS)   /* then the characters again: their remixes, which only play in The Crash Club */
#define MAX_SONGS  512
static const char *const BGM_KEY[BGM_ALL] = {
    "zack", "tina", "jannlee", "ein", "hayabusa", "kasumi", "genfu", "helena", "leon", "bass", "kokoro", "hayate",
    "leifang", "ayane", "eliot", "lamariposa", "alpha152", "tengu", "spartan458", "bradwong", "christie", "hitomi",
    "npc", "kasumi_alpha", "bayman", "main_menu", "demo", "training", "gallery", "mods",
    "zack_remix", "tina_remix", "jannlee_remix", "ein_remix", "hayabusa_remix", "kasumi_remix", "genfu_remix", "helena_remix",
    "leon_remix", "bass_remix", "kokoro_remix", "hayate_remix", "leifang_remix", "ayane_remix", "eliot_remix", "lamariposa_remix",
    "alpha152_remix", "tengu_remix", "spartan458_remix", "bradwong_remix", "christie_remix", "hitomi_remix", "npc_remix",
    "kasumi_alpha_remix", "bayman_remix"};
/* songs the game names in its code (ori rX, rX, <id>), the extra slots' sites: bgm_select 0x1F at the 7
 * places that start the menus' music, bgm_eat 0x0A where the opening demo picks its song (8244F918),
 * bgm_sparring 0x22 in training's music setter 823F6F00 (its Spartan stage plays bgm_spa, kept) */
static const DWORD BGM_SITE[] = {0x824A51CC, 0x824A52E4, 0x824A5A58, 0x824AE5FC, 0x8251D4B0, 0x8253B2D8, 0x8253DB50,
                                 0x8244F9D8, 0x823F7068};
static const BYTE BGM_SITE_SLOT[] = {0, 0, 0, 0, 0, 0, 0, 1, 2};
static const DWORD BGM_SITE_WORD[] = {0x6063001F, 0x6063001F, 0x6063001F, 0x6063001F, 0x6063001F, 0x6063001F, 0x6063001F,
                                      0x6063000A, 0x616B0022};
static const BYTE BGM_EXTRA_ID[BGM_EXTRA] = {0x1F, 0x0A, 0x22, 0x25, 0x20};
static BYTE s_bgmSiteOk[sizeof BGM_SITE / 4];
/* 0.85: the opening demos are scripts (pointer table 82C9F6C0): command 04150C77 + bgm id, the only three
 * in the game, all bgm_eat (0.84 patched only 8244F9D8, the log showed the demo still playing 8000000A) */
static const DWORD BGM_DEMO_ID[] = {0x82C9F0A4, 0x82C9F14C, 0x82C9F1F4};
static BYTE s_bgmDemoOk[sizeof BGM_DEMO_ID / 4];
static const char *const GAME_SONGS[61] = {
    "bgm_alp","bgm_amazing","bgm_aya","bgm_bas","bgm_bas_doa2","bgm_bas_doa3","bgm_bay","bgm_boy","bgm_bra","bgm_cri",
    "bgm_eat","bgm_ein","bgm_ein_doa2","bgm_gen","bgm_hak","bgm_hel","bgm_hel_doa2","bgm_hel_doa3","bgm_heli","bgm_hyt",
    "bgm_jan","bgm_kas","bgm_kor","bgm_lei","bgm_leo","bgm_lis","bgm_market","bgm_ringin","bgm_ryu","bgm_ryu_doa2",
    "bgm_ryu_doa3","bgm_select","bgm_shop","bgm_spa","bgm_sparring","bgm_tin","bgm_tng","bgm_ups","bgm_zac","rmx_alp",
    "rmx_aya","rmx_bas","rmx_bay","rmx_boy","rmx_bra","rmx_cri","rmx_ein","rmx_gen","rmx_hak","rmx_hel","rmx_hyt",
    "rmx_jan","rmx_kas","rmx_kor","rmx_lei","rmx_leo","rmx_lis","rmx_ryu","rmx_tin","rmx_tng","rmx_zac"};
/* the songs' real names (DOA4 Original Sound Trax titles, Dead or Alive Wiki, 2026-12-08), in
 * GAME_SONGS order; cues whose title wasn't found keep a plain description. [song_names] in
 * doa4lr.ini (cue = title) renames any song, new ones too. */
static const char *const GAME_TITLES[61] = {
    "Alpha-152", "Amazing", "Shade", "Steel Horse Rider", "YES or YES (DOA2)", "Bass (DOA3)",
    "Russian Roulette", "Successor", "Drunk Wolf", "Serpent Dance", "Eat", "Vigaku", "Vigaku (DOA2)",
    "Mentor", "Moonlit Lady", "Solitary Desperation", "Blazed Up Melpomene (DOA2)", "Helena (DOA3)",
    "Heliport", "The Wind Is Howling", "Fang", "Purity", "Turn On The Lights", "Flowerbed", "Sorrow",
    "Tribal Beats", "Market", "Ring In", "Hunter's Moon", "The Shooted (DOA2)", "Hayabusa (DOA3)",
    "Zero Hour", "Zack's Shop", "Spartan-458", "Evolution", "I Feel For You", "Jintsuriki", "User Profiles",
    "Zany Zapper", "Alpha-152 Remix", "Ayane Remix", "Bass Remix", "Bayman Remix", "Eliot Remix",
    "Brad Wong Remix", "Christie Remix", "Ein Remix", "Gen Fu Remix", "Kokoro Remix", "Helena Remix",
    "Hayate Remix", "Jann Lee Remix", "Kasumi Remix", "Hitomi Remix", "Lei Fang Remix", "Leon Remix",
    "La Mariposa Remix", "Hayabusa Remix", "Tina Remix", "Tengu Remix", "Zack Remix"};
#define MAX_SONG_NAMES 128
static char (*s_songNameCue)[48], (*s_songNameVal)[48];   /* MAX_SONG_NAMES each, made with the first one */
static DWORD s_numSongNames;
static BYTE s_bgmSet[BGM_ALL];           /* doa4lr.ini has a line for it */
static char s_bgmCue[BGM_ALL][48];       /* from [bgm]: the cue name, "" = the game's own */
static char s_songs[MAX_SONGS][48];      /* the game's 61 (index = id), then the bank's new cues */
static WORD s_songCue[MAX_SONGS];         /* new songs: their cue index in the mods xsb */
static DWORD s_numSongs;
static int s_bgmPick[BGM_ALL];            /* index into s_songs, -1 the game's own */
static DWORD s_bgmOrig[BGM_ALL];
static BOOL s_bgmOrigOk;

static void BgmIniKey(const char *key, const char *val)
{
    DWORD c;
    for (c = 0; c < BGM_ALL; c++)
        if (!_stricmp(key, BGM_KEY[c])) {
            s_bgmSet[c] = TRUE;
            _snprintf(s_bgmCue[c], sizeof s_bgmCue[c], "%s", _stricmp(val, "default") ? val : "");
            s_bgmCue[c][sizeof s_bgmCue[c] - 1] = 0;
            return;
        }
}

/* 82542038 plays an id only if the sound list [8310B89C] (set to 821881B0 at audio init: 0x18-byte
 * entries {id, 8 = bgm, bank 1, cue index, 1, 1}, -1 ends it, bgm ids 80000000..8000003C) has it.
 * New songs get ids 8000003D.. in a copy of that list with their entries added. */
static DWORD *s_idList;
static volatile LONG s_idBusy;
static BOOL s_idListSys;
static void EnsureBgmIds(void)
{
    DWORD *head = (DWORD *)T(0x8310B89C), orig = T(0x821881B0), n, k, extra, *list;
    if (s_numSongs <= 61 || !MmIsAddressValid(head)) return;
    if (s_idList) {
        if (*head == orig) *head = (DWORD)s_idList;
        return;
    }
    if (*head != orig) return;  /* not set up by the game yet: the next call tries again */
    if (InterlockedCompareExchange(&s_idBusy, 1, 0)) return;
    for (n = 0; n < 20000 && G32(orig + n * 24) != 0xFFFFFFFFu; n++) {}
    extra = s_numSongs - 61;
    if (n >= 20000 || (list = (DWORD *)MemAlloc((n + extra + 1) * 24)) == NULL) {
        s_idBusy = 0;
        return;
    }
    memcpy(list, (const void *)orig, n * 24);
    for (k = 0; k < extra; k++) {
        DWORD *e = list + (n + k) * 6;
        e[0] = 0x80000000u | (61 + k); e[1] = 8; e[2] = 1; e[3] = s_songCue[61 + k]; e[4] = 1; e[5] = 1;
    }
    list[(n + extra) * 6] = 0xFFFFFFFFu;
    s_idListSys = SysAlloc();
    s_idList = list;
    *head = (DWORD)list;
    Log("music: %u new song ids added to the sound list (%u entries)", extra, n);
}

static void SongNameIniKey(const char *key, const char *val)
{
    if (s_numSongNames >= MAX_SONG_NAMES || !*key || !*val) return;
    if (!s_songNameCue) {
        if ((s_songNameCue = (char (*)[48])MemAlloc(MAX_SONG_NAMES * 96)) == NULL) return;
        s_songNameVal = s_songNameCue + MAX_SONG_NAMES;
    }
    _snprintf(s_songNameCue[s_numSongNames], 48, "%s", key);
    _snprintf(s_songNameVal[s_numSongNames], 48, "%s", val);
    s_songNameCue[s_numSongNames][47] = s_songNameVal[s_numSongNames][47] = 0;
    s_numSongNames++;
}

/* a song's name as shown: [song_names], else its real title, else the cue without zz_ */
static const char *SongTitle(DWORD i)
{
    DWORD k;
    if (i >= s_numSongs) return "?";
    for (k = 0; k < s_numSongNames; k++)
        if (!_stricmp(s_songNameCue[k], s_songs[i])) return s_songNameVal[k];
    if (i < 61) return GAME_TITLES[i];
    return !strncmp(s_songs[i], "zz_", 3) ? s_songs[i] + 3 : s_songs[i];
}

/* a song named "-" is left out of the music page */
static BOOL SongHidden(DWORD i)
{
    const char *t = SongTitle(i);
    return t[0] == '-' && !t[1];
}

/* bgm_names.ini next to the bank (written by tools/doa4_music_gui.py): cue = name lines, "-" hides
 * the song. [song_names] in doa4lr.ini wins over it. */
static void LoadBankNames(void)
{
    DWORD size, k;
    char *buf, *line, *next;
    if (!FileSize("bgm_names.ini", &size) || !size || size > 0x40000 || (buf = (char *)MemAlloc(size + 1)) == NULL) return;
    if (ReadWhole("bgm_names.ini", buf, size) != size) {
        MemFree(buf);
        return;
    }
    buf[size] = 0;
    for (line = buf; line && *line; line = next) {
        char *eq, *key, *val, *e;
        next = strchr(line, 10);
        if (next) *next++ = 0;
        eq = strchr(line, '=');
        if (!eq || *line == ';' || *line == '#' || *line == '[') continue;
        *eq = 0;
        for (key = line; *key == ' ' || *key == 9; key++) {}
        for (e = eq; e > key && (e[-1] == ' ' || e[-1] == 9); e--) *(e - 1) = 0;
        for (val = eq + 1; *val == ' ' || *val == 9; val++) {}
        for (e = val + strlen(val); e > val && (e[-1] == ' ' || e[-1] == 9 || e[-1] == 13); e--) *(e - 1) = 0;
        for (k = 0; k < s_numSongNames && _stricmp(s_songNameCue[k], key); k++) {}
        if (k == s_numSongNames) SongNameIniKey(key, val);
    }
    MemFree(buf);
}

static void WriteCode(DWORD addr, DWORD value);
/* the theme table as s_bgmPick says (any thread: plain u32 writes) */
static void ApplyBgm(void)
{
    DWORD c, t = T(0x821E4388);
    EnsureBgmIds();
    if (!s_bgmOrigOk) {
        for (c = 0; c < BGM_CHARS; c++) s_bgmOrig[c] = G32(t + c * 4), s_bgmOrig[BGM_SLOTS + c] = G32(t + 0x68 + c * 4);
        for (c = 0; c < BGM_EXTRA; c++) s_bgmOrig[BGM_CHARS + c] = 0x80000000u | BGM_EXTRA_ID[c];
        for (c = 0; c < sizeof BGM_SITE / 4; c++)
            if ((s_bgmSiteOk[c] = (BYTE)CodeIs(BGM_SITE[c], BGM_SITE_WORD[c])) == 0)
                Log("music: %08X is not the expected code, %s keeps the game's song", BGM_SITE[c], BGM_KEY[BGM_CHARS + BGM_SITE_SLOT[c]]);
        for (c = 0; c < sizeof BGM_DEMO_ID / 4; c++)
            if ((s_bgmDemoOk[c] = (BYTE)(G32(T(BGM_DEMO_ID[c]) - 4) == 0x04150C77 && G32(T(BGM_DEMO_ID[c])) == 0x8000000Au)) == 0)
                Log("music: demo script %08X is not as expected, it keeps the game's song", BGM_DEMO_ID[c]);
        s_bgmOrigOk = TRUE;
    }
    for (c = 0; c < BGM_CHARS; c++) {
        int r = s_bgmPick[BGM_SLOTS + c];
        G32(t + c * 4) = s_bgmPick[c] >= 0 ? 0x80000000u | (DWORD)s_bgmPick[c] : s_bgmOrig[c];
        G32(t + 0x68 + c * 4) = r >= 0 ? 0x80000000u | (DWORD)r : s_bgmOrig[BGM_SLOTS + c];   /* the game reads these on stage 0x24 */
    }
    for (c = 0; c < sizeof BGM_SITE / 4; c++)
        if (s_bgmSiteOk[c]) {
            int pick = s_bgmPick[BGM_CHARS + BGM_SITE_SLOT[c]];
            DWORD w = (BGM_SITE_WORD[c] & 0xFFFF0000u) | (pick >= 0 ? (DWORD)pick : BGM_SITE_WORD[c] & 0xFFFF);
            if (G32(T(BGM_SITE[c])) != w) WriteCode(T(BGM_SITE[c]), w);
        }
    for (c = 0; c < sizeof BGM_DEMO_ID / 4; c++)
        if (s_bgmDemoOk[c]) G32(T(BGM_DEMO_ID[c])) = s_bgmPick[BGM_CHARS + 1] >= 0 ? 0x80000000u | (DWORD)s_bgmPick[BGM_CHARS + 1] : 0x8000000Au;
}

/* versus_music: what the modes other than story / time attack play. They ask 823E7C20
 * (no arguments, returns the bgm id): a playlist of 17 character ids (82C650E0), its place
 * in 8302F08F (moved on after each fight elsewhere), entries whose character is locked
 * (save byte +0x3FD9 + 82C59FF8[char]) skipped; the id is that character's theme (821E4388),
 * its remix (+0x68) on stage 0x24. The plugin replaces the function with the same code plus
 * the other choices. */
enum { VM_PLAYLIST, VM_P1, VM_P2, VM_RANDOM, VM_COUNT };
static const char *const VM_NAME[VM_COUNT] = {"playlist", "p1", "p2", "random"};
static DWORD s_opt_vmusic;

static DWORD ThemeOf(DWORD chr)
{
    DWORD slot = G8(T(0x82FCC967)), stage = G8(T(0x83035CC4) + slot);
    return G32(T(0x821E4388) + (stage == 0x24 ? 0x68 : 0) + (chr & 0xFF) * 4);
}

static DWORD NextBgm(void)
{
    volatile BYTE *pos = (volatile BYTE *)T(0x8302F08F);
    DWORD save = G32(T(0x83035CC8)), i, chr, guard;
    EnsureBgmIds();
    if (s_opt_vmusic == VM_P1 || s_opt_vmusic == VM_P2) {
        chr = G8(T(0x83033B00) + (s_opt_vmusic == VM_P2 ? 0x9C : 0) + 0x41);
        if (chr < 25) return ThemeOf(chr);
    }
    if (s_opt_vmusic == VM_RANDOM && s_numSongs) return 0x80000000u | (DWORD)(rand() % s_numSongs);
    if (*pos >= 17) *pos = 0;
    i = *pos;
    for (guard = 0; guard < 18; guard++) {
        DWORD x;
        chr = G8(T(0x82C650E0) + i);
        x = G8(T(0x82C59FF8) + chr);
        if (x < 0x17 && save && G8(save + x + 0x3FD9)) break;
        i = (i + 1) & 0xFF;
        if (i >= 17) i = 0;
        *pos = (BYTE)i;
    }
    return ThemeOf(chr);
}

/* the song list: the game's 61 cues (index = bgm id), then the cues of the mods folder's
 * bgm_stream.xsb that the game doesn't have (ids 8000003D.., see EnsureBgmIds) */
static void LoadSongs(BOOL from_mods)
{
    DWORD c, i, j, size, n;
    char *buf = NULL;
    for (i = 0; i < 61; i++) strcpy(s_songs[i], GAME_SONGS[i]);
    s_numSongs = 61;
    if (from_mods && FileSize("bgm_stream.xsb", &size) && size > 0x50 && (buf = (char *)MemAlloc(size + 1)) != NULL &&
        ReadWhole("bgm_stream.xsb", buf, size) == size) {
        const BYTE *d = (const BYTE *)buf;
        DWORD no = d[0x3A] << 24 | d[0x3B] << 16 | d[0x3C] << 8 | d[0x3D];
        n = d[0x09] << 8 | d[0x0A];
        buf[size] = 0;
        for (i = 0; i < n && s_numSongs < MAX_SONGS && no + i * 6 + 4 <= size; i++) {
            DWORD o = d[no + i * 6] << 24 | d[no + i * 6 + 1] << 16 | d[no + i * 6 + 2] << 8 | d[no + i * 6 + 3];
            if (o >= size) continue;
            for (j = 0; j < 61 && strcmp(buf + o, GAME_SONGS[j]); j++) {}
            if (j < 61) continue;
            _snprintf(s_songs[s_numSongs], sizeof s_songs[0], "%s", buf + o);
            s_songs[s_numSongs][sizeof s_songs[0] - 1] = 0;
            s_songCue[s_numSongs++] = (WORD)i;
        }
    }
    MemFree(buf);
    if (from_mods) LoadBankNames();
    for (c = 0; c < BGM_ALL; c++) {
        s_bgmPick[c] = -1;
        if (!s_bgmCue[c][0]) continue;
        for (i = 0; i < s_numSongs && strcmp(s_songs[i], s_bgmCue[c]); i++) {}
        if (i < s_numSongs) s_bgmPick[c] = (int)i;
        else Log("[bgm] %s = %s: no such song in the bank, the game's own plays", BGM_KEY[c], s_bgmCue[c]);
    }
    Log("music: %u songs%s", s_numSongs, from_mods ? " (the mods folder's bank)" : "");
}

static DWORD s_opt_cos_rows = 10;  /* costume_rows = N: costume rows a select panel shows */
static DWORD s_cos_first[4];       /* per player: the first costume row shown */
static BOOL s_opt_debris;      /* keep_debris = 1 */

/* stage ids with real files (the others are 16-byte placeholders) */
static const BYTE REAL_STAGES[] = {
    0x0A, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x1A,
    0x1C, 0x1D, 0x1E, 0x1F, 0x23, 0x24, 0x25, 0x26, 0x28, 0x29,
};

/* --- stages with their own files (tpr = / dat = in a stage entry) ------------------
 * The game reads a stage's files by the numbers in G_STAGE_FILES (stage id -> {tpr, dat});
 * mods-folder files get numbers of their own (AddModFile) that the read hooks serve. An
 * entry's numbers are put in the table when it is previewed or picked, the disc's back
 * for the other entries and when stage select is left. The free stage ids (16-byte
 * placeholders on the disc, a leftover stage class each) take an entry only with files.
 * Each stage's load books its own files' shipped sizes (lis/ori pairs, STAGE_SIZE_SITES)
 * and puts its run-time data right behind them: a bigger file gets its size booked. */
#define NUM_STAGE_IDS 0x2A
#define STAGE_NO_COLL 0x8255AB40  /* POL / AQU collision start: none, endless flat floor */
static WORD s_stage_files[MAX_STAGES][2];   /* FILE_NONE: the disc's */
static WORD s_disc_files[NUM_STAGE_IDS][2];
static char s_stage_code[MAX_STAGES][8];
static BOOL s_any_files;

/* the free stage ids: their class's vtable (+0x3C collision start; WAL / WL2 have the stub) */
static const struct { BYTE id; DWORD vtable; } FREE_STAGES[] = {
    {0x01, 0x8229DE60},  /* MDL */
    {0x02, 0x8229CF88},  /* GL1 */
    {0x03, 0x822A1028},  /* WAL */
    {0x04, 0x822A1190},  /* WL2 */
    /* LOB (08): its class could not be matched on the other builds - not offered */
    {0x0B, 0x822A03C0},  /* ST */
    {0x12, 0x8229EF50},  /* MT */
    {0x19, 0x822A0230},  /* SNW */
};

/* {code, 0 tpr / 1 dat, lis, ori, shipped size + 0x10} - the stage load's file booking */
static const struct { const char *code; BYTE dat; DWORD lis, ori, size; } STAGE_SIZE_SITES[] = {
    {"AQU", 0, 0x82580260, 0x82580264, 0x1168810},
    {"BAB", 0, 0x82581740, 0x82581744, 0x19FB810},
    {"BAB", 1, 0x82581760, 0x8258176C, 0x1A810},
    {"BO", 0, 0x82587220, 0x82587224, 0x21E6810},
    {"BO", 1, 0x82587240, 0x8258724C, 0x40E20},
    {"BRI", 0, 0x825AA660, 0x825AA664, 0x2952810},
    {"BRI", 1, 0x825AA680, 0x825AA68C, 0x50B50},
    {"CP", 0, 0x825B7EA0, 0x825B7EA4, 0x245C810},
    {"CP", 1, 0x825B7EC0, 0x825B7ECC, 0x195B80},
    {"DAN", 0, 0x825D3664, 0x825D3668, 0x2274810},
    {"DAN", 1, 0x825D3684, 0x825D3690, 0x6A060},
    {"DS", 0, 0x825E9DF4, 0x825E9E00, 0x2A3B810},
    {"DS", 1, 0x825E9E18, 0x825E9E24, 0x34F600},
    {"HEL", 0, 0x825FD050, 0x825FD054, 0x2726810},
    {"HEL", 1, 0x825FD070, 0x825FD07C, 0x1DF570},
    {"KYN", 0, 0x82624354, 0x82624360, 0x1F8A810},
    {"KYN", 1, 0x82624378, 0x82624384, 0x27BF0},
    {"KYO", 0, 0x82635F3C, 0x82635F48, 0x21AD810},
    {"KYO", 1, 0x82635F60, 0x82635F6C, 0x27BF0},
    {"MK", 0, 0x82645108, 0x8264510C, 0x2408010},
    {"MK", 1, 0x82645128, 0x82645134, 0x373940},
    {"MK2", 0, 0x826591F8, 0x826591FC, 0x2A0F010},
    {"MK2", 1, 0x82659218, 0x82659224, 0x9A890},
    {"NY", 0, 0x826651E8, 0x826651EC, 0x232F810},
    {"NY", 1, 0x82665208, 0x82665214, 0x16550},
    {"NY2", 0, 0x82674178, 0x8267417C, 0x1FBB810},
    {"NY2", 1, 0x82674198, 0x826741A4, 0x55000},
    {"PRO", 0, 0x8267CB90, 0x8267CB98, 0x2000010},
    {"PRO", 1, 0x8267CBC4, 0x8267CBD0, 0x1DD040},
    {"RAY", 0, 0x82697F90, 0x82697F98, 0x255C810},
    {"RAY", 1, 0x82697FC4, 0x82697FD0, 0x57200},
    {"RN", 0, 0x826AC370, 0x826AC374, 0x22EF810},
    {"RN", 1, 0x826AC390, 0x826AC39C, 0x1A720},
    {"SAF", 0, 0x826B50C4, 0x826B50D0, 0x13F6810},
    {"SAF", 1, 0x826B50E8, 0x826B50F4, 0x266390},
    {"TC", 0, 0x826CF0D0, 0x826CF0D4, 0x24DB810},
    {"TC", 1, 0x826CF0F0, 0x826CF0FC, 0x23E40},
    {"TCR", 0, 0x826E9BC8, 0x826E9BCC, 0x2489810},
    {"TCR", 1, 0x826E9BE8, 0x826E9BF4, 0x46530},
    {"TS", 0, 0x826F35B8, 0x826F35BC, 0x227B810},
    {"TS", 1, 0x826F35D8, 0x826F35E4, 0x217CF0},
    {"TS2", 0, 0x826F9B98, 0x826F9B9C, 0x10F5810},
    {"TS2", 1, 0x826F9BB8, 0x826F9BC4, 0x1DE8F0},
};

/* "MK2" -> stage id from the stage's file name (D:\dat\stage\stage_MK2\...), -1 if none;
 * any_id: the free ids too (their names are on the disc, their files are placeholders) */
static long StageIdOf(const char *code, BOOL any_id)
{
    char want[24];
    DWORD i, n_ids = any_id ? NUM_STAGE_IDS : sizeof REAL_STAGES;
    _snprintf(want, sizeof want, "\\stage_%s\\", code);
    want[sizeof want - 1] = 0;
    for (i = 0; i < n_ids; i++) {
        DWORD id = any_id ? i : REAL_STAGES[i];
        WORD file = G16(G_STAGE_FILES + id * 4);
        const char *path, *p;
        size_t n = strlen(want);
        if (file >= NUM_GAME_FILES) continue;
        path = (const char *)G32(G_FILE_NAMES + file * 4);
        for (p = path; *p; p++)
            if (!_strnicmp(p, want, n)) return (long)id;
    }
    return -1;
}

static long StageId(const char *code) { return StageIdOf(code, FALSE); }

static BOOL IsFreeStage(DWORD id)
{
    DWORD i;
    for (i = 0; i < sizeof FREE_STAGES / sizeof FREE_STAGES[0]; i++)
        if (FREE_STAGES[i].id == id) return TRUE;
    return FALSE;
}

static void WriteCode(DWORD addr, DWORD value);

/* --- 0.60: a real stage's collision counts (count = lines) -----------------------------
 * A shipped stage's collision start loads each part's vertex / triangle / wall counts with
 * li (the Blender plugin's COLL_COUNT_SITES). Collision made bigger than the shipped one
 * needs those raised: count = <Rev 1 address> <count> in the entry. Only the sites below
 * are taken, each checked to be li rX, <shipped count>; raised when the entry is previewed
 * or picked, back when another entry is or stage select is left. */
static const struct { DWORD addr; WORD orig; } COLL_COUNT_SITES[] = {
    /* BAB */
    {0x82581230, 2},    {0x82581234, 4},    {0x82581308, 40},
    /* BO */
    {0x82587080, 848},    {0x82587084, 973},    {0x82587158, 119},
    /* BRI */
    {0x825AA1E0, 73},    {0x825AA1E4, 49},    {0x825AA2C0, 51},    {0x825AA398, 230},
    {0x825AA39C, 119},    {0x825AA478, 99},    {0x825AA554, 194},    {0x825AA558, 101},
    {0x825AA624, 64},
    /* CP */
    {0x825C9630, 228},    {0x825C9634, 123},    {0x825C9710, 190},
    /* DS */
    {0x825D9690, 526},    {0x825D9694, 330},    {0x825D9770, 201},    {0x825D9848, 526},
    {0x825D984C, 330},    {0x825D9928, 203},    {0x825D9A04, 204},    {0x825D9A08, 122},
    {0x825D9AD4, 132},    {0x825D9B24, 129},    {0x825D9B28, 81},    {0x825D9BF4, 85},
    {0x825D9C44, 204},    {0x825D9C48, 122},    {0x825D9D14, 132},
    /* HEL */
    {0x825ED6E8, 396},    {0x825ED6EC, 488},    {0x825ED7C4, 40},    {0x825ED898, 102},
    {0x825ED89C, 64},    {0x825ED974, 40},
    /* KYN */
    {0x82612B88, 364},    {0x82612B8C, 290},    {0x82612C68, 339},    {0x82612D40, 2},
    {0x82612D44, 4},    {0x82612E20, 54},
    /* MK2 */
    {0x82659440, 309},    {0x82659444, 182},    {0x82659524, 150},    {0x826595F8, 2},
    {0x826595FC, 4},
    /* MK */
    {0x82646924, 449},    {0x82646928, 281},    {0x82646A04, 406},    {0x82646A20, 72},
    {0x82646A30, 55},    {0x82646ABC, 40},    {0x82646AF8, 14},    {0x82646AFC, 16},
    {0x82646BDC, 23},    {0x82646CAC, 312},    {0x82646CB0, 214},    {0x82646D7C, 148},
    {0x82646DCC, 457},    {0x82646DD0, 366},    {0x82646E9C, 406},    {0x82646EE4, 449},
    {0x82646EE8, 281},    {0x82646FC4, 378},    {0x82646FE0, 72},    {0x82646FF0, 55},
    {0x8264707C, 40},
    /* NY2 */
    {0x82674AB0, 794},    {0x82674AB4, 539},    {0x82674B90, 113},    {0x82674C68, 18},
    {0x82674C6C, 12},    {0x82674D48, 20},
    /* NY */
    {0x826662D8, 23},    {0x826662DC, 28},    {0x826663B8, 275},    {0x826663D4, 10},
    {0x826663E4, 8},    {0x82666470, 8},    {0x826664B0, 18},    {0x826664B4, 16},
    {0x82666594, 38},    {0x826665B8, 10},    {0x826665C0, 8},    {0x82666644, 8},
    {0x82666680, 1055},    {0x82666684, 579},    {0x82666760, 38},
    /* PRO */
    {0x8267F3C0, 234},    {0x8267F3C4, 120},    {0x8267F49C, 20},
    /* RAY */
    {0x826990D8, 166},    {0x826990DC, 96},    {0x826991B0, 72},
    /* RN */
    {0x826AE7E4, 12},    {0x826AE7E8, 10},    {0x826AE8C4, 213},    {0x826AE8E0, 34},
    {0x826AE8F0, 20},    {0x826AE97C, 32},    {0x826AE9B8, 10},    {0x826AE9BC, 8},
    {0x826AEA98, 12},    {0x826AEB6C, 121},    {0x826AEB70, 67},    {0x826AEC4C, 333},
    {0x826AEC68, 104},    {0x826AEC78, 66},    {0x826AED04, 56},    {0x826AED3C, 12},
    {0x826AED40, 10},    {0x826AEE1C, 231},    {0x826AEE38, 34},    {0x826AEE48, 20},
    {0x826AEED4, 32},    {0x826AEF14, 12},    {0x826AEF18, 10},    {0x826AEFE4, 213},
    {0x826AF034, 26},    {0x826AF038, 32},
    /* SAF */
    {0x826B48A0, 290},    {0x826B48A4, 190},    {0x826B4980, 142},    {0x826B4A58, 464},
    {0x826B4A5C, 263},    {0x826B4B38, 178},    {0x826B4C10, 140},    {0x826B4C14, 76},
    {0x826B4CEC, 43},
    /* TC */
    {0x826C7708, 148},    {0x826C770C, 90},    {0x826C77E8, 188},    {0x826C78C0, 84},
    {0x826C78C4, 64},    {0x826C7998, 64},    {0x826C7A70, 148},    {0x826C7A74, 90},
    {0x826C7B50, 188},    {0x826C7C28, 84},    {0x826C7C2C, 64},    {0x826C7D00, 64},
    {0x826C7DD8, 148},    {0x826C7DDC, 90},    {0x826C7EB8, 188},    {0x826C7F90, 84},
    {0x826C7F94, 64},    {0x826C8068, 64},    {0x826C8140, 148},    {0x826C8144, 90},
    {0x826C8220, 188},    {0x826C82F8, 84},    {0x826C82FC, 64},    {0x826C83D0, 64},
    {0x826C84D0, 64},    {0x826C84D4, 80},    {0x826C8560, 36},    {0x826C85F0, 64},
    {0x826C85F4, 80},    {0x826C8680, 36},    {0x826C8710, 64},    {0x826C8714, 80},
    {0x826C87A0, 36},    {0x826C8830, 64},    {0x826C8834, 80},    {0x826C88C0, 36},
    {0x826C8950, 64},    {0x826C8954, 80},    {0x826C89E0, 36},
    /* TS2 */
    {0x826F9F20, 24},    {0x826F9F24, 18},    {0x826FA000, 139},    {0x826FA0DC, 28},
    {0x826FA0E0, 20},    {0x826FA1AC, 30},
    /* TS */
    {0x826F3940, 27},    {0x826F3944, 32},    {0x826F3A20, 227},    {0x826F3AF8, 24},
    {0x826F3AFC, 20},    {0x826F3BD8, 18},    {0x826F3CB0, 36},    {0x826F3CB4, 48},
    {0x826F3D90, 73},    {0x826F3E68, 24},    {0x826F3E6C, 20},    {0x826F3F48, 18},
    {0x826F4020, 54},    {0x826F4024, 80},    {0x826F4100, 118},    {0x826F41D8, 76},
    {0x826F41DC, 42},    {0x826F42B8, 51},    {0x826F4390, 24},    {0x826F4394, 20},
    {0x826F446C, 18},    {0x826F4540, 276},    {0x826F4544, 260},    {0x826F4620, 319},
    {0x826F46F8, 18},    {0x826F46FC, 13},    {0x826F47D8, 227},    {0x826F48B4, 562},
    {0x826F48B8, 747},    {0x826F4984, 27},
};
typedef struct CountPatch { BYTE entry; WORD site, val; } CountPatch;
static CountPatch s_counts[256];
static DWORD s_count_n;
static struct { DWORD addr; WORD val; } s_count_pend[32];   /* the entry being read */
static DWORD s_count_pend_n;
#define MAX_LIVE 64
static DWORD s_count_live[MAX_LIVE], s_count_word[MAX_LIVE], s_count_live_n;  /* written: address, shipped word */

/* --- 0.62: a shipped stage's collision grid made bigger (grid = <Rev 1 address> <value>) ---
 * The floor query finds nothing outside the grid a section's start sets (SetGrid 825504F8:
 * x min, x max, z min, z max, cell size from lfs, cell counts from li; 82550670 gives an
 * empty cell past them). The Blender plugin writes one grid = line per float it changes;
 * the cell counts stay, so the file's grid table keeps its size. Each site is the lfs of
 * one of those floats, loaded through a lis of its own (nothing else reads that register):
 * both are checked to be lis rX / lfs fY,d(rX) on the shipped constant, then pointed at the
 * entry's value when the entry is previewed or picked, back as for count =. */
static const struct { DWORD lfs, lis, bits; } COLL_GRID_SITES[] = {
    /* BAB */ {0x825812B0, 0x825812A8, 0x40000000}, {0x825812B8, 0x825812B4, 0x42E80000}, {0x825812C4, 0x825812BC, 0xC2E80000},
    /* BO */  {0x82587100, 0x825870F8, 0x3F000000}, {0x82587108, 0x82587104, 0x41B80000}, {0x82587114, 0x8258710C, 0xC1B80000},
    /* PRO */ {0x8267F444, 0x8267F43C, 0x3F4CCCCD}, {0x8267F44C, 0x8267F448, 0x41933333}, {0x8267F458, 0x8267F450, 0xC1933333},
    /* RAY */ {0x82699158, 0x82699150, 0x3F800000}, {0x82699160, 0x8269915C, 0x41700000}, {0x8269916C, 0x82699164, 0xC1700000},
    /* TC floors 1, 3, 5, 7 */
    {0x826C7940, 0x826C7938, 0x40000000}, {0x826C7948, 0x826C7944, 0x41A00000}, {0x826C7954, 0x826C794C, 0xC1A00000},
    {0x826C7CA8, 0x826C7CA0, 0x40000000}, {0x826C7CB0, 0x826C7CAC, 0x41A00000}, {0x826C7CBC, 0x826C7CB4, 0xC1A00000},
    {0x826C8010, 0x826C8008, 0x40000000}, {0x826C8018, 0x826C8014, 0x41A00000}, {0x826C8024, 0x826C801C, 0xC1A00000},
    {0x826C8378, 0x826C8370, 0x40000000}, {0x826C8380, 0x826C837C, 0x41A00000}, {0x826C838C, 0x826C8384, 0xC1A00000},
};
typedef struct GridPatch { BYTE entry; WORD site; float val; } GridPatch;
static GridPatch s_grids[64];
static DWORD s_grid_n;
static struct { DWORD addr; float val; } s_grid_pend[16];   /* the entry being read */
static DWORD s_grid_pend_n;
static float s_grid_vals[16];   /* the floats the patched lfs read (one per site in use) */

static BOOL ApplyGrid(DWORD i, DWORD k, DWORD *used)
{
    DWORD lfs = T(COLL_GRID_SITES[s_grids[k].site].lfs), lis = T(COLL_GRID_SITES[s_grids[k].site].lis);
    DWORD wl = G32(lfs), wi = G32(lis), ra = (wl >> 16) & 0x1F, at, p;
    long d = (long)(short)(wl & 0xFFFF);
    if (lfs == (DWORD)s_scratch || lis == (DWORD)s_scratch || (wl >> 26) != 48 || (wi >> 26) != 15
        || ((wi >> 16) & 0x1F) != 0 || ((wi >> 21) & 0x1F) != ra || ra == 0 || *used >= 16)
        return FALSE;
    at = ((wi & 0xFFFF) << 16) + (DWORD)d;
    if (G32(at) != COLL_GRID_SITES[s_grids[k].site].bits) return FALSE;  /* T() maps the code, not the constant: read it */
    if (s_count_live_n + 2 > MAX_LIVE) return FALSE;
    s_grid_vals[*used] = s_grids[k].val;
    p = (DWORD)&s_grid_vals[(*used)++];
    s_count_live[s_count_live_n] = lis; s_count_word[s_count_live_n++] = wi;
    s_count_live[s_count_live_n] = lfs; s_count_word[s_count_live_n++] = wl;
    WriteCode(lis, (wi & 0xFFFF0000) | (((p + 0x8000) >> 16) & 0xFFFF));
    WriteCode(lfs, (wl & 0xFFFF0000) | (p & 0xFFFF));
    (void)i;
    return TRUE;
}

static DWORD s_upd_slot[NUM_STAGE_IDS], s_upd_stub[NUM_STAGE_IDS];
static DWORD s_draw_slot[NUM_STAGE_IDS], s_draw_orig[NUM_STAGE_IDS], s_pc_n;  /* 0.88: class draw hook, live debris */
static long s_mover_entry, s_mover_id;
static DWORD s_fence_frames;            /* 0.58: FenceFrame calls since the pick (first one logged) */
static DWORD GroundSniff(DWORD floor, float x, float z, float y);
static void RestoreStageFiles(void)
{
    DWORD id, k;
    if (!s_any_files) return;
    {
        DWORD fl = T(0x82E76500);                /* 0.57: the ground-query watcher off */
        if (fl != (DWORD)s_scratch && G32(fl + 0x70) == (DWORD)GroundSniff) G32(fl + 0x70) = G32(fl + 0x74) = 0;
    }
    for (id = 0; id < NUM_STAGE_IDS; id++)      /* 0.57: frame updates back to their stubs */
        if (s_upd_slot[id] && G32(s_upd_slot[id]) != s_upd_stub[id]) WriteCode(s_upd_slot[id], s_upd_stub[id]);
    for (id = 0; id < NUM_STAGE_IDS; id++)      /* 0.88: the class draws back */
        if (s_draw_slot[id] && G32(s_draw_slot[id]) != s_draw_orig[id]) WriteCode(s_draw_slot[id], s_draw_orig[id]);
    s_pc_n = 0;
    s_mover_entry = s_mover_id = -1;
    s_fence_frames = 0;
    while (s_count_live_n) {                    /* 0.60: collision counts back to the shipped ones */
        s_count_live_n--;
        WriteCode(s_count_live[s_count_live_n], s_count_word[s_count_live_n]);
    }
    /* 1.19: a free stage keeps the entry's files: its disc files are 16-byte dummies, and a load still going on when
     * the cursor leaves the entry started over with them (stage MT, then the next entry: the console froze) */
    for (id = 0; id < NUM_STAGE_IDS; id++)
        for (k = 0; k < 2 && !IsFreeStage(id); k++) G16(G_STAGE_FILES + id * 4 + k * 2) = s_disc_files[id][k];
}

/* --- a free stage's own collision (collision = in its entry) ---------------------------
 * The stage's collision start (vtable +0x3C) is built like RAY's (826990B8), as the Blender
 * plugin wrote it into the xex before: SetMesh / SetGrid / the flag call on the floor
 * object 82E76500, walls on 82E76580 (82555860) from the section at `offset` of the stage's
 * dat (dat table 831A64E4 by stage slot 82FCC967), the second mesh and the outline empty.
 * The code goes into CollStartCode (reserved below) when the entry is previewed / picked;
 * game calls go through ctr (the plugin is too far away for bl). */
typedef struct CollParams { DWORD offset, nv, nt, ne, nx, nz; float x0, z0, cell, height;
                            DWORD nv2, nt2, ne2; float height2;
                            DWORD mask; } CollParams;  /* nt2 0 = no second mesh; mask: the start's state mask */
static CollParams s_stage_coll[MAX_STAGES];
static BYTE s_has_coll[MAX_STAGES];
static DWORD s_free_slot[NUM_STAGE_IDS];  /* vtable +0x3C of a free stage we may set, 0 = none */

/* --- 0.57: objects a free stage floats around (move = lines) ---------------------------
 * A free stage's class leaves its frame update (vtable +0x18, called every frame by
 * 82566B80) as a blr stub. When an entry with move = lines is picked, +0x18 points at
 * MoverFrame, which gives each listed object a world matrix (identity + a slow circle /
 * bob offset) through the game's own setter 8254A738 (render object, matrix, 0) - what
 * the stage codes use for their moving pieces (139 calls). The render objects are the
 * class's own: its +0x0C (MT 82665018) sets them up from lis/addi pairs read here. */
typedef struct MoveParams { WORD obj; float r, ya, wxz, wy, ph; } MoveParams;
static MoveParams (*s_moves)[16];  /* heap (MainThread) */
static DWORD s_move_n[MAX_STAGES];
/* s_upd_slot / s_upd_stub (vtable +0x18 and its stub): declared before RestoreStageFiles */
static DWORD s_robj_base[NUM_STAGE_IDS], s_robj_list[NUM_STAGE_IDS], s_robj_n[NUM_STAGE_IDS];
static DWORD s_mover_t;

/* 0.57: breakable fences. Each fence's wall edges carry its own state bit (state A = bit + 1,
 * state B = 0: 82557480 shows the fence while the bit is set in the state mask 82E764F0 and
 * leaves the edge open once it is cleared). The collision start sets every fence bit.
 * 0.58: the game has no fence-hit event for a stage without code (MK's own 0x400 switch in
 * its update 82644628 is a story-mode script), so the two fighters' positions (fighter
 * setup 83033B00 + p * 0x9C: +0x44 x / y / z, +0x60 active - what the viewer moves) are
 * tracked frame to frame (0.57 watched the ground queries through floor +0x70: never
 * triggered on console). A fighter within BREAK_REACH of a fence line, moving through it
 * outwards faster than BREAK_SPEED (knock-backs, throws, wall splats; walking and dashing
 * are slower) clears its bit, the walls are set up again (82555860, as MK's update does)
 * and the panel object is moved out of sight. A new round's start sets the bits again. */
typedef struct FenceParams { DWORD bit, obj; float x1, z1, x2, z2;
                             DWORD broken;                    /* 0.88: object shown once broken (0xFFFF none) */
                             BOOL has_pos; float ox, oy, oz, ax, az, nx, nz; } FenceParams;  /* panel origin, local x / z */
typedef struct DebrisParams { WORD obj; float ox, oy, oz; } DebrisParams;
static DebrisParams (*s_debris)[32];   /* 0.88a: heap (MainThread), image size limit */
static DWORD s_debris_n[MAX_STAGES];
/* 0.89: water = obj file alpha scale_x scale_y fresnel shine lx ly lz r g b
 * A layer drawn over the stage's own pond with the water pass MK, BRI and SBE share:
 * 82451438(ripple texture, reflection texture, settings) binds its shaders, samplers 10 / 11
 * and constants; then the object is drawn in mode 2 (+0x0C: geometry only), as SBE's
 * 8265A6A0 does. The file: 17 ripple maps (128 x 128 k_8_8, tiled) + one 128 x 128 DXT1. */
#define WATER_FRAMES 17
DWORD MmGetPhysicalAddress(PVOID address);
static const DWORD WATER_W4[2] = { 0x81000156, 0x81000002 }, WATER_W5[2] = { 0x04A, 0x052 }, WATER_W7[2] = { 0x1690, 0x0D10 };
#define WATER_BYTES  (WATER_FRAMES * 0x8000 + 0x2000)
typedef struct WaterParams { DWORD obj, mem; float p[16]; } WaterParams;
static WaterParams s_water[MAX_STAGES];
static DWORD s_water_tex[2][10];
__declspec(align(16)) static float s_water_set[16];
static FenceParams (*s_fences)[30];    /* 0.88a: heap (MainThread) */
static DWORD s_fence_n[MAX_STAGES];
static float s_fpos[2][3];
static BYTE s_fpos_ok[2];
static DWORD s_fence_logt;
#define BREAK_SPEED 0.10f   /* m per frame through the fence line, outwards (6 m/s) */
#define BREAK_REACH 0.85f   /* m from the fence line (fighter centre: the wall stops the body ~0.4 m off) */

static DWORD GroundSniff(DWORD floor, float x, float z, float y)
{
    (void)floor; (void)x; (void)z; (void)y;
    return 0;   /* 0.57's watcher; 0.58 no longer installs it (RestoreStageFiles still removes it) */
}

static void SpawnDebris(long e, const FenceParams *f);
static void FenceFrame(long e)
{
    DWORD p, k, mask, broke = 0;
    DWORD flag = T(0x82E764F0), walls = T(0x82E76580), setwalls = T(0x82555860), fs0 = T(0x83033B00);
    DWORD sc = (DWORD)s_scratch;
    if (flag == sc || walls == sc || setwalls == sc || fs0 == sc) return;
    mask = G32(flag);
    if (s_fence_frames++ == 0)
        Log("fences: frame update running, %u fences, state mask %08X", s_fence_n[e], mask);
    for (p = 0; p < 2; p++) {
        DWORD fs = fs0 + p * 0x9C;
        volatile float *pos = (volatile float *)(fs + 0x44);
        float x = pos[0], y = pos[1], z = pos[2], vx, vz;
        if (!G8(fs + 0x60)) { s_fpos_ok[p] = 0; continue; }
        vx = x - s_fpos[p][0]; vz = z - s_fpos[p][2];
        s_fpos[p][0] = x; s_fpos[p][1] = y; s_fpos[p][2] = z;
        if (!s_fpos_ok[p] || vx * vx + vz * vz > 1.0f) { s_fpos_ok[p] = 1; continue; }   /* first frame / teleport */
        for (k = 0; k < s_fence_n[e]; k++) {
            const FenceParams *f = &s_fences[e][k];
            float ex = f->x2 - f->x1, ez = f->z2 - f->z1, len2 = ex * ex + ez * ez, t, px, pz, d, nx, nz, nl, out;
            if (!(mask & (1u << f->bit)) || len2 < 1e-4f) continue;
            t = ((x - f->x1) * ex + (z - f->z1) * ez) / len2;
            if (t < -0.15f || t > 1.15f) continue;
            px = f->x1 + t * ex; pz = f->z1 + t * ez;
            d = (x - px) * (x - px) + (z - pz) * (z - pz);
            if (d > BREAK_REACH * BREAK_REACH) continue;
            /* the fence's outward side: away from the stage centre (the start, 0 / 0) */
            nx = ez; nz = -ex; nl = sqrtf(nx * nx + nz * nz);
            nx /= nl; nz /= nl;
            if (nx * (f->x1 + f->x2) + nz * (f->z1 + f->z2) < 0) { nx = -nx; nz = -nz; }
            out = vx * nx + vz * nz;
            if (out > BREAK_SPEED) {
                mask &= ~(1u << f->bit);
                broke++;
                Log("fences: player %u broke fence %u (object %u) at %d mm/frame, %d mm off its line",
                    p + 1, f->bit, f->obj, (int)(out * 1000), (int)(sqrtf(d) * 1000));
                SpawnDebris(e, f);
            } else if (out > 0.03f && s_fence_frames - s_fence_logt > 30) {
                s_fence_logt = s_fence_frames;   /* tuning: how fast fighters reach the fences */
                Log("fences: player %u at fence %u, %d mm/frame outwards (breaks over %d)",
                    p + 1, f->bit, (int)(out * 1000), (int)(BREAK_SPEED * 1000));
            }
        }
    }
    if (broke) {
        typedef void (*SetWallsFn)(DWORD walls);
        G32(flag) = mask;
        ((SetWallsFn)setwalls)(walls);
    }
}

/* --- 0.88: a broken fence's remains and its flying debris (DOA2's AG1N) -----------------
 * DOA2 (DOA2.xbe 0x151eb0 spawn, 0x155487 step, 0x151c2d draw) throws one set of 31 pieces
 * per break (a new break restarts it): each starts at the panel origin + its offset in the
 * panel's frame, speed ((r-0.5)*0.5 + dx) * 0.05, ((r-0.25)*0.1 + dy) * 0.05,
 * (r-0.5)*0.025 + dz*0.05 (d = the panel's local z), spin r*20-10 deg/frame on x and z, life
 * 5.5 (-0.05 a frame, alpha = life under 1). Per frame: under the ground -> on it, speed
 * x/z *0.5, y *-0.75, spin *-0.8; then moved, gravity 0.00272 m/frame^2. Drawn
 * T(p) . yaw . rotZ . rotX. The broken fence shows its remains (DOA2 object 133) instead.
 * Free stages draw a fixed object list (MT 0-36), so the pieces and the remains are drawn
 * here, after the class's own draw (vtable +0x1C), through the game's ready-made render
 * objects (82EC9D30, 332 x 0x28: entries past the class's own list stand for objects 0..,
 * found by their object number +0x1E) with 8254C9C0(robj, -, 0, alpha), the call the
 * class draw uses, and only for objects the loaded tpr has. */
typedef struct Piece { float p[3], v[3], r[2], rv[2], life; } Piece;
static Piece s_pc[32];
static DWORD s_pc_fence, s_rng = 0x2545F491;
static DWORD s_xrobj[1000 / 32 + 1];          /* objects looked up already (bit set) */
static WORD s_xrobj_k[1000];                   /* their render object entry (0 = none) */

static float Rand01(void)                      /* DOA2's rand() / 32768 */
{
    s_rng = s_rng * 214013 + 2531011;
    return (float)((s_rng >> 16) & 0x7FFF) * (1.0f / 32768.0f);
}

static void SpawnDebris(long e, const FenceParams *f)
{
    DWORD k;
    if (!f->has_pos || !s_debris_n[e]) return;
    s_pc_n = s_debris_n[e];
    s_pc_fence = f->bit;
    for (k = 0; k < s_pc_n; k++) {
        const DebrisParams *dp = &s_debris[e][k];
        Piece *pc = &s_pc[k];
        pc->p[0] = f->ox + dp->ox * f->ax + dp->oz * f->nx;
        pc->p[1] = f->oy + dp->oy;
        pc->p[2] = f->oz + dp->ox * f->az + dp->oz * f->nz;
        pc->v[0] = ((Rand01() - 0.5f) * 0.5f + f->nx) * 0.05f;
        pc->v[1] = ((Rand01() - 0.25f) * 0.1f) * 0.05f;
        pc->v[2] = (Rand01() - 0.5f) * 0.025f + f->nz * 0.05f;
        pc->r[0] = pc->r[1] = 0.0f;
        pc->rv[0] = Rand01() * 20.0f - 10.0f;
        pc->rv[1] = Rand01() * 20.0f - 10.0f;
        pc->life = 5.5f;
    }
}

static void DebrisStep(void)
{
    typedef float (*GroundFn)(DWORD floor, float x, float z, float y);
    DWORD k, fl = T(0x82E76500), gq = T(0x825537B0);
    BOOL ground = fl != (DWORD)s_scratch && gq != (DWORD)s_scratch && CodeIs(0x825537DC, 0x817F0070);
    for (k = 0; k < s_pc_n; k++) {
        Piece *pc = &s_pc[k];
        if (pc->life <= 0.0f) continue;
        if (ground) {
            float g = ((GroundFn)gq)(fl, pc->p[0], pc->p[2], 0.1f);   /* 0.89: the 4th value is a search radius */
            if (g > pc->p[1] && g < pc->p[1] + 2.0f) {
                pc->p[1] = g;
                pc->v[0] *= 0.5f; pc->v[1] *= -0.75f; pc->v[2] *= 0.5f;
                pc->rv[0] *= -0.8f; pc->rv[1] *= -0.8f;
            }
        }
        pc->p[0] += pc->v[0]; pc->p[1] += pc->v[1]; pc->p[2] += pc->v[2];
        pc->r[0] += pc->rv[0]; pc->r[1] += pc->rv[1];
        pc->v[1] -= 0.00272f;
        pc->life -= 0.05f;
    }
}

static DWORD StageObjCount(void)                /* objects in the loaded stage tpr (8254A818's walk) */
{
    DWORD a = T(0x831A64D8), m;
    if (a == (DWORD)s_scratch) return 0;
    m = G32(a);
    if ((m >> 28) < 4) return 0;
    m = G32(m);
    if ((m >> 28) < 4) return 0;
    m = G32(m);
    if ((m >> 28) < 4) return 0;
    m += G32(m + 0x24);
    return G32(m + 0x20);
}

static DWORD ExtraRobj(DWORD id, DWORD obj)     /* a render object of object obj outside the class's list */
{
    DWORD k, base = s_robj_base[id], vt;
    if (obj >= 1000 || !base) return 0;
    if (!(s_xrobj[obj >> 5] & (1u << (obj & 31)))) {
        s_xrobj[obj >> 5] |= 1u << (obj & 31);
        s_xrobj_k[obj] = 0;
        vt = G32(base);
        for (k = s_robj_n[id]; k < 600; k++) {
            DWORD r = base + 0x28 * k;
            if (G32(r) != vt) break;
            if ((WORD)G16(r + 0x1E) == obj) { s_xrobj_k[obj] = (WORD)k; break; }
        }
        Log("debris: object %u -> render object %u", obj, s_xrobj_k[obj]);
    }
    return s_xrobj_k[obj] ? base + 0x28 * s_xrobj_k[obj] : 0;
}

static void WaterDraw(long e, DWORD id, DWORD nobj);
static void DrawFrame(DWORD self)
{
    typedef void (*OrigFn)(DWORD self);
    typedef void (*SetMatrixFn)(DWORD robj, const float *m, DWORD flag);
    typedef void (*DrawFn)(DWORD robj, DWORD unused, DWORD flag, float alpha);
    __declspec(align(16)) float m[16];
    DWORD id = (DWORD)s_mover_id, k, nobj, mask, flag = T(0x82E764F0);
    long e = s_mover_entry;
    SetMatrixFn set = (SetMatrixFn)T(0x8254A738);
    DrawFn draw = (DrawFn)T(0x8254C9C0);
    if (id < NUM_STAGE_IDS && s_draw_orig[id]) ((OrigFn)s_draw_orig[id])(self);
    if (e < 0 || id >= NUM_STAGE_IDS || !s_robj_base[id] || (DWORD)set == (DWORD)s_scratch
        || (DWORD)draw == (DWORD)s_scratch || flag == (DWORD)s_scratch) return;
    nobj = StageObjCount();
    mask = G32(flag);
    for (k = 0; k < s_fence_n[e]; k++) {        /* broken fences: their remains */
        const FenceParams *f = &s_fences[e][k];
        DWORD r;
        if ((mask & (1u << f->bit)) || f->broken >= nobj) continue;
        if (!(r = ExtraRobj(id, f->broken))) continue;
        memset(m, 0, sizeof m);
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        set(r, m, 0);
        draw(r, 0, 0, 1.0f);
    }
    for (k = 0; k < s_pc_n; k++) {               /* the flying pieces */
        const Piece *pc = &s_pc[k];
        const FenceParams *f = 0;
        DWORD j, r, obj = s_debris[e][k].obj;
        float cx, sx, cz, sz, a[9], b[9], c[9];
        if (pc->life <= 0.0f || obj >= nobj || !(r = ExtraRobj(id, obj))) continue;
        for (j = 0; j < s_fence_n[e]; j++) if (s_fences[e][j].bit == s_pc_fence) f = &s_fences[e][j];
        if (!f) continue;
        cx = cosf(pc->r[0] * 0.017453293f); sx = sinf(pc->r[0] * 0.017453293f);
        cz = cosf(pc->r[1] * 0.017453293f); sz = sinf(pc->r[1] * 0.017453293f);
        /* rows (D3D row vectors): rotX . rotZ . panel frame (x, up, z) */
        a[0] = 1; a[1] = 0; a[2] = 0;  a[3] = 0; a[4] = cx; a[5] = sx;  a[6] = 0; a[7] = -sx; a[8] = cx;
        b[0] = cz; b[1] = sz; b[2] = 0;  b[3] = -sz; b[4] = cz; b[5] = 0;  b[6] = 0; b[7] = 0; b[8] = 1;
        for (j = 0; j < 9; j++) c[j] = a[j / 3 * 3] * b[j % 3] + a[j / 3 * 3 + 1] * b[3 + j % 3] + a[j / 3 * 3 + 2] * b[6 + j % 3];
        memset(m, 0, sizeof m);
        for (j = 0; j < 3; j++) {               /* row j = c row j . frame */
            m[j * 4 + 0] = c[j * 3] * f->ax + c[j * 3 + 2] * f->nx;
            m[j * 4 + 1] = c[j * 3 + 1];
            m[j * 4 + 2] = c[j * 3] * f->az + c[j * 3 + 2] * f->nz;
        }
        m[12] = pc->p[0]; m[13] = pc->p[1]; m[14] = pc->p[2]; m[15] = 1.0f;
        set(r, m, 0);
        draw(r, 0, 0, pc->life < 1.0f ? pc->life : 1.0f);
    }
    WaterDraw(e, id, nobj);
}

static void WaterDraw(long e, DWORD id, DWORD nobj)
{
    typedef void (*BeginFn)(DWORD ripple, DWORD reflection, const float *settings);
    typedef void (*StateFn)(DWORD dev, DWORD state, DWORD value);
    typedef void (*SetMatrixFn)(DWORD robj, const float *m, DWORD flag);
    typedef void (*DrawFn)(DWORD robj, DWORD unused, DWORD flag, float alpha);
    __declspec(align(16)) float m[16];
    const WaterParams *w = &s_water[e];
    DWORD k, r, phys, sc = (DWORD)s_scratch, d3d = T(0x8357A970), dev = T(0x83579C28);
    BeginFn begin = (BeginFn)T(0x82451438);
    StateFn state = (StateFn)T(0x82766248);
    if (!w->mem || w->obj >= nobj || d3d == sc || dev == sc || (DWORD)begin == sc || (DWORD)state == sc
        || !CodeIs(0x82451438, 0x7D8802A6) || !(r = ExtraRobj(id, w->obj))) return;
    phys = MmGetPhysicalAddress((PVOID)w->mem);
    for (k = 0; k < 2; k++) {                   /* the words of MK's own records, our address */
        DWORD *t = s_water_tex[k];
        t[0] = 0x00030001; t[1] = 0; t[2] = t[3] = 0xFFFF0000;
        t[4] = WATER_W4[k];
        t[5] = (k ? phys + WATER_FRAMES * 0x8000 : phys + (s_mover_t / 3 % WATER_FRAMES) * 0x8000) | WATER_W5[k];
        t[6] = 0x000FE07F; t[7] = WATER_W7[k]; t[8] = 0; t[9] = 0x00000200;
    }
    memcpy(s_water_set, w->p, sizeof s_water_set);
    begin((DWORD)s_water_tex[0], (DWORD)s_water_tex[1], s_water_set);
    G32(d3d + 0x9D4) = 0; G32(d3d + 0x9D8) = 0;
    state(dev, 0x28, 1);
    memset(m, 0, sizeof m);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    ((SetMatrixFn)T(0x8254A738))(r, m, 0);
    G16(r + 0x0C) = 2; G32(r + 0x10) = 0;
    ((DrawFn)T(0x8254C9C0))(r, 0, 0, 1.0f);
    G32(d3d + 0x9D4) = 1; G32(d3d + 0x9D8) = 1;
}

static DWORD AddiPair(DWORD lis_w, DWORD addi_w)
{
    return ((lis_w & 0xFFFF) << 16) + (DWORD)(long)(short)(addi_w & 0xFFFF);
}

static void MoverFrame(DWORD self)
{
    typedef void (*SetMatrixFn)(DWORD robj, const float *m, DWORD flag);
    __declspec(align(16)) float m[16];
    SetMatrixFn set = (SetMatrixFn)T(0x8254A738);
    DWORD k, j, id = (DWORD)s_mover_id;
    long e = s_mover_entry;
    float t;
    (void)self;
    if (e < 0 || id >= NUM_STAGE_IDS || !s_robj_base[id]) return;
    t = (float)(s_mover_t++);
    if (s_fence_n[e]) {
        DWORD mask, flag = T(0x82E764F0);
        FenceFrame(e);
        DebrisStep();
        mask = flag == (DWORD)s_scratch ? 0xFFFFFFFF : G32(flag);
        for (k = 0; k < s_fence_n[e]; k++) {
            const FenceParams *f = &s_fences[e][k];
            DWORD robj = 0;
            for (j = 0; j < s_robj_n[id]; j++) {
                DWORD r = s_robj_base[id] + 0x28 * G16(s_robj_list[id] + 2 * j);
                if ((WORD)G16(r + 0x1E) == f->obj) { robj = r; break; }
            }
            if (!robj) continue;
            memset(m, 0, sizeof m);
            m[0] = m[5] = m[10] = m[15] = 1.0f;
            if (!(mask & (1u << f->bit))) m[13] = -200.0f;   /* broken: the panel out of sight */
            set(robj, m, 0);
        }
    }
    for (k = 0; k < s_move_n[e]; k++) {
        const MoveParams *mv = &s_moves[e][k];
        DWORD robj = 0;
        for (j = 0; j < s_robj_n[id]; j++) {
            DWORD r = s_robj_base[id] + 0x28 * G16(s_robj_list[id] + 2 * j);
            if ((WORD)G16(r + 0x1E) == mv->obj) { robj = r; break; }
        }
        if (!robj) continue;
        memset(m, 0, sizeof m);
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        m[12] = mv->r * sinf(mv->wxz * t + mv->ph);
        m[13] = mv->ya * sinf(mv->wy * t + 1.3f * mv->ph);
        m[14] = mv->r * cosf(mv->wxz * t + mv->ph);
        set(robj, m, 0);
    }
}
/* room for a free stage's collision start (BuildCollStart writes COLL_CODE_WORDS words) */
__declspec(naked) static void CollStartCode(void)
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

#define COLL_CODE_WORDS 176

static DWORD PpcD(DWORD op, DWORD rt, DWORD ra, long d) { return op << 26 | rt << 21 | ra << 16 | ((DWORD)d & 0xFFFF); }
static DWORD PpcX(DWORD rt, DWORD ra, DWORD rb, DWORD xo) { return 31u << 26 | rt << 21 | ra << 16 | rb << 11 | xo << 1; }

/* the code for one stage's collision start into w (at = its address); words written, 0 when
 * a game address is not known on this build */
#pragma optimize("s", on)   /* small: runs once, when the game starts */
static DWORD BuildCollStart(DWORD at, const CollParams *c, DWORD *w)
{
    DWORD floor_ = T(0x82E76500), flag = T(0x82E764F0), dattab = T(0x831A64E4), slot = T(0x82FCC967);
    DWORD walls = T(0x82E76580), mesh2 = T(0x82E76640), outline = T(0x82E766D0), setwalls = T(0x82555860);
    DWORD n = 0, pool, k;
    float pv[12];
    DWORD sc = (DWORD)s_scratch;
    if (floor_ == sc || flag == sc || dattab == sc || slot == sc || walls == sc || mesh2 == sc || outline == sc ||
        setwalls == sc)
        return 0;
#define EMIT(x) (w[n++] = (x))
#define LA(r, a) (EMIT(PpcD(15, r, 0, (long)(((a) + 0x8000) >> 16))), EMIT(PpcD(14, r, r, (long)((a) & 0xFFFF))))
#define LI(r, v) EMIT(PpcD(14, r, 0, (long)(v)))
#define LWZ(rt, d, ra) EMIT(PpcD(32, rt, ra, d))
#define STW(rs, d, ra) EMIT(PpcD(36, rs, ra, d))
#define LFS(fr, d, ra) EMIT(PpcD(48, fr, ra, d))
#define ADD(rt, ra, rb) EMIT(PpcX(rt, ra, rb, 266))
#define MR(ra, rs) EMIT(PpcX(rs, ra, rs, 444))
#define MTCTR(rs) EMIT(31u << 26 | (rs) << 21 | 9u << 16 | 467u << 1)
#define BCTRL EMIT(0x4E800421)
#define VCALL(obj, off, r) (LWZ(10, 0, obj), LWZ(r, off, 10), MTCTR(r), BCTRL)
#define FARCALL(a) (EMIT(PpcD(15, 0, 0, (long)((a) >> 16))), EMIT(PpcD(24, 0, 0, (long)((a) & 0xFFFF))), MTCTR(0), BCTRL)
    for (k = 0; k < 2; k++) {  /* twice: the pool's address is known after the first pass */
        pool = at + 4 * n;
        n = 0;
#define POOL(r) LA(r, pool)
        EMIT(0x7D8802A6);                                   /* mflr r12 */
        STW(12, -8, 1);
        EMIT(PpcD(62, 31, 1, -0x10)); EMIT(PpcD(62, 30, 1, -0x18)); EMIT(PpcD(62, 29, 1, -0x20));  /* std */
        EMIT(PpcD(37, 1, 1, -0x90));                        /* stwu r1, -0x90(r1) */
        /* the state mask: 1 (every edge's state B), 0.57: + the fence bits (fence = lines) */
        LA(30, floor_); LA(29, flag);
        EMIT(PpcD(15, 10, 0, (long)((c->mask ? c->mask : 1) >> 16)));
        EMIT(PpcD(24, 10, 10, (long)((c->mask ? c->mask : 1) & 0xFFFF)));
        STW(10, 0, 29);
        LA(11, dattab);
        EMIT(PpcD(15, 10, 0, (long)((slot + 0x8000) >> 16))); EMIT(PpcD(34, 10, 10, (long)(slot & 0xFFFF)));  /* lbz */
        EMIT(21u << 26 | 10u << 21 | 8u << 16 | 2u << 11 | 0u << 6 | 29u << 1);                 /* slwi r8, r10, 2 */
        EMIT(PpcX(11, 8, 11, 23));                          /* lwzx r11, r8, r11: the stage's dat */
        EMIT(PpcD(15, 10, 0, (long)(c->offset >> 16))); EMIT(PpcD(24, 10, 10, (long)(c->offset & 0xFFFF)));
        ADD(31, 10, 11);                                    /* r31 = the collision section */
        /* SetMesh(floor, verts, nv, tris, nt, height) */
        LWZ(10, 0, 31); ADD(4, 10, 31); LWZ(10, 4, 31); ADD(6, 10, 31); LI(5, c->nv); LI(7, c->nt);
        POOL(9); LFS(1, 0, 9); MR(3, 30); VCALL(30, 8, 9);
        /* SetGrid(floor, grid, xmin f1, xmax f2, zmin f3, zmax f4, cell f5, nz r7 + 0x54(r1), nx r10):
         * 0.51: r10 is the X count (floor +0x58, as KYO's start stores it); 0.50 passed them swapped,
         * so a non-square grid never found a triangle and the floor was flat (0 m) */
        LWZ(10, 8, 31); ADD(4, 10, 31); LI(7, c->nz); STW(7, 0x54, 1);
        POOL(9); LFS(1, 4, 9); LFS(2, 8, 9); LFS(3, 12, 9); LFS(4, 16, 9); LFS(5, 20, 9);
        MR(3, 30); LWZ(10, 0, 30); LWZ(6, 0x10, 10); LI(10, c->nx); MTCTR(6); BCTRL;
        /* vtable +0 with the flag word */
        MR(4, 29); MR(3, 30); VCALL(30, 0, 5);
        /* walls: +8 vertices, +4 count, +0xC edges, then 82555860 */
        LA(3, walls); LWZ(10, 0xC, 31); ADD(10, 10, 31); STW(10, 8, 3); LI(10, c->ne); STW(10, 4, 3);
        LWZ(10, 0x10, 31); ADD(10, 10, 31); STW(10, 0xC, 3); FARCALL(setwalls);
        if (c->nt2) {
            /* 0.56: the second mesh as MK's start sets it (82646A14): SetMesh(mesh2, part 5, nv2,
             * part 6, nt2, height2), SetGrid with no grid, list +0x80 / +0x84 none, its walls
             * (parts 7 / 8) on the second outline */
            LWZ(9, 0x18, 31); LWZ(10, 0x14, 31); LI(7, c->nt2); ADD(6, 9, 31); LI(5, c->nv2); ADD(4, 10, 31);
            LA(29, mesh2); MR(3, 29); POOL(9); LFS(1, 44, 9); LWZ(11, 0, 29); LWZ(11, 8, 11); MTCTR(11); BCTRL;
            LI(8, 0); STW(8, 0x54, 1); LI(10, 0); LI(7, 0); LI(4, 0); MR(3, 29);
            POOL(9); LFS(1, 24, 9); LFS(2, 28, 9); LFS(3, 32, 9); LFS(4, 36, 9); LFS(5, 40, 9);
            LWZ(11, 0, 29); LWZ(6, 0x10, 11); MTCTR(6); BCTRL;
            LI(11, 0); STW(11, 0x84, 29); STW(11, 0x80, 29);
            LA(3, outline); LWZ(10, 0x1C, 31); ADD(10, 10, 31); STW(10, 8, 3); LI(10, c->ne2); STW(10, 4, 3);
            LWZ(10, 0x20, 31); ADD(10, 10, 31); STW(10, 0xC, 3); FARCALL(setwalls);
        } else {
            /* the second mesh: empty */
            LA(31, mesh2); LI(7, 0); LI(6, 0); LI(5, 0); LI(4, 0); MR(3, 31); LWZ(11, 0, 31); LWZ(10, 8, 11);
            POOL(9); LFS(1, 24, 9); MTCTR(10); BCTRL;
            LI(8, 0); STW(8, 0x54, 1); LI(10, 0); LI(7, 0); LI(4, 0);
            POOL(9); LFS(1, 24, 9); LFS(2, 28, 9); LFS(3, 32, 9); LFS(4, 36, 9); LFS(5, 40, 9);
            LWZ(11, 0, 31); LWZ(6, 0x10, 11); MR(3, 31); MTCTR(6); BCTRL;
            /* the outline: empty */
            LI(11, 0); STW(11, 0x80, 31); STW(11, 0x84, 31);
            LA(3, outline); LI(11, 0); STW(11, 8, 3); STW(11, 0xC, 3); STW(11, 4, 3); FARCALL(setwalls);
        }
        EMIT(PpcD(14, 1, 1, 0x90));                         /* addi r1, r1, 0x90 */
        LWZ(12, -8, 1); EMIT(0x7D8803A6);                   /* mtlr r12 */
        EMIT(PpcD(58, 29, 1, -0x20)); EMIT(PpcD(58, 30, 1, -0x18)); EMIT(PpcD(58, 31, 1, -0x10));  /* ld */
        EMIT(0x4E800020);                                   /* blr */
    }
    pv[0] = c->height; pv[1] = c->x0; pv[2] = c->x0 + c->nx * c->cell; pv[3] = c->z0;
    pv[4] = c->z0 + c->nz * c->cell; pv[5] = c->cell;
    for (k = 6; k < 11; k++) pv[k] = 0.0f;
    pv[11] = c->height2;
    for (k = 0; k < 12; k++) w[n++] = *(DWORD *)&pv[k];
    return n;
#undef POOL
#undef EMIT
#undef LA
#undef LI
#undef LWZ
#undef STW
#undef LFS
#undef ADD
#undef MR
#undef MTCTR
#undef BCTRL
#undef VCALL
#undef FARCALL
}
#pragma optimize("", on)

#include "newstage.c"

/* entry i's files into the game's stage file table; every other stage (and RANDOM's
 * pick) loads the disc's. A free stage gets entry i's collision start (or none). */
static void ApplyStageFiles(DWORD i)
{
    DWORD id = s_stage_list[i * 16], k;
    NsReady();
    RestoreStageFiles();
    if (!s_any_files || id >= NUM_STAGE_IDS || s_stage_files[i][0] == FILE_NONE) return;
    for (k = 0; k < 2; k++) G16(G_STAGE_FILES + id * 4 + k * 2) = s_stage_files[i][k];
    {   /* 0.62: grid = lines */
        DWORD used = 0;
        for (k = 0; k < s_grid_n; k++)
            if (s_grids[k].entry == i && !ApplyGrid(i, k, &used))
                Log("stage %s: grid float at %08X is not the expected lis / lfs - not changed", s_stage_code[i],
                    COLL_GRID_SITES[s_grids[k].site].lfs);
    }
    for (k = 0; k < s_count_n && s_count_live_n < MAX_LIVE; k++) {   /* 0.60: count = lines */
        DWORD a, w;
        if (s_counts[k].entry != i) continue;
        a = T(COLL_COUNT_SITES[s_counts[k].site].addr);
        w = G32(a);
        if (a == (DWORD)s_scratch || (w >> 26) != 14 || ((w >> 16) & 0x1F) != 0
            || (w & 0xFFFF) != COLL_COUNT_SITES[s_counts[k].site].orig) {
            Log("stage %s: count at %08X is not the expected li %u (%08X) - not raised", s_stage_code[i],
                COLL_COUNT_SITES[s_counts[k].site].addr, COLL_COUNT_SITES[s_counts[k].site].orig, w);
            continue;
        }
        s_count_live[s_count_live_n] = a;
        s_count_word[s_count_live_n++] = w;
        WriteCode(a, (w & 0xFFFF0000) | s_counts[k].val);
    }
    if (s_free_slot[id]) {
        DWORD start = T(STAGE_NO_COLL);
        if (s_has_coll[i]) {
            static DWORD code[COLL_CODE_WORDS];
            DWORD at = (DWORD)CollStartCode, n = BuildCollStart(at, &s_stage_coll[i], code);
            if (n && n <= COLL_CODE_WORDS) {
                for (k = 0; k < n; k++) WriteCode(at + 4 * k, code[k]);
                start = at;
            } else {
                Log("stage %s: collision start not built (%u words, a game address unknown on this build?)",
                    s_stage_code[i], n);
            }
        }
        if (G32(s_free_slot[id]) != start) WriteCode(s_free_slot[id], start);
        if ((s_move_n[i] || s_fence_n[i] || s_water[i].mem) && s_upd_slot[id] && s_robj_base[id]) {
            s_mover_entry = (long)i; s_mover_id = (long)id; s_mover_t = 0;
            WriteCode(s_upd_slot[id], (DWORD)MoverFrame);
            s_pc_n = 0;
            memset(s_xrobj, 0, sizeof s_xrobj);
            if (s_draw_slot[id] && G32(s_draw_slot[id]) == s_draw_orig[id])
                WriteCode(s_draw_slot[id], (DWORD)DrawFrame);   /* 0.88: remains + debris */
        }
    }
}

/* the size a stage's load books for one of its files: raised to a mods-folder file */
static void BookStageSize(DWORD e, DWORD which)
{
    DWORD i, need = (s_files[s_stage_files[e][which] - MOD_FILE_BASE].size + 0x10) & ~0xFu;
    for (i = 0; i < sizeof STAGE_SIZE_SITES / sizeof STAGE_SIZE_SITES[0]; i++) {
        DWORD a, b, cur;
        if (_stricmp(STAGE_SIZE_SITES[i].code, s_stage_code[e]) || STAGE_SIZE_SITES[i].dat != which) continue;
        a = G32(T(STAGE_SIZE_SITES[i].lis));
        b = G32(T(STAGE_SIZE_SITES[i].ori));
        cur = (a & 0xFFFF) << 16 | (b & 0xFFFF);
        if ((a >> 26) != 15 || (b >> 26) != 24 || (cur != STAGE_SIZE_SITES[i].size && cur < need)) {
            Log("stage %s: its %s booking at %08X is not the expected lis / ori (%08X %08X) - file size not booked",
                s_stage_code[e], which ? "dat" : "tpr", T(STAGE_SIZE_SITES[i].lis), a, b);
            return;
        }
        if (need <= cur) return;  /* fits in what is booked */
        WriteCode(T(STAGE_SIZE_SITES[i].lis), (a & 0xFFFF0000) | (need >> 16));
        WriteCode(T(STAGE_SIZE_SITES[i].ori), (b & 0xFFFF0000) | (need & 0xFFFF));
        Log("stage %s: %s booking 0x%X -> 0x%X", s_stage_code[e], which ? "dat" : "tpr", cur, need);
        return;
    }
}

/* after the manifest: free stages get a collision start, bigger files their booking */
static void PatchStageFiles(void)
{
    DWORD e, i;
    if (s_nsCardN) NsCardRects();
    for (i = 0; i < s_nsCardN && s_nsCardsOn; i++)
        if (s_nsCard[i].entry < s_num_stages) {
            BYTE *p = &s_stage_list[s_nsCard[i].entry * 16];
            p[4] = 0, p[5] = 8, p[6] = 0, p[7] = (BYTE)(NS_RECTS + 2 * i);
            p[8] = 0, p[9] = 8, p[10] = 0, p[11] = (BYTE)(NS_RECTS + 2 * i + 1);
        }
    for (e = RETAIL_STAGES; e < s_num_stages; e++) {
        DWORD id = s_stage_list[e * 16];
        if (s_stage_files[e][0] == FILE_NONE) continue;
        if (IsFreeStage(id)) {
            for (i = 0; i < sizeof FREE_STAGES / sizeof FREE_STAGES[0]; i++) {
                DWORD vt, slot, fn, none;
                if (FREE_STAGES[i].id != id) continue;
                vt = T(FREE_STAGES[i].vtable);
                none = T(STAGE_NO_COLL);
                /* the right table on this build: every stage class starts with 8257FCD0 */
                if (vt == (DWORD)s_scratch || none == (DWORD)s_scratch || G32(vt) != T(0x8257FCD0)) {
                    Log("stage %s (free id %02X): its stage class was not found on this build - no collision start",
                        s_stage_code[e], id);
                    continue;
                }
                if ((s_move_n[e] || s_fence_n[e] || s_water[e].mem) && !s_upd_slot[id]) {
                    /* 0.57: the frame update stub and the class's render objects (+0x0C) */
                    DWORD up = G32(vt + 0x18), f0c = G32(vt + 0x0C);
                    if ((up >> 24) == 0x82 && G32(up) == 0x4E800020 && (f0c >> 24) == 0x82
                        && G32(f0c + 0x10) >> 16 == 0x3D60 && G32(f0c + 0x14) >> 16 == 0x3B60
                        && G32(f0c + 0x18) >> 16 == 0x3BAB && G32(f0c + 0x1C) >> 16 == 0x3D60
                        && G32(f0c + 0x28) >> 16 == 0x3BCB && CodeIs(0x8254A738, 0x7D8802A6)) {
                        s_upd_slot[id] = vt + 0x18;
                        s_upd_stub[id] = up;
                        s_robj_base[id] = AddiPair(G32(f0c + 0x10), G32(f0c + 0x18));
                        s_robj_list[id] = AddiPair(G32(f0c + 0x1C), G32(f0c + 0x28));
                        s_robj_n[id] = G32(f0c + 0x14) & 0xFFFF;
                        {   /* 0.88: the class draw (+0x1C) is the plain list loop - debris / remains go after it */
                            DWORD dr = G32(vt + 0x1C), j2, ok = 0;
                            for (j2 = 0; j2 < s_fence_n[e]; j2++) ok |= s_fences[e][j2].broken != 0xFFFF;
                            if ((ok || s_debris_n[e] || s_water[e].mem) && (dr >> 24) == 0x82 && G32(dr) == 0x7D8802A6
                                && CodeIs(0x8254C9C0, 0x7D8802A6) && CodeIs(0x825537DC, 0x817F0070)) {
                                s_draw_slot[id] = vt + 0x1C;
                                s_draw_orig[id] = dr;
                            }
                        }
                        Log("stage %s (free id %02X): move = on, %u render objects at %08X (list %08X)",
                            s_stage_code[e], id, s_robj_n[id], s_robj_base[id], s_robj_list[id]);
                    } else {
                        Log("stage %s (free id %02X): its frame update / render objects are not the expected code - move = off",
                            s_stage_code[e], id);
                    }
                }
                slot = vt + 0x3C;
                fn = G32(slot);
                if (((fn >> 24) == 0x82 && G32(fn) == 0x4E800020) || fn == none) {  /* blr: the empty stub */
                    WriteCode(slot, none);
                    s_free_slot[id] = slot;
                    Log("stage %s (free id %02X): %s", s_stage_code[e], id, s_has_coll[e]
                        ? "its own collision (collision =) when picked" : "collision start = none (endless flat floor)");
                } else {
                    Log("stage %s (free id %02X): keeps its own collision start %08X%s", s_stage_code[e], id, fn,
                        s_has_coll[e] ? " (collision = ignored: the stage's code reads its dat itself)" : "");
                }
            }
        } else {
            BookStageSize(e, 0);
            BookStageSize(e, 1);
        }
    }
}

static void InitStageList(void)
{
    DWORD i;
    for (i = 0; i < RETAIL_STAGES * 16; i++) s_stage_list[i] = G8(G_STAGE_LIST + i);
    memset(s_stage_files, 0xFF, sizeof s_stage_files);
    memset(s_stage_code, 0, sizeof s_stage_code);
    for (i = 0; i < NUM_STAGE_IDS; i++) {
        s_disc_files[i][0] = G16(G_STAGE_FILES + i * 4);
        s_disc_files[i][1] = G16(G_STAGE_FILES + i * 4 + 2);
    }
    s_any_files = FALSE;
    memset(s_stage_variant, 0xFF, sizeof s_stage_variant);
    memset(s_stage_event, 0, sizeof s_stage_event);
    memset(s_stage_story, 0xFF, sizeof s_stage_story);
    s_any_story = FALSE;
    s_any_event = FALSE;
    s_any_variant = FALSE;
    s_num_stages = RETAIL_STAGES;
    s_nsN = s_nsCardN = 0;
    s_count_n = s_count_pend_n = 0;
    s_grid_n = s_grid_pend_n = 0;
}

/* the retail entry of a stage id, or NULL */
static const BYTE *RetailStageEntry(DWORD id)
{
    DWORD i;
    for (i = 0; i < RETAIL_STAGES; i++)
        if (s_stage_list[i * 16] == id) return &s_stage_list[i * 16];
    return NULL;
}

typedef struct StageEntry {
    char name[48];
    char stage[8];    /* stage = MK2 */
    char picture[8];  /* picture = MK: whose thumbnail and name to show */
    BOOL tag;         /* tag = 1: also offered in tag/team */
    long variant;     /* variant = N: the story version (82FCC8E7), -1 = the stage's own */
    long hel_event;   /* hel_event = 1 | 2: HEL's story event, 0 = none */
    long story_set, story_step;  /* story = SET STEP: the story state HEL/TC code sees, -1 none */
    char tpr[64], dat[64];       /* tpr = / dat = the stage's own files in the mods folder */
    char coll[160];              /* collision = (a free stage's own collision, from the Blender plugin) */
    char coll2[96];              /* collision2 = nv2 nt2 ne2 height2: its second mesh (MK's ceiling) */
    char move[16][48];           /* move = lines: objects a free stage's frame update floats around */
    DWORD move_n;
    char fence[30][128];         /* fence = lines: breakable fences (state bit, panel object, line, 0.88: broken object, place) */
    DWORD fence_n;
    char water[160];             /* water = (0.89) */
    char debris[32][48];         /* debris = lines (0.88) */
    DWORD debris_n;
} StageEntry;

#pragma optimize("s", on)   /* small: runs once, when the game starts */
static BOOL AddStage(const StageEntry *s)
{
    DWORD k_;
    BOOL own = s->tpr[0] || s->dat[0];
    long id, pic;
    const BYTE *from;
    BYTE *e;
    if (!_stricmp(s->stage, "NEW")) {           /* 1.11: a stage number of its own (newstage.c) */
        NsStage *n = NsAdd(s->name, s->tpr, s->dat, s->coll);
        if (!n) return FALSE;
        if (s->move_n || s->fence_n || s->debris_n || s->water[0]) Log("[%s] move, fence, debris and water do not work on a new stage - ignored", s->name);
        s_any_files = s_any_variant = TRUE;
        if (s_nsKey[NK_SELECT] && s_nsKey[NK_SELECT][0] == '0') return TRUE;
        if (s_num_stages >= MAX_STAGES) return Log("[%s] more than %d stages", s->name, MAX_STAGES), FALSE;
        pic = s->picture[0] ? StageId(s->picture) : -1;
        from = pic >= 0 ? RetailStageEntry((DWORD)pic) : NULL;
        if (!from) from = RetailStageEntry(0xFF);
        e = &s_stage_list[s_num_stages * 16];
        memcpy(e, from, 16);
        e[0] = NS_IDS[s_nsN - 1], e[1] = (BYTE)(s->tag != 0), e[2] = 0;
        e[0xC] = e[0xD] = e[0xE] = 0, e[0xF] = 3;
        strcpy(s_stage_code[s_num_stages], "NEW");
        s_stage_files[s_num_stages][0] = n->files[0], s_stage_files[s_num_stages][1] = n->files[1];
        s_move_n[s_num_stages] = 0;
        NsCardAdd(s->name, s_num_stages);
        n->entry = s_num_stages++;
        return TRUE;
    }
    id = StageIdOf(s->stage, own);
    if (id < 0) return Log("[%s] no stage %s (codes: DS BO TC MK NY TS CP RN PRO KYO MK2 AQU SAF BRI POL NY2 TS2 KYN DAN RAY HEL BAB TCR KYR;%s)", s->name, s->stage,
                           own ? "" : " with tpr = / dat = also MDL GL1 WAL WL2 LOB ST MT SNW"), FALSE;
    if (s_num_stages >= MAX_STAGES) return Log("[%s] more than %d stages", s->name, MAX_STAGES), FALSE;
    if (!own && IsFreeStage((DWORD)id))
        return Log("[%s] stage %s has no files on the disc: give it tpr = and dat =", s->name, s->stage), FALSE;
    strncpy(s_stage_code[s_num_stages], s->stage, sizeof s_stage_code[0] - 1);
    if (own) {
        if (!s->tpr[0] || !s->dat[0]) return Log("[%s] a stage with its own files needs both tpr = and dat =", s->name), FALSE;
        if (!AddModFile(s->tpr, &s_stage_files[s_num_stages][0]) || !AddModFile(s->dat, &s_stage_files[s_num_stages][1]))
            return FALSE;
        s_any_files = TRUE;
        Log("[%s] stage %s files: %s, %s", s->name, s->stage, s->tpr, s->dat);
    }
    s_move_n[s_num_stages] = 0;
    for (k_ = 0; k_ < s->move_n; k_++) {
        /* move = obj radius yamp period_xz period_y phase: the object circles `radius` m
         * around its place in x / z every period_xz frames and bobs yamp m every period_y */
        double w[6];
        const char *q = s->move[k_];
        char *qe;
        DWORD n_;
        for (n_ = 0; n_ < 6; n_++) {
            while (*q == ' ' || *q == '\t' || *q == ',') q++;
            w[n_] = strtod(q, &qe);
            if (qe == q) return Log("[%s] move needs 6 numbers: obj radius yamp period_xz period_y phase", s->name), FALSE;
            q = qe;
        }
        if (!IsFreeStage((DWORD)id)) {
            Log("[%s] move = only works on a free stage (MDL GL1 WAL WL2 ST MT SNW) - ignored", s->name);
            break;
        }
        if (w[0] < 0 || w[0] > 999 || w[3] < 1 || w[4] < 1)
            return Log("[%s] move numbers out of range", s->name), FALSE;
        {
            MoveParams *mv = &s_moves[s_num_stages][s_move_n[s_num_stages]++];
            mv->obj = (WORD)w[0]; mv->r = (float)w[1]; mv->ya = (float)w[2];
            mv->wxz = (float)(6.2831853 / w[3]); mv->wy = (float)(6.2831853 / w[4]);
            mv->ph = (float)(w[5] * 0.017453293);
        }
    }
    if (s_move_n[s_num_stages])
        Log("[%s] %u moving objects (move =)", s->name, s_move_n[s_num_stages]);
    memset(&s_water[s_num_stages], 0, sizeof s_water[0]);
    if (s->water[0]) {
        WaterParams *w = &s_water[s_num_stages];
        char file[64], *q;
        DWORD n_, sz = 0;
        float v[11];
        w->obj = strtoul(s->water, &q, 10);
        while (*q == ' ' || *q == '\t') q++;
        for (n_ = 0; *q && *q != ' ' && *q != '\t' && n_ < sizeof file - 1; n_++) file[n_] = *q++;
        file[n_] = 0;
        if (!n_ || !ParseFloats(q, v, 11))
            return Log("[%s] water needs: obj file alpha scale_x scale_y fresnel shine lx ly lz r g b", s->name), FALSE;
        if (!IsFreeStage((DWORD)id)) Log("[%s] water = only works on a free stage - ignored", s->name);
        else if (!FileSize(file, &sz) || sz != WATER_BYTES) Log("[%s] water: %s is not a water file - no water", s->name, file);
        else {
            w->mem = (DWORD)XPhysicalAlloc(WATER_BYTES, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE);
            if (w->mem && ReadWhole(file, (void *)w->mem, WATER_BYTES) != WATER_BYTES) { XPhysicalFree((void *)w->mem); w->mem = 0; }
            for (n_ = 0; n_ < 4; n_++) w->p[n_] = v[n_];
            w->p[12] = v[4];
            for (n_ = 0; n_ < 3; n_++) { w->p[4 + n_] = v[5 + n_]; w->p[8 + n_] = v[8 + n_]; }
            Log("[%s] water: object %u, %s%s", s->name, w->obj, file, w->mem ? "" : " - no memory, no water");
        }
    }
    s_fence_n[s_num_stages] = 0;
    for (k_ = 0; k_ < s->fence_n; k_++) {
        double w[15];
        const char *q = s->fence[k_];
        char *qe;
        DWORD n_, got = 0;
        for (n_ = 0; n_ < 15; n_++) {
            while (*q == ' ' || *q == '\t' || *q == ',') q++;
            w[n_] = strtod(q, &qe);
            if (qe == q) break;
            got++;
            q = qe;
        }
        if (got != 6 && got != 7 && got != 14)
            return Log("[%s] fence needs 6 numbers (bit obj x1 z1 x2 z2), 7 (+ broken object) or 14 "
                       "(+ broken ox oy oz ax az nx nz)", s->name), FALSE;
        if (!IsFreeStage((DWORD)id)) {
            Log("[%s] fence = only works on a free stage - ignored", s->name);
            break;
        }
        if (w[0] < 1 || w[0] > 31 || w[1] < 0 || w[1] > 999)
            return Log("[%s] fence bit must be 1-31", s->name), FALSE;
        {
            FenceParams *f = &s_fences[s_num_stages][s_fence_n[s_num_stages]++];
            f->bit = (DWORD)w[0]; f->obj = (DWORD)w[1];
            f->x1 = (float)w[2]; f->z1 = (float)w[3]; f->x2 = (float)w[4]; f->z2 = (float)w[5];
            f->broken = got >= 7 && w[6] >= 0 && w[6] < 999 ? (DWORD)w[6] : 0xFFFF;
            f->has_pos = got == 14;
            if (f->has_pos) {
                f->ox = (float)w[7]; f->oy = (float)w[8]; f->oz = (float)w[9];
                f->ax = (float)w[10]; f->az = (float)w[11]; f->nx = (float)w[12]; f->nz = (float)w[13];
            }
        }
    }
    if (s_fence_n[s_num_stages])
        Log("[%s] %u breakable fences (fence =)", s->name, s_fence_n[s_num_stages]);
    s_debris_n[s_num_stages] = 0;
    for (k_ = 0; k_ < s->debris_n && IsFreeStage((DWORD)id); k_++) {
        float w[4];
        const char *q = s->debris[k_];
        char *qe;
        DWORD n_;
        for (n_ = 0; n_ < 4; n_++) {
            while (*q == ' ' || *q == '\t' || *q == ',') q++;
            w[n_] = (float)strtod(q, &qe);
            if (qe == q) return Log("[%s] debris needs 4 numbers: obj ox oy oz", s->name), FALSE;
            q = qe;
        }
        if (w[0] < 0 || w[0] > 999) return Log("[%s] debris object out of range", s->name), FALSE;
        {
            DebrisParams *dp = &s_debris[s_num_stages][s_debris_n[s_num_stages]++];
            dp->obj = (WORD)w[0]; dp->ox = w[1]; dp->oy = w[2]; dp->oz = w[3];
        }
    }
    if (s_debris_n[s_num_stages])
        Log("[%s] %u debris pieces (debris =)", s->name, s_debris_n[s_num_stages]);
    s_has_coll[s_num_stages] = 0;
    if (s->coll[0]) {
        /* offset nv nt ne x0 z0 cell nx nz height */
        CollParams *c = &s_stage_coll[s_num_stages];
        const char *p = s->coll;
        char *end;
        double v[10];
        DWORD k;
        for (k = 0; k < 10; k++) {
            while (*p == ' ' || *p == 9 || *p == ',') p++;
            if (k == 0 || (k >= 1 && k <= 3) || k == 7 || k == 8) v[k] = (double)strtoul(p, &end, 0);
            else v[k] = strtod(p, &end);
            if (end == p) return Log("[%s] collision needs 10 numbers: offset nv nt ne x0 z0 cell nx nz height", s->name), FALSE;
            p = end;
        }
        c->offset = (DWORD)v[0]; c->nv = (DWORD)v[1]; c->nt = (DWORD)v[2]; c->ne = (DWORD)v[3];
        c->x0 = (float)v[4]; c->z0 = (float)v[5]; c->cell = (float)v[6]; c->nx = (DWORD)v[7]; c->nz = (DWORD)v[8];
        c->height = (float)v[9];
        if (!own || !IsFreeStage((DWORD)id))
            return Log("[%s] collision = is for a free stage with its own files (WAL, WL2, MDL, ...)", s->name), FALSE;
        if (c->nv > 0x7FFF || c->nt > 0x7FFF || c->ne > 0x7FFF || c->nx > 0x7FFF || c->nz > 0x7FFF || c->cell <= 0.0f)
            return Log("[%s] collision numbers out of range", s->name), FALSE;
        s_has_coll[s_num_stages] = 1;
        c->mask = 1;
        for (k = 0; k < s_fence_n[s_num_stages]; k++) c->mask |= 1u << s_fences[s_num_stages][k].bit;
        Log("[%s] collision: section 0x%X, %u vertices, %u triangles, %u wall edges, grid %u x %u", s->name,
            c->offset, c->nv, c->nt, c->ne, c->nx, c->nz);
        c->nv2 = c->nt2 = c->ne2 = 0;
        c->height2 = 0.0f;
        if (s->coll2[0]) {
            /* 0.56: the section's parts 5-8 = a second mesh (no grid) and its walls, as MK's start
             * sets them (82646A14): MK's ceiling, DOA2's secondary floor (areas 0A / 0D) */
            double w[4];
            p = s->coll2;
            for (k = 0; k < 4; k++) {
                while (*p == ' ' || *p == '\t' || *p == ',') p++;
                if (k < 3) w[k] = (double)strtoul(p, &end, 0);
                else w[k] = strtod(p, &end);
                if (end == p) return Log("[%s] collision2 needs 4 numbers: nv2 nt2 ne2 height2", s->name), FALSE;
                p = end;
            }
            if (w[0] > 0x7FFF || w[1] > 0x7FFF || w[2] > 0x7FFF)
                return Log("[%s] collision2 numbers out of range", s->name), FALSE;
            c->nv2 = (DWORD)w[0]; c->nt2 = (DWORD)w[1]; c->ne2 = (DWORD)w[2]; c->height2 = (float)w[3];
            Log("[%s] collision2: second mesh %u vertices, %u triangles, %u wall edges", s->name, c->nv2, c->nt2, c->ne2);
        }
    }
    /* the picture: the named stage, else the stage itself, else RANDOM's */
    pic = s->picture[0] ? StageId(s->picture) : id;
    if (s->picture[0] && pic < 0) return Log("[%s] picture: no stage %s", s->name, s->picture), FALSE;
    from = RetailStageEntry((DWORD)pic);
    if (!from) from = RetailStageEntry(0xFF);
    if (s->picture[0] && pic != id && !RetailStageEntry((DWORD)pic))
        return Log("[%s] picture: %s is not on the select screen", s->name, s->picture), FALSE;
    e = &s_stage_list[s_num_stages * 16];
    memcpy(e, from, 16);
    e[0] = (BYTE)id;
    e[1] = (BYTE)(s->tag != 0);
    e[2] = 0;  /* meaning unknown (set on PRO SAF CP DS RANDOM): left off */
    e[0xC] = e[0xD] = e[0xE] = 0;
    e[0xF] = 3;
    if (s->hel_event) {
        if (id != 0x25) return Log("[%s] hel_event is for stage = HEL", s->name), FALSE;
        if (s->hel_event != 1 && s->hel_event != 2) return Log("[%s] hel_event must be 1 or 2", s->name), FALSE;
        /* 0.9's events, now as story states (HEL's round start checked set 6, step 7 / 0) */
        s_stage_story[s_num_stages][0] = 6;
        s_stage_story[s_num_stages][1] = s->hel_event == 1 ? 7 : 0;
        s_any_story = TRUE;
    }
    if (s->story_set >= 0) {
        if (id != 0x25 && id != 0x0D) return Log("[%s] story is for stage = HEL or TC", s->name), FALSE;
        if (s->story_set > 255 || s->story_step < 0 || s->story_step > 255)
            return Log("[%s] story needs two numbers 0-255 (set step)", s->name), FALSE;
        s_stage_story[s_num_stages][0] = (BYTE)s->story_set;
        s_stage_story[s_num_stages][1] = (BYTE)s->story_step;
        s_any_story = TRUE;
    }
    if (s_stage_story[s_num_stages][0] != 0xFF)
        Log("[%s] story state: set %u, ladder step %u", s->name, s_stage_story[s_num_stages][0],
            s_stage_story[s_num_stages][1]);
    if (s->variant >= 0) {
        if (s->variant > 7) return Log("[%s] variant must be 0-7", s->name), FALSE;
        s_stage_variant[s_num_stages] = (BYTE)s->variant;
        s_any_variant = TRUE;
    }
    Log("[%s] stage %s (id %02X) -> select entry %u%s%s", s->name, s->stage, id, s_num_stages,
        s->tag ? ", tag/team" : "", s->variant >= 0 ? ", story variant" : "");
    if (s->variant >= 0) Log("[%s] variant %d", s->name, (int)s->variant);
    if (NsCardAdd(s->name, s_num_stages)) s_any_files = TRUE;   /* 1.12: its own name and picture; brings the stage hooks */
    s_num_stages++;
    return TRUE;
}
#pragma optimize("", on)

static char *s_manifest;  /* doa4lr.ini as read, any size */

/* [options] section of the manifest */
static BOOL s_opt_alpha;   /* alpha_select = 1: Alpha-152 on the select grid */
static BOOL s_opt_trace;   /* trace = 1: log file reads and character requests */
static BOOL s_opt_hidden;  /* hidden_costumes = 1: the disc's unused costumes on the select screen */
static char *s_manifest_work;

static BOOL ParseBool(const char *val, BOOL *out)
{
    if (!strcmp(val, "1")) *out = TRUE;
    else if (!strcmp(val, "0")) *out = FALSE;
    else return FALSE;
    return TRUE;
}

/* One pass over the manifest (parsed in place, so each pass gets a fresh copy). With
 * add = FALSE only [options] is read. Returns the number of costumes, -1 on any error. */
#pragma optimize("s", on)   /* small: runs once, when the game starts */
static long ParseManifest(char *p, BOOL add)
{
    /* 0.57.1: static, not on the stack - with the move / fence lines Costume and StageEntry
     * grew ~2.7 KB each and the plugin thread's default stack overflowed at boot (black screen) */
    static Costume cur;
    long added = 0;
    BOOL have = FALSE, options = FALSE;
    memset(&cur, 0, sizeof cur);
    memset((void *)s_nsKey, 0, sizeof s_nsKey);
    s_count_pend_n = 0;
    s_grid_pend_n = 0;
    for (;;) {
        BOOL eof = !*p;
        char *line = p, *eq, *key, *val;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
        if ((eq = strchr(line, ';')) != NULL) *eq = 0;
        line = Trim(line);
        if (eof || *line == '[') {
            if (have && !options && add) {
                if (cur.stage[0]) {
                    static StageEntry st;
                    memset(&st, 0, sizeof st);
                    strncpy(st.name, cur.name, sizeof st.name - 1);
                    strncpy(st.stage, cur.stage, sizeof st.stage - 1);
                    strncpy(st.picture, cur.picture, sizeof st.picture - 1);
                    st.tag = cur.stage_tag;
                    st.variant = cur.stage_variant;
                    st.hel_event = cur.hel_event;
                    st.story_set = cur.story_set;
                    st.story_step = cur.story_step;
                    strncpy(st.tpr, cur.tpr, sizeof st.tpr - 1);
                    strncpy(st.dat, cur.dat, sizeof st.dat - 1);
                    strncpy(st.coll, cur.coll, sizeof st.coll - 1);
                    strncpy(st.coll2, cur.coll2, sizeof st.coll2 - 1);
                    memcpy(st.move, cur.move, sizeof st.move);
                    st.move_n = cur.move_n;
                    memcpy(st.fence, cur.fence, sizeof st.fence);
                    st.fence_n = cur.fence_n;
                    memcpy(st.debris, cur.debris, sizeof st.debris);
                    st.debris_n = cur.debris_n;
                    memcpy(st.water, cur.water, sizeof st.water);
                    if (!AddStage(&st)) return -1;
                    if (s_count_pend_n) {   /* 0.60: count = lines of the entry just added */
                        DWORD k, m;
                        for (k = 0; k < s_count_pend_n; k++) {
                            for (m = 0; m < sizeof COLL_COUNT_SITES / sizeof COLL_COUNT_SITES[0]; m++)
                                if (COLL_COUNT_SITES[m].addr == s_count_pend[k].addr) break;
                            if (m == sizeof COLL_COUNT_SITES / sizeof COLL_COUNT_SITES[0])
                                return Log("[%s] count: %08X is not a stage's collision count", cur.name,
                                           s_count_pend[k].addr), -1;
                            if (s_count_n >= 256) return Log("[%s] more than 256 count = lines in all", cur.name), -1;
                            s_counts[s_count_n].entry = (BYTE)(s_num_stages - 1);
                            s_counts[s_count_n].site = (WORD)m;
                            s_counts[s_count_n++].val = s_count_pend[k].val;
                            Log("[%s] count at %08X: %u -> %u", cur.name, s_count_pend[k].addr,
                                COLL_COUNT_SITES[m].orig, s_count_pend[k].val);
                        }
                        s_count_pend_n = 0;
                    }
                    if (s_grid_pend_n) {    /* 0.62: grid = lines of the entry just added */
                        DWORD k, m;
                        for (k = 0; k < s_grid_pend_n; k++) {
                            for (m = 0; m < sizeof COLL_GRID_SITES / sizeof COLL_GRID_SITES[0]; m++)
                                if (COLL_GRID_SITES[m].lfs == s_grid_pend[k].addr) break;
                            if (m == sizeof COLL_GRID_SITES / sizeof COLL_GRID_SITES[0])
                                return Log("[%s] grid: %08X is not a stage's collision grid float", cur.name,
                                           s_grid_pend[k].addr), -1;
                            if (s_grid_n >= 64) return Log("[%s] more than 64 grid = lines in all", cur.name), -1;
                            s_grids[s_grid_n].entry = (BYTE)(s_num_stages - 1);
                            s_grids[s_grid_n].site = (WORD)m;
                            s_grids[s_grid_n++].val = s_grid_pend[k].val;
                            Log("[%s] grid float at %08X: %d/1000 -> %d/1000", cur.name, s_grid_pend[k].addr,
                                (int)(*(const float *)&COLL_GRID_SITES[m].bits * 1000.0f), (int)(s_grid_pend[k].val * 1000.0f));
                        }
                        s_grid_pend_n = 0;
                    }
                } else {
                    /* a costume that cannot be added is left out, the others still load */
                    if (AddCostume(&cur)) added++;
                    else Log("[%s] left out", cur.name);
                }
            }
            if (eof) break;
            memset(&cur, 0, sizeof cur);
    memset((void *)s_nsKey, 0, sizeof s_nsKey);
            s_count_pend_n = 0;
            s_grid_pend_n = 0;
            cur.char_id = -1;
            cur.stage_variant = -1;
            cur.story_set = cur.story_step = -1;
            if ((eq = strchr(line, ']')) == NULL) return Log("%s: missing ]", g_ini), -1;
            *eq = 0;
            strncpy(cur.name, Trim(line + 1), sizeof cur.name - 1);
            options = !_stricmp(cur.name, "options") || !_stricmp(cur.name, "bgm") || !_stricmp(cur.name, "song_names");
            have = TRUE;
            continue;
        }
        if (!*line) continue;
        if ((eq = strchr(line, '=')) == NULL || !have) return Log("%s: expected [name] or key = value", g_ini), -1;
        *eq = 0;
        key = Trim(line);
        val = Trim(eq + 1);
        if (options && !_stricmp(cur.name, "bgm")) {
            BgmIniKey(key, val);
            continue;
        }
        if (options && !_stricmp(cur.name, "song_names")) {
            SongNameIniKey(key, val);
            continue;
        }
        if (options && !_stricmp(key, "versus_music")) {
            DWORD m;
            for (m = 0; m < VM_COUNT && _stricmp(val, VM_NAME[m]); m++) {}
            if (m == VM_COUNT) return Log("[options] versus_music is playlist, p1, p2 or random"), -1;
            s_opt_vmusic = m;
            continue;
        }
        if (options && !_stricmp(key, "costume_rows")) {
            char *end;
            long n = strtol(val, &end, 10);
            if (!*val || *end || n < 1 || n > 10) return Log("[options] costume_rows must be 1 to 10"), -1;
            s_opt_cos_rows = (DWORD)n;
            continue;
        }
        if (options) {
            BOOL *opt = !_stricmp(key, "alpha_select")    ? &s_opt_alpha
                      : !_stricmp(key, "trace")           ? &s_opt_trace
                      : !_stricmp(key, "hidden_costumes") ? &s_opt_hidden
                      : !_stricmp(key, "tag_all_stages")  ? &s_opt_tag_stages
                      : !_stricmp(key, "costume_tabs")    ? &s_opt_tabs
                      : !_stricmp(key, "skip_intro")      ? &s_opt_intro
                      : !_stricmp(key, "wet_fighters")    ? &s_opt_wet
                      : !_stricmp(key, "dirty_fighters")  ? &s_opt_dirt
                      : !_stricmp(key, "keep_debris")     ? &s_opt_debris : NULL;
            if (!opt)
                return Log("[options] unknown key %s (hidden_costumes, tag_all_stages, keep_debris, alpha_select, trace, costume_rows, costume_tabs, skip_intro, wet_fighters, dirty_fighters)",
                           key), -1;
            if (!ParseBool(val, opt)) return Log("[options] %s must be 0 or 1", key), -1;
            continue;
        }
        if (!add) continue;
        if (!_stricmp(key, "char")) {
            char *end;
            cur.char_id = strtol(val, &end, 10);
            if (!*val || *end) return Log("[%s] char must be a number", cur.name), -1;
        } else if (!_stricmp(key, "tpr")) strncpy(cur.tpr, val, sizeof cur.tpr - 1);
        else if (!_stricmp(key, "cat")) strncpy(cur.cat, val, sizeof cur.cat - 1);
        else if (!_stricmp(key, "dat")) strncpy(cur.dat, val, sizeof cur.dat - 1);
        else if (!_stricmp(key, "collision")) strncpy(cur.coll, val, sizeof cur.coll - 1);
        else if (!_stricmp(key, "collision2")) strncpy(cur.coll2, val, sizeof cur.coll2 - 1);
        else if (!_stricmp(key, "count")) {
            char *end, *q;
            unsigned long a = strtoul(val, &end, 0), n;
            q = end;
            n = strtoul(q, &end, 0);
            if (end == q || a == 0 || n > 0x7FFF) return Log("[%s] count needs: address count (up to 32767)", cur.name), -1;
            if (s_count_pend_n >= 32) return Log("[%s] more than 32 count = lines", cur.name), -1;
            s_count_pend[s_count_pend_n].addr = a;
            s_count_pend[s_count_pend_n++].val = (WORD)n;
        }
        else if (!_stricmp(key, "grid")) {
            char *end, *q;
            unsigned long a = strtoul(val, &end, 0);
            double v;
            q = end;
            v = strtod(q, &end);
            if (end == q || a == 0 || !(v > -10000.0 && v < 10000.0))
                return Log("[%s] grid needs: address value", cur.name), -1;
            if (s_grid_pend_n >= 16) return Log("[%s] more than 16 grid = lines", cur.name), -1;
            s_grid_pend[s_grid_pend_n].addr = a;
            s_grid_pend[s_grid_pend_n++].val = (float)v;
        }
        else if (!_stricmp(key, "fence")) {
            if (cur.fence_n >= 30) return Log("[%s] more than 30 fence = lines", cur.name), -1;
            strncpy(cur.fence[cur.fence_n++], val, sizeof cur.fence[0] - 1);
        }
        else if (!_stricmp(key, "water")) strncpy(cur.water, val, sizeof cur.water - 1);
        else if (!_stricmp(key, "debris")) {
            if (cur.debris_n >= 32) return Log("[%s] more than 32 debris = lines", cur.name), -1;
            strncpy(cur.debris[cur.debris_n++], val, sizeof cur.debris[0] - 1);
        }
        else if (!_stricmp(key, "move")) {
            if (cur.move_n >= 16) return Log("[%s] more than 16 move = lines", cur.name), -1;
            strncpy(cur.move[cur.move_n++], val, sizeof cur.move[0] - 1);
        }
        else if (!_stricmp(key, "extra_tpr")) strncpy(cur.extra_tpr, val, sizeof cur.extra_tpr - 1);
        else if (!_stricmp(key, "extra_cat")) strncpy(cur.extra_cat, val, sizeof cur.extra_cat - 1);
        else if (!_stricmp(key, "extra")) strncpy(cur.extra_part, val, sizeof cur.extra_part - 1);
        else if (!_stricmp(key, "model")) strncpy(cur.model_part, val, sizeof cur.model_part - 1);
        else if (!_stricmp(key, "hair")) strncpy(cur.hair, val, sizeof cur.hair - 1);
        else if (!_stricmp(key, "stage")) strncpy(cur.stage, val, sizeof cur.stage - 1);
        else if (!_stricmp(key, "picture")) strncpy(cur.picture, val, sizeof cur.picture - 1);
        else if (!_stricmp(key, "story")) {
            float v[2];
            if (!ParseFloats(val, v, 2)) return Log("[%s] story needs two numbers (set step)", cur.name), -1;
            cur.story_set = (long)v[0];
            cur.story_step = (long)v[1];
        }
        else if (!_stricmp(key, "hel_event")) {
            char *end;
            cur.hel_event = strtol(val, &end, 10);
            if (!*val || *end) return Log("[%s] hel_event must be 1 or 2", cur.name), -1;
        }
        else if (!_stricmp(key, "variant")) {
            char *end;
            cur.stage_variant = strtol(val, &end, 10);
            if (!*val || *end) return Log("[%s] variant must be a number", cur.name), -1;
        }
        else if (!_stricmp(key, "tag")) {
            if (!ParseBool(val, &cur.stage_tag)) return Log("[%s] tag must be 0 or 1", cur.name), -1;
        }
        else if (!_stricmp(key, "alpha_look")) {
            if (!ParseBool(val, &cur.alpha_look)) return Log("[%s] alpha_look must be 0 or 1", cur.name), -1;
        }
        else if (!_stricmp(key, "alpha_tint")) {
            if (!ParseFloats(val, cur.tint, 3)) return Log("[%s] alpha_tint needs 3 numbers (r g b)", cur.name), -1;
            cur.has_tint = TRUE;
        } else if (!_stricmp(key, "alpha_aura") || !_stricmp(key, "alpha_refract")) {
            /* r g b, optionally the strength (retail 10) */
            cur.refract[3] = 10.0f;
            if (!ParseFloats(val, cur.refract, 4) && !ParseFloats(val, cur.refract, 3))
                return Log("[%s] %s needs r g b (and optionally a strength)", cur.name, key), -1;
            cur.has_refract = TRUE;
        }
        else if (!_stricmp(key, "material")) {
            /* body|extra OBJECT MESH r g b power */
            MatLine *m;
            float v[6];
            size_t wl = strcspn(val, " \t");
            if (cur.mat_n >= s_cap_cur_mat) {
                DWORD cap = s_cap_cur_mat ? s_cap_cur_mat * 2 : 256;
                MatLine *n = (MatLine *)MemAlloc(cap * sizeof *n);
                if (!n) return Log("[%s] out of memory for material lines", cur.name), -1;
                if (cur.mat_n) memcpy(n, s_cur_mat, cur.mat_n * sizeof *n);
                MemFree(s_cur_mat);
                s_cur_mat = n;
                s_cap_cur_mat = cap;
            }
            m = &s_cur_mat[cur.mat_n];
            if (wl == 4 && !_strnicmp(val, "body", 4)) m->part = 0;
            else if (wl == 5 && !_strnicmp(val, "extra", 5)) m->part = 1;
            else return Log("[%s] material starts with body or extra", cur.name), -1;
            val += wl;
            while (*val == ' ' || *val == '\t') val++;
            if (!ParseFloats(val, v, 6) || v[0] < 0 || v[0] > 1023 || v[1] < 0 || v[1] > 255)
                return Log("[%s] material needs body|extra object mesh r g b power", cur.name), -1;
            m->obj = (WORD)v[0];
            m->mesh = (BYTE)v[1];
            m->spec[0] = v[2], m->spec[1] = v[3], m->spec[2] = v[4], m->spec[3] = v[5];
            cur.mat_n++;
        }
        else if (NsIsKey(key, val)) {}          /* 1.11: a new stage's own lines */
        else return Log("%s: unknown key %s", g_ini, key), -1;
    }
    return added;
}
#pragma optimize("", on)

static void ModsCleanup(void);

/* Returns the number of costumes added (hidden ones included), -1 on any error. */
static long LoadManifest(void)
{
    DWORD size, i;
    long added;
    s_opt_alpha = s_opt_trace = s_opt_hidden = s_opt_tag_stages = s_opt_debris = s_opt_wet = s_opt_dirt = FALSE;
    s_opt_cos_rows = 10;
    s_opt_vmusic = VM_PLAYLIST;
    s_num_mat = 0;
    if (!FindModsDir()) return -1;
    ModsCleanup();
    if (!FileSize(g_ini, &size)) return -1;  /* FileSize logged why */
    MemFree(s_manifest);
    MemFree(s_manifest_work);
    s_manifest = (char *)MemAlloc(size + 1);
    s_manifest_work = (char *)MemAlloc(size + 1);
    if (!s_manifest || !s_manifest_work) return Log("no memory for %s (%u bytes)", g_ini, size), -1;
    if (ReadWhole(g_ini, s_manifest, size) != size) return Log("cannot read %s", g_ini), -1;
    s_manifest[size] = 0;

    /* options first, so the hidden costumes come right after the retail ones */
    memcpy(s_manifest_work, s_manifest, size + 1);
    if (ParseManifest(s_manifest_work, FALSE) < 0) return -1;
    AddHiddenCostumes();  /* always: hidden_costumes only decides whether they are shown */
    InitStageList();
    memcpy(s_manifest_work, s_manifest, size + 1);
    added = ParseManifest(s_manifest_work, TRUE);
    if (added < 0) return -1;
    if (s_opt_hidden)
        for (i = 0; i < sizeof HIDDEN_COSTUMES / sizeof HIDDEN_COSTUMES[0]; i++) added++;
    return added;
}

/* ----------------------------------------------------------------------- hooks --- */

/* Trampolines live in our own code section and are filled in at install time: the
 * hooked function's first four instructions (a relative bl rewritten as an absolute
 * call) and a jump back to the fifth through r0. 24 words each. */
#define TRAMP_WORDS 24

__declspec(naked) static void Tramp_ReadStart(void)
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
        li r3, 1   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_ReadPoll(void)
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
        li r3, 2   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_ReadAbort(void)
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
        li r3, 3   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_ReadError(void)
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
        li r3, 4   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_GetSize(void)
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
        li r3, 5   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_FillCounts(void)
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
        li r3, 6   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_ChrRequest(void)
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
        li r3, 7   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_SelUpdate(void)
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
        li r3, 41  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_SelDraw(void)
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
        li r3, 42  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_EffUpdate(void)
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
        li r3, 43  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_FlushQueue(void)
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
        li r3, 44  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_Keystroke(void)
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
        li r3, 45  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_CamApply(void)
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
        li r3, 46  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_ViewApply(void)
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
        li r3, 47  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_PoseStep(void)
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
        li r3, 48  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_NtCreate(void)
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
        li r3, 55  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_PlaySound(void)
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
        li r3, 57  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_PlaySe(void)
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
        li r3, 91  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_NtOpen(void)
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
        li r3, 56  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_MovieDone(void)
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
        li r3, 57  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_CosLabels(void)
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
        li r3, 54  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_PoseRoot(void)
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
        li r3, 52  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_RotY(void)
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
        li r3, 53  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_CamBuild(void)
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
        li r3, 49  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_PhysFrame(void)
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
        li r3, 50  /* never runs; keeps the slots distinct */
        blr
    }
}


__declspec(naked) static void Tramp_SelCostume(void)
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
        li r3, 95  /* never runs; keeps the slots distinct */
        blr
    }
}


__declspec(naked) static void Tramp_LoadUpdate(void)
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
        li r3, 51  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_ChrProgram(void)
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
        li r3, 8   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_DrawAlpha(void)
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
        li r3, 9   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_FxPic(void)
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
        li r3, 108   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_FxPicAny(void)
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
        li r3, 109   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_FxPicNext(void)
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
        li r3, 110   /* never runs; keeps the slots distinct */
        blr
    }
}

#ifdef DOA4_TITLE
__declspec(naked) static void Tramp_GameMain(void)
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
        li r3, 111   /* never runs; keeps the slots distinct */
        blr
    }
}
#endif

__declspec(naked) static void Tramp_VariantSet(void)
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
        li r3, 10   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_StageSelectDone(void)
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
        li r3, 11   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_StageDefault(void)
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
        li r3, 12   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_StagePreview(void)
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
        li r3, 14   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_StageUpdate(void)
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
        li r3, 15   /* never runs; keeps the slots distinct */
        blr
    }
}
__declspec(naked) static void Tramp_ScenePasses(void)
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
        li r3, 15   /* never runs; keeps the slots distinct */
        blr
    }
}

#ifdef DOA4_TITLE
__declspec(naked) static void Tramp_NetFight(void)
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
        li r3, 148  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_NetTeam(void)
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
        li r3, 149  /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_NetNext(void)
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
        li r3, 150  /* never runs; keeps the slots distinct */
        blr
    }
}

#endif

__declspec(naked) static void Tramp_HelRound(void)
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
        li r3, 13   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Icbi(DWORD addr)
{
    __asm {
        icbi r0, r3
        blr
    }
}

static void FlushLine(DWORD addr)
{
    __dcbst(0, (void *)addr);
    __sync();
    Icbi(addr);
    __sync();
    __emit(0x4C00012C);  /* isync */
}

static void WriteCode(DWORD addr, DWORD value)
{
    *(volatile DWORD *)addr = value;
    FlushLine(addr);
}

static DWORD Lis(DWORD r, DWORD v) { return 0x3C000000 | r << 21 | (v >> 16); }
static DWORD Ori(DWORD r, DWORD v) { return 0x60000000 | r << 21 | r << 16 | (v & 0xFFFF); }
static DWORD Mtctr(DWORD r) { return 0x7C0903A6 | r << 21; }
#define BCTR  0x4E800420
#define BCTRL 0x4E800421

static void InstallHook(DWORD func, DWORD hook, DWORD tramp)
{
    DWORD w[TRAMP_WORDS], n = 0, i;
    for (i = 0; i < 4; i++) {
        DWORD x = G32(func + i * 4);
        if ((x >> 26) == 18 && (x & 3) == 1) {  /* bl: call the target absolutely */
            long disp = (long)(x & 0x03FFFFFC);
            DWORD target;
            if (disp & 0x02000000) disp -= 0x04000000;
            target = func + i * 4 + (DWORD)disp;
            w[n++] = Lis(0, target);
            w[n++] = Ori(0, target);
            w[n++] = Mtctr(0);
            w[n++] = BCTRL;
        } else {
            w[n++] = x;
        }
    }
    /* back to the fifth instruction through r0: the copied code may have loaded r11 */
    w[n++] = Lis(0, func + 16);
    w[n++] = Ori(0, func + 16);
    w[n++] = Mtctr(0);
    w[n++] = BCTR;
    for (i = 0; i < n; i++) WriteCode(tramp + i * 4, w[i]);

    /* the entry: r11 is free there (nothing of the function has run yet) */
    {   /* all four at once, then the cache: no moment with only some of them */
        volatile DWORD *p = (volatile DWORD *)func;
        DWORD w0 = Lis(11, hook), w1 = Ori(11, hook), w2 = Mtctr(11);
        p[3] = BCTR, p[2] = w2, p[1] = w1, p[0] = w0;
        FlushLine(func);
        FlushLine(func + 12);
    }
}

/* 0.62: a function replaced by the plugin's (nothing of the game's runs): its entry jumps there */
static void ReplaceFunction(DWORD func, DWORD with)
{
    WriteCode(func + 12, BCTR);
    WriteCode(func + 8, Mtctr(11));
    WriteCode(func + 4, Ori(11, with));
    WriteCode(func + 0, Lis(11, with));
}

typedef long (*ReadStartFn)(DWORD file, DWORD dest, DWORD *size_out, DWORD max_size);
typedef long (*ReadPollFn)(long slot);
typedef void (*ReadAbortFn)(long slot);
typedef void (*ReadErrorFn)(DWORD file);
typedef DWORD (*GetSizeFn)(DWORD file);
typedef void (*FillCountsFn)(DWORD a, DWORD b, DWORD c, BYTE *counts);
typedef DWORD (*Fn8)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);

#ifndef DOA4_TITLE   /* file work: small rather than fast in the DashLaunch build (0xE0000 bytes) */
#pragma optimize("s", on)
#endif
/* --- trace: game threads only append to this ring; the plugin thread writes it out --- */
#define TRACE_FILE_READ   1  /* a = file, b = dest, c = max size */
#define TRACE_CHR_REQUEST 2  /* a = player, b = char, c = costume */
#define TRACE_CHR_PROGRAM 3  /* a = player, b = char, c = variant, d = extra */
#define TRACE_SELECT_INIT 4  /* 82525E80 ran (select screen built) */
#define TRACE_STAGE_VARIANT 5  /* a = stage id, b = variant, c = slot (82550B80) */
#define TRACE_STAGE_PICK 6     /* a = stage id, b = list entry, c = variant (0xFF none) */
#define TRACE_HEL_EVENT 7      /* a = event */
#define TRACE_HEL_STATE 8      /* a = mode 83035CC0, b = story set 82FCCC43, c = ladder step 830ACFCD, d = 83036A30 */
#define TRACE_COUNT_CAP 9      /* a = char, b = save count, c = capped to */
#define TRACE_STAGE_PREVIEW 11 /* a = stage id, b = list entry, c = variant */
#define TRACE_HEL_SEEN 10      /* what HEL's code reads: a = mode, b = set, c = step */
#define TRACE_MENU 14          /* a = 2 closed, 3 font (b mem, c phys), 4 no font memory, 6 opened (b user, c char, d costume) */
#define TRACE_ALPHA_DIAG 13    /* a = where << 8 | line, b c d values */
#define TRACE_SEL_ALPHA 12     /* a = 1 built (b mem, c size, d game pool), 2 failed (b why), 3 drawn (b player), 4 skipped */
#define TRACE_RING 512
typedef struct TraceEntry { DWORD tick, kind, a, b, c, d; volatile DWORD ready; } TraceEntry;
static TraceEntry s_trace[TRACE_RING];
static volatile LONG s_trace_w;
static LONG s_trace_r;

static void Trace(DWORD kind, DWORD a, DWORD b, DWORD c, DWORD d)
{
    TraceEntry *e;
    if (!s_opt_trace) return;
    e = &s_trace[(InterlockedIncrement(&s_trace_w) - 1) & (TRACE_RING - 1)];
    e->tick = GetTickCount();
    e->kind = kind;
    e->a = a;
    e->b = b;
    e->c = c;
    e->d = d;
    __lwsync();
    e->ready = 1;
}

/* plugin thread */
static void FlushTrace(void)
{
    while (s_trace_r < s_trace_w) {
        TraceEntry *e = &s_trace[s_trace_r & (TRACE_RING - 1)];
        if (!e->ready) break;
        __lwsync();
        switch (e->kind) {
        case TRACE_FILE_READ:
            Log("%8u read %4u %s -> %08X (max %u)", e->tick, e->a,
                e->a < NUM_GAME_FILES ? (const char *)G32(G_FILE_NAMES + e->a * 4)
                                      : IsMod(e->a) ? s_files[e->a - MOD_FILE_BASE].name : "?",
                e->b, e->c);
            break;
        case TRACE_CHR_REQUEST:
            Log("%8u CHR_Request player %u char %u costume %u", e->tick, e->a, e->b, e->c);
            break;
        case TRACE_CHR_PROGRAM:
            Log("%8u CHR_RequestProgram player %u char %u variant %u extra %u", e->tick, e->a, e->b, e->c, e->d);
            break;
        case TRACE_SELECT_INIT:
            Log("%8u select screen built", e->tick);
            break;
        case TRACE_STAGE_PICK:
            Log("%8u stage select: entry %u, stage %02X, variant %s%u", e->tick, e->b, e->a,
                e->c == 0xFF ? "own " : "", e->c == 0xFF ? 0 : e->c);
            break;
        case TRACE_HEL_STATE:
            Log("%8u HEL round start: mode %u, story set %u, ladder step %u (83036A30 %u)", e->tick, e->a, e->b, e->c, e->d);
            break;
        case TRACE_STAGE_PREVIEW:
            Log("%8u stage preview: entry %u, stage %02X, variant %u", e->tick, e->b, e->a, e->c);
            break;
        case TRACE_HEL_SEEN:
            Log("%8u   HEL's code sees: mode %u, story set %u, ladder step %u", e->tick, e->a, e->b, e->c);
            break;
        case TRACE_COUNT_CAP:
            if (e->d)
                Log("%8u costume count of char %u: save unlocks %u, shown all %u (it has added costumes)", e->tick, e->a, e->b, e->c);
            else
                Log("%8u costume count of char %u capped: save %u, tables hold %u", e->tick, e->a, e->b, e->c);
            break;
        case TRACE_HEL_EVENT:
            Log("%8u HEL round start with story event %u", e->tick, e->a);
            break;
        case TRACE_MENU:
            if (e->a == 6) Log("%8u editor: opened by pad %u on char %u costume %u", e->tick, e->b, e->c, e->d);
            else if (e->a == 9) Log("%8u photo mode: opened by pad %u (game mode 830318FB %u, 82FCC952 %u)", e->tick, e->b, e->c, e->d);
            else if (e->a == 10) Log("%8u photo mode: closed", e->tick);
            else if (e->a == 7) Log("%8u editor: new slot: char %u list index %u, the character has %u costumes now", e->tick, e->b, e->c, e->d);
            else if (e->a == 8) Log("%8u editor: char %u: tables full, the new costume shows from the next start", e->tick, e->b);
            else if (e->a == 2) Log("%8u editor: closed", e->tick);
            else if (e->a == 3) Log("%8u editor: font at %08X (physical %08X)", e->tick, e->b, e->c);
            else if (e->a == 0xC05 && e->b >= 100) Log("%8u costume labels: COS. 11 - %u made (%08X)", e->tick, e->b - 90, e->c);
            else if (e->a == 0xD2) Log("%8u dirt: the kept colours at %08X were written over (%08X, sum %08X), they are not put back", e->tick, e->b, e->c, e->d);
            else if (e->a == 0xD1) Log("%8u dirt: player %u, %u textures, %u bytes%s", e->tick, e->b, e->c, e->d, e->d ? "" : ": no memory");
            else if (e->a == 0xC05) Log("%8u costume labels: the select picture is another one (texel %u), COS. 10 for all", e->tick, e->b);
            else Log("%8u editor: no memory for the font, no editor", e->tick);
            break;
        case TRACE_ALPHA_DIAG:
            {
                static const char *const what[9] = {
                    "EDRAM base 83579C48 %08X / 4C %08X, target 831A7AB8 %08X",
                    "viewport x %08X y %08X w %08X", "viewport h %08X, box scale %08X %08X",
                    "box offset %08X %08X, fov 83033150 %08X", "near %08X far %08X, surface %08X",
                    "select proj row 0: %08X %08X %08X", "select proj row 1: %08X %08X %08X",
                    "select proj row 2: %08X %08X %08X", "select proj row 3: %08X %08X %08X"};
                char line[128];
                _snprintf(line, sizeof line, what[(e->a & 0xFF) % 9], e->b, e->c, e->d);
                line[sizeof line - 1] = 0;
                Log("%8u Alpha diag (%s): %s", e->tick, (e->a >> 8) ? "fight" : "select", line);
            }
            break;
        case TRACE_SEL_ALPHA:
            if (e->a == 1)
                Log("%8u select Alpha draw: targets built in plugin memory %08X (%u bytes; game pool %08X)", e->tick, e->b, e->c, e->d);
            else if (e->a == 2)
                Log("%8u select Alpha draw: targets NOT built (reason %u, %X %X) - Alpha looks stay hidden", e->tick, e->b, e->c, e->d);
            else if (e->a == 3)
                Log("%8u select Alpha draw: player %u drawn (char %u costume %u)", e->tick, e->b, e->c, e->d);
            else if (e->a == 5)
                Log("%8u select Alpha draw: step %u (player %u, #%u)", e->tick, e->b, e->c, e->d);
            else if (e->a == 8)
                Log("%8u select Alpha draw: depth for the other fighters %s (%08X, %ux%u)", e->tick, e->b ? "made" : "NOT made", e->b, e->c, e->d);
            else if (e->a == 9)
                Log("%8u select Alpha draw: tag partner NOT drawn (record %08X, load %08X, program %08X)", e->tick, e->b, e->c, e->d);
            else if (e->a == 7)
                Log("%8u select Alpha draw: select closed, her targets left for the game to build", e->tick);
            else if (e->a == 6)
                Log("%8u select Alpha draw: depth copy and glow targets in plugin memory %08X (%u bytes; game pool %08X)", e->tick, e->b, e->c, e->d);
            else
                Log("%8u select Alpha draw: player %u skipped, frame not set up (8357A148 %u, 831A7ABC %u)", e->tick, e->b, e->c, e->d);
            break;
        case TRACE_STAGE_VARIANT:
            Log("%8u stage %02X variant %u (slot %u)", e->tick, e->a, e->b, e->c);
            break;
        }
        e->ready = 0;
        s_trace_r++;
    }
}

/* Alpha-152 sparks (see PatchAlphaSparks) */
#define G_SPARKS        T(0x83303BBC)  /* + slot * 0xC: object, list node, mode */
#define G_LOAD_STATE    T(0x830ADBEC)  /* + player * 0x2C: FF idle */
#define G_DRAWN_CHAR    T(0x8302BB36)  /* + slot * 8 */
static BOOL s_sparks_on;

static void DetachSparks(DWORD slot)
{
    DWORD e = G_SPARKS + slot * 0xC, obj = G32(e);
    if (!obj) return;
    G32(G32(e + 4) + 4) = 0;
    if (G32(e + 8) == 1 || (G32(e + 8) == 0xFFFFFFFF && G32(obj + 4) == 0xFFFFFFFF)) G32(obj + 4) = 0;
    G32(e) = 0;
}

/* 823FE150 CHR_LoadUpdate(player): state 0 reads the character's split (82C5E800: model,
 * cat) into the load (830ADBF4 / F8) and the extra part goes at body buffer + split. For a
 * character in s_split_char the split is 0x1400000 - part (0x400000 - part cat) of the
 * costume being loaded, for this call only: costumes with the same part get the same split
 * (a body-only reload keeps the part where it is). */
/* Where the extra part goes in one buffer: the game's own split when both fit it; else
 * the free room is shared by size (the cat's cloth work memory and the model's vertex
 * copies sit right after each file, 0.52 left the part none and aya00 crashed), on 64 KB
 * like the game's splits (textures need it). 0: the pair does not fit. */
static DWORD SplitFor(DWORD game, DWORD total, DWORD a, DWORD b)
{
    DWORD s;
    if (a <= game && b <= total - game) return game;
    if (a + b > total) return 0;
    s = a + (DWORD)((unsigned __int64)(total - a - b) * a / (a + b));
    s = (s + 0xFFFF) & ~0xFFFFu;
    if (s > total - b) s = (total - b) & ~0xFFFFu;
    return s >= a ? s : 0;
}

/* 0.90: a pair over the buffer (only known here: the part is the game's). The body's read was
 * refused and the load waited in state 5 for good, so no model loaded any more. The entry
 * takes the character's first costume instead; the plugin thread says so (ReportUnfit). */
static volatile DWORD s_unfit[4];  /* [0] file, set last; [1] body, [2] part, [3] 1: the cat */

/* 0.91: the part's address is the body's + split, and nothing needs it inside the body's
 * 20 MB (the four buffers are one 80 MB block the menus share, so it cannot grow). A pair over
 * it keeps the whole buffer for the body; the part gets PART_MEM of the game's free memory,
 * allocated the way the game does (cached, read / write), kept until the game ends. */
#define G_CHAR_MODEL_BUF  T(0x83035D64)  /* + player * 0x38 */
static DWORD s_partMem[4];
static volatile DWORD s_partLog[4];      /* 1: allocated, 2: not enough memory, 0x10 bit: said */
static volatile DWORD s_partFree[4];

/* game thread: the split that puts player p's part in its own memory; 0: not possible */
static DWORD PartMem(DWORD p, DWORD body, DWORD part)
{
    DWORD model = G32(G_CHAR_MODEL_BUF + p * 0x38);
    if (model < 0xA0000000u || !part || body > BODY_MAX || part > PART_MAX) return 0;
    if (!s_partMem[p]) {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        s_partFree[p] = (DWORD)ms.dwAvailPhys;
        if (ms.dwAvailPhys >= PART_MEM + PART_MEM_LEAVE)
            s_partMem[p] = (DWORD)XPhysicalAlloc(PART_MEM, MAXULONG_PTR, 0x10000, PAGE_READWRITE);
        __lwsync();
        s_partLog[p] = s_partMem[p] ? 1 : 2;
    }
    return s_partMem[p] ? s_partMem[p] - model : 0;
}

static void ReportUnfit(void)
{
    DWORD f = s_unfit[0], p;
    char msg[120];
    for (p = 0; p < 4; p++) {
        if (!s_partLog[p] || s_partLog[p] & 0x10) continue;
        if (s_partLog[p] == 1)
            Log("big model: player %u's extra part has its own %u bytes at %08X (%u bytes were free)", p, PART_MEM, s_partMem[p], s_partFree[p]);
        else
            Log("big model: no memory for player %u's extra part (%u bytes free, %u needed)", p, s_partFree[p], PART_MEM + PART_MEM_LEAVE);
        s_partLog[p] |= 0x10;
    }
    if (!f) return;
    __lwsync();
    Log("%s: body %u + extra part %u bytes does not fit (%u for both%s), costume 0 is loaded instead",
        s_files[f - MOD_FILE_BASE].name, s_unfit[1], s_unfit[2], s_unfit[3] ? CAT_BUFFER : MODEL_BUFFER,
        s_unfit[3] ? "" : "; with the part in its own memory: body up to 20447232, part up to 5242880");
    _snprintf(msg, sizeof msg, "%s is too big. The first costume is used", s_files[f - MOD_FILE_BASE].name);
    msg[sizeof msg - 1] = 0;
    Notify(msg);
    s_unfit[0] = 0;
}

static void DirtClean(DWORD p);          /* dirt.c */
static DWORD LoadUpdateSplit(DWORD p, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r, tbl = 0, sm = 0, sc = 0;
    if (p < 4 && G8(G_LOAD_STATE + p * 0x2C) == 0) {
        DWORD chr = G8(G_LOAD_STATE + p * 0x2C + 3), cos = G8(G_LOAD_STATE + p * 0x2C + 4), list;
        DirtClean(p);
        if (chr < NUM_CHARS && s_split_char[chr] && (list = G32(G_CHAR_FILE_TABLE + chr * 8 + 4)) != 0) {
            WORD body = G16(list + cos * 8), bcat = G16(list + cos * 8 + 2);
            WORD part = G16(list + cos * 8 + 4), pcat = G16(list + cos * 8 + 6);
            /* both files load again: a body-only reload reads the body with the whole
             * buffer as its room, over a part that sits at a smaller split */
            G32(G_LOAD_STATE + p * 0x2C + 0x20) = 0;
            if (part != FILE_NONE && pcat != FILE_NONE && PartSize(part) && PartSize(pcat)) {
                DWORD t = G_MAIN_BUDGET + chr * 8;
                DWORD nm = SplitFor(G32(t), MODEL_BUFFER, PartSize(body), PartSize(part));
                DWORD nc = SplitFor(G32(t + 4), CAT_BUFFER, PartSize(bcat), PartSize(pcat));
                if (!nm) nm = PartMem(p, PartSize(body), PartSize(part));
                if (nm && nc) {
                    tbl = t;
                    sm = G32(tbl), sc = G32(tbl + 4);
                    G32(tbl) = nm, G32(tbl + 4) = nc;
                } else if (cos && IsMod(nm ? bcat : body)) {
                    if (!s_unfit[0]) {
                        s_unfit[1] = PartSize(nm ? bcat : body);
                        s_unfit[2] = PartSize(nm ? pcat : part);
                        s_unfit[3] = nm != 0;
                        __lwsync();
                        s_unfit[0] = nm ? bcat : body;
                    }
                    G32(list + cos * 8) = G32(list);
                    G32(list + cos * 8 + 4) = G32(list + 4);
                }
            }
        }
    }
    r = ((Fn8)Tramp_LoadUpdate)(p, b, c, d, e, f, g, h);
    if (tbl) G32(tbl) = sm, G32(tbl + 4) = sc;
    return r;
}

#define G_PROGRAM_LOAD  T(0x830ADC9C)      /* + slot * 0x10: state, .., +3 char, +4 variant, +6 / +7 the loaded ones */
#define Hook_LoadUpdate LoadUpdateSplit

/* 823FE870 CHR_Request(player, char, costume) */
static DWORD Hook_ChrRequest(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    Trace(TRACE_CHR_REQUEST, a & 0xFF, b & 0xFF, c & 0xFF, 0);
    DirtClean(a & 0xFF);
    /* a fighter drawn as Alpha-152 is about to unload her model: sparks off first */
    if (s_sparks_on && (a & 0xFF) < 4 && G8(G_DRAWN_CHAR + (a & 0xFF) * 8) == ALPHA_CHAR &&
        ((b & 0xFF) != G8(G_LOAD_STATE + (a & 0xFF) * 0x2C + 3) || (c & 0xFF) != G8(G_LOAD_STATE + (a & 0xFF) * 0x2C + 4)))
        DetachSparks(a & 0xFF);
#ifdef DOA4_RECOMP
    /* the PC Recomp checks the number first and makes 0 of every added costume (its "load-request guard") */
    {
        DWORD p = a & 0xFF, chr = b & 0xFF, cos = c & 0xFF, r, ls = G_LOAD_STATE + p * 0x2C;
        if (p < 4 && chr < NUM_CHARS && cos < MAX_COSTUMES && cos && s_modded[chr] && s_list[chr][cos * 4] && s_list[chr][cos * 4] != FILE_NONE) {
            if (G8(ls + 3) == chr && G8(ls + 4) == cos) return 1;
            r = ((Fn8)Tramp_ChrRequest)(a, b, c, d, e, f, g, h);
            if (r && G8(ls + 3) == chr) G8(ls + 4) = (BYTE)cos;
            return r;
        }
    }
#endif
    return ((Fn8)Tramp_ChrRequest)(a, b, c, d, e, f, g, h);
}

/* 823FF498 CHR_RequestProgram(player, char, variant, extra) */
static BOOL s_on_select;     /* character select is up: FillCounts on, spGameW / spModeW / stage select off */
static void SelLeave(void);
static DWORD Hook_ChrProgram(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    /* character select asks for variant 2, a fight for 0, the scenes before it for 1: select is over (a
     * tag fight reads none of the files ReadStart goes by, and Alpha stayed hidden, 1.4) */
    if (s_on_select && (c & 0xFF) != 2) SelLeave();
    Trace(TRACE_CHR_PROGRAM, a & 0xFF, b & 0xFF, c & 0xFF, d & 0xFF);
    return ((Fn8)Tramp_ChrProgram)(a, b, c, d, e, f, g, h);
}

/* 82402600 DOA_FileReadStart: returns the read slot (0) or -1 */
static DWORD s_memA, s_memB, s_sizeA, s_sizeB;  /* her targets' memory on select (kept) */

/* music (tools/doa4_music_gui.py): bgm_stream.xsb (game file 716) and the streamed
 * bgm_stream.xwb from the mods folder when both are there. The xsb is served like a mod
 * file under the game's own number; the xwb path in the streamed-bank table (82F5F2F0:
 * {type, path, ?} x 25, type 1 = D:\Sound\bgm_stream.xwb) points at the mods folder through
 * the drive DOA4M: (a symbolic link to it). */
#define BGM_XSB_FILE 716
static WORD s_bgm_xsb;          /* the mods folder's bgm_stream.xsb (mod file id), 0 none */
static volatile BOOL s_bgm_served;  /* the game read it (so its bgm_stream.xwb goes too) */
static char s_bgm_xwb[200];     /* the mods folder's bgm_stream.xwb as a device path */
static BOOL s_early_hooks;

/* 0.61 pointed the streamed-bank path at a drive of the plugin's: the game's open of it
 * failed again and again (half-second stalls, no music). Now the name stays and the open
 * itself goes to the mods folder: the game's NtCreateFile / NtOpenFile import thunks. */
typedef LONG (*NtCreateFn)(HANDLE *, DWORD, DM_OBJATTR *, DM_IOSB *, LARGE_INTEGER *, DWORD, DWORD, DWORD, DWORD);
typedef LONG (*NtOpenFn)(HANDLE *, DWORD, DM_OBJATTR *, DM_IOSB *, DWORD, DWORD);

static BOOL IsBgmXwb(const DM_OBJATTR *oa)
{
    const DM_STRING *n;
    static const char want[] = "\\sound\\bgm_stream.xwb";
    size_t wl = sizeof want - 1;
    static volatile LONG seen;
    if (!s_bgm_xsb || !oa || !(n = oa->ObjectName) || !n->Buffer || n->Length < wl) return FALSE;
    /* the game opens its streamed banks before it reads bgm_stream.xsb: so the mods xwb goes
     * whenever the mods xsb is used (decided in SetupMusic), not only once it was read */
    if (!_strnicmp(n->Buffer + n->Length - 4, ".xwb", 4) && InterlockedIncrement(&seen) <= 12) {
        char nm[120];
        DWORD k = n->Length < sizeof nm - 1 ? n->Length : sizeof nm - 1;
        memcpy(nm, n->Buffer, k);
        nm[k] = 0;
        Log("music: game opens %s", nm);
    }
    return !_strnicmp(n->Buffer + n->Length - wl, want, wl);
}

/* the first few redirected opens go to the log (status 0 = opened) */
static volatile LONG s_xwbOpenLogs;
static BOOL s_xwbMods;          /* the mods folder's bgm_stream.xwb was opened */
static void LogXwbOpen(const char *how, LONG status)
{
    if (status >= 0) s_xwbMods = TRUE;
    if (InterlockedIncrement(&s_xwbOpenLogs) <= 4) Log("music: game %s of bgm_stream.xwb -> %s, status %08X", how, s_bgm_xwb, (DWORD)status);
}

/* 82542038(id, r4, f1) starts a sound by id; music ids (80000000 | n) go to the log when they
 * change, with the result (-1: not started) */
typedef DWORD (*PlayFn)(DWORD, DWORD, float);
static DWORD s_lastPlayId = 0xFFFFFFFFu;
static BOOL s_playHooked;
static volatile DWORD s_selcmn, s_selcmnPasses;  /* where spSelcmn.xpr was read (the MUSIC label goes in) */
static DWORD s_pageSong;         /* the song of MODS or GALLERY while it plays, 0 none */
static BOOL s_songHold;          /* the model viewer is on: its screens keep that song */
static DWORD Hook_PlaySound(DWORD id, DWORD a, float f)
{
    DWORD r;
    if (s_songHold && (id >> 28) == 8) id = s_pageSong;     /* (nothing happens when it plays already) */
    r = ((PlayFn)Tramp_PlaySound)(id, a, f);
    if ((id >> 28) == 8 && id != s_lastPlayId) {
        s_lastPlayId = id;
        Log("music: game plays id %08X (%s) -> %08X", id, (id & 0xFFFF) < s_numSongs ? s_songs[id & 0xFFFF] : "?", r);
    }
    return r;
}

#ifdef DOA4_XENIA
#define CALL_NTCREATE NtCreateFile
#define CALL_NTOPEN   NtOpenFile
LONG NtOpenFile(HANDLE *, DWORD, DM_OBJATTR *, DM_IOSB *, DWORD, DWORD);
static void ReplaceFunction(DWORD func, DWORD with);
#else
#define CALL_NTCREATE ((NtCreateFn)Tramp_NtCreate)
#define CALL_NTOPEN   ((NtOpenFn)Tramp_NtOpen)
#endif
static LONG Hook_NtCreate(HANDLE *h, DWORD acc, DM_OBJATTR *oa, DM_IOSB *io, LARGE_INTEGER *sz, DWORD attr,
                          DWORD share, DWORD disp, DWORD opt)
{
    if (IsBgmXwb(oa)) {
        DM_OBJATTR o = *oa;
        DM_STRING n;
        LONG r;
        n.Buffer = s_bgm_xwb;
        n.Length = (USHORT)strlen(s_bgm_xwb);
        n.MaximumLength = n.Length + 1;
        o.RootDirectory = NULL;
        o.ObjectName = &n;
        r = CALL_NTCREATE(h, acc, &o, io, sz, attr, share, disp, opt);
        LogXwbOpen("create", r);
        return r;
    }
    return CALL_NTCREATE(h, acc, oa, io, sz, attr, share, disp, opt);
}

static LONG Hook_NtOpen(HANDLE *h, DWORD acc, DM_OBJATTR *oa, DM_IOSB *io, DWORD share, DWORD opt)
{
    if (IsBgmXwb(oa)) {
        DM_OBJATTR o = *oa;
        DM_STRING n;
        LONG r;
        n.Buffer = s_bgm_xwb;
        n.Length = (USHORT)strlen(s_bgm_xwb);
        n.MaximumLength = n.Length + 1;
        o.RootDirectory = NULL;
        o.ObjectName = &n;
        r = CALL_NTOPEN(h, acc, &o, io, share, opt);
        LogXwbOpen("open", r);
        return r;
    }
    return CALL_NTOPEN(h, acc, oa, io, share, opt);
}

/* the game's import thunk of a kernel function: the same lis / ori r11 words as the
 * plugin's own thunk of it, then mtctr r11 / bctr (searched: the place differs per build) */
static DWORD FindGameThunk(void *own)
{
    DWORD w0 = ((DWORD *)own)[0], w1 = ((DWORD *)own)[1], a;
    if ((w0 & 0xFFFF0000) != 0x3D600000 || ((DWORD *)own)[2] != 0x7D6903A6) return 0;
    for (a = 0x82Au << 20; a < 0x82Cu << 20; a += 4) {
        if (!(a & 0xFFF) && !MmIsAddressValid((PVOID)a)) {
            a += 0xFFC;  /* not mapped: the next page */
            continue;
        }
        if (G32(a) == w0 && (a & 0xFFF) <= 0xFF0 && G32(a + 4) == w1 && G32(a + 8) == 0x7D6903A6 && G32(a + 12) == 0x4E800420)
            return a;
    }
    return 0;
}

LONG NtOpenFile(HANDLE *, DWORD, DM_OBJATTR *, DM_IOSB *, DWORD, DWORD);

#ifdef DOA4_XENIA
/* Xenia runs its own code for the game's import thunks, so words written there do nothing:
 * the ten calls to them go to two far jumps in the zeros after the game's code instead,
 * and the hooks call the plugin's own imports (Rev 1 addresses) */
#define XE_STUBS 0x82B67000
static const struct { DWORD addr, word; } XE_OPENS[10] = {
    {0x8278F1C0, 0x483CF0FD}, {0x827906BC, 0x483CDC01}, {0x82790810, 0x483CDAAD}, {0x82790B94, 0x483CD729},  /* NtCreateFile */
    {0x8279172C, 0x483CCC71}, {0x8279186C, 0x483CCB31}, {0x82791AD4, 0x483CC8C9}, {0x827931F0, 0x483CB1AD},  /* NtOpenFile */
    {0x827933D4, 0x483CAFC9}, {0x82793888, 0x483CAB15},
};
static BOOL XeniaOpensOk(void)
{
    DWORD k;
    if (g_build != BUILD_REV1) return FALSE;
    for (k = 0; k < 10; k++)
        if (G32(XE_OPENS[k].addr) != XE_OPENS[k].word) return FALSE;
    for (k = 0; k < 8; k++)
        if (G32(XE_STUBS + k * 4)) return FALSE;
    return TRUE;
}
static void XeniaHookOpens(void)
{
    DWORD k;
    ReplaceFunction(XE_STUBS, (DWORD)Hook_NtCreate);
    ReplaceFunction(XE_STUBS + 16, (DWORD)Hook_NtOpen);
    for (k = 0; k < 10; k++)
        WriteCode(XE_OPENS[k].addr, 0x48000001 | ((XE_STUBS + (k < 4 ? 0 : 16) - XE_OPENS[k].addr) & 0x03FFFFFC));
}
#endif

/* the bank pair from the mods folder, decided before the game loads its sound banks: the
 * read and size hooks and the file-open thunks go in first (PatchGame, right at the start) */
#pragma optimize("", on)

static long Hook_ReadStart(DWORD file, DWORD dest, DWORD *size_out, DWORD max_size);
static DWORD Hook_GetSize(DWORD file);
static long Hook_ReadPoll(long slot);
static void Hook_ReadAbort(long slot);
static void Hook_ReadError(DWORD file);
/* 1.22: the plugin reads the game's own files too. The game reads them through CRI's library, whose calls wait
 * with no time limit inside the main thread (closing a file, opening one, a lock its other threads share):
 * three logs show the main menu stopped for good in there, each time as spSelcmn.xpr (665) was read.
 * GF_FILES: file number -> {archive, 0, u16 index}. anm.afs (2) stays the game's: an update can replace it
 * (downcontent:\anm.afs). */
#define AFS_N 10
#define AFS_ANM 2
#define GAME_FILE_N 1640
static DWORD *s_afsToc[AFS_N], s_afsCount[AFS_N];   /* {offset, size} as in the file (little-endian) */
static const char *const AFS_NAME[AFS_N] = {"avt.afs", "stg.afs", "anm.afs", "chrone.afs", "chrtwo.afs",
                                            "chrthree.afs", "cmn.afs", "mot.afs", "snd.afs", "spr.afs"};
static LONG AfsOpen(DWORD a, HANDLE *h)
{
    return DirOpen(DRIVES[NUM_DRIVES - 1], AFS_NAME[a], GENERIC_READ, 1 /* FILE_OPEN */, h);
}
static DWORD AfsRead(HANDLE h, DWORD at, void *dest, DWORD size)
{
    DM_IOSB io;
    LARGE_INTEGER o;
    o.QuadPart = at;
    io.Information = 0;
    return NtReadFile(h, NULL, NULL, NULL, &io, dest, size, &o) >= 0 ? io.Information : 0;
}

/* plugin thread, before the game reads anything */
static void AfsTables(void)
{
    DWORD a, n, all = 0, head[2];
    for (a = 0; a < AFS_N; a++) {
        HANDLE h;
        if (a == AFS_ANM || s_afsToc[a] || g_build != BUILD_REV1 || AfsOpen(a, &h) < 0) continue;
        if (AfsRead(h, 0, head, 8) == 8 && head[0] == 0x41465300 && (n = _byteswap_ulong(head[1])) != 0 && n <= 0x2000) {
            DWORD *t = (DWORD *)MemAlloc(n * 8);
            if (t && AfsRead(h, 8, t, n * 8) == n * 8) {
                s_afsCount[a] = n;
                __lwsync();
                s_afsToc[a] = t;
                all++;
            } else {
                MemFree(t);
            }
        }
        NtClose(h);
    }
    if (all) Log("game files: the plugin reads %u of the game's archives", all);
}

/* where a file of the game is: its archive, or -1 when the game has to read it */
static int AfsFind(DWORD file, DWORD *at, DWORD *size)
{
    DWORD a, i;
    if (file >= GAME_FILE_N) return -1;
    a = G8(0x82C3B2E8 + file * 4), i = G16(0x82C3B2E8 + file * 4 + 2);
    if (a >= AFS_N || !s_afsToc[a] || i >= s_afsCount[a]) return -1;
    *at = _byteswap_ulong(s_afsToc[a][i * 2]), *size = _byteswap_ulong(s_afsToc[a][i * 2 + 1]);
    return *size && *size < 0x8000000 && !(*at & 2047) ? (int)a : -1;
}

/* plugin thread; in parts, so a read the game gives up ends quickly */
static void ServeGameFile(DWORD file)
{
    DWORD at, size, done = 0, n, got;
    HANDLE h;
    BOOL ok = TRUE;
    int a = AfsFind(file, &at, &size);
    if (a < 0 || AfsOpen(a, &h) < 0) {
        s_req_state = REQ_FAILED;
        return;
    }
    while (done < size && !s_req_cancel) {
        n = s_req_size - done > 0x40000 ? 0x40000 : s_req_size - done;
        got = AfsRead(h, at + done, (BYTE *)s_req_dest + done, n);
        if (got < n && done + got < size) {
            ok = FALSE;
            break;
        }
        done += got;
    }
    NtClose(h);
    if (ok && done < s_req_size && !s_req_cancel) memset((BYTE *)s_req_dest + done, 0, s_req_size - done);
    if (!ok) Log("game file %u: could not be read at %u of %u, the game tries itself", file, done, size);
    __lwsync();
    s_req_state = ok ? REQ_DONE : REQ_FAILED;
}

/* the start of a read last: a read the plugin serves must never reach the game's own poll (1.15: up to 1.14
 * the poll came after the whole mod list was read, a crash when the game was quicker) */
static void HookReads(void)
{
    AfsTables();
    InstallHook(T(0x824026E8), (DWORD)Hook_ReadPoll, (DWORD)Tramp_ReadPoll);
    InstallHook(T(0x82402850), (DWORD)Hook_ReadAbort, (DWORD)Tramp_ReadAbort);
    InstallHook(T(0x82402910), (DWORD)Hook_ReadError, (DWORD)Tramp_ReadError);
    InstallHook(T(0x824029F0), (DWORD)Hook_GetSize, (DWORD)Tramp_GetSize);
    InstallHook(T(0x82402600), (DWORD)Hook_ReadStart, (DWORD)Tramp_ReadStart);
    /* the game copies its archives to the hard disk's cache and, once done, opens the copies one after another
     * (82401E40, on the main menu or later), waiting for each with no time limit: a copy that does not open
     * stops the game for good. The archives in the game's folder stay in use instead */
    if (CodeIs(0x82401E48, 0x419A0024)) WriteCode(T(0x82401E48), 0x48000024);
    /* 1.22: so nothing uses the copies, and the thread that makes them (from the start of the game on, with
     * the same CRI calls and locks as the main thread) is not started: 823852C8 bne -> b */
    if (CodeIs(0x823852C4, 0x2B090000) && CodeIs(0x823852C8, 0x409A0048)) WriteCode(T(0x823852C8), 0x48000048);
}
static BOOL SetupMusic(void)
{
    WORD id;
    DWORD size, t1, t2;
    HANDLE h;
    LONG st;
    s_bgm_xsb = 0;
    s_bgm_served = s_xwbMods = FALSE;
    if (!FindModsDir() || !FileSize("bgm_stream.xsb", &size)) return FALSE;
    /* the xwb is streamed, never loaded whole: it only has to be there (any size; 0.80 refused
     * one over 256 MB through FileSize's limit) */
    st = RawOpen("bgm_stream.xwb", GENERIC_READ, 1 /* FILE_OPEN */, &h);
    if (st < 0) {
        Log("music: cannot open %sbgm_stream.xwb (status %08X), the game's own music plays", g_modsDir, st);
        return FALSE;
    }
    NtClose(h);
    if (G32(T(0x830B5368))) {
        Log("music: the game had loaded its sound banks before the plugin started, its own music plays");
        return FALSE;
    }
#ifdef DOA4_XENIA
    t1 = t2 = XeniaOpensOk();
#else
    t1 = FindGameThunk((void *)NtCreateFile);
    t2 = FindGameThunk((void *)NtOpenFile);
#endif
    if (!t1 || !t2) {
        Log("music: the game's file-open imports were not found, its own music plays");
        return FALSE;
    }
#ifdef DOA4_XENIA
    _snprintf(s_bgm_xwb, sizeof s_bgm_xwb, "%sbgm_stream.xwb", IniTime(SAVE_DIR, "bgm_stream.xwb") ? SAVE_DIR : GAME_DIR);
#else
    _snprintf(s_bgm_xwb, sizeof s_bgm_xwb, "%sbgm_stream.xwb", g_modsDir);
#endif
    s_bgm_xwb[sizeof s_bgm_xwb - 1] = 0;
    if (!AddModFile("bgm_stream.xsb", &id)) return FALSE;
    s_bgm_xsb = id;
#ifdef DOA4_XENIA
    XeniaHookOpens();
#else
    InstallHook(t1, (DWORD)Hook_NtCreate, (DWORD)Tramp_NtCreate);
    InstallHook(t2, (DWORD)Hook_NtOpen, (DWORD)Tramp_NtOpen);
#endif
    HookReads();
    if (CodeIs(0x82542038, 0x7D8802A6) && CodeIs(0x82542048, 0x7C7D1B78))
        InstallHook(T(0x82542038), (DWORD)Hook_PlaySound, (DWORD)Tramp_PlaySound), s_playHooked = TRUE;
    s_early_hooks = TRUE;
    Log("music: bgm_stream.xsb (%u bytes) and bgm_stream.xwb from the mods folder", s_files[id - MOD_FILE_BASE].size);
    return TRUE;
}

/* The game opens its 25 streamed banks once, at the end of its sound start (827758F0: {handle, name[0x100]} x 48),
 * and keeps them open. When it was quicker than the plugin that is its own bgm_stream.xwb, which has none of the
 * new songs: silence. So before the game reads bgm_stream.xsb (nothing plays yet) its handle is exchanged, on the
 * game's thread and with the game's own open, which now goes to the mods folder (Hook_NtCreate) */
#define STREAM_FILES 0x8319FCA0
typedef HANDLE (*OpenStreamFn)(const char *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
static void TakeBgmXwb(void)
{
    DWORD e = T(STREAM_FILES), k;
    HANDLE h;
    if (s_xwbMods || !CodeIs(0x8278F070, 0x7D8802A6)) return;
    for (k = 0; k < 48 && G32(e); k++, e += 0x104)
        if (!_stricmp((const char *)(e + 4), "D:\\Sound\\bgm_stream.xwb")) {
            h = ((OpenStreamFn)T(0x8278F070))((const char *)(e + 4), 0x80000000, 0, 0, 3, 0x60000001, 0);
            if (h == INVALID_HANDLE_VALUE) return;
            if (!s_xwbMods) {               /* not from the mods folder after all */
                NtClose(h);
                return;
            }
            NtClose((HANDLE)G32(e));
            G32(e) = (DWORD)h;
            Log("music: the game had opened its own bgm_stream.xwb first, exchanged");
            return;
        }
}

static long Hook_ReadStart(DWORD file, DWORD dest, DWORD *size_out, DWORD max_size)
{
    DWORD padded, asked;
    file &= 0xFFFF;
    asked = file;
    if (file == BGM_XSB_FILE && s_bgm_xsb) TakeBgmXwb(), file = s_bgm_xsb, s_bgm_served = TRUE;
    EnsureBgmIds();  /* the game sets its sound list up at some point after start: before a fight's reads */
    Trace(TRACE_FILE_READ, file, dest, max_size, 0);
    if (file == 665) s_selcmnPasses = 0, s_selcmn = dest;
    if (file == 667) ClearPending();  /* spModeW.xpr: the mode menu, nothing picked any more */
    /* fight HUD (spGameW), mode menu (spModeW), stage select: character select is over (694: Settings) */
    if ((file == 664 || file == 667 || file == 677 || file == 694) && s_on_select) SelLeave();
    if (!IsMod(file)) {
        DWORD at, size;
        if (AfsFind(file, &at, &size) < 0) return ((ReadStartFn)Tramp_ReadStart)(file, dest, size_out, max_size);
        padded = RoundSector(size);
    } else {
        padded = RoundSector(s_files[file - MOD_FILE_BASE].size);
        if (max_size && padded > max_size) padded = 0;  /* checked at start-up; never expected */
    }
    if (G32(G_READ_SLOT + 0x20) != 0 || s_req_state != REQ_IDLE) return -1;  /* the one slot is busy */
    G32(G_READ_SLOT + 0x00) = 0;
    G8(G_READ_SLOT + 0x08) = 0;
    G16(G_READ_SLOT + 0x0A) = (WORD)asked;  /* the number the game asked for */
    G16(G_READ_SLOT + 0x0C) = 0;
    G32(G_READ_SLOT + 0x10) = dest;
    G32(G_READ_SLOT + 0x14) = padded;
    G32(G_READ_SLOT + 0x18) = max_size;
    G32(G_READ_SLOT + 0x1C) = 0;
    if (size_out) *size_out = padded;

    s_req_file = file;
    s_req_dest = dest;
    s_req_size = padded;
    s_req_cancel = FALSE;
    __lwsync();
    s_req_state = padded ? REQ_PENDING : REQ_DONE;
    __lwsync();
    G32(G_READ_SLOT + 0x20) = READ_MARKER;   /* last: a poll that sees it also sees the request */
    return 0;
}

/* 824026E8 DOA_FileReadPoll: non-zero while the read runs */
static long Hook_ReadPoll(long slot)
{
    if (slot < 1 && G32(G_READ_SLOT + 0x20) == READ_MARKER) {
        BOOL failed;
        if (s_req_state == REQ_PENDING) return 1;
        __lwsync();
        failed = s_req_state == REQ_FAILED;
        s_req_state = REQ_IDLE;
        G32(G_READ_SLOT + 0x20) = 0;
        if (failed) {  /* its own read, with its own retries and message */
            ((ReadStartFn)Tramp_ReadStart)(s_req_file, s_req_dest, NULL, G32(G_READ_SLOT + 0x18));
            return 1;
        }
        return 0;
    }
    return ((ReadPollFn)Tramp_ReadPoll)(slot);
}

/* 82402850 FileRead_Abort */
static void Hook_ReadAbort(long slot)
{
    if (slot == 0 && G32(G_READ_SLOT + 0x20) == READ_MARKER) {
        s_req_cancel = TRUE;
        while (s_req_state == REQ_PENDING) Sleep(1);  /* the plugin thread is writing into dest */
        s_req_state = REQ_IDLE;
        G32(G_READ_SLOT + 0x14) = 0;
        G32(G_READ_SLOT + 0x18) = 0;
        G32(G_READ_SLOT + 0x1C) = 0;
        G32(G_READ_SLOT + 0x20) = 0;
        G16(G_READ_SLOT + 0x0A) = FILE_NONE;
        G32(G_READ_SLOT + 0x10) = 0xFFFFFFFF;
        return;
    }
    ((ReadAbortFn)Tramp_ReadAbort)(slot);
}

/* 82402910 DOA_FileReadError */
static void Hook_ReadError(DWORD file)
{
    if (IsMod(file & 0xFFFF)) return;
    ((ReadErrorFn)Tramp_ReadError)(file);
}

/* 824029F0: file size in bytes (sectors * 2048) */
static DWORD Hook_GetSize(DWORD file)
{
    DWORD at, size;
    file &= 0xFFFF;
    if (file == BGM_XSB_FILE && s_bgm_xsb) file = s_bgm_xsb;
    if (IsMod(file)) return RoundSector(s_files[file - MOD_FILE_BASE].size);
    if (AfsFind(file, &at, &size) >= 0) return RoundSector(size);
    return ((GetSizeFn)Tramp_GetSize)(file);
}

/* where a costume comes from: 0 DOA4 (also when a mod replaces its files), 1 DOA1 Ultimate, 2 DOA2 Hard*Core, 3 DOA2 Ultimate,
 * 4 DOA3, 5 a mod (every other section of doa4lr.ini). The Mod Manager's imported models are called doa1_..., doahc_..., doa2_...
 * and doa3_... */
static DWORD CosGame(DWORD c, DWORD idx)
{
    DWORD f = idx < s_list_len[c] ? s_list[c][idx * 4] : FILE_NONE;
    const char *n;
    if (idx >= MAX_COSTUMES || !s_entry_sec[c][idx]) return 0;
    if (!IsMod(f)) return 5;                /* a new look of a costume of the disc */
    n = s_files[f - MOD_FILE_BASE].name;
    return _strnicmp(n, "doa1_", 5) == 0 ? 1 : _strnicmp(n, "doahc_", 6) == 0 ? 2 : _strnicmp(n, "doa2_", 5) == 0 ? 3 : _strnicmp(n, "doa3_", 5) == 0 ? 4 : 5;
}

/* the costumes [lo, hi) of cos's game on character select (they stand together), and that game. FALSE:
 * the character has costumes of one game only, or the option is off */
static BOOL CosTab(DWORD c, DWORD cos, DWORD n, DWORD *lo, DWORD *hi, DWORD *game)
{
    DWORD i, at = 0, first = 0, g = 0, last = 0xFF;
    BOOL found = FALSE;
    *lo = 0, *hi = n, *game = 0;
    if (s_netIn) return FALSE;
    if (!s_opt_tabs || c >= NUM_CHARS || !s_modded[c]) return FALSE;
    if (n > v_costumes[c]) n = v_costumes[c];
    if (cos >= n) return FALSE;
    for (i = 0; i < n; i++) {
        g = CosGame(c, v_map[c][at]);
        at += v_hair[c][i];
        if (g != last) {
            if (found) break;
            first = i, last = g;
        }
        if (i == cos) found = TRUE;
    }
    if (!first && i == n) return FALSE;
    *lo = first, *hi = i, *game = last;
    return TRUE;
}

static void PointGame(DWORD c)
{
    G32(G_CHAR_FILE_TABLE + c * 8 + 4) = (DWORD)s_list[c];
#ifdef HAS_NET
    if (s_netIn) {        /* the files of the added costumes stay: this console's own fighter can wear them */
        G32(G_MAP + c * 4) = s_ret_map[c];
        G32(G_HAIR_COUNTS + c * 4) = s_ret_hair[c];
        G8(G_MAP_COUNT + c) = s_ret_len[c];
        return;
    }
#endif
    G32(G_MAP + c * 4) = (DWORD)v_map[c];
    G32(G_HAIR_COUNTS + c * 4) = (DWORD)v_hair[c];
    G8(G_MAP_COUNT + c) = v_map_len[c];
}

/* the visible tables from the full ones (game thread or start-up, never during character
 * select: its cursor indexes them) and the game pointed at them */
static void ApplyVisible(void)
{
    DWORD c, i, k, g, at;
    for (c = 0; c < NUM_CHARS; c++) {
        DWORD hc = s_hid_cos[c], hm = s_hid_map[c], hn = s_opt_hidden ? 0 : s_hid_n[c], n;
        if (!s_modded[c]) continue;
        if (s_opt_tabs) {
            /* sorted: DOA4, DOA1 Ultimate, DOA2 Hard*Core, DOA2 Ultimate, DOA3, the mods, what was saved on this character select */
            DWORD m = 0, old = s_costumes[c] - s_cosNew[c];
            for (g = n = 0; g < 8; g++)
                for (i = at = 0; i < s_costumes[c]; at += s_hair[c][i++]) {
                    if ((hn && i >= hc && i < hc + hn) || (i < old ? CosGame(c, s_map[c][at]) : 6) != g) continue;
                    v_hair[c][n++] = s_hair[c][i];
                    for (k = 0; k < s_hair[c][i]; k++) v_map[c][m++] = s_map[c][at + k];
                }
            v_costumes[c] = (BYTE)n;
            v_map_len[c] = (BYTE)m;
        } else {
            for (i = n = 0; i < s_costumes[c]; i++)
                if (!hn || i < hc || i >= hc + hn) v_hair[c][n++] = s_hair[c][i];
            v_costumes[c] = (BYTE)n;
            for (i = n = 0; i < s_map_len[c]; i++)
                if (!hn || i < hm || i >= hm + hn) v_map[c][n++] = s_map[c][i];
            v_map_len[c] = (BYTE)n;
        }
        PointGame(c);
    }
    s_vis_dirty = FALSE;
}

#ifdef DOA4_RECOMP
/* the Recomp's menu has boxes for three extra costumes (Helena, Kokoro, Christie): a click gives the game its own tables
 * for that fighter. Ours go back in each time, they have those costumes too (hidden_costumes) */
static void KeepTables(void)
{
    DWORD c;
    if (s_vis_dirty) return;      /* they are being made */
    for (c = 0; c < NUM_CHARS; c++)
        if (s_modded[c] && v_map_len[c] && (G32(G_MAP + c * 4) != (DWORD)v_map[c] || G32(G_HAIR_COUNTS + c * 4) != (DWORD)v_hair[c]
                                            || G8(G_MAP_COUNT + c) != v_map_len[c])) {
            PointGame(c);
            Log("the Recomp changed the costumes of character %u, changed back", c);
        }
}
#endif

static BOOL s_alphaGridOk;               /* alpha_select switchable */
static BOOL s_stage_list_on;              /* the plugin's stage list is in (tag_all_stages switchable) */
static void ApplyAlphaGrid(void);
static void ApplyTagStages(void);

/* 82525E80 fills the select screen's costume counts (83103000 + player * 0x19, one byte
 * per character id) from the save. New costumes are added once the retail ones are all
 * unlocked; counts above retail (edited saves) become retail + new. */
static void Hook_FillCounts(DWORD a, DWORD b, DWORD c, BYTE *counts)
{
    DWORD id;
    Trace(TRACE_SELECT_INIT, 0, 0, 0, 0);
    ClearPending();
    /* options switched in the menu: before the select screen reads its tables */
    for (id = 0; id < NUM_CHARS; id++)
        if (s_cosNew[id]) s_cosNew[id] = 0, s_vis_dirty = TRUE;
    if (s_vis_dirty) ApplyVisible();
    ApplyAlphaGrid();
    s_on_select = TRUE;
    ((FillCountsFn)Tramp_FillCounts)(a, b, c, counts);
    for (id = 0; id < NUM_CHARS; id++) {
        /* what the character's tables hold: retail (82C34888) plus the plugin's costumes */
        DWORD retail = G8(G_COSTUME_LIMIT + id), avail = s_modded[id] ? CosCount(id) : retail;
#ifdef HAS_NET
        if (s_netIn) {
            if (counts[id] > retail || (id == ALPHA_CHAR && s_netAlpha)) counts[id] = (BYTE)retail;
            continue;
        }
#endif
        if (counts[id] < retail && !s_modded[id]) continue;  /* not everything unlocked yet: keep */
        /* a character with costumes of the plugin shows all of them, else the added ones
         * (after the retail list) stay out of reach while one retail costume is locked */
        if (counts[id] < retail) Trace(TRACE_COUNT_CAP, id, counts[id], avail, 1);
        /* A save with more unlocked costumes than the tables hold (edited saves) gives
         * select slots past the hair-count table: their count is 0 and the hair cursor's
         * "% count" traps (Kasumi 10/7, Tina 6/5). Cap them; the save is not changed. */
        else if (counts[id] != avail) Trace(TRACE_COUNT_CAP, id, counts[id], avail, 0);
        counts[id] = (BYTE)avail;
    }
}

/* 8245D538 CHR_DrawAlpha152(player): her three refraction passes. For a costume with its
 * own look, swap the two source constants in for this draw and put the retail ones back:
 *   8357EE30 = RefractColor (c28): the body tint, built once by 8245C270 while bit 0 of
 *              8357EE40 is clear;
 *   82F6A330 = Color (c30) of the glow composite (ps 821D4600 / 821D47B8: rgb * w): the aura.
 * Nothing else in the game reads either (find_refs). */
#define G_ALPHA_TINT       T(0x8357EE30)
#define G_ALPHA_TINT_BUILT T(0x8357EE40)
#define G_ALPHA_REFRACT    T(0x82F6A330)
#define G_FIGHTER_SETUP    T(0x83033B00)  /* + player * 0x9C: +0x41 char, +0x42 costume (list index) */
typedef void (*DrawAlphaFn)(DWORD player);

#define G_SPECIAL_PASS_EARLY T(0x8357A148)
static DWORD s_sel_tick;          /* last frame of the select task's model update */
static float s_edLiveTint[4], s_edLiveAura[4];  /* the color editor's colors (menu.c) */
static DWORD s_edLivePlayer = 0xFF;              /* the player they are drawn on, 0xFF none */
static BOOL s_hdrs_ok, s_sel_built, s_sel_failed, s_sel_on;
static WORD s_selWait;
static BYTE s_sel_ok[4], s_sel_drawn[4], s_sel_skip_traced;
static BOOL s_draw_alpha_hooked;
static DWORD s_sel_steps;
static DWORD s_sel_bad_frames;  /* frames in a row with the switch but no fight branch */

/* 0.40: what her passes see, once per place (0 select, 1 fight) and costume: the EDRAM base
 * her 512x512 surfaces are built at (83579C48 / 4C), the viewport, the frame's target
 * (831A7AB8), the box 8245C8D0 computed (82C4D0C4 / C8 scale, 831A61CC / D0 offset) and the
 * camera values the glow pass projects with (83033150 fov, 83033154 near, 830318FC far). */
static void AlphaDiag(DWORD where, DWORD player)
{
    static BYTE done[2];
    DWORD k;
    (void)player;
    /* once per place and session (0.41 logged it every frame: the flood stalled the game) */
    if (where > 1 || done[where]) return;
    done[where] = 1;
    Trace(TRACE_ALPHA_DIAG, where << 8 | 0, G32(T(0x83579C48)), G32(T(0x83579C4C)), G32(T(0x831A7AB8)));
    Trace(TRACE_ALPHA_DIAG, where << 8 | 1, G32(T(0x83579C2C)), G32(T(0x83579C30)), G32(T(0x83579C34)));
    Trace(TRACE_ALPHA_DIAG, where << 8 | 2, G32(T(0x83579C38)), G32(T(0x82C4D0C4)), G32(T(0x82C4D0C8)));
    Trace(TRACE_ALPHA_DIAG, where << 8 | 3, G32(T(0x831A61CC)), G32(T(0x831A61D0)), G32(T(0x83033150)));
    Trace(TRACE_ALPHA_DIAG, where << 8 | 4, G32(T(0x83033154)), G32(T(0x830318FC)), G32(T(0x82E6EC14) + 0x18));
    for (k = 0; k < 4; k++)
        Trace(TRACE_ALPHA_DIAG, where << 8 | (5 + k), G32(T(0x8321B0B0) + k * 16), G32(T(0x8321B0B0) + k * 16 + 4),
              G32(T(0x8321B0B0) + k * 16 + 8));
}

/* tag partners (players 2 and 3): the game keeps a record per team, +4 active, +6 char, +7 costume,
 * +8 slot; its drawing code takes the one G_PARTNER_TEAM names */
#define G_PARTNER_TEAM  T(0x831A5FC4)
static DWORD PartnerRec(DWORD team) { return team == 1 ? T(0x830BC6C0) : T(0x830BCEB0); }
static BOOL s_partnerOk;      /* the fight's partner checks are redirected (InstallLookStubs) */

/* draws a player with fn (her passes) in the costume's Alpha-152 look colors */
static void DrawLook(DWORD player, DrawAlphaFn fn)
{
    DWORD chr, costume, li, saved_tint[4], saved_refract[4], saved_built, i;
    const float *tint, *aura;
    if (player == s_edLivePlayer) {
        tint = s_edLiveTint;  /* the color editor's values (menu.c) */
        aura = s_edLiveAura;
    } else {
        chr = G8(G_FIGHTER_SETUP + player * 0x9C + 0x41);
        costume = G8(G_FIGHTER_SETUP + player * 0x9C + 0x42);
        if (player >= 2) chr = G8(PartnerRec(player & 1) + 6), costume = G8(PartnerRec(player & 1) + 7);
        li = chr < NUM_CHARS && costume < MAX_COSTUMES ? s_look_idx[chr][costume] : 0;
        if (!li || !s_look_colors[li - 1]) {
            fn(player);
            return;
        }
        tint = s_look_tint[li - 1];
        aura = s_look_refract[li - 1];
    }
    for (i = 0; i < 4; i++) {
        saved_tint[i] = G32(G_ALPHA_TINT + i * 4);
        saved_refract[i] = G32(G_ALPHA_REFRACT + i * 4);
    }
    saved_built = G32(G_ALPHA_TINT_BUILT);
    for (i = 0; i < 4; i++) {
        G32(G_ALPHA_TINT + i * 4) = *(const DWORD *)&tint[i];
        G32(G_ALPHA_REFRACT + i * 4) = *(const DWORD *)&aura[i];
    }
    G32(G_ALPHA_TINT_BUILT) = saved_built | 1;  /* use our tint, don't rebuild */
    fn(player);
    for (i = 0; i < 4; i++) {
        G32(G_ALPHA_TINT + i * 4) = saved_tint[i];
        G32(G_ALPHA_REFRACT + i * 4) = saved_refract[i];
    }
    G32(G_ALPHA_TINT_BUILT) = saved_built;
}

static void Hook_DrawAlpha(DWORD player)
{
    /* on character select she is drawn with the select screen's fighters (Hook_SelDraw) */
    if (s_on_select && s_sel_on) return;
    if (player >= 2) {
        /* the partner. A fight has one at a time, whichever team it is on: player 2, record 0 (the
         * normal draw 82354EB8 asks for 0, 1, 2 too). The other record is the select screen's, with
         * the bones it had there: 1.5 drew it as well, a ghost in the fight */
        if (s_partnerOk && G8(PartnerRec(player & 1) + 0x55)) return;   /* hidden */
    }
    DrawLook(player, (DrawAlphaFn)Tramp_DrawAlpha);
    if (G32(G_SPECIAL_PASS_EARLY)) AlphaDiag(1, player);
}

/* plugin thread: serves the read the game asked for */
static void ServeRead(void)
{
    const ModFile *m;
    DWORD want;
    if (s_req_state != REQ_PENDING) return;
    __lwsync();
    if (!IsMod(s_req_file)) {
        ServeGameFile(s_req_file);
        return;
    }
    m = &s_files[s_req_file - MOD_FILE_BASE];
    want = m->size;
    if (ReadWhole(m->name, (void *)s_req_dest, want) != want) {
        Log("read of %s failed", m->name);
        Notify("A costume could not be loaded");
    }
    memset((BYTE *)s_req_dest + want, 0, s_req_size - want);
    __lwsync();
    s_req_state = REQ_DONE;
}

/* keep_debris: broken pieces stay until the stage reloads.
 * Breakables (shared class 825456F0..: a piece object with a linked list of fragments; each
 * frame 82545A18 / 82545B88 unlink and destroy a fragment whose state (+0x30 getter) is 0)
 * lose their pieces off camera in three ways, all in the fragment's "add to draw list"
 * method (vtable +0x54), when the visibility test (825454D0 / 8254CF48) says not visible:
 *   82548670 (shared; Great Hall, most stages' generic fragments): ~1% chance per frame
 *            (8276B770 < 0x028F5C28) to set the state to 0      -> bge made b
 *   826C9FA8 (Great Hall): at rest (state 3) and +0x98 == 1    -> state 0, bne made b
 *   Market's fragment classes: at rest (state 3) -> 82545E38 (unlink + destroy) -> nop
 * Not visible then only means not drawn this frame. The piece reset (825459B0, run when
 * the stage (re)loads, e.g. falling to the lower floor) still clears every fragment. */
static const DWORD DEBRIS_MK_KILL[15] = {0x8263A544, 0x8263A59C, 0x8263A644, 0x8263A840, 0x8263AF0C,
                                         0x8263BDD8, 0x8263CE00, 0x8263CEFC, 0x8263D0EC, 0x8263F714,
                                         0x8264067C, 0x82642A48, 0x82642B44, 0x82642D34, 0x8266157C};
static DWORD s_debrisOrig[15];   /* the bl 82545E38 words, to put back */
static BOOL s_debrisOk, s_debrisOn;

/* plugin thread, start-up: is the code what keep_debris patches? */
static BOOL CheckDebrisCode(void)
{
    DWORD i;
    s_debrisOk = CodeIs(0x8254870C, 0x40980024) && CodeIs(0x826CA208, 0x409A0054);
    for (i = 0; i < 15 && s_debrisOk; i++) {
        DWORD wd = G32(T(DEBRIS_MK_KILL[i]));
        DWORD t = T(DEBRIS_MK_KILL[i]) + ((wd & 0x03FFFFFC) | ((wd & 0x02000000) ? 0xFC000000 : 0));
        if ((wd & 0xFC000003) != 0x48000001 || t != T(0x82545E38)) s_debrisOk = FALSE;
        s_debrisOrig[i] = wd;
    }
    s_debrisOn = FALSE;
    return s_debrisOk;
}

/* any thread (the menu switches it live): no log here */
static void SetDebris(BOOL on)
{
    DWORD i;
    if (!s_debrisOk || on == s_debrisOn) return;
    WriteCode(T(0x8254870C), on ? 0x48000024 : 0x40980024);  /* b / bge 0x82548730: random removal */
    WriteCode(T(0x826CA208), on ? 0x48000054 : 0x409A0054);  /* b / bne 0x826CA25C: Great Hall */
    for (i = 0; i < 15; i++) WriteCode(T(DEBRIS_MK_KILL[i]), on ? 0x60000000 : s_debrisOrig[i]);
    s_debrisOn = on;
}

static void PatchDebris(void)
{
    if (!s_debrisOk) {
        Log("keep_debris: code differs, not patched");
        return;
    }
    SetDebris(TRUE);
    Log("keep_debris: broken pieces stay until the stage reloads (15 Market sites, 2 shared)");
}

/* trace: watch the stage state that breakables may use, and log every change with the
 * time, so a log shows what changes when a broken object disappears off camera.
 *   82E764F0 u32  state mask (breakable / switchable collision edges pick their kind by it)
 *   82FCC8E7 u8   stage variant;  831A4F03 u8  its copy (TS's stage state reads it)
 *   8319B180 u32  read by TS's stage state (1 -> state 9) */
static DWORD s_watch_last[4] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
static void WatchStageState(void)
{
    static const DWORD addr[4] = {0x82E764F0, 0x82FCC8E7, 0x831A4F03, 0x8319B180};
    static const char *const name[4] = {"state mask 82E764F0", "variant 82FCC8E7", "variant copy 831A4F03",
                                        "8319B180"};
    DWORD k, v, slot = G8(G_STAGE_CUR_SLOT) & 1;
    for (k = 0; k < 4; k++) {
        v = (k == 0 || k == 3) ? G32(T(addr[k])) : G8(T(addr[k]));
        if (v != s_watch_last[k]) {
            Log("%8u stage %02X: %s %08X -> %08X", GetTickCount(), G8(G_STAGE_IN_SLOT + slot), name[k],
                s_watch_last[k], v);
            s_watch_last[k] = v;
        }
    }
}

/* Character load watch (trace = 1, plugin thread, reads only): logs each step of the
 * game's character loader and what hangs off the fighter, so the last line before a crash
 * says how far the game got. Rev 1 addresses:
 *   830ADBE8 + p*0x2C  char load record: +4 state (FF idle, 0 start .. 0A done), +7 char,
 *                      +8 costume, +0x20 what is reloaded (1 model, 2 head)
 *   830ADC9C + p*0x10  program (move script / select motions) load: +0 state
 *   8302BB36 + p*8     the fighter's char as drawn, +2 its Alpha flag
 *   833019C0 + i*0xC0  model instance i (0/1 fighters, 4/5 their heads): model pointer
 *   83303BBC + s*0xC   Alpha-152's own spark effect of slot s (82378918 makes it for char 16)
 *   83301930           flipped by EFF_Update each frame: the game loop's heartbeat */
#define WATCH_N 14
static DWORD s_cw_last[WATCH_N];
static DWORD s_cw_flip, s_cw_flip_tick, s_cw_frames;
static BOOL s_cw_stopped, s_cw_init;
static DWORD s_cw_long;

/* The game's main thread when its loop stands still: who called whom, from its stack (read only).
 * s_gameSp is a frame of the main render, the main loop is above it. Below it, the lowest frame whose
 * chain leads up there: where the thread is now (or, when that is higher up, where it last was). */
static volatile DWORD s_gameSp;
#pragma optimize("s", on)
/* the frame above q (0: none that can be read) and the return address kept under it. The thread runs on while its stack
 * is read, so every word is read once, and only what was checked is used */
static DWORD FrameAbove(DWORD q, DWORD *ret)
{
    DWORD k;
    if (!q || (q & 15) || !MmIsAddressValid((PVOID)q)) return 0;
    k = *(volatile DWORD *)q;
    if (k <= q || k - q > 0x4000 || (k & 15) || !MmIsAddressValid((PVOID)(k - 8)) || !MmIsAddressValid((PVOID)k)) return 0;
    *ret = *(volatile DWORD *)(k - 8);
    return k;
}
static DWORD StackTrail(DWORD from, DWORD top, const char *who)
{
    DWORD p, q, n, k, at, ret[18];
    char line[200];
    for (p = from; p < top; p += 16) {
        if (!MmIsAddressValid((PVOID)p)) {
            p |= 0xFF0;
            continue;
        }
        for (q = p, n = 0; q < top && n < 64; n++, q = k) {
            if ((k = FrameAbove(q, &at)) == 0 || at < 0x80040000 || at >= 0x8C000000 || (at & 3)) break;
            if (n < 18) ret[n] = at;
        }
        if (q < top || n < 2) continue;
        /* up to four more above the main loop, by the same rules */
        for (k = n + 4; n < k && n < 18 && (q = FrameAbove(q, &at)) != 0; n++) ret[n] = at;
        if (n > 18) n = 18;
        for (k = at = 0; k < n; k++) at += _snprintf(line + at, sizeof line - at - 1, " %08X", ret[k]);
        line[at] = 0;
        Log("           %s (stack %08X):%s", who, p, line);
        return p;
    }
    return 0;
}
static void GameThreadTrail(void)
{
    static DWORD said;
    DWORD top = s_gameSp & ~15u, task = G32(T(0x831011CC)), f, k, n;
    char who[24];
    if (!top || said >= 16) return;
    /* 1.33: the lowest chain can be an old one that nothing has written over yet: the next ones too */
    for (n = 0, k = top - 0x6000; n < 4 && (k = StackTrail(k, top, "its thread")) != 0; n++, k += 16) ;
    if (n) said++;
    /* 1.32: the game's 24 tasks run on stacks of their own (824F31E8): the one that has its turn, where it is */
    if (task >= 24) return;
    f = G32(T(0x83100F28) + task * 0x1C + 8);
    if (!f || !MmIsAddressValid((PVOID)f) || !MmIsAddressValid((PVOID)(f + 0x34))) return;
    for (top = G32(f + 0x34) & ~15u, n = 0; n < 64 && MmIsAddressValid((PVOID)top); n++, top = k) {
        if ((k = FrameAbove(top, &f)) == 0) break;
    }
    _snprintf(who, sizeof who - 1, "its task %u", task), who[sizeof who - 1] = 0;
    if (n) StackTrail(top - 0x6000, top, who);
}
#pragma optimize("", on)

static void WatchCharState(void)
{
    static const char *const name[WATCH_N] = {
        "p0 load state", "p0 load char", "p0 load costume", "p0 load parts", "p0 program state",
        "p0 drawn char", "p0 Alpha flag", "p0 model", "p0 head model", "p0 Alpha sparks",
        "p1 load state", "p1 drawn char", "p1 model", "p1 Alpha sparks"};
    DWORD v[WATCH_N], k, now = GetTickCount(), flip = G32(T(0x83301930));
    v[0] = G8(T(0x830ADBEC));
    v[1] = G8(T(0x830ADBEF));
    v[2] = G8(T(0x830ADBF0));
    v[3] = G8(T(0x830ADC08));
    v[4] = G8(T(0x830ADC9C));
    v[5] = G8(T(0x8302BB36));
    v[6] = G8(T(0x8302BB38));
    v[7] = G32(T(0x833019C0));
    v[8] = G32(T(0x833019C0) + 4 * 0xC0);
    v[9] = G32(T(0x83303BBC));
    v[10] = G8(T(0x830ADBEC) + 0x2C);
    v[11] = G8(T(0x8302BB36) + 8);
    v[12] = G32(T(0x833019C0) + 0xC0);
    v[13] = G32(T(0x83303BBC) + 0xC);
    if (!s_cw_init) {
        for (k = 0; k < WATCH_N; k++) s_cw_last[k] = v[k];
        s_cw_flip = flip;
        s_cw_flip_tick = now;
        s_cw_init = TRUE;
        return;
    }
    if (flip != s_cw_flip) {
        s_cw_flip = flip;
        s_cw_flip_tick = now;
        s_cw_frames++;
        if (s_cw_stopped) {
            Log("%8u   game loop running again (frame %u)", now, s_cw_frames);
            s_cw_stopped = FALSE;
        }
    } else if (!s_cw_stopped && now - s_cw_flip_tick > 400) {
        Log("%8u   game loop stopped after frame %u (%u ms without a frame)", now, s_cw_frames, now - s_cw_flip_tick);
        LogFlush();   /* (the trail reads the game's stack: the line above is safe first) */
        GameThreadTrail();
        s_cw_stopped = TRUE;
    } else if (s_cw_stopped && now - s_cw_flip_tick > 3000 && s_cw_long != s_cw_flip_tick) {
        s_cw_long = s_cw_flip_tick;
        Log("%8u   still no frame after 3 s", now);
        GameThreadTrail();
    }
    for (k = 0; k < WATCH_N; k++)
        if (v[k] != s_cw_last[k]) {
            Log("%8u   frame %u: %s %X -> %X", now, s_cw_frames, name[k], s_cw_last[k], v[k]);
            s_cw_last[k] = v[k];
        }
}

/* ---------------------------------------------------------------------- set-up --- */

static BOOL SitesMatch(BOOL log)
{
    DWORD i, k;
    BOOL ok = TRUE;
    for (i = 0; i < sizeof EXPECTED_CODE / sizeof EXPECTED_CODE[0]; i++) {
        if (!MmIsAddressValid((PVOID)T(EXPECTED_CODE[i].addr))) return FALSE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(EXPECTED_CODE[i].addr + k * 4, EXPECTED_CODE[i].words[k])) {
                if (log) Log("  code %08X (%08X): %08X", EXPECTED_CODE[i].addr + k * 4, T(EXPECTED_CODE[i].addr + k * 4),
                             G32(T(EXPECTED_CODE[i].addr + k * 4)));
                ok = FALSE;
            }
    }
    for (i = 0; i < sizeof EXPECTED_DATA / sizeof EXPECTED_DATA[0]; i++) {
        if (!MmIsAddressValid((PVOID)T(EXPECTED_DATA[i].addr))) return FALSE;
        if (G32(T(EXPECTED_DATA[i].addr)) != T(EXPECTED_DATA[i].value)) {
            if (log) Log("  table %08X: %08X, expected %08X", T(EXPECTED_DATA[i].addr), G32(T(EXPECTED_DATA[i].addr)),
                         T(EXPECTED_DATA[i].value));
            ok = FALSE;
        }
    }
    return ok;
}

static void MenuReset(void);

static void ResetState(void)
{
    MenuReset();
    memset(s_entry_sec, 0, NUM_CHARS * sizeof *s_entry_sec);
    s_num_secs = 0;
    s_num_mat = 0;
    memset(s_cos_first, 0, sizeof s_cos_first);
    s_num_files = 0;
    s_req_state = REQ_IDLE;
    s_num_stages = 0;
    s_story_on = FALSE;
    s_pending_story_set = 0xFF;
    memset(s_modded, 0, sizeof s_modded);
    memset(s_look_idx, 0, NUM_CHARS * sizeof *s_look_idx);
    memset(s_look_flag, 0, LOOK_FLAGS);
    s_num_looks = 0;
    s_look_other = FALSE;
    s_cw_init = s_cw_stopped = FALSE;
    s_sparks_on = FALSE;
    s_sel_built = s_sel_failed = s_sel_on = s_draw_alpha_hooked = FALSE;
    s_sel_tick = 0;
    s_sel_skip_traced = 0;
    memset(s_sel_ok, 0, sizeof s_sel_ok);
    memset(s_sel_drawn, 0, sizeof s_sel_drawn);
    s_partnerOk = FALSE;
    s_sel_steps = 0;
    memset(s_split_char, 0, sizeof s_split_char);
    s_unfit[0] = 0;
    memset(s_partMem, 0, sizeof s_partMem);  /* the game's memory: gone with it */
    memset((void *)s_partLog, 0, sizeof s_partLog);
    s_bgm_xsb = 0;
    s_bgm_served = FALSE;
    memset(s_bgmCue, 0, sizeof s_bgmCue);
    s_numSongNames = 0;
    s_bgmOrigOk = FALSE;
    memset(s_hid_n, 0, sizeof s_hid_n);
    memset(s_cosNew, 0, sizeof s_cosNew);
    s_vis_dirty = FALSE;
    s_alphaGridOk = FALSE;
    s_stage_list_on = FALSE;
    s_game_sizes_ok = FALSE;
    s_sel_bad_frames = 0;
    s_on_select = FALSE;
    s_memA = s_memB = s_sizeA = s_sizeB = 0;
    s_cw_frames = 0;
    /* 0.87: tables made on a game thread can be gone with the game; the next DOA4 start must
     * not use them (the song id list pointed the new game's sound list at freed memory) */
    if (s_idListSys) MemFree(s_idList);
    s_idList = NULL;
    s_idListSys = FALSE;
    s_idBusy = 0;
    if (!s_matSys) {
        s_mat = NULL;
        s_cap_mat = 0;
    }
}

/* --- Alpha-152's pass on other characters' costumes ---------------------------------
 * The render side asks "is this fighter Alpha?" with cmplwi crN, rX, 0x10. CHR_CostumeSetup
 * (82354F80) stores the answer per slot (8302BB34 + slot * 8: +2 char, +3 costume, +4 flag),
 * so one stub there decides from s_look_flag (slots 0 and 1; LookSync does the rest) and the per-player checks
 * read that flag. Every stub sits in an unused function of the game (8288E558: nothing
 * branches to it or points at it), within branch range, and returns with a relative b, so
 * no register but r12 (and r6 in CHR_CostumeSetup, both dead there) is touched; each site
 * is switched over with one word. Tag partners (1.5): where the game loads the partner record's
 * character, a stub gives 16 for a costume with the look (PARTNER_SITES). */
#define CAVE_REV1      0x8288E558
#define CAVE           T(CAVE_REV1)
#define CAVE_BYTES     0x474
#define G_SLOT_FLAGS   T(0x8302BB38)  /* + slot * 8 */
static const DWORD CAVE_OLD[4] = {0x7D8802A6, 0x4817486D, 0x9421FF20, 0x7C741B78};

typedef struct LookSite {
    DWORD addr;   /* cmplwi cr6, rX, 0x10 */
    BYTE reg;     /* rX */
    BYTE kind;    /* 0: CHR_CostumeSetup, 1: slot record (r30 + r31), 2: player 0, 3: player 1 */
} LookSite;
static const LookSite LOOK_SITES[] = {
    {0x82354FD4, 10, 0},  /* CHR_CostumeSetup: r10 char, r7 costume, r31 slot */
    {0x8234FB18, 11, 1},  /* normal draw 8234F9A8: record r30 (8302BB34) + r31 (slot * 8) */
    {0x8245D65C, 9, 2},   /* 8245D628 pass set-up, player 0 */
    {0x8245D688, 7, 3},   /*                       player 1 */
    {0x8245D7D4, 5, 2},   /* 8245D718 per-frame pass, player 0 */
    {0x8245D7EC, 3, 3},   /*                          player 1 */
    {0x8245A82C, 9, 2},   /* 8245A808 render targets, player 0 */
    {0x8245A844, 7, 3},   /*                          player 1 */
};

/* lbz r11, 6(r11): the character of the partner record in r11, only ever compared with 16 */
static const DWORD PARTNER_SITES[] = {0x8245D6E0, 0x8245D820, 0x8245A888};
#define LBZ_R11_6 0x896B0006

static DWORD Cmplwi6(DWORD r, DWORD imm) { return 0x2B000000 | r << 16 | imm; }
static DWORD Branch(DWORD from, DWORD to) { return 0x48000000 | ((to - from) & 0x03FFFFFC); }
static DWORD Bc6(DWORD bit, DWORD from, DWORD to) { return 0x41800000 | (24 + bit) << 16 | ((to - from) & 0xFFFC); }
#define EQ 2
#define GT 1

/* the Alpha-look flag of player 0/1's own slot (setup +0x61; the opening demo puts fighters in
 * other slots than their player number) */
static BOOL SlotLook(DWORD player)
{
    DWORD slot = G8(G_FIGHTER_SETUP + player * 0x9C + 0x61);
    return slot < (s_partnerOk ? 4u : 2u) && G8(G_SLOT_FLAGS + slot * 8) == 1;
}

/* a tag partner: Alpha, or the look's flag on the partner's slot */
static BOOL PartnerLook(DWORD team)
{
    DWORD rec = PartnerRec(team), slot = G8(rec + 8);
    if (!G8(rec + 4)) return FALSE;
    return G8(rec + 6) == ALPHA_CHAR || (s_partnerOk && slot < 4 && G8(G_SLOT_FLAGS + slot * 8) == 1);
}

/* every frame, game thread: the slot flags as the loaded costumes want them. CHR_CostumeSetup sets
 * them only when it loads files: a costume with the look that shares its files with the one before (a
 * look on a base costume) kept that one's flag, and slots 2 and 3 (tag partners) never got one. A slot
 * no player and no partner uses is drawn normally: nothing else would draw it. */
static void LookSync(void)
{
    DWORD s, p, chr, cos, ls;
    BYTE want;
    for (s = 0; s < 4; s++) {
        ls = G_LOAD_STATE + s * 0x2C;
        chr = G8(ls + 3), cos = G8(ls + 4);
        if (G8(ls) != 0xFF || chr >= NUM_CHARS || cos >= MAX_COSTUMES || chr == ALPHA_CHAR ||
            chr != G8(G_DRAWN_CHAR + s * 8) || (chr == 5 && cos == 9) || s == s_edLivePlayer)
            continue;   /* (5, 9: the game's own exception) */
        want = 0;
        if (s_look_flag[(chr << 8) + cos])
            for (p = 0; p < 2; p++) {
                DWORD su = G_FIGHTER_SETUP + p * 0x9C, rec = PartnerRec(p);
                if (G8(su + 0x60) && G8(su + 0x61) == s && (s < 2 || s_partnerOk)) want = 1;
                /* (record 1 is only the select screen's) */
                if (s_partnerOk && (!p || s_on_select) && G8(rec + 4) && G8(rec + 8) == s) want = 1;
            }
        if (G8(G_SLOT_FLAGS + s * 8) != want) G8(G_SLOT_FLAGS + s * 8) = want;
    }
}

/* 8245D598(player): draw this player with Alpha's pass? Replaced whole (it is a leaf
 * whose second instruction is a relative branch): player 0/1 use the slot flag. */
static DWORD Hook_IsAlphaPass(DWORD player)
{
    DWORD chr;
    if ((long)player < 2) {
        if (!G8(G_FIGHTER_SETUP + player * 0x9C + 0x60)) return 0;  /* not active */
        chr = G8(G_FIGHTER_SETUP + player * 0x9C + 0x41);
        return chr == ALPHA_CHAR || SlotLook(player);
    }
    return PartnerLook(G32(G_PARTNER_TEAM));
}

/* --- Alpha-152's sparks while her model is unloaded (0.32) ----------------------------
 * 82378918 (each frame, from EFF_Update) gives every active fighter drawn as char 16 her
 * spark effect (object at 83303BBC + slot * 0xC) and detaches it once the fighter is no
 * longer Alpha. In a fight that always happens before her model goes; on the select screen
 * her model was unloaded (CHR_LoadUpdate state 0) with the sparks still attached and the
 * game stopped in that frame (0.31 log). So: a fighter whose character is loading gets no
 * sparks (stub at the char test 82378A20), and a request for a fighter drawn as Alpha
 * detaches them at once, the way 82378918 does (Hook_ChrRequest). */
#define SPARK_SITE_REV1 0x82378A20  /* cmplwi cr6, r5, 0x10: r5 drawn char, r11 slot */
#define SPARK_STUB_REV1 0x8288E98C  /* 8288E558 + 0x474 - 0x40 */
static BOOL PatchAlphaSparks(void)
{
    /* the stub goes in the last 0x40 bytes of the unused function 8288E558 (the look stubs
     * use its start) */
    static const DWORD STUB_OLD[8] = {0x556B1838, 0x7D6BD02E, 0x806B0004, 0x4BFFF7A9,
                                      0x817A01AC, 0x815A01A8, 0x396B0001, 0x7F0B5040};
    DWORD at = T(SPARK_STUB_REV1), site = T(SPARK_SITE_REV1), L = G_LOAD_STATE, w[8], k;
    if (!CodeIs(SPARK_SITE_REV1, 0x2B050010) || !CodeIs(SPARK_SITE_REV1 + 8, 0x409A00EC))
        return Log("alpha sparks: code at %08X differs, not patched", site), FALSE;
    for (k = 0; k < 8; k++)
        if (!CodeIs(SPARK_STUB_REV1 + k * 4, STUB_OLD[k]))
            return Log("alpha sparks: unused-code area differs, not patched"), FALSE;
    w[0] = 0x2B050010;                                       /* cmplwi cr6, r5, 0x10 */
    w[1] = 0x409A0018;                                       /* bne cr6, +0x18 (the b back) */
    w[2] = 0x1D8B002C;                                       /* mulli r12, r11, 0x2C */
    w[3] = 0x3CA00000 | (((L >> 16) + ((L >> 15) & 1)) & 0xFFFF);  /* lis r5, L@ha */
    w[4] = 0x38A50000 | (L & 0xFFFF);                        /* addi r5, r5, L@l */
    w[5] = 0x7CA560AE;                                       /* lbzx r5, r5, r12 */
    w[6] = 0x2B0500FF;                                       /* cmplwi cr6, r5, 0xFF: idle = Alpha */
    w[7] = Branch(at + 28, site + 4);                        /* b back */
    for (k = 0; k < 8; k++) WriteCode(at + k * 4, w[k]);
    WriteCode(site, Branch(site, at));
    s_sparks_on = TRUE;
    Log("alpha sparks: off while a fighter's character loads (stub %08X)", at);
    return TRUE;
}

/* --- Alpha-152's effects on another body (1.25) -----------------------------------------
 * Her sparks and glows use the pictures 1 - 120 of the body that is loaded (alp01 has 144; its
 * objects 29 - 33 only carry them). On another body those numbers are not pictures: the game gave
 * the GPU whatever came next in the file and stood still. Three functions look a picture up, each
 * for a record (+0 the picture, +8 slot): 82736BA8 first, 82736968 any of 1 - 29, 82737318 the next.
 * A body without them gets a picture with nothing on it. */
#define FX_PICTURES 121
#define G_MODEL_RES     T(0x830B5340)  /* + slot * 4 */
typedef void (*FxPicFn)(DWORD rec, DWORD first, DWORD last, DWORD ticks, DWORD loop);
static DWORD s_fxTex[10], s_fxMem;

static void FxPicFix(DWORD rec)
{
    DWORD slot = G32(rec + 8), model = slot < 4 ? G32(G_MODEL_RES + slot * 4) : 0, base, user, k;
    if (!model || !s_fxMem) return;
    base = G32(G32(model));
    user = base + G32(base + 0x14);          /* +0x14 how many pictures, +0x18 the first one's entry */
    if (G32(user + 0x14) >= FX_PICTURES) return;
    if (!s_fxTex[0]) {
        const DWORD *own = (const DWORD *)(base + G32(base + G32(user + 0x18) * 16 + 0x14) + 0xC);
        for (k = 1; k < 4; k++) s_fxTex[k] = own[k];
        s_fxTex[4] = 0x81000002, s_fxTex[5] = (MmGetPhysicalAddress((PVOID)s_fxMem) & 0xFFFFF000) | 0x54;  /* DXT5, 4 x 4 */
        s_fxTex[6] = 3 << 13 | 3, s_fxTex[7] = 0xD10, s_fxTex[8] = 0, s_fxTex[9] = 0x200;
        s_fxTex[0] = own[0];
    }
    G32(rec) = (DWORD)s_fxTex;
}
static void Hook_FxPic(DWORD rec, DWORD first, DWORD last, DWORD ticks, DWORD loop)
{
    ((FxPicFn)Tramp_FxPic)(rec, first, last, ticks, loop);
    FxPicFix(rec);
}
static void Hook_FxPicAny(DWORD rec)
{
    ((FxPicFn)Tramp_FxPicAny)(rec, 0, 0, 0, 0);
    FxPicFix(rec);
}
static void Hook_FxPicNext(DWORD rec)
{
    ((FxPicFn)Tramp_FxPicNext)(rec, 0, 0, 0, 0);
    FxPicFix(rec);
}
static void InstallFxPics(void)
{
    if (!CodeIs(0x82736BA8, 0x81430008) || !CodeIs(0x82736968, 0x7D8802A6) || !CodeIs(0x82737318, 0x8143000C)) {
        Log("Alpha-152's effects: the code differs, another body for her can stop the game");
        return;
    }
    s_fxMem = (DWORD)XPhysicalAlloc(0x4000, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!s_fxMem) return;
    memset((void *)s_fxMem, 0, 0x4000);
    s_fxTex[0] = 0;
    InstallHook(T(0x82736BA8), (DWORD)Hook_FxPic, (DWORD)Tramp_FxPic);
    InstallHook(T(0x82736968), (DWORD)Hook_FxPicAny, (DWORD)Tramp_FxPicAny);
    InstallHook(T(0x82737318), (DWORD)Hook_FxPicNext, (DWORD)Tramp_FxPicNext);
}

/* --- cloth of two fighters at once (1.25) ----------------------------------------------
 * A strip of cloth may not get further than its distance from the next one. With switch 0x10 of a cloth
 * the strips also keep that distance. The game puts the switch of the cloth it works on into 82FE0554, one
 * place for both fighters, and both are worked out at the same time: the cloth of one fighter could get the
 * switch of the other's. The step function 8233D648 now calls a copy of the distance function (82335FE0,
 * 51 words, no call in it) that reads the switch from the cloth itself (r28 there). */
#define APART_REV1 0x8288E888  /* in 8288E558: after the look stubs, before 8288E958 */
static void PatchClothApart(void)
{
    static const DWORD CALL[3] = {0x8233E328, 0x8233E388, 0x8233E3DC};
    DWORD at = T(APART_REV1), from = T(0x82335FE0), k;
    for (k = 0; k < 3; k++)
        if ((G32(T(CALL[k])) & 0xFC000003) != 0x48000001 || ((T(CALL[k]) + (G32(T(CALL[k])) & 0x03FFFFFC) - from) & 0x03FFFFFC)) return;
    if (!CodeIs(APART_REV1, 0x48000008) || !CodeIs(0x82335FF4, 0x3D6082FE) || !CodeIs(0x82336008, 0x816B0554) ||
        !CodeIs(0x8233600C, 0x2F0B0000) || !CodeIs(0x823360A8, 0x4E800020))
        return;
    for (k = 0; k < 51; k++) WriteCode(at + k * 4, G32(from + k * 4));
    WriteCode(at + 0x14, 0x817C000C);   /* lwz r11, 0xC(r28): the cloth's switches */
    WriteCode(at + 0x28, 0x556B06F6);   /* rlwinm r11, r11, 0, 27, 27: 0x10 */
    for (k = 0; k < 3; k++) WriteCode(T(CALL[k]), Branch(T(CALL[k]), at) | 1);
}

/* --- costume labels past COS. 10 (0.39) -----------------------------------------------
 * The select screen's costume list (82528190) draws row n with sprite 0x7B + n of its
 * sprite package (add r11, r31, r27 at 82528348; r27 = 0x6007B). The package holds
 * COS. 1 - COS. 10 (0x7B - 0x84) only, so with the plugin's costumes an 11th row drew 0x85
 * and on: other select sprites. A stub sends rows 11+ to label rects of the plugin's own (0.98;
 * before that they all reused COS. 10). Only r11 and cr6 change (the next cr6 user, 8252837C,
 * sets it first). */
#define COSLABEL_SITE_REV1 0x82528348  /* add r11, r31, r27 */
#define COSLABEL_STUB_REV1 0x8288E958  /* 8288E558 + 0x400, before the sparks stub */

/* The costume rows of a select panel (82528190(?, panel): panel +8 player, +0x1D char,
 * +0x2C costume under the cursor; the count from 83103000 + player * 0x19 + char): one label
 * sprite per row, y = 0x83 + 25 per row from row 0, so with more costumes than the panel
 * holds the rows ran into the character icons. The plugin shows costume_rows rows (10) and
 * scrolls them with the cursor: the loop starts at the first shown costume (r31, stub at
 * 82528240) and ends after the last (stub at 825283B0); its y still starts at the top, the
 * cursor test and the label use the real costume number. */
static volatile DWORD s_cos_cur, s_cos_end;
typedef struct TabName { float x; DWORD game, tick; BOOL picking; } TabName;
static TabName s_tabName[4];
#define COSROW_STUB_REV1 0x8288E970  /* 7 words up to the sparks stub */

/* COS. 11 and on (0.98): the plugin builds these plates from the game's own COS. 10 plate and the
 * digits of COS. 1 - 10 (tools/gen_cos_labels.py: positions, preview), into a texture of its own
 * with the same palette, 4 plates a row. Slot 6's rect table is replaced by a longer copy
 * (rects 197+ = COS. 11+) and its handle array by one with one more sprite (53). Until the plates
 * are built, rects 197+ are COS. 10's. */
#define SEL_SLOT      6
#define SEL_RECTS     197   /* 82C706B8 - 82C70FF4 */
#define SEL_SPRITES   53
#define COS_PLATES    (MAX_COSTUMES - 10)
#define COS_W         103
#define COS_H         32
#define COS_STATE     (T(0x82C791B8) + SEL_SLOT * 8)
#define COS_HANDLES   (T(0x82C6DBA8) + SEL_SLOT * 4)
#define COS_RECTS     (T(0x82C77D08) + SEL_SLOT * 4)
#define COS_TEXELS    0x2000  /* image 0 (512x256, 8-bit) in spChrW / spChrN.xpr */
static short s_cosRects[(SEL_RECTS + COS_PLATES) * 6];
static DWORD s_cosHandles[(SEL_SPRITES + 1) * 2], s_cosTex[10];
static DWORD s_cosBuilt;      /* plates in the texture */
static BOOL s_cosOwn, s_cosFailed;
static const short COS_DIGIT[10][3] = {  /* x, y of the plate it is on, columns */
    {177, 103, 9}, {66, 37, 5}, {170, 37, 9}, {276, 37, 9}, {382, 37, 9}, {64, 70, 9}, {170, 70, 9}, {276, 70, 8}, {382, 70, 9}, {64, 103, 9}};
static const short COS_CHECK[8][3] = {  /* x, y, texel: the picture is the one known */
    {66, 38, 76}, {177, 114, 179}, {136, 115, 254}, {191, 122, 221}, {280, 80, 238}, {386, 80, 254}, {68, 113, 254}, {60, 160, 174}};
static DWORD TiledOff8(DWORD x, DWORD y, DWORD width);  /* menu.c */

static void CosRect(DWORD k, short x, short y, DWORD sprite)
{
    short *r = s_cosRects + (SEL_RECTS + k) * 6;
    r[0] = x, r[1] = y, r[2] = (short)(x + COS_W), r[3] = (short)(y + COS_H);
    *(DWORD *)(r + 4) = SEL_SLOT << 16 | sprite;
}

/* at start-up: the longer tables; FALSE = the old way (COS. 10 for all) */
static BOOL CosLabelsInstall(void)
{
    const short *r = (const short *)G32(COS_RECTS);
    DWORD h = G32(COS_HANDLES), k;
    if (!MmIsAddressValid((void *)r) || !MmIsAddressValid((void *)(r + SEL_RECTS * 6 - 1)) || !MmIsAddressValid((void *)h) ||
        !MmIsAddressValid((void *)(h + SEL_SPRITES * 8 - 1)) || G16(COS_STATE) != SEL_SPRITES ||
        r[0x84 * 6] != 106 || r[0x84 * 6 + 1] != 103 || r[0x84 * 6 + 2] != 209 || *(const DWORD *)(r + 0x84 * 6 + 4) != SEL_SLOT << 16)
        return FALSE;
    memcpy(s_cosRects, r, SEL_RECTS * 12);
    memcpy(s_cosHandles, (void *)h, SEL_SPRITES * 8);
    for (k = 0; k < COS_PLATES; k++) CosRect(k, 106, 103, 0);
    G32(COS_HANDLES) = (DWORD)s_cosHandles;
    G32(COS_RECTS) = (DWORD)s_cosRects;
    __dcbst(0, (void *)COS_HANDLES);
    __dcbst(0, (void *)COS_RECTS);
    return s_cosOwn = TRUE;
}

/* game thread, the select screen draws its labels (so its package is loaded) */
static void CosLabelsBuild(void)
{
    const BYTE *src = (const BYTE *)G32(COS_STATE + 4) + COS_TEXELS;
    const DWORD *rec = (const DWORD *)s_cosHandles[0];
    DWORD most = 0, n, k, x, y, h, i;
    BYTE *mem;
    if (!s_cosOwn) return;
    s_cosHandles[SEL_SPRITES * 2 + 1] = s_cosHandles[1];  /* image 0's palette, of this load */
    if (s_cosBuilt || s_cosFailed) return;
    for (k = 0; k < NUM_CHARS; k++)
        if (s_costumes[k] > most) most = s_costumes[k];
    if (most <= 10) return;
    if (!rec || !s_cosHandles[1] || !MmIsAddressValid((void *)rec) || !MmIsAddressValid((void *)src) ||
        !MmIsAddressValid((void *)(src + 0x1FFFF)))
        return;
    for (k = 0; k < 8; k++)
        if (src[TiledOff8(COS_CHECK[k][0], COS_CHECK[k][1], 512)] != (BYTE)COS_CHECK[k][2]) {
            s_cosFailed = TRUE;
            Trace(TRACE_MENU, 0xC05, k, (DWORD)src, 0);
            return;
        }
    n = most - 10 + 8;  /* some spare: costumes saved in the game */
    if (n > COS_PLATES) n = COS_PLATES;
    n = (n + 3) & ~3u;
    if (n > COS_PLATES) n = COS_PLATES;
    h = ((n + 3) / 4 * 33 + 31) & ~31u;
    mem = (BYTE *)XPhysicalAlloc(512 * h, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!mem) {
        s_cosFailed = TRUE;
        return;
    }
    memset(mem, 0, 512 * h);
    for (k = 0; k < n; k++) {
        DWORD ox = k % 4 * 106, oy = k / 4 * 33, num = k + 11, at = 64;
        for (y = 0; y < COS_H; y++)
            for (x = 0; x < COS_W; x++) {
                DWORD sx = y >= 6 && y < 20 && x >= 63 && x < 85 ? 85 : x;  /* without its number */
                mem[TiledOff8(ox + x, oy + y, 512)] = src[TiledOff8(106 + sx, 103 + y, 512)];
            }
        for (i = num < 100 ? 1 : 0; i < 3; i++) {
            DWORD d = i == 2 ? num % 10 : i ? num / 10 % 10 : num / 100;
            const short *g = COS_DIGIT[d];
            for (y = 6; y < 20; y++)
                for (x = 0; x < (DWORD)g[2]; x++)
                    mem[TiledOff8(ox + at + x, oy + y, 512)] = src[TiledOff8(g[0] + x, g[1] + y, 512)];
            at += g[2] + (d == 1 ? 2 : 1);
        }
    }
    __sync();
    for (i = 0; i < 10; i++) s_cosTex[i] = rec[i];
    s_cosTex[5] = (MmGetPhysicalAddress(mem) & 0xFFFFF000) | (s_cosTex[5] & 0xFFF);
    s_cosTex[6] = 511 | (h - 1) << 13;
    s_cosHandles[SEL_SPRITES * 2] = (DWORD)s_cosTex;
    for (k = 0; k < n; k++) CosRect(k, (short)(k % 4 * 106), (short)(k / 4 * 33), SEL_SPRITES);
    s_cosBuilt = n;
    Trace(TRACE_MENU, 0xC05, 100 + n, (DWORD)mem, h);
}

static DWORD Hook_CosLabels(DWORD a, DWORD panel, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD chr = G8(panel + 0x1D), pl = G8(panel + 8), n = 1, v = s_opt_cos_rows, first, lo, hi, game, r, all;
    BOOL tab;
    long cur = (long)G32(panel + 0x2C);
#ifdef HAS_NET
    NetPanel(pl, chr);
#endif
    if (chr <= 0x18 && pl < 4) n = G8(T(0x83103000) + pl * 0x19 + chr);
    all = n;
    CosLabelsBuild();
    if (cur < 0) cur = 0;
    first = pl < 4 ? s_cos_first[pl] : 0;
    tab = CosTab(chr, (DWORD)cur, n, &lo, &hi, &game);   /* 1.19: only the costumes of one game */
    if (hi - lo <= v) {
        first = lo;
    } else {
        if ((DWORD)cur < first) first = (DWORD)cur;
        if ((DWORD)cur >= first + v) first = (DWORD)cur - v + 1;
        if (first < lo) first = lo;
        if (first > hi - v) first = hi - v;
    }
    if (pl < 4) s_cos_first[pl] = first;
    s_cos_cur = first;
    s_cos_end = first + v < hi ? first + v : hi;
    if (n != all) G8(T(0x83103000) + pl * 0x19 + chr) = (BYTE)n;      /* the game's loop goes up to it */
    r = ((Fn8)Tramp_CosLabels)(a, panel, c, d, e, f, g, h);
    if (n != all) G8(T(0x83103000) + pl * 0x19 + chr) = (BYTE)all;
    if (tab && pl < 4) {   /* its name over the list (TabsDraw); 8309A2A8 = the x of the list's sprites */
        TabName *t = &s_tabName[pl];
        t->x = *(volatile float *)T(0x8309A2A8), t->game = game, t->picking = G32(panel) == 2, t->tick = GetTickCount();
    }
    return r;
}

static DWORD LisHa(DWORD r, DWORD addr) { return 0x3C000000 | r << 21 | ((addr + 0x8000) >> 16); }
static DWORD LwzLo(DWORD r, DWORD addr) { return 0x80000000 | r << 21 | r << 16 | (addr & 0xFFFF); }

/* 1.19 skip_intro. 82403518 plays the Team Ninja movie (0x12 ninja_vi_hd.sfd) when the game starts: 8242A168
 * starts it, 8242A3A8 = 1 once it ended (asked after every frame, back at 824035AC), 8242A0F0 stops it. No button
 * is asked there. Story endings end early the same way (824048CC: a button, then 8242A0F0). */
void *_ReturnAddress(void);
#pragma intrinsic(_ReturnAddress)
static BOOL s_introOk;
static DWORD Hook_MovieDone(void)
{
    DWORD at = (DWORD)_ReturnAddress(), r = ((DWORD (*)(void))Tramp_MovieDone)();
    return !r && s_opt_intro && at == T(0x824035AC) ? 1 : r;
}

static DWORD Hook_SelCostume(DWORD a, DWORD menu, DWORD cursor, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h);
static void InstallTabs(void)
{
    static const ExpectedCode want[3] = {
        {0x8242A3A8, {0x7D8802A6, 0x9181FFF8, 0xFBE1FFF0, 0x9421FFA0}},
        {0x82525200, {0x7D8802A6, 0x484DDBF1, 0x9421FF70, 0x7CBE2B78}},
        {0x824035A0, {0x396B0001, 0x917F69F0, 0x48026E01, 0x2F030000}}};
    BOOL ok[3];
    DWORD i, k;
    for (i = 0; i < 3; i++)
        for (ok[i] = TRUE, k = 0; k < 4; k++)
            if (!CodeIs(want[i].addr + k * 4, want[i].words[k])) ok[i] = FALSE;
    s_introOk = ok[0] && ok[2];
    if (s_introOk) InstallHook(T(0x8242A3A8), (DWORD)Hook_MovieDone, (DWORD)Tramp_MovieDone);
    if (ok[1]) InstallHook(T(0x82525200), (DWORD)Hook_SelCostume, (DWORD)Tramp_SelCostume);
    else s_opt_tabs = FALSE;
    Log("intro movie: %s; costumes sorted by game: %s", !s_introOk ? "code differs" : s_opt_intro ? "skipped" : "plays",
        !ok[1] ? "code differs" : s_opt_tabs ? "on" : "off");
}

static BOOL PatchCostumeRows(void)
{
    static const DWORD CAVE_WORDS[7] = {0x41980008, 0x4BF01AAD, 0x817A01AC, 0x38C10050, 0x7F45D378, 0x396B0019, 0x38800010};
    static const DWORD ENTRY[4] = {0x7D8802A6, 0x484DAC4D, 0xDBC1FF98, 0xDBE1FFA0};
    DWORD at = T(COSROW_STUB_REV1), s1 = T(0x82528240), s2 = T(0x825283B0), k, w[7];
    for (k = 0; k < 7; k++)
        if (!CodeIs(COSROW_STUB_REV1 + k * 4, CAVE_WORDS[k]))
            return Log("costume rows: unused-code area differs, not patched"), FALSE;
    for (k = 0; k < 4; k++)
        if (!CodeIs(0x82528190 + k * 4, ENTRY[k])) return Log("costume rows: code differs, not patched"), FALSE;
    if (!CodeIs(0x82528240, 0x7D5F5378) || !CodeIs(0x825283B0, 0x7F1FC800))
        return Log("costume rows: loop code differs, not patched"), FALSE;
    s_cos_cur = 0;
    s_cos_end = 1;
    InstallHook(T(0x82528190), (DWORD)Hook_CosLabels, (DWORD)Tramp_CosLabels);
    w[0] = LisHa(31, (DWORD)&s_cos_cur);       /* r31 = first costume shown */
    w[1] = LwzLo(31, (DWORD)&s_cos_cur);
    w[2] = Branch(at + 8, s1 + 4);
    w[3] = LisHa(11, (DWORD)&s_cos_end);       /* row < end */
    w[4] = LwzLo(11, (DWORD)&s_cos_end);
    w[5] = 0x7F1F5800;                         /* cmpw cr6, r31, r11 */
    w[6] = Branch(at + 24, s2 + 4);
    for (k = 0; k < 7; k++) WriteCode(at + k * 4, w[k]);
    WriteCode(s1, Branch(s1, at));
    WriteCode(s2, Branch(s2, at + 12));
    Log("costume rows: %u per panel, scrolling with the cursor (stubs %08X)", s_opt_cos_rows, at);
    return TRUE;
}

static BOOL PatchCostumeLabels(void)
{
    static const DWORD STUB_OLD[6] = {0x7EA4AB78, 0x7E639B78, 0x4BFFF8B9, 0x2F100000, 0x419A0050, 0x7F16B840};
    DWORD at = T(COSLABEL_STUB_REV1), site = T(COSLABEL_SITE_REV1), w[6], k;
    if (!CodeIs(COSLABEL_SITE_REV1, 0x7D7FDA14) || !CodeIs(COSLABEL_SITE_REV1 + 4, 0xF8810050))
        return Log("costume labels: code at %08X differs, not patched", site), FALSE;
    for (k = 0; k < 6; k++)
        if (!CodeIs(COSLABEL_STUB_REV1 + k * 4, STUB_OLD[k]))
            return Log("costume labels: unused-code area differs, not patched"), FALSE;
    w[0] = 0x7FEBFB78;                 /* mr r11, r31 */
    w[1] = 0x2F0B0009;                 /* cmpwi cr6, r11, 9 */
    w[2] = 0x40990008;                 /* ble cr6, +8 */
    if (CosLabelsInstall())
        w[3] = 0x396B0000 | (SEL_RECTS - 10 - 0x7B);  /* addi r11, r11, 0x40: rect 197 + (row - 10) */
    else
        w[3] = 0x39600009;             /* li r11, 9 */
    w[4] = 0x7D6BDA14;                 /* add r11, r11, r27 */
    w[5] = Branch(at + 20, site + 4);  /* b back */
    for (k = 0; k < 6; k++) WriteCode(at + k * 4, w[k]);
    WriteCode(site, Branch(site, at));
    Log("costume labels: rows past COS. 10 use %s (stub %08X)", s_cosOwn ? "plates of their own" : "the COS. 10 sprite", at);
    PatchCostumeRows();
    return TRUE;
}


/* --- Alpha-152 looks on character select (0.33) ----------------------------------------
 * The select screen draws its fighters from a sprite-queue callback (8252B020, queued by
 * the select task 8252ADF0 through 823BB3F8), i.e. in the 2D pass, after the main render's
 * Alpha dispatcher (8245D718). The normal draw (8234F9A8) skips a slot set up as Alpha, so
 * these costumes were invisible there. A fight with Alpha does, each frame, from the scene
 * code before the main render looks at it (8245D628): build her targets once (8245A2B0),
 * switch 8357A148 on (the main render then resolves the 3D scene first and draws the rest
 * on 831A7ABC's target, and sets 831A7ABC) and queue the depth copy 8245D460(99999). Then
 * her passes 8245C8D0 / 8245ACF0 / 8245C270 draw her.
 * On select the plugin does the same from the select task's model update (8252AE70, same
 * point of the frame as the fight's scene code), and draws her passes right after the
 * select screen draws that player's fighter (82411948), with that panel's camera. Only
 * when the main render really took the fight branch this frame (831A7ABC set), her model
 * is loaded and idle, and the slot shows what the cursor is on.
 * Her targets: the game puts three 512x512 targets and 20 noise textures at pool
 * 830364F4 + 0x3A0000, where the select screen keeps its own buffers (82535150). The plugin
 * builds them in memory of its own instead (pool pointer swapped around 8245A2B0; if a
 * fight built them already, the headers are put back to the game's start-up state first),
 * so fights use that memory from then on as well. */
#define G_SPECIAL_PASS  T(0x8357A148)
#define G_PASS_RESOLVED T(0x831A7ABC)
#define G_ALPHA_BUILT   T(0x831A6174)
#define G_POOL_B        T(0x830364F4)
#define G_POOL_A        T(0x83035E78)  /* 83035D50 + 0x128: depth copy + two 512x512 targets */
#define G_BACKBUFFER    T(0x8357D0D0)  /* width, height */
#define G_ALPHA_HDRS    T(0x830C5C48)
#define G_ALPHA_HDRS_END T(0x830C60B4)
#define ALPHA_HDRS_LEN  (0x830C60B4 - 0x830C5C48)
#define G_VIEWPORT      T(0x83579C2C)  /* x, y, w, h, min z, max z */
#define G_DEVICE        T(0x83579C64)
#define G_PROGRAM_LOAD  T(0x830ADC9C)  /* + slot * 0x10: state, +6 / +7 char and variant loaded (1.0 - 1.5
                                        * read the state 4 bytes too early: another record's bytes) */
#define G_FRONT_BUFFERS T(0x8357A138)  /* the frame's two buffers (textures), index 8357A140 */
#define G_FRONT_INDEX   T(0x8357A140)
#define G_DEPTH_COPY    T(0x831A61F0)  /* her depth copy texture (8245A2B0) */
#define G_RESOLVE_COLOR T(0x8357A118)  /* resolve parameters of the present: clear color, */
#define G_RESOLVE_Z     T(0x8357A128)  /* clear z, stencil (8357A12C) */
/* D3DDevice_Resolve(device, flags, rect, texture, point, level, slice, clear color, z, stencil, params) */
typedef void (*ResolveFn)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, float, DWORD, DWORD);
/* 8287B4E8(width, height, levels, usage, format, ?, ?, -1, 0, header, 0, 0): fills a
 * texture header and returns the memory size. 12 arguments: the last four on the stack
 * (caller sp + 0x54 / 0x5C / 0x64 / 0x6C); 0.33-0.41 passed 8, so the header pointer was
 * whatever lay on the stack. The plugin's calls write into s_size_hdr. */
typedef DWORD (*SizeFn)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, __int64, DWORD, DWORD, DWORD, DWORD);
static __declspec(align(16)) DWORD s_size_hdr[32];
#define TEX_SIZE(w, h, usage, fmt) ((SizeFn)T(0x8287B4E8))((w), (h), 1, (usage), (fmt), 0, 0, -1, 0, (DWORD)s_size_hdr, 0, 0)
static BYTE s_alpha_hdrs[ALPHA_HDRS_LEN];

/* the first steps of the select set-up and draw, in the log (it is still written after a
 * crash, so the last one names the step that crashed) */
static void SelStep(DWORD step, DWORD p)
{
    if (s_sel_steps < 40) s_sel_steps++, Trace(TRACE_SEL_ALPHA, 5, step, p, s_sel_steps);
}

/* plugin thread, at start-up: the targets' headers as the game starts with them */
static void SnapshotAlphaHeaders(void)
{
    s_hdrs_ok = FALSE;
    if (G_ALPHA_HDRS_END - G_ALPHA_HDRS != ALPHA_HDRS_LEN || G32(G_ALPHA_BUILT) != 0) return;
    memcpy(s_alpha_hdrs, (const void *)G_ALPHA_HDRS, ALPHA_HDRS_LEN);
    s_hdrs_ok = TRUE;
}

static BOOL SelAlphaReady(DWORD p)
{
    /* the cursor's character and costume (+0, +1): a player's set-up; a tag partner has none (82411588
     * writes the set-up for players 0 and 1 only: 1.5 read zeroes, never drew her), only the record */
    DWORD slot = p, chr, cur = p < 2 ? G_FIGHTER_SETUP + p * 0x9C + 0x41 : PartnerRec(p & 1) + 6;
    if (p >= 2) {
        DWORD rec = PartnerRec(p & 1);
        slot = G8(rec + 8);
        if (p > 3 || !s_partnerOk || slot > 3 || !PartnerLook(p & 1) || G8(rec + 6) != G8(G_DRAWN_CHAR + slot * 8)) return FALSE;
    } else if (G8(G_FIGHTER_SETUP + p * 0x9C + 0x61) != p) return FALSE;  /* slot = player */
    chr = G8(G_DRAWN_CHAR + slot * 8);
    if (G8(G_LOAD_STATE + slot * 0x2C) != 0xFF || !G32(G_MODEL_RES + slot * 4)) return FALSE;
    /* its motions are in: the game's own test (823FF7C8) */
    if (G8(G_PROGRAM_LOAD + slot * 0x10) <= 2 || G8(G_PROGRAM_LOAD + slot * 0x10 + 6) == 0xFF ||
        G8(G_PROGRAM_LOAD + slot * 0x10 + 7) == 0xFF)
        return FALSE;
    if (p < 2 && chr != ALPHA_CHAR && !SlotLook(p)) return FALSE;
    /* the cursor's character and costume are the ones loaded: the loader's record (+3 char,
     * +4 costume), not the drawn record, whose costume stays put when the next costume uses
     * the same files (alpha_red / alpha_gold reuse alp01: nothing is reloaded) */
    return G8(cur) == chr && G8(G_LOAD_STATE + slot * 0x2C + 3) == chr &&
           G8(cur + 1) == G8(G_LOAD_STATE + slot * 0x2C + 4);
}

/* 8245A2B0 also hangs its render target object (82E6EC14) at the end of the screen's list
 * (83579C50: +4 first, +8 last), and nothing in the game ever takes it out: there the set-up runs
 * once. A second run linked the object behind itself, a ring. The list is only walked when the
 * screen is made again (82765960, from the present after 82405B80: every way from a fight to the
 * main menu), and that walk never ended (0.32 - 1.1: Sparring -> main menu froze). So: whoever
 * marks her targets as not built takes the object out of the list first (game thread). */
static void AlphaUnbuild(void)
{
    DWORD hi = G32(T(0x8245A2D0)), lo = G32(T(0x8245A2D4)), list = G_VIEWPORT + 0x24, node, p, q, n;
    if (hi >> 16 == 0x3D60 && lo >> 16 == 0x3BAB) {  /* lis r11 / addi r29, r11 */
        node = (hi << 16) + (DWORD)(long)(short)lo;
        for (p = list, n = 0; n < 256 && (q = G32(p + 4)) != 0; p = q, n++)
            if (q == node) {
                G32(p + 4) = G32(node + 4) == node ? 0 : G32(node + 4);
                if (G32(list + 8) == node) G32(list + 8) = p;
                G32(node + 4) = 0;
                break;
            }
    }
    memcpy((void *)G_ALPHA_HDRS, s_alpha_hdrs, ALPHA_HDRS_LEN);
    G32(G_ALPHA_BUILT) = 0;
}

/* game thread (select task): her targets in the plugin's memory */
static BOOL SelAlphaBuild(void)
{
    DWORD s512, s32, total, mem, old, sA, memA, oldA, w, h;
    if (s_sel_built) return TRUE;
    if (s_sel_failed) return FALSE;
    s_sel_failed = TRUE;
    if (G32(G_ALPHA_BUILT) != 0 && !s_hdrs_ok)
        return Trace(TRACE_SEL_ALPHA, 2, 1, 0, 0), FALSE;  /* built by a fight, no clean headers */
    s512 = TEX_SIZE(0x200, 0x200, 0, 0x28280144);
    s32 = TEX_SIZE(0x20, 0x20, 4, 0x18280186);
    total = 3 * s512 + 20 * s32;
    if (!s512 || s512 > 0x800000 || !s32 || s32 > 0x40000)
        return Trace(TRACE_SEL_ALPHA, 2, 2, s512, s32), FALSE;
    /* pool A: a back-buffer-size A8R8G8B8 (not kept), the depth copy (8245C860 resolves the
     * depth there every frame), then from its start again the two 512x512 targets */
    w = G32(G_BACKBUFFER);
    h = G32(G_BACKBUFFER + 4);
    if (!w || w > 1920 || !h || h > 1088) return Trace(TRACE_SEL_ALPHA, 2, 4, w, h), FALSE;
    sA = TEX_SIZE(w, h, 0, 0x18280186) + TEX_SIZE(w, h, 0, 0x2D200196);
    if (sA < 2 * s512) sA = 2 * s512;
    if (sA > 0xB00000) return Trace(TRACE_SEL_ALPHA, 2, 5, sA, 0), FALSE;
    /* allocated once, used again every time character select comes back */
    if (!s_memA) s_memA = (DWORD)XPhysicalAlloc(sA, MAXULONG_PTR, 0x10000, PAGE_READWRITE | PAGE_WRITECOMBINE), s_sizeA = sA;
    if (!s_memA || s_sizeA < sA) return Trace(TRACE_SEL_ALPHA, 2, 6, sA, 0), FALSE;
    if (!s_memB) s_memB = (DWORD)XPhysicalAlloc(total, MAXULONG_PTR, 0x10000, PAGE_READWRITE | PAGE_WRITECOMBINE), s_sizeB = total;
    if (!s_memB || s_sizeB < total) return Trace(TRACE_SEL_ALPHA, 2, 3, total, 0), FALSE;
    memA = s_memA;
    mem = s_memB;
    memset((void *)mem, 0, total);
    memset((void *)memA, 0, sA);
    SelStep(10, 0);
    if (G32(G_ALPHA_BUILT) != 0) {
        AlphaUnbuild();
    }
    old = G32(G_POOL_B);
    oldA = G32(G_POOL_A);
    G32(G_POOL_B) = mem - 0x3A0000;
    G32(G_POOL_A) = memA;
    ((VoidFn)T(0x8245A2B0))();
    G32(G_POOL_B) = old;
    G32(G_POOL_A) = oldA;
    SelStep(11, 0);
    Trace(TRACE_SEL_ALPHA, 6, memA, sA, oldA);
    s_sel_failed = FALSE;
    s_sel_built = TRUE;
    Trace(TRACE_SEL_ALPHA, 1, mem, total, old + 0x3A0000);
    return TRUE;
}

/* game thread (a file read of the next screen): character select is over. Her targets go
 * back to the game's start-up state, so a fight builds them itself as in retail (its own
 * pools, its own surface layout); the next character select builds them in the plugin's
 * memory again. */
static void SelLeave(void)
{
    s_on_select = FALSE;
    memset(s_sel_ok, 0, sizeof s_sel_ok);
    if (!s_sel_built) return;
    s_sel_built = FALSE;
    if (s_hdrs_ok && G32(G_ALPHA_BUILT) != 0) {
        AlphaUnbuild();
        Trace(TRACE_SEL_ALPHA, 7, 0, 0, 0);
    }
}

/* Her aura is drawn on a 512 x 512 picture first (8245ACF0), then that picture is laid over her (8245C270).
 * The first uses a camera of its own (8231A3D8): the whole screen's field of view, in its middle. That is a
 * fight's camera; here she stands in a window with its own scale and centre (projection 8321B0B0), and the
 * picture was pressed into that window: too small and too high. 8231A3D8 also takes a scale and an offset
 * (82C4D0C4, 831A61CC: 8245C8D0 fits the picture around her with them), 8245C270 takes them back out. So:
 * for the first step the values that make its camera the window's, for the second "nothing to take out". */
#define GF(a) (*(volatile float *)(DWORD)(a))
#define G_AURA_SCALE  T(0x82C4D0C4)
#define G_AURA_OFFSET T(0x831A61CC)
static BOOL AuraToWindow(void)
{
    const volatile float *s = (const volatile float *)T(0x8321B0B0);
    XVIDEO_MODE vm;
    float t, x, y;
    XGetVideoMode(&vm);
    t = tanf(GF(T(0x83033150)) * 0.5f);
    x = s[0] * t * (vm.fIsWideScreen ? 16.0f / 9.0f : 4.0f / 3.0f), y = s[5] * t;
    if (!(x > 0.05f && x < 50.0f && y > 0.05f && y < 50.0f)) return FALSE;
    GF(G_AURA_SCALE) = x, GF(G_AURA_SCALE + 4) = y;
    GF(G_AURA_OFFSET) = s[8], GF(G_AURA_OFFSET + 4) = -s[9];
    return TRUE;
}

static void SelPasses(DWORD p)
{
    BOOL fit;
    SelStep(20, p);
    ((DrawAlphaFn)T(0x8245C8D0))(p);
    SelStep(21, p);
    fit = AuraToWindow();
    ((DrawAlphaFn)T(0x8245ACF0))(p);
    if (fit) GF(G_AURA_SCALE) = GF(G_AURA_SCALE + 4) = 1, GF(G_AURA_OFFSET) = GF(G_AURA_OFFSET + 4) = 0;
    SelStep(22, p);
    ((DrawAlphaFn)T(0x8245C270))(p);
    SelStep(23, p);
}

static void SvTask(void);
/* 8252AE70: the select task's model update, every frame of character select */
static DWORD Hook_SelUpdate(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r, p;
    BOOL any = FALSE;
    SvTask();
    r = ((Fn8)Tramp_SelUpdate)(a, b, c, d, e, f, g, h);
    s_sel_tick = GetTickCount();
    if (!s_on_select) {  /* the same task runs in intro and victory scenes */
        memset(s_sel_ok, 0, sizeof s_sel_ok);
        return r;
    }
    LookSync();
    for (p = 0; p < 4; p++) {
        s_sel_ok[p] = (BYTE)SelAlphaReady(p);
        if (s_sel_ok[p]) any = TRUE, s_selWait = 0;
        /* a partner's look that stays undrawn: the values behind it, once in the log */
        else if (p >= 2 && PartnerLook(p & 1) && ++s_selWait == 600) {
            DWORD rec = PartnerRec(p & 1), slot = G8(rec + 8) & 3;
            Trace(TRACE_SEL_ALPHA, 9, G32(rec + 5), G32(G_LOAD_STATE + slot * 0x2C), G32(G_PROGRAM_LOAD + slot * 0x10));
        }
    }
    if (!any || !SelAlphaBuild()) memset(s_sel_ok, 0, sizeof s_sel_ok);
    return r;
}

/* 82354DB0 EFF_Update: called by the main render (824F4878) every frame right after it
 * turns the special-pass switch off and before it looks at it (the select task runs
 * outside that window: 0.34 set the switch there and it never reached the main render).
 * A fight's scene code sets it in the same window. */
static void MatService(void);
static void PictureStep(void);
static void WetOff(void);
static void WetOn(void);

static DWORD Hook_EffUpdate(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    static BYTE logged;
    DWORD r;
    s_gameSp = (DWORD)&r;
    r = ((Fn8)Tramp_EffUpdate)(a, b, c, d, e, f, g, h);
    LookSync();
    PictureStep();
    if (s_on_select && s_sel_built && (s_sel_ok[0] || s_sel_ok[1] || s_sel_ok[2] || s_sel_ok[3]) && GetTickCount() - s_sel_tick < 100) {
        G32(G_SPECIAL_PASS) = 1;
        if (!logged) SelStep(12, 0);
        ((Fn8)T(0x8245D460))(99999, 0, 0, 0, 0, 0, 0, 0);
        if (!logged) logged = 1, SelStep(13, 0);
    }
    WetOff();
    MatService();  /* material = lines on loaded costumes, the material editor's flashing part */
    WetOn();
    return r;
}

/* With the special pass on, the main render (824F4B80 - 824F4B9C) goes on in the back buffer without a
 * depth surface: in a fight only the 2D follows. Here the fighters do (8252B020 draws them in the 2D
 * pass), and without depth their triangles covered each other in the order they are drawn (up to 1.2:
 * everybody next to an Alpha look was torn). They get one: behind the back buffer in the EDRAM, before
 * her own targets (at 0x5C0). Made once, kept. */
#define SEL_DEPTH_TILES 0x2D0   /* 1280 x 720 without anti-aliasing, 32 bits */
typedef void (*ClearFn)(DWORD dev, DWORD flags, const void *rect, const void *colour, float z, DWORD stencil, DWORD h);
static DWORD s_selDepth;
static void SelDepthClear(void)
{
    __declspec(align(16)) float colour[4];
    colour[0] = colour[1] = colour[2] = colour[3] = 0;
    ((ClearFn)T(0x8274F0C0))(G32(G_DEVICE), 0x30, NULL, colour, 1.0f, 0, 0);
}
static BOOL SelDepthOn(void)
{
    static BOOL tried;
    if (!tried) {
        DWORD at[3], w = G32(G_BACKBUFFER), h = G32(G_BACKBUFFER + 4);
        tried = TRUE;
        at[0] = SEL_DEPTH_TILES, at[1] = 0xFFFFFFFF, at[2] = 0;   /* no hierarchical Z: the scene's is there */
        if (CodeIs(0x8274E6B0, 0x7D8802A6) && CodeIs(0x82758DB0, 0x7D8802A6) && CodeIs(0x8274F0C0, 0x7D8802A6) && CodeIs(0x82783BA8, 0x7D8802A6) && CodeIs(0x827839D8, 0x81630000) &&
            (w + 79) / 80 * ((h + 15) / 16) <= SEL_DEPTH_TILES)
            s_selDepth = ((Fn8)T(0x8274E6B0))(w, h, 0x2D200196, 0, (DWORD)at, 0, 0, 0);
        if (s_selDepth) G32(s_selDepth + 0x38) = 0;   /* (left as it was without hierarchical Z) */
        Trace(TRACE_SEL_ALPHA, 8, s_selDepth, w, h);
    }
    if (!s_selDepth) return FALSE;
    ((Fn8)T(0x82758DB0))(G32(G_DEVICE), s_selDepth, 0, 0, 0, 0, 0, 0);
    SelDepthClear();
    return TRUE;
}
/* 8252B020 draws what the fighter left in the queue 8357D1F8 (hair and all that is see-through) after
 * 82411948 is back, and empties it: here instead, while the depth is there (1.3 had taken it away by
 * then); the game finds an empty queue */
static void SelQueue(void)
{
    ((Fn8)T(0x82783BA8))(T(0x8357D1F8), 1, 0, 0, 0, 0, 0, 0);
    ((Fn8)T(0x827839D8))(T(0x8357D1F8), 0, 0, 0, 0, 0, 0, 0);
}
static void SelDepthOff(void) { ((Fn8)T(0x82758DB0))(G32(G_DEVICE), 0, 0, 0, 0, 0, 0, 0); }

/* 82411948(player): the select screen draws that player's fighter (sprite pass) */
static DWORD Hook_SelDraw(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    BOOL depth = s_on_select && s_sel_built && G32(G_SPECIAL_PASS) && G32(G_PASS_RESOLVED) && SelDepthOn();
    DWORD r = ((Fn8)Tramp_SelDraw)(a, b, c, d, e, f, g, h), p = a, vp[6], k;
    if (depth && (p >= 4 || !s_sel_ok[p] || !SelAlphaReady(p))) SelQueue(), SelDepthOff(), depth = FALSE;
    if (p >= 4 || !s_sel_ok[p]) return r;
    if (G32(G_SPECIAL_PASS) && !G32(G_PASS_RESOLVED)) {
        /* the switch came too late for the main render this frame: off again before the
         * present (82765AE0) reads it and skip this frame. Only when it keeps happening
         * (2 s of frames in a row) the select set-up stops for the session: one odd frame
         * (0.41: a stall) must not hide her for good. */
        G32(G_SPECIAL_PASS) = 0;
        if (++s_sel_bad_frames >= 120) {
            s_sel_failed = TRUE;
            s_sel_built = FALSE;
            if (!s_sel_skip_traced)
                s_sel_skip_traced = 1, Trace(TRACE_SEL_ALPHA, 4, p, 1, 0);
        }
        return r;
    }
    s_sel_bad_frames = 0;
    if (!G32(G_SPECIAL_PASS) || !SelAlphaReady(p)) return r;
    for (k = 0; k < 6; k++) vp[k] = G32(G_VIEWPORT + k * 4);
    {
        /* her body refracts the frame's own buffer (8245BF38 -> 82474DD8(8357A138[8357A140])).
         * The main render copied the 3D scene there before the 2D pass, but the select
         * screen's background is drawn in the 2D pass, so she refracted black: copy what is
         * on screen now into it, the way the present (82765AE0) does at the frame's end. */
        __declspec(align(16)) DWORD color[8];
        DWORD tex = G32(G_FRONT_BUFFERS + G32(G_FRONT_INDEX) * 4);
        if (tex) {
            ((Fn8)T(0x827655C0))((DWORD)color, G_RESOLVE_COLOR, 0, 0, 0, 0, 0, 0);
            ((ResolveFn)T(0x8274FDD8))(G32(G_DEVICE), 0, 0, tex, 0, 0, 0, (DWORD)color,
                                       *(volatile float *)G_RESOLVE_Z, G32(G_RESOLVE_Z + 4), 0);
        }
        /* and the depth she is blended against (texture 8, 82474FC0): the game copies it with
         * 8245C860 from its draw list, in the 3D part of the frame, before the select screen
         * draws anything; run that copy now as well */
        if (depth) SelDepthClear();   /* (nothing is in front of her) */
        if (G32(G_DEPTH_COPY)) ((VoidFn)T(0x8245C860))();
        if (depth) SelDepthOff();     /* as her passes find it in a fight; they set their own */
    }
    {
        DWORD team = G32(G_PARTNER_TEAM);
        if (p >= 2) G32(G_PARTNER_TEAM) = p & 1;   /* as 82411948 does for a partner */
        DrawLook(p, SelPasses);
        G32(G_PARTNER_TEAM) = team;
    }
    AlphaDiag(0, p);
    for (k = 0; k < 6; k++) G32(G_VIEWPORT + k * 4) = vp[k];
    ((Fn8)T(0x82758800))(G32(G_DEVICE), G_VIEWPORT, 0, 0, 0, 0, 0, 0);
    if (depth && SelDepthOn()) SelQueue(), SelDepthOff();
    {
        DWORD cur = p < 2 ? G_FIGHTER_SETUP + p * 0x9C + 0x41 : PartnerRec(p & 1) + 6;
        BYTE key = (BYTE)(G8(cur + 1) + 1);  /* log each costume once in a row */
        if (s_sel_drawn[p] != key)
            s_sel_drawn[p] = key, Trace(TRACE_SEL_ALPHA, 3, p, G8(cur), key - 1);
    }
    return r;
}

static void InstallSelAlpha(void)
{
    static const DWORD upd[4] = {0x7D8802A6, 0x484D7F7D, 0x9421FF60, 0x3D4082E7};
    static const DWORD drw[4] = {0x7D8802A6, 0x485F14B1, 0x9421FF90, 0x7C7E1B78};
    static const DWORD eff[4] = {0x7D8802A6, 0x9181FFF8, 0xFBE1FFF0, 0x9421FFA0};
    DWORD k;
    for (k = 0; k < 4; k++)
        if (!CodeIs(0x8252AE70 + k * 4, upd[k]) || !CodeIs(0x82411948 + k * 4, drw[k]) ||
            !CodeIs(0x82354DB0 + k * 4, eff[k])) {
            Log("select Alpha draw: code differs");
            return;
        }
    if (!s_draw_alpha_hooked) {
        Log("select Alpha draw: 8245D538 not hooked, not installed");
        return;
    }
    SnapshotAlphaHeaders();
    InstallHook(T(0x8252AE70), (DWORD)Hook_SelUpdate, (DWORD)Tramp_SelUpdate);
    InstallHook(T(0x82411948), (DWORD)Hook_SelDraw, (DWORD)Tramp_SelDraw);
    InstallHook(T(0x82354DB0), (DWORD)Hook_EffUpdate, (DWORD)Tramp_EffUpdate);
    s_sel_on = TRUE;
    Log("select Alpha draw: on (clean target headers %s)", s_hdrs_ok ? "saved" : "NOT saved");
}

#ifndef DOA4_TITLE   /* the menus: small rather than fast in the DashLaunch build (0xE0000 bytes) */
#pragma optimize("s", on)
#endif
#include "fire.c"
#include "menu.c"
#pragma optimize("", on)

/* from here on: start-up and the plugin thread, small rather than fast */
#ifndef DOA4_TITLE
#pragma optimize("s", on)
#endif
static BOOL InstallLookStubs(void)
{
    DWORD i, k, at = CAVE, w[16], n, table = (DWORD)s_look_flag, d598 = (DWORD)Hook_IsAlphaPass;
    static const DWORD D598_OLD[4] = {0x2F030002, 0x40980024, 0x3D408303, 0x1D63009C};
    for (k = 0; k < 4; k++)
        if (!CodeIs(CAVE_REV1 + k * 4, CAVE_OLD[k]) || !CodeIs(0x8245D598 + k * 4, D598_OLD[k]))
            return Log("alpha_look: unused-code area or 8245D598 differs, not installed"), FALSE;
    for (i = 0; i < sizeof LOOK_SITES / sizeof LOOK_SITES[0]; i++)
        if (!CodeIs(LOOK_SITES[i].addr, Cmplwi6(LOOK_SITES[i].reg, 0x10)))
            return Log("alpha_look: check at %08X differs, not installed", T(LOOK_SITES[i].addr)), FALSE;

    s_partnerOk = TRUE;
    for (i = 0; i < 3; i++)
        if (!CodeIs(PARTNER_SITES[i], LBZ_R11_6)) s_partnerOk = FALSE;
    for (i = 0; i < sizeof LOOK_SITES / sizeof LOOK_SITES[0]; i++) {
        const LookSite *s = &LOOK_SITES[i];
        DWORD back, flag = G_SLOT_FLAGS + (s->kind == 3 ? 8 : 0);
        n = 0;
        w[n++] = Cmplwi6(s->reg, 0x10);          /* Alpha herself */
        if (s->kind == 0) {
            /* r6 = slot < 2 ? s_look_flag[(char << 8) + costume] : 0 */
            w[n++] = 0;                          /* beq -> back, set below */
            w[n++] = 0x38C00000;                 /* li r6, 0 */
            w[n++] = Cmplwi6(31, 1);             /* cmplwi cr6, r31, 1 */
            w[n++] = 0;                          /* bgt -> test, set below */
            w[n++] = 0x3D800000 | (table >> 16); /* lis r12, table@h */
            w[n++] = 0x618C0000 | (table & 0xFFFF);  /* ori r12, r12, table@l */
            w[n++] = 0x554644EE;                 /* rlwinm r6, r10, 8, 19, 23: (char & 31) << 8 */
            w[n++] = 0x7CC63A14;                 /* add r6, r6, r7 (costume) */
            w[n++] = 0x7CCC30AE;                 /* lbzx r6, r12, r6 */
            w[n++] = Cmplwi6(6, 1);              /* test: cmplwi cr6, r6, 1 */
            back = n;
            w[4] = Bc6(GT, at + 4 * 4, at + 10 * 4);
        } else {
            w[n++] = 0;                          /* beq -> back */
            if (s->kind == 1) {
                w[n++] = 0x399E0004;             /* addi r12, r30, 4 */
                w[n++] = 0x7D8CF8AE;             /* lbzx r12, r12, r31 */
            } else {
                /* 0.86: the flag of the player's own slot (setup +0x61), not slot = player: the
                 * opening demo sets fighters up in other slots, and Alpha's slot-1 flag gave
                 * player 1 (Kokoro, Jann Lee there) her look */
                DWORD slot = G_FIGHTER_SETUP + (s->kind == 3 ? 0x9C : 0) + 0x61, base = G_SLOT_FLAGS;
                w[n++] = LisHa(12, slot);                       /* lis r12, slot@ha */
                w[n++] = 0x898C0000 | (slot & 0xFFFF);         /* lbz r12, slot@l(r12) */
                /* 1.6: a fighter tagged in plays in the partner's slot, 2 or 3 */
                w[n++] = Cmplwi6(12, s_partnerOk ? 3 : 1);     /* cmplwi cr6, r12, last slot */
                w[n++] = 0;                                    /* bgt -> back (not Alpha), set below */
                w[n++] = 0x558C1838;                           /* slwi r12, r12, 3 */
                w[n++] = 0x3D8C0000 | ((base + 0x8000) >> 16); /* addis r12, r12, flag@ha */
                w[n++] = 0x898C0000 | (base & 0xFFFF);         /* lbz r12, flag@l(r12) */
            }
            w[n++] = Cmplwi6(12, 1);             /* cmplwi cr6, r12, 1 */
            back = n;
            if (s->kind != 1) w[5] = Bc6(GT, at + 5 * 4, at + back * 4);
        }
        w[1] = Bc6(EQ, at + 4, at + back * 4);
        w[n] = Branch(at + n * 4, T(s->addr) + 4); /* b back to the site's next instruction */
        n++;
        for (k = 0; k < n; k++) WriteCode(at + k * 4, w[k]);
        WriteCode(T(s->addr), Branch(T(s->addr), at));  /* the site: one word */
        at += n * 4;
    }
    /* tag partners: the record's character is given as 16 when the partner's slot has the look */
    for (i = 0; i < 3 && s_partnerOk; i++) {
        DWORD base = G_SLOT_FLAGS;
        w[0] = 0x898B0008;                             /* lbz r12, 8(r11): slot */
        w[1] = LBZ_R11_6;
        w[2] = Cmplwi6(12, 3);
        w[3] = Bc6(GT, 12, 40);                        /* bgt -> back */
        w[4] = 0x558C1838;                             /* slwi r12, r12, 3 */
        w[5] = 0x3D8C0000 | ((base + 0x8000) >> 16);   /* addis r12, r12, flag@ha */
        w[6] = 0x898C0000 | (base & 0xFFFF);           /* lbz r12, flag@l(r12) */
        w[7] = Cmplwi6(12, 1);
        w[8] = 0x409A0008;                             /* bne cr6 -> back */
        w[9] = 0x39600000 | ALPHA_CHAR;                /* li r11, 16 */
        w[10] = Branch(at + 40, T(PARTNER_SITES[i]) + 4);
        for (k = 0; k < 11; k++) WriteCode(at + k * 4, w[k]);
        WriteCode(T(PARTNER_SITES[i]), Branch(T(PARTNER_SITES[i]), at));   /* (cr6 is set anew after it) */
        at += 44;
    }
    if (!s_partnerOk) Log("alpha_look: tag partners keep their own look on this build");
    /* 8245D598 replaced whole: lis r11 / ori / mtctr / bctr at its entry */
    WriteCode(T(0x8245D598) + 12, BCTR);
    WriteCode(T(0x8245D598) + 8, Mtctr(11));
    WriteCode(T(0x8245D598) + 4, Ori(11, d598));
    WriteCode(T(0x8245D598) + 0, Lis(11, d598));
    Log("alpha_look: %d checks redirected (stubs %08X-%08X)", (int)(sizeof LOOK_SITES / sizeof LOOK_SITES[0]) + 1,
        CAVE, at);
    return TRUE;
}

/* Alpha-152 on the select grid: the three writes of the Xenia patch "Alpha-152 can now be
 * selected!". Grid slot 22 (RANDOM) becomes Alpha (char 16, flags 1 1 1: flags[2] makes
 * 82525E80 unlock the slot without the save), slot 23 is shown and becomes RANDOM. */
static const BYTE ALPHA_SLOT_OLD[0x28] = {
    0xFF,0x01,0x01,0x01, 0x00,0x06,0x00,0x11, 0x00,0x06,0x00,0x11, 0x00,0x06,0x00,0x11, 0x00,0x06,0x00,0x11,
    0x00,0x06,0x00,0xB8, 0x00,0x06,0x00,0xB8, 0x00,0x06,0x00,0x3E, 0x00,0x06,0x00,0x6E, 0x00,0x00,0x00,0x00 };
static const BYTE ALPHA_SLOT_NEW[0x28] = {
    0x10,0x01,0x01,0x01, 0x00,0x06,0x00,0x18, 0x00,0x06,0x00,0x18, 0x00,0x06,0x00,0x32, 0x00,0x06,0x00,0x32,
    0x00,0x06,0x00,0xB9, 0x00,0x06,0x00,0xB9, 0x00,0x06,0x00,0x61, 0x00,0x06,0x00,0x49, 0x00,0x00,0x00,0x00 };
static const BYTE SPECIAL_SLOT_OLD[0x28] = {
    0xFE,0x00,0x00,0x00, 0x00,0x06,0x00,0x12, 0x00,0x06,0x00,0x12, 0x00,0x06,0x00,0x12, 0x00,0x06,0x00,0x12,
    0x00,0x06,0x00,0xB9, 0x00,0x06,0x00,0xB9, 0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF, 0x00,0x00,0x00,0x01 };
#define G_GRID_SLOT22   T(0x82F5F2A0)
#define G_SLOT23_SHOWN  T(0x821B52A7)
#define G_SPECIAL_ENTRY T(0x82C346D0)

/* start-up: is the grid what alpha_select changes? */
static BOOL PatchAlphaSelect(void)
{
    DWORD i;
    for (i = 0; i < 0x28; i++)
        if (G8(G_GRID_SLOT22 + i) != ALPHA_SLOT_OLD[i] || G8(G_SPECIAL_ENTRY + i) != SPECIAL_SLOT_OLD[i])
            return Log("alpha_select: grid data differs from Rev 1, not switchable"), FALSE;
    if (G8(G_SLOT23_SHOWN) != 0) return Log("alpha_select: slot 23 already shown, not switchable"), FALSE;
    s_alphaGridOk = TRUE;
    ApplyAlphaGrid();
    if (s_opt_alpha) Log("alpha_select: Alpha-152 on grid slot 22, RANDOM on slot 23");
    return TRUE;
}

/* the grid as alpha_select says (start-up, and when character select opens) */
static void ApplyAlphaGrid(void)
{
    DWORD i;
    BOOL on = s_netIn ? s_netAlpha : s_opt_alpha;
    if (!s_alphaGridOk) return;
    /* slot 23 itself has to be RANDOM: A on it looks for a 0xFF entry in the grid (825250AC) and does nothing
     * without one. The game fills slot 23 from the special entry when it starts (82A3DCB0), maybe after the
     * plugin: so written again each time character select opens. The special entry (locked slots) stays. */
    for (i = 0; i < 0x28; i++) {
        G8(G_GRID_SLOT22 + i) = on ? ALPHA_SLOT_NEW[i] : ALPHA_SLOT_OLD[i];
        G8(G_GRID_SLOT22 + 0x28 + i) = on ? ALPHA_SLOT_OLD[i] : SPECIAL_SLOT_OLD[i];
    }
    G8(G_SLOT23_SHOWN) = on ? 1 : 0;
}

/* words the patch changes, with their Rev 1 values */
static const DWORD STAGE_SITES[][2] = {
    {0x825374F4, 0x3D6082C3},  /* lis r11, list@ha          (select setup) */
    {0x825374FC, 0x3B8B2AF8},  /* addi r28, r11, list@l */
    {0x82537500, 0x39600011},  /* li r11, 17                 count */
    {0x825376FC, 0x38C00011},  /* li r6, 17                  tag/team filter loop */
    {0x82538354, 0x3D6082C3},  /* lis r11, list@ha          (RANDOM) */
    {0x82538358, 0x3D40F0F0},  /* lis r10, 0xF0F0           magic for / 17 */
    {0x8253835C, 0x3BCB2AF8},  /* addi r30, r11, list@l */
    {0x82538370, 0x615FF0F1},  /* ori r31, r10, 0xF0F1 */
    {0x82538380, 0x7D03F816},  /* mulhwu r8, r3, r31 */
    {0x82538384, 0x550BE13E},  /* srwi r11, r8, 4 */
    {0x82538388, 0x556A2036},  /* slwi r10, r11, 4 */
    {0x8253838C, 0x7CEA5A14},  /* add r7, r10, r11 */
};

static BYTE s_stage_tag_orig[MAX_STAGES];
static DWORD s_stage_label[MAX_STAGES];   /* each entry's own name picture (+8) */

/* tag_all_stages: every stage in tag/team, or each one's own flag (any time but on stage
 * select: the list is read when it opens) */
static void ApplyTagStages(void)
{
    DWORD i;
    if (!s_stage_list_on) return;
    for (i = 0; i < s_num_stages; i++)
        if (s_stage_list[i * 16] != 0xFF) s_stage_list[i * 16 + 1] = s_opt_tag_stages ? 1 : s_stage_tag_orig[i];
}

static BOOL PatchStageList(void)
{
    DWORD i, list = (DWORD)s_stage_list, ha = (list + 0x8000) >> 16, lo = list & 0xFFFF, n = s_num_stages;
    for (i = 0; i < sizeof STAGE_SITES / sizeof STAGE_SITES[0]; i++)
        if (!CodeIs(STAGE_SITES[i][0], STAGE_SITES[i][1]))
            return Log("stages: code at %08X differs, stage list not changed", T(STAGE_SITES[i][0])), FALSE;
    for (i = 0; i < n && i < MAX_STAGES; i++) s_stage_tag_orig[i] = s_stage_list[i * 16 + 1], s_stage_label[i] = *(DWORD *)&s_stage_list[i * 16 + 8];
    s_stage_list_on = TRUE;
    ApplyTagStages();
    /* select setup and tag/team filter */
    WriteCode(T(0x825374F4), 0x3D600000 | ha);       /* lis r11, list@ha */
    WriteCode(T(0x825374FC), 0x3B8B0000 | lo);       /* addi r28, r11, list@l */
    WriteCode(T(0x82537500), 0x39600000 | n);        /* li r11, n */
    WriteCode(T(0x825376FC), 0x38C00000 | n);        /* li r6, n */
    /* RANDOM: index = rand % n with a real division */
    WriteCode(T(0x82538358), 0x3D400000);            /* lis r10, 0 */
    WriteCode(T(0x82538370), 0x615F0000 | n);        /* ori r31, r10, n */
    WriteCode(T(0x82538380), 0x7D03FB96);            /* divwu r8, r3, r31 */
    WriteCode(T(0x82538384), 0x7CE8F9D6);            /* mullw r7, r8, r31 */
    WriteCode(T(0x82538388), 0x60000000);            /* nop */
    WriteCode(T(0x8253838C), 0x60000000);            /* nop (r6 = r3 - r7 follows) */
    WriteCode(T(0x8253835C), 0x3BCB0000 | lo);       /* addi r30, r11, list@l */
    WriteCode(T(0x82538354), 0x3D600000 | ha);       /* lis r11, list@ha */
    Log("stages: %u on the select screen%s", n, s_opt_tag_stages ? ", all of them in tag/team" : "");
    return TRUE;
}

/* Story versions of a stage (variant = N): the chosen entry is resolved when stage select
 * finishes (825381A0) like 82538F30 does (the 8310B718-th entry whose state is not 0), and
 * applied when the fight asks the stage for its default variant (82550B00). Opening the
 * character select (82525E80) forgets it, so story mode is never affected. */
typedef DWORD (*Fn1)(DWORD);

/* the list entry under the stage-select cursor (8310B718-th visible entry), -1 if unknown */
static long HoveredEntry(void)
{
    DWORD list = G32(T(0x8310B728)), count = G32(T(0x8310B72C)), want = G32(T(0x8310B718)), i, seen = (DWORD)-1;
    if (list != (DWORD)s_stage_list || count > MAX_STAGES) return -1;
    for (i = 0; i < count; i++) {
        if (G32(list + i * 16 + 0xC) != 0) seen++;
        if (seen == want) return (long)i;
    }
    return 0;
}

/* 1.14: the select screen looks its big name up by stage number (82538438: the first shown entry with it), so
 * entries of the same stage all showed the first one's: that one gets the name of the entry under the cursor */
static void StageLabel(DWORD i)
{
    DWORD k;
    for (k = 0; k < s_num_stages; k++) {
        BYTE *e = &s_stage_list[k * 16];
        if (e[0] != s_stage_list[i * 16] || !*(DWORD *)(e + 0xC)) continue;
        *(DWORD *)(e + 8) = s_stage_label[i];
        return;
    }
}

/* everything an entry changes about its stage, to compare two entries */
static DWORD EntryKey(DWORD i)
{
    return (s_stage_variant[i] | (DWORD)s_stage_story[i][0] << 8 | (DWORD)s_stage_story[i][1] << 16 |
            (DWORD)s_stage_event[i] << 24) ^ ((DWORD)s_stage_files[i][0] * 0x9E3779B1u);
}

static void SetPending(DWORD i)
{
    s_pending_event = s_stage_event[i];
    s_pending_story_step = s_stage_story[i][1];
    s_pending_story_set = s_stage_story[i][0];
    if (s_stage_variant[i] != 0xFF || s_stage_event[i] || s_stage_story[i][0] != 0xFF) {
        s_pending_variant = s_stage_variant[i];
        s_pending_stage = s_stage_list[i * 16];
    } else {
        s_pending_stage = 0xFF;
    }
}

static void ClearPending(void)
{
    s_pending_stage = 0xFF;
    s_pending_story_set = 0xFF;
    s_preview_key = 0xFFFFFFFF;
    RestoreStageFiles();  /* story / other modes load the disc's stages */
}

/* --- 0.62: a stage slot holds the files it was loaded from ------------------------------
 * The game's stage loader (STG_Update 82401390, per slot {s8 state, priority, requested,
 * loaded, res, job} at 830ADCDC) looks the stage's files up in G_STAGE_FILES when it asks
 * for them (state 4) and again every frame until both are in (states 5 - 7); stage select
 * and the fight start re-use a slot that already holds the stage id (STG_Find 82401A48,
 * STG_FindLoaded 824019F8). doa4mods changes that table with the hovered entry, so moving
 * the cursor while a stage loaded left the slot with the disc's files (the entry's counts
 * then read past the disc's collision) or waiting forever for a file never asked for - the
 * endless loading of the RAY count test. Now each slot remembers the files it asked for:
 * a load whose files changed starts over, and the lookups pass over a loaded slot whose
 * files are not the ones the table holds now (its `requested` is cleared so the game's own
 * request loads the stage again - into the slot not on screen, as for any other stage). */
#define G_STAGE_SLOTS T(0x830ADCDC)
typedef void (*StgRequestFn)(DWORD slot, DWORD stage, DWORD priority);
static WORD s_slot_files[2][2] = {{0xFFFF, 0xFFFF}, {0xFFFF, 0xFFFF}};  /* 0xFFFF: before the hooks = the disc's */

static BOOL SlotFilesMatch(DWORD s, DWORD id)
{
    WORD t = s_slot_files[s][0], d = s_slot_files[s][1];
    if (id >= NUM_STAGE_IDS) return TRUE;
    if (t == 0xFFFF) { t = s_disc_files[id][0]; d = s_disc_files[id][1]; }
    return t == G16(G_STAGE_FILES + id * 4) && d == G16(G_STAGE_FILES + id * 4 + 2);
}

/* the slot holding `stage` for the lookups: a loaded one only with the table's files */
static long StageSlotOf(DWORD stage, BOOL loading_too)
{
    DWORD s;
    stage &= 0xFF;
    for (s = 0; s < 2; s++) {
        DWORD st = G_STAGE_SLOTS + 12 * s;
        if (G8(st) == 0xFF) {
            if (G8(st + 3) != stage) continue;
            if (!SlotFilesMatch(s, stage)) {
                G8(st + 2) = 0xFF;  /* so STG_Request does not take it for "already asked" */
                continue;
            }
            return (long)s;
        }
        if (loading_too && G8(st + 2) == stage) return (long)s;
    }
    return -1;
}

static long Hook_StageFindLoaded(DWORD stage) { return StageSlotOf(stage, FALSE); }
static long Hook_StageFind(DWORD stage) { return StageSlotOf(stage, TRUE); }

/* What the game's entry points jump to. The game was compiled as a whole: callers of a small
 * function keep values in registers it does not touch (r4, r5, r6 here), which a C function
 * is free to overwrite. 0.62-0.66 jumped straight to the C functions: the menus' background
 * stage task (82387950) got its step number back as -1, stored step 0 and started the stage
 * again every frame. tools/check_hook_registers.py lists such callers for every hook. */
__declspec(naked) static void Entry_StageFindLoaded(void)
{
    __asm {
        mflr r11
        stwu r1, -256(r1)
        std  r11, 96(r1)
        std  r0, 104(r1)
        std  r4, 112(r1)
        std  r5, 120(r1)
        std  r6, 128(r1)
        std  r7, 136(r1)
        std  r8, 144(r1)
        std  r9, 152(r1)
        std  r10, 160(r1)
        std  r12, 168(r1)
        bl   Hook_StageFindLoaded
        ld   r0, 104(r1)
        ld   r4, 112(r1)
        ld   r5, 120(r1)
        ld   r6, 128(r1)
        ld   r7, 136(r1)
        ld   r8, 144(r1)
        ld   r9, 152(r1)
        ld   r10, 160(r1)
        ld   r12, 168(r1)
        ld   r11, 96(r1)
        mtlr r11
        addi r1, r1, 256
        blr
    }
}

__declspec(naked) static void Entry_StageFind(void)
{
    __asm {
        mflr r11
        stwu r1, -256(r1)
        std  r11, 96(r1)
        std  r0, 104(r1)
        std  r4, 112(r1)
        std  r5, 120(r1)
        std  r6, 128(r1)
        std  r7, 136(r1)
        std  r8, 144(r1)
        std  r9, 152(r1)
        std  r10, 160(r1)
        std  r12, 168(r1)
        bl   Hook_StageFind
        ld   r0, 104(r1)
        ld   r4, 112(r1)
        ld   r5, 120(r1)
        ld   r6, 128(r1)
        ld   r7, 136(r1)
        ld   r8, 144(r1)
        ld   r9, 152(r1)
        ld   r10, 160(r1)
        ld   r12, 168(r1)
        ld   r11, 96(r1)
        mtlr r11
        addi r1, r1, 256
        blr
    }
}

static void Hook_StageUpdate(DWORD slot)
{
    DWORD s = slot & 0xFF;
    if (s < 2) {
        DWORD st = G_STAGE_SLOTS + 12 * s, id = G8(st + 2);
        signed char state = (signed char)G8(st);
        if (id < NUM_STAGE_IDS) {
            WORD t = G16(G_STAGE_FILES + id * 4), d = G16(G_STAGE_FILES + id * 4 + 2);
            if (state == 3 || state == 4) {         /* asks for the files in this call or a later one */
                s_slot_files[s][0] = t;
                s_slot_files[s][1] = d;
            } else if (state >= 5 && state <= 7 && (s_slot_files[s][0] != t || s_slot_files[s][1] != d)) {
                G8(st + 2) = 0xFF;                  /* STG_Request: cancel the reads, start over */
                ((StgRequestFn)T(0x82401640))(s, id, G8(st + 1));
                return;
            }
        }
    }
    ((Fn1)Tramp_StageUpdate)(slot);
}

/* 82472ED8, the passes over the finished 3D scene. With an Alpha-152 look in the fight the scene is saved to a
 * texture first and the target is a new, empty one (831A7ABC). The scene comes back only if a pass is asked for
 * (831A62A0 is not 0). Most stages ask in their draw (82472DA8 queues bit 0x100), but MT, WAL, SNW and the other
 * stages the game never uses do not: everything but her stayed black. So the hook asks for them, with the same bit. */
static DWORD Hook_ScenePasses(DWORD view)
{
    DWORD want = T(0x831A62A0), r;
    BOOL add = !view && G32(T(0x831A7ABC)) && !G32(want);
    if (add) G32(want) = 0x100;
    r = ((Fn1)Tramp_ScenePasses)(view);
    if (add) G32(want) = 0;
    return r;
}

/* 8252C2A8 (only called by stage select) shows a stage in the preview: loads it into the
 * free slot, or re-inits the slot already holding it, unless it is the one on screen
 * (83103677, with 8310367B == 1). The hovered entry's variant / story state is made
 * pending first, so 82550B00 and the story copies give the preview that version; when the
 * stage on screen is the same but the version differs, 83103677 is cleared so it re-inits. */
static DWORD Hook_StagePreview(DWORD stage)
{
    long i = HoveredEntry();
    stage &= 0xFF;
    if (i >= 0 && s_stage_list[i * 16] == stage) {
        DWORD key = EntryKey((DWORD)i);
        StageLabel((DWORD)i);
        SetPending((DWORD)i);
        ApplyStageFiles((DWORD)i);
        if (s_story_on) UpdateStoryShadows();
        if (key != s_preview_key) {
            if (G8(T(0x83103677)) == stage && G8(T(0x8310367B)) == 1) G8(T(0x83103677)) = 0xFF;
            Trace(TRACE_STAGE_PREVIEW, stage, (DWORD)i, s_stage_variant[i], 0);
            s_preview_key = key;
        }
    }
    return ((Fn1)Tramp_StagePreview)(stage);
}

static DWORD Hook_StageSelectDone(DWORD a)
{
    long i = HoveredEntry();
    if (i >= 0) {
        SetPending((DWORD)i);
        ApplyStageFiles((DWORD)i);
        Trace(TRACE_STAGE_PICK, s_stage_list[i * 16], i, s_stage_variant[i], 0);
    }
    return ((Fn1)Tramp_StageSelectDone)(a);
}

static void Hook_StageDefault(void)
{
    DWORD slot = G8(G_STAGE_CUR_SLOT) & 1;
    ((VoidFn)Tramp_StageDefault)();
    if (s_pending_stage != 0xFF && s_pending_variant != 0xFF && G8(G_STAGE_IN_SLOT + slot) == s_pending_stage)
        G8(G_STAGE_VARIANT) = (BYTE)s_pending_variant;
}

/* HEL (8229D118 vtable +0x34 = 825FDBA8, every round start) starts its story events only
 * in story mode: 83035CC0 == 3, 82FCCC43 == 6 and the ladder step 830ACFCD == 7 (event 1:
 * three actors get 0x1E2/0x1E3, then 82606F18) or 0 (event 2: eighteen actors). For a HEL
 * entry with hel_event, those three bytes hold the story values only while it runs. */
static DWORD Hook_HelRound(DWORD a)
{
    /* the story state at every HEL round start: real, and what HEL's code reads */
    Trace(TRACE_HEL_STATE, G8(T(0x83035CC0)), G8(T(0x82FCCC43)), G8(T(0x830ACFCD)), G8(T(0x83036A30)));
    if (s_story_on) Trace(TRACE_HEL_SEEN, s_story[0].mode[0], s_story[0].set[0], s_story[0].ladder[1], 0);
    return ((Fn1)Tramp_HelRound)(a);
}

/* --- story state for HEL's and TC's own code ---------------------------------------
 * HEL and TC pick their story versions by reading the game mode (83035CC0 == 3), the
 * story set (82FCCC43) and the ladder step (830ACFCC + 1) in many places, every frame.
 * Those 47 reads (story_sites.h; each lis feeds exactly one load or addi) are pointed at
 * copies here, one set per stage. The plugin thread keeps the copies equal to the real
 * bytes, except for the stage of a picked entry with story = SET STEP: there they say
 * mode 3, that set and that step. The rest of the game keeps the real values. */

static DWORD StoryStageOf(DWORD addr)
{
    return addr >= (g_build == BUILD_ORIGINAL ? V1_TC_START : g_build == BUILD_TU ? TU_TC_START : 0x826C0000) ? 1 : 0;
}

static void UpdateStoryShadows(void)
{
    DWORD k, i;
    for (k = 0; k < 2; k++) {
        StoryShadow *sh = &s_story[k];
        BOOL on = s_pending_story_set != 0xFF && s_pending_stage == (k == 0 ? 0x25u : 0x0Du);
        for (i = 0; i < 16; i++) {
            sh->mode[i] = G8(T(0x83035CC0) + i);
            sh->ladder[i] = G8(T(0x830ACFCC) + i);
        }
        sh->set[0] = G8(T(0x82FCCC43));
        if (on) {
            sh->mode[0] = 3;
            sh->set[0] = (BYTE)s_pending_story_set;
            sh->ladder[1] = (BYTE)s_pending_story_step;
        }
    }
}

static BOOL PatchStoryReads(void)
{
    /* every word of every site is checked first: one lis can feed several reads in its
     * function (0.11 missed 826D4D2C, a second read through TC's r25 -> crash on Great Hall) */
    const StoryWord *tbl = g_build == BUILD_ORIGINAL ? STORY_WORDS_V1 : g_build == BUILD_TU ? STORY_WORDS_TU : STORY_WORDS;
    DWORD i, sites = 0, n = g_build == BUILD_ORIGINAL ? sizeof STORY_WORDS_V1 / sizeof STORY_WORDS_V1[0]
                          : g_build == BUILD_TU   ? sizeof STORY_WORDS_TU / sizeof STORY_WORDS_TU[0]
                                                  : sizeof STORY_WORDS / sizeof STORY_WORDS[0];
    for (i = 0; i < n; i++)
        if (G32(tbl[i].addr) != tbl[i].word)
            return Log("story: code at %08X differs, story entries off", tbl[i].addr), FALSE;
    UpdateStoryShadows();
    /* low halves first, then the lis words, so no read ever mixes old and new halves badly */
    for (i = 0; i < n; i++) {
        const StoryWord *st = &tbl[i];
        StoryShadow *sh = &s_story[StoryStageOf(st->addr)];
        DWORD to = (st->target == 0 ? (DWORD)sh->mode : st->target == 1 ? (DWORD)sh->set : (DWORD)sh->ladder) + st->offset;
        if (!st->is_lis) WriteCode(st->addr, (st->word & 0xFFFF0000) | (to & 0xFFFF));
    }
    for (i = 0; i < n; i++) {
        const StoryWord *st = &tbl[i];
        StoryShadow *sh = &s_story[StoryStageOf(st->addr)];
        DWORD to = st->target == 0 ? (DWORD)sh->mode : st->target == 1 ? (DWORD)sh->set : (DWORD)sh->ladder;
        if (st->is_lis) WriteCode(st->addr, (st->word & 0xFFFF0000) | ((to + 0x8000) >> 16)), sites++;
    }
    s_story_on = TRUE;
    Log("story: %u reads in HEL and TC code use the plugin's story state", sites);
    return TRUE;
}

/* trace: 82550B80 runs after every change of the stage variant (story scripts 82380D88,
 * stage defaults 82550B00, fight start 8272FC68 ...): log which stage gets which variant */
static void Hook_VariantSet(void)
{
    DWORD slot = G8(G_STAGE_CUR_SLOT) & 1;
    Trace(TRACE_STAGE_VARIANT, G8(G_STAGE_IN_SLOT + slot), G8(G_STAGE_VARIANT), slot, 0);
    ((VoidFn)Tramp_VariantSet)();
}

#include "online.c"

/* prologues of the two trace hooks (mflr; bl __savegprlr; stwu; ...) */
static const ExpectedCode TRACE_CODE[] = {
    {0x823FE870, {0x7D8802A6, 0x48604581, 0x9421FF80, 0x546B063E}},  /* CHR_Request */
    {0x823FF498, {0x7D8802A6, 0x48603959, 0x9421FF80, 0x7C9E2378}},  /* CHR_RequestProgram */
};

static void InstallNextBgm(void)
{
    static const DWORD old[4] = {0x3CE08303, 0x8967F08F, 0x2B0B0011, 0x4198000C};
    DWORD k, at = T(0x823E7C20);
    for (k = 0; k < 4; k++)
        if (!CodeIs(0x823E7C20 + k * 4, old[k])) {
            Log("music: playlist code differs, versus music stays the game's");
            return;
        }
    /* replaced outright (a leaf: lis / ori / mtctr / bctr into the plugin) */
    WriteCode(at + 12, BCTR);
    WriteCode(at + 8, Mtctr(11));
    WriteCode(at + 4, Ori(11, (DWORD)NextBgm));
    WriteCode(at + 0, Lis(11, (DWORD)NextBgm));
}

#ifdef DOA4_TITLE
#define GAME_WAITS               /* the game's main thread waits until the game is patched */
#endif
static volatile LONG s_patched;  /* PatchGame is through: DllMain may return, the game may start */

/* returns the number of costumes added, 0 when nothing was patched */
static long PatchGame(void)
{
    DWORD c, i, k;
    long added;
    ResetState();
    SetupMusic();  /* first: the game loads its sound banks early */
    added = LoadManifest();
    if (added >= 0) {
        /* options only: the hooks still go in (they pass every game file through), so the
         * in-game Options menu can switch everything */
    } else {
        char msg[140];
        if (added == 0) Log("%s lists no costumes", g_ini);
        /* the notification carries the reason, so it reads without the log */
        _snprintf(msg, sizeof msg, "doa4mods: %s", g_lastLine);
        msg[sizeof msg - 1] = 0;
        Log("nothing patched");
        s_patched = 1;           /* (Notify asks the loader, which the waiting game thread may hold) */
        Notify(msg);
        ResetState();
        return 0;
    }

    LoadSongs(s_bgm_xsb != 0);
    ApplyBgm();
    InstallNextBgm();
    if (!s_early_hooks) HookReads();
    s_game_sizes_ok = TRUE;
    for (c = 0; c < NUM_CHARS && !s_split_char[c]; c++) {}
    if (c < NUM_CHARS) {
        static const DWORD load[4] = {0x7D8802A6, 0x48604C91, 0x9421FF60, 0x3D60830B};
        BOOL ok = TRUE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x823FE150 + k * 4, load[k])) ok = FALSE;
        if (ok) InstallHook(T(0x823FE150), (DWORD)Hook_LoadUpdate, (DWORD)Tramp_LoadUpdate);
        else Log("CHR_LoadUpdate differs: costumes that need a moved split may not load right");
    }
    InstallHook(T(0x82525E80), (DWORD)Hook_FillCounts, (DWORD)Tramp_FillCounts);

    PatchCostumeLabels();
    PatchAlphaSparks();
    InstallFxPics();
    PatchClothApart();
    {
        BOOL ok = TRUE;
        for (i = 0; i < sizeof TRACE_CODE / sizeof TRACE_CODE[0]; i++)
            for (k = 0; k < 4; k++)
                if (!CodeIs(TRACE_CODE[i].addr + k * 4, TRACE_CODE[i].words[k])) ok = FALSE;
        if (ok) {
            InstallHook(T(0x823FE870), (DWORD)Hook_ChrRequest, (DWORD)Tramp_ChrRequest);
            InstallHook(T(0x823FF498), (DWORD)Hook_ChrProgram, (DWORD)Tramp_ChrProgram);
            if (CodeIs(0x82550B80, 0x7D8802A6) && CodeIs(0x82550B84, 0x9181FFF8) && CodeIs(0x82550B88, 0xFBE1FFF0) &&
                CodeIs(0x82550B8C, 0x9421FFA0))
                InstallHook(T(0x82550B80), (DWORD)Hook_VariantSet, (DWORD)Tramp_VariantSet);
            if (s_opt_trace) Log("trace on");
        } else {
            Log("trace: CHR_Request code differs, only file reads are logged");
        }
    }
    PatchAlphaSelect();
    if (s_opt_trace || s_any_event) {
        static const DWORD hel_old[4] = {0x7D8802A6, 0x48405245, 0xDBE1FFC0, 0x9421FF70};
        BOOL hel_ok = TRUE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x825FDBA8 + k * 4, hel_old[k])) hel_ok = FALSE;
        if (hel_ok) {
            InstallHook(T(0x825FDBA8), (DWORD)Hook_HelRound, (DWORD)Tramp_HelRound);
            Log("HEL round-start hook on (story state traced%s)", s_any_event ? ", hel_event entries" : "");
        } else {
            Log("HEL code differs: HEL hook off");
        }
    }
    if (s_any_files) PatchStageFiles();
    if (s_any_files) {
        /* 0.62: stage slots follow the entry's files (STG_Update / STG_Find / STG_FindLoaded) */
        static const DWORD upd_old[4] = {0x7D8802A6, 0x48601A61, 0x9421FF80, 0x3D60830B};
        static const DWORD fl_old[4] = {0x3D60830B, 0x39400000, 0x396BDBE8, 0x396B00F4};
        static const DWORD f_old[4] = {0x3D60830B, 0x39200000, 0x396BDBE8, 0x396B00F4};
        BOOL sok = CodeIs(0x82401640, 0x7D8802A6) && CodeIs(0x82401644, 0x486017B5);
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x82401390 + k * 4, upd_old[k]) || !CodeIs(0x824019F8 + k * 4, fl_old[k])
                || !CodeIs(0x82401A48 + k * 4, f_old[k])) sok = FALSE;
        if (sok) {
            InstallHook(T(0x82401390), (DWORD)Hook_StageUpdate, (DWORD)Tramp_StageUpdate);
            ReplaceFunction(T(0x824019F8), (DWORD)Entry_StageFindLoaded);
            ReplaceFunction(T(0x82401A48), (DWORD)Entry_StageFind);
            Log("stages: a stage slot is re-used only with the entry's own files");
        } else {
            Log("stages: stage loader code differs - moving the cursor while a stage loads may give it the wrong files");
        }
    }
    if (PatchStageList() &&
        (s_any_variant || s_any_event || s_any_story || s_any_files)) {
        static const DWORD done_old[4] = {0x7D8802A6, 0x484CAC41, 0x9421FF60, 0x3F008311};
        static const DWORD def_old[4] = {0x7D8802A6, 0x9181FFF8, 0x9421FFA0, 0x3D6082FD};
        BOOL ok = TRUE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x825381A0 + k * 4, done_old[k]) || !CodeIs(0x82550B00 + k * 4, def_old[k])) ok = FALSE;
        if (ok) {
            InstallHook(T(0x825381A0), (DWORD)Hook_StageSelectDone, (DWORD)Tramp_StageSelectDone);
            InstallHook(T(0x82550B00), (DWORD)Hook_StageDefault, (DWORD)Tramp_StageDefault);
            Log("stages: story variants on");
            {
                static const DWORD prev_old[4] = {0x7D8802A6, 0x9181FFF8, 0xFBE1FFF0, 0x9421FFA0};
                BOOL pok = TRUE;
                for (k = 0; k < 4; k++)
                    if (!CodeIs(0x8252C2A8 + k * 4, prev_old[k])) pok = FALSE;
                if (pok) {
                    InstallHook(T(0x8252C2A8), (DWORD)Hook_StagePreview, (DWORD)Tramp_StagePreview);
                    Log("stages: the select preview shows story versions");
                }
            }
            if (s_any_story) PatchStoryReads();

        } else {
            Log("stages: stage-select code differs, story variants off");
        }
    }
    CheckDebrisCode();
    if (CodeIs(0x82472ED8, 0x7D8802A6) && CodeIs(0x82472EE0, 0x9421FF50) && CodeIs(0x82472F1C, 0x419A0018))
        InstallHook(T(0x82472ED8), (DWORD)Hook_ScenePasses, (DWORD)Tramp_ScenePasses);
    else Log("the passes over the scene differ");
    if (s_opt_debris) PatchDebris();
    /* the stubs read each slot's Alpha flag: the editor sets it live on any costume */
    if (!InstallLookStubs()) {
        /* the costumes still load, with their normal look */
        memset(s_look_flag, 0, LOOK_FLAGS);
    }
    for (i = 0; i < s_num_looks && !s_look_colors[i]; i++) {}
    {
        static const DWORD draw_alpha[4] = {0x7D8802A6, 0x9181FFF8, 0xFBE1FFF0, 0x9421FFA0};
        BOOL ok = TRUE;
        for (k = 0; k < 4; k++)
            if (!CodeIs(0x8245D538 + k * 4, draw_alpha[k])) ok = FALSE;
        if (ok) {
            InstallHook(T(0x8245D538), (DWORD)Hook_DrawAlpha, (DWORD)Tramp_DrawAlpha);
            s_draw_alpha_hooked = TRUE;
            if (i < s_num_looks) Log("Alpha-152 look colors per costume: on");
        } else {
            Log("CHR_DrawAlpha152 code differs");
        }
    }
    InstallSelAlpha();
    InstallTabs();
    FireStart();
    MenuInstall();
    ApplyVisible();
    Log("hooks installed, %d costume(s) added", added);
#ifdef HAS_NET
    NetLoad();
#endif
    return added;
}

/* "doa4mods 1.25: 79 costumes, 14 stages, 36 songs added", without the parts that are 0 */
static void AddedText(char *to, DWORD size, long costumes)
{
    static const char *const WHAT[3] = {"costume", "stage", "song"};
    DWORD n[3], i, at = _snprintf(to, size, "doa4mods " PLUGIN_VERSION), first = at;
    n[0] = costumes > 0 ? costumes : 0;
    n[1] = s_num_stages > RETAIL_STAGES ? s_num_stages - RETAIL_STAGES : 0;
    n[2] = s_bgm_xsb && s_numSongs > 61 ? s_numSongs - 61 : 0;
    for (i = 0; i < 3; i++)
        if (n[i]) at += _snprintf(to + at, size - at, "%s %u %s%s", at == first ? ":" : ",", n[i], WHAT[i], n[i] == 1 ? "" : "s");
    strcpy(to + at, at == first ? " is on" : " added");
}

static void KeepCrashFilter(void);
static DWORD WINAPI MainThread(LPVOID param)
{
    static BOOL inGame, done, ignored;
    static DWORD waitStart;
    static char msg[96];
#ifdef DOA4_XENIA
    /* DllMain has called this once already (param 1): the tables are made and the game is patched */
    if (!param && inGame) goto run;
#endif
    (void)param;
    /* big tables on the heap: the plugin image must end before RB3ELoader (0x91C60000) */
    s_files = (ModFile *)MemAlloc(MAX_MOD_FILES * sizeof *s_files);
    s_list = (WORD (*)[MAX_COSTUMES * 4])MemAlloc(NUM_CHARS * sizeof *s_list);
    s_look_idx = (WORD (*)[MAX_COSTUMES])MemAlloc(NUM_CHARS * sizeof *s_look_idx);
    s_entry_sec = (WORD (*)[MAX_COSTUMES])MemAlloc(NUM_CHARS * sizeof *s_entry_sec);
    s_look_flag = (BYTE *)MemAlloc(LOOK_FLAGS);
    s_look_tint = (float (*)[4])MemAlloc(MAX_LOOKS * sizeof *s_look_tint);
    s_look_refract = (float (*)[4])MemAlloc(MAX_LOOKS * sizeof *s_look_refract);
    s_mp = (MatPart *)MemAlloc(MAX_MAT_PARTS * sizeof *s_mp);
    s_wetMesh = (WetMesh *)MemAlloc(WET_MESHES * sizeof *s_wetMesh);
    DirtInit();
    s_touch = (MatTouch (*)[MAT_TOUCH])MemAlloc(4 * MAT_TOUCH * sizeof(MatTouch));
    s_fences = (FenceParams (*)[30])MemAlloc(MAX_STAGES * 30 * sizeof(FenceParams));
    s_debris = (DebrisParams (*)[32])MemAlloc(MAX_STAGES * 32 * sizeof(DebrisParams));
    s_sec_names = (char (*)[48])MemAlloc(MAX_SECS * 48);
    s_moves = (MoveParams (*)[16])MemAlloc(MAX_STAGES * 16 * sizeof(MoveParams));
    s_saveMat = (MatLine *)MemAlloc(MAX_MAT_PARTS * sizeof *s_saveMat);
    if (!s_saveMat || !s_files || !s_mp || !s_touch || !s_fences || !s_debris || !s_sec_names || !s_moves || !s_look_tint || !s_look_refract || !s_list || !s_look_idx ||
        !s_entry_sec || !s_look_flag) {
        s_patched = 1;
        return 0;
    }
    memset(s_list, 0, NUM_CHARS * sizeof *s_list);
    memset(s_look_idx, 0, NUM_CHARS * sizeof *s_look_idx);
    memset(s_entry_sec, 0, NUM_CHARS * sizeof *s_entry_sec);
    memset(s_look_flag, 0, LOOK_FLAGS);
    memset(s_moves, 0, MAX_STAGES * 16 * sizeof(MoveParams));
    memset(s_sec_names, 0, MAX_SECS * 48);
    memset(s_fences, 0, MAX_STAGES * 30 * sizeof(FenceParams));
    memset(s_debris, 0, MAX_STAGES * 32 * sizeof(DebrisParams));
    memset(s_files, 0, MAX_MOD_FILES * sizeof *s_files);
    memset(s_mp, 0, MAX_MAT_PARTS * sizeof *s_mp);
    memset(s_touch, 0, 4 * MAT_TOUCH * sizeof(MatTouch));
#ifdef DOA4_XENIA
run:
#endif
    s_logThread = GetCurrentThreadId();
#ifdef DOA4_XENIA
    if (!param && msg[0]) Notify(msg);
#endif
    for (;;) {
        DWORD tid = XamGetCurrentTitleId();
        if (tid == DOA4_TITLE_ID) {
            if (!inGame) {
                inGame = TRUE;
                waitStart = GetTickCount();
                {
                    const char *drive = LogStart();
                    Log("doa4mods " PLUGIN_VERSION ": DOA4 started, log on %s (%s)", drive ? drive : "none", LOADED_BY);
                }
                KeepCrashFilter();       /* a crash while the game starts is logged too */
            }
            if (!done && !MmIsAddressValid((PVOID)(0x834u << 20))) {
                /* a build whose image ends before 834 << 20 (the E3 2005 demo, 0x1190000):
                 * not one of the retail builds; nothing is read, patched or shown */
                Log("game: not a retail build (image under 0x1400000, e.g. the E3 demo) - doa4mods does nothing");
                done = ignored = TRUE;
            }
            if (!done) {
                /* which build: Rev 1, the original release, the original + Title Update #1 */
                DWORD b;
                for (b = 0; b < NUM_BUILDS; b++) {
                    SetBuild(b);
                    if (SitesMatch(FALSE)) break;
                }
                if (b == NUM_BUILDS) SetBuild(BUILD_REV1);
                else Log("game: %s", BUILD_NAME[b]);
                if (b < NUM_BUILDS) {
                    long added = PatchGame();
                    LogFlush();
                    __lwsync();
                    s_patched = 1;
                    AddedText(msg, sizeof msg, added);
                    if (!param) Notify(msg);     /* (Xenia: once the plugin's thread runs) */
                    done = TRUE;
                } else if (GetTickCount() - waitStart > 10000) {
                    Log("code or tables match no known DOA4 build - nothing patched");
                    for (b = 0; b < NUM_BUILDS; b++) {
                        Log("%s checks:", BUILD_NAME[b]);
                        SetBuild(b);
                        SitesMatch(TRUE);
                    }
                    SetBuild(BUILD_REV1);
                    Log("unknown DOA4 build: nothing patched (no notification)");
                    done = TRUE;
                }
            }
            s_patched = 1;               /* also when nothing fits: the game goes on */
            KeepCrashFilter();           /* again each pass: the game may set its own */
            if (param) return 0;         /* Xenia: DllMain's one pass */
            ServeRead();
            ReportUnfit();
            FireReport();
            if (done && !ignored) MenuService();
#ifdef HAS_NET
            NetService();
#endif
            if (s_story_on) UpdateStoryShadows();
            FlushTrace();
            if (s_opt_trace && done) {
                WatchStageState();
                WatchCharState();
            }
        } else if (inGame) {
            inGame = done = FALSE;
            ResetState();
        }
        if (param) return 0;
        LogFlush();
        /* quick while a read may be waiting, idle otherwise */
        Sleep(inGame ? (done ? 2 : 20) : 1000);
    }
    return 0;
}

#ifdef DOA4_TITLE
/* loaded by the game: a crash in any game thread reaches the title's unhandled-exception
 * filter; log where it happened, then let the next handler (DashLaunch's) have it */
static LPTOP_LEVEL_EXCEPTION_FILTER s_prevFilter;
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep)
{
    static volatile LONG once;
    if (ep && ep->ExceptionRecord && ep->ContextRecord && !InterlockedExchange(&once, 1)) {
        CONTEXT *c = ep->ContextRecord;
        DWORD fp = (DWORD)c->Gpr1, i, ret;
        s_logBusy = 0;                   /* the crash may have hit inside Log */
        Log("CRASH: exception %08X at %08X (thread %08X)", ep->ExceptionRecord->ExceptionCode,
            (DWORD)ep->ExceptionRecord->ExceptionAddress, GetCurrentThreadId());
        if (ep->ExceptionRecord->NumberParameters >= 2)
            Log("CRASH: access %u to %08X", (DWORD)ep->ExceptionRecord->ExceptionInformation[0],
                (DWORD)ep->ExceptionRecord->ExceptionInformation[1]);
        Log("CRASH: iar %08X lr %08X ctr %08X r1 %08X", c->Iar, c->Lr, (DWORD)c->Ctr, fp);
        Log("CRASH: r3 %08X r4 %08X r5 %08X r6 %08X r7 %08X", (DWORD)c->Gpr3, (DWORD)c->Gpr4,
            (DWORD)c->Gpr5, (DWORD)c->Gpr6, (DWORD)c->Gpr7);
        Log("CRASH: r8 %08X r9 %08X r10 %08X r11 %08X r12 %08X", (DWORD)c->Gpr8, (DWORD)c->Gpr9,
            (DWORD)c->Gpr10, (DWORD)c->Gpr11, (DWORD)c->Gpr12);
        Log("CRASH: r28 %08X r29 %08X r30 %08X r31 %08X", (DWORD)c->Gpr28, (DWORD)c->Gpr29,
            (DWORD)c->Gpr30, (DWORD)c->Gpr31);
        for (i = 0; i < 10 && (fp = FrameAbove(fp, &ret)) != 0; i++)  /* back chain; each function keeps its LR at caller frame - 8 */
            Log("CRASH: caller %u: %08X", i, ret);
        LogFlush();
        FlushTrace();                    /* what the game asked for just before */
        LogFlush();
    }
    return s_prevFilter ? s_prevFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static void KeepCrashFilter(void)
{
    LPTOP_LEVEL_EXCEPTION_FILTER old = SetUnhandledExceptionFilter(CrashFilter);
    if (old != CrashFilter) s_prevFilter = old;
}
#else
static void KeepCrashFilter(void) {}
#endif

#ifdef GAME_WAITS
/* every hook has to be in before the game starts: on a console (1.15) the game ran while its code was being
 * changed, a random crash at the start. 60 s at most, then it starts anyway: 221 costumes take 13 s (12 was too short) */
static void WaitPatched(void)
{
    DWORD k, t0 = GetTickCount();
    for (k = 0; k < 6000 && !s_patched; k++) Sleep(10);
    Log("the game waited %u ms for the plugin%s", GetTickCount() - t0, s_patched ? "" : " and starts without it");
}
#endif
#ifdef DOA4_TITLE
/* The patched default.xex loads this file right before the game's main. Up to 1.25 DllMain itself waited, but the
 * system's loader is locked until DllMain returns and the plugin's thread did not get past it: it only started
 * after the 12 s, together with the game (no "the game waited" line in any log). Now main waits */
#define GAME_MAIN 0x824F41E0
typedef void (*GameMainFn)(DWORD, DWORD, DWORD);
static void Hook_GameMain(DWORD a, DWORD b, DWORD c)
{
    WaitPatched();
    ((GameMainFn)Tramp_GameMain)(a, b, c);
}
static BOOL MainWaits(void)     /* Rev 1 only, like the patched default.xex */
{
    if (!MmIsAddressValid((PVOID)GAME_MAIN) || G32(GAME_MAIN) != 0x7D8802A6 || G32(GAME_MAIN + 4) != 0x9181FFF8 ||
        G32(GAME_MAIN + 8) != 0x9421FFA0 || G32(GAME_MAIN + 12) != 0x48000025) return FALSE;
    InstallHook(GAME_MAIN, (DWORD)Hook_GameMain, (DWORD)Tramp_GameMain);
    return TRUE;
}
#endif

BOOL APIENTRY DllMain(HANDLE module, DWORD reason, LPVOID reserved)
{
    s_module = module;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE th;
        DWORD id;
#ifdef DOA4_TITLE
        BOOL waits = MainWaits();
#endif
#ifdef DOA4_XENIA
        /* 1.28: the game is patched right here. Xenia Edge compiles all of the game's code as soon as DllMain
         * returns and never looks at its words again, and it holds the loader's lock during DllMain: up to 1.27
         * DllMain waited for the plugin's thread, which waited for that lock, so after 12 s the game was compiled
         * while the thread was still patching it. Some stubs then ran the old code (crash at 8288E578) */
        MainThread((LPVOID)1);
#endif
        /* THREAD_FLAGS: system thread (DashLaunch) or the game's own (patched default.xex) */
        if (ExCreateThread(&th, 0, &id, (PVOID)XapiThreadStartup, MainThread, NULL, THREAD_FLAGS | CREATE_SUSPENDED) == 0) {
            XSetThreadProcessor(th, 4);
            ResumeThread(th);
            CloseHandle(th);
#ifdef DOA4_TITLE
            if (!waits) WaitPatched();
#endif
        }
    }
    return TRUE;
}
