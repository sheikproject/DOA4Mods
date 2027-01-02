/* 0.99: the MODS page of the main menu (included by menu.c): what doa4lr.ini has (on / off, order)
 * and the mods of GameBanana's Dead or Alive 4 section (download, install, remove). The work itself is in
 * net_core.h (HTTPS), pack_core.h (.zip / .7z) and mod_core.h, tested on the PC by
 * tools/test_modcore.c. The page runs on the game's thread and only asks for jobs: the plugin
 * thread does the small ones, a thread of its own the ones that use the network. */

/* ---- console side of the three files */
typedef struct { void *h; DWORD size; } OsFile;
LONG NtSetInformationFile(HANDLE handle, DM_IOSB *io, PVOID info, DWORD length, DWORD infoClass);
VOID XeCryptRandom(PBYTE out, DWORD n);

/* large pieces leave the game 1.5 MB: the console stops when nothing is left */
static BOOL MemRoom(DWORD n)
{
    MEMORYSTATUS ms;
    if (n < 0x40000) return TRUE;
    GlobalMemoryStatus(&ms);
    return ms.dwAvailPhys >= n + 0x180000;
}
static void *CoreAlloc(DWORD n) { return MemRoom(n) ? MemAlloc(n) : NULL; }
static void CoreFree(void *p) { MemFree(p); }

static BOOL OsOpen(const char *name, BOOL make, OsFile *f)
{
    HANDLE h;
    DM_IOSB io;
    DM_NETINFO net;
    if (RawOpen(name, make ? 0x0003 /* read and write data */ : GENERIC_READ, make ? 5 : 1, &h) < 0) return FALSE;
    f->h = h, f->size = 0;
    if (!make) {
        memset(&net, 0, sizeof net);
        if (NtQueryInformationFile(h, &io, &net, sizeof net, 34) < 0 || net.EndOfFile.QuadPart >= 0x7FFFFFFF) {
            NtClose(h);
            return FALSE;
        }
        f->size = (DWORD)net.EndOfFile.QuadPart;
    }
    return TRUE;
}
static BOOL OsRead(OsFile *f, DWORD at, void *p, DWORD n)
{
    DM_IOSB io;
    LARGE_INTEGER o;
    o.QuadPart = at;
    return NtReadFile((HANDLE)f->h, NULL, NULL, NULL, &io, p, n, &o) >= 0 && io.Information == n;
}
static BOOL OsWrite(OsFile *f, DWORD at, const void *p, DWORD n)
{
    DM_IOSB io;
    LARGE_INTEGER o;
    o.QuadPart = at;
    return NtWriteFile((HANDLE)f->h, NULL, NULL, NULL, &io, (PVOID)p, n, &o) >= 0 && io.Information == n;
}
static void OsClose(OsFile *f) { NtClose((HANDLE)f->h); }
static BOOL OsExists(const char *name)
{
    HANDLE h;
    if (RawOpen(name, GENERIC_READ, 1, &h) < 0) return FALSE;
    NtClose(h);
    return TRUE;
}
static void OsDelete(const char *name)
{
    HANDLE h;
    DM_IOSB io;
    BYTE yes = 1;
    if (RawOpen(name, 0x00010000 /* DELETE */, 1, &h) < 0) return;
    NtSetInformationFile(h, &io, &yes, 1, 13 /* FileDispositionInformation */);
    NtClose(h);
}

/* files that could not go at once (OsRemove) go at the game's next start */
#define MD_LATER "_remove_next_start.txt"
static void OsDeleteLater(const char *name)
{
    OsFile f;
    char *b, line[64];
    DWORD n = 0, k;
    BOOL have = OsOpen(MD_LATER, FALSE, &f);
    if ((b = (char *)MemAlloc((have ? f.size : 0) + 64)) == NULL) {
        if (have) OsClose(&f);
        return;
    }
    if (have) {
        if (OsRead(&f, 0, b, f.size)) n = f.size;
        OsClose(&f);
    }
    k = _snprintf(line, sizeof line, "%s\r\n", name);
    if (k < sizeof line) {
        memcpy(b + n, line, k);
        WriteWhole(MD_LATER, b, n + k);
    }
    MemFree(b);
}
/* a removed mod's file goes now. The running game still lists its costume: that slot loads the fighter's first
 * costume from here on, never a missing file. A stage's files have no such stand-in, they wait for the next start */
static void OsRemove(const char *name)
{
    DWORD i, c, k;
    BOOL wait = FALSE;
    for (i = 0; i < s_num_files; i++) {
        BOOL found = FALSE;
        if (_stricmp(s_files[i].name, name)) continue;
        for (c = 0; c < NUM_CHARS; c++)
            for (k = 4; s_modded[c] && k < MAX_COSTUMES * 4; k++)
                if (s_list[c][k] == MOD_FILE_BASE + i) {
                    memcpy(&s_list[c][k & ~3u], s_list[c], 8);
                    found = TRUE;
                }
        if (!found) for (k = 0; k < s_num_stages; k++) wait |= s_stage_files[k][0] == MOD_FILE_BASE + i || s_stage_files[k][1] == MOD_FILE_BASE + i;
    }
    __lwsync();
    if (!wait && s_req_state == REQ_IDLE) OsDelete(name);
    wait = OsExists(name);
    if (wait) OsDeleteLater(name);
    Log("mods: %s %s", name, wait ? "goes at the next start" : "deleted");
}

/* ---- network: xam's socket calls (by ordinal, like Notify), as a system caller, whose sockets
 * may talk to ordinary servers; the game's own network use is another caller's */
#define NET_CALLER s_way->caller
/* ways to a plain socket, tried in this order until a server answers (the first works on a console;
 * both options together, 0.99, gave "host unreachable"): the caller, then the options 0x5801 (bit 0) and 0x5802 (bit 1) */
typedef struct { BYTE caller, opts; } NetWay;
static const NetWay NET_WAYS[] = {{2, 1}, {2, 3}, {1, 1}, {1, 3}, {1, 0}, {2, 0}};
static const NetWay *s_way = NET_WAYS;
typedef int (*NetFn)(DWORD caller, ...);
typedef int (*SendToFn)(DWORD caller, SOCKET s, const void *p, int n, int flags, const void *to, int len);
static NetFn xStartup, xWsaStartup, xSocket, xClose, xIoctl, xSetOpt, xConnect, xSelect, xRecv, xSend, xError, xDns, xDnsFree, xAddr;
static SendToFn xSendTo;
static SOCKET s_sock = INVALID_SOCKET;
static const char *s_netErr;         /* net_core.h's */
static BOOL s_netHub;                /* net_core.h's */
static const BYTE *s_netBody;
static DWORD s_netBodyN;
static volatile BOOL s_netStop;

static BOOL NetStart(void)
{
    static BOOL on[3], found;
    static const struct { DWORD ord; NetFn *fn; } imp[] = {
        {51, &xStartup}, {1, &xWsaStartup}, {3, &xSocket}, {4, &xClose}, {6, &xIoctl}, {7, &xSetOpt}, {12, &xConnect},
        {15, &xSelect}, {18, &xRecv}, {22, &xSend}, {24, (NetFn *)&xSendTo}, {27, &xError}, {67, &xDns}, {68, &xDnsFree},
        {73, &xAddr}};
    HANDLE xam;
    DWORD i;
    int a, b, n = 0;
    WSADATA *w;
    XNetStartupParams p;
    DWORD c = NET_CALLER;
    XNADDR x;
    if (on[c]) return TRUE;
    s_netErr = "the console's network is not working";
    if (!found) {
        if (XexGetModuleHandle("xam.xex", &xam) != 0) return FALSE;
        for (i = 0; i < sizeof imp / sizeof imp[0]; i++)
            if (XexGetProcedureAddress(xam, imp[i].ord, (PVOID *)imp[i].fn) != 0) {
                Log("network: xam has no ordinal %u", imp[i].ord);
                return FALSE;
            }
        found = TRUE;
    }
    if ((w = (WSADATA *)MemAlloc(sizeof *w)) == NULL) return FALSE;
    memset(&p, 0, sizeof p);
    p.cfgSizeOfStruct = sizeof p, p.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
    a = xStartup(NET_CALLER, &p);
    b = xWsaStartup(NET_CALLER, 0x0202, w);
    MemFree(w);
    memset(&x, 0, sizeof x);
    for (i = 0; i < 100 && (n = xAddr(c, &x)) == 0 && !s_netStop; i++) Sleep(50);  /* the address can take a moment */
    Log("network: caller %u: start %d, sockets %d, address %u.%u.%u.%u (state %X)", c, a, b, x.ina.s_addr >> 24,
        (x.ina.s_addr >> 16) & 255, (x.ina.s_addr >> 8) & 255, x.ina.s_addr & 255, n);
    if (b) return FALSE;
    return on[c] = TRUE;
}

static int s_netOpt[2];  /* what the last socket's two options answered */
static SOCKET NetSocket(int type, int proto)
{
    BOOL yes = TRUE;
    u_long nb = 1;
    SOCKET s = (SOCKET)xSocket(NET_CALLER, AF_INET, type, proto);
    if (s == INVALID_SOCKET) {
        Log("network: no socket (%d)", xError(NET_CALLER));
        return s;
    }
    s_netOpt[0] = s_way->opts & 1 && xSetOpt(NET_CALLER, s, SOL_SOCKET, 0x5801, &yes, 4) ? xError(NET_CALLER) : 0;
    s_netOpt[1] = s_way->opts & 2 && xSetOpt(NET_CALLER, s, SOL_SOCKET, 0x5802, &yes, 4) ? xError(NET_CALLER) : 0;
    xIoctl(NET_CALLER, s, FIONBIO, &nb);
    return s;
}

/* waits until the socket can be read (or written): 1, 0 after the seconds or a stop, -1 broken */
static int NetWait(SOCKET s, BOOL wr, DWORD seconds)
{
    DWORD i;
    for (i = 0; i < seconds * 4 && !s_netStop; i++) {
        fd_set f, e;
        struct timeval tv;
        int r;
        f.fd_count = e.fd_count = 1, f.fd_array[0] = e.fd_array[0] = s;
        tv.tv_sec = 0, tv.tv_usec = 250000;
        r = xSelect(NET_CALLER, 0, wr ? NULL : &f, wr ? &f : NULL, &e, &tv);
        if (r < 0) return -1;
        if (f.fd_count && r > 0) return 1;
        if (e.fd_count && r > 0) return -1;
    }
    return 0;
}

/* a name's address, asked by hand from a public name server (when xam's lookup fails) */
static DWORD NetAsk(const char *host, DWORD server)
{
    BYTE q[512];
    DWORD n = 12, i, an, at = 0;
    const char *p = host;
    struct sockaddr_in to;
    SOCKET s = NetSocket(SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    memset(q, 0, 12);
    q[0] = 0xD4, q[1] = (BYTE)GetTickCount(), q[2] = 1, q[5] = 1;
    while (*p) {
        DWORD k = (DWORD)strcspn(p, ".");
        q[n++] = (BYTE)k;
        memcpy(q + n, p, k);
        n += k, p += k;
        if (*p) p++;
    }
    q[n++] = 0, q[n++] = 0, q[n++] = 1, q[n++] = 0, q[n++] = 1;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET, to.sin_port = 53, to.sin_addr.s_addr = server;  /* big endian: as they are */
    xSendTo(NET_CALLER, s, q, (int)n, 0, &to, sizeof to);
    i = n;
    if (NetWait(s, FALSE, 4) == 1) {
        int got = xRecv(NET_CALLER, s, q, sizeof q, 0);
        an = got > 12 ? (DWORD)q[6] << 8 | q[7] : 0;
        while (an-- && i + 12 <= (DWORD)got && !at) {
            DWORD len;
            while (i < (DWORD)got && q[i] && q[i] < 0xC0) i += q[i] + 1;
            i += i < (DWORD)got && q[i] ? 2 : 1;
            if (i + 10 > (DWORD)got) break;
            len = (DWORD)q[i + 8] << 8 | q[i + 9];
            if (q[i + 1] == 1 && len == 4 && i + 14 <= (DWORD)got)
                at = (DWORD)q[i + 10] << 24 | (DWORD)q[i + 11] << 16 | (DWORD)q[i + 12] << 8 | q[i + 13];
            i += 10 + len;
        }
    }
    xClose(NET_CALLER, s);
    return at;
}

static DWORD NetAddress(const char *host)
{
    XNDNS *d = NULL;
    DWORD ip = 0, i;
    int r = xDns(NET_CALLER, host, NULL, &d), st = -1;
    if (r == 0 && d) {
        for (i = 0; i < 100 && (st = *(volatile INT *)&d->iStatus) == WSAEINPROGRESS && !s_netStop; i++) Sleep(50);
        if (st == 0 && d->cina) ip = d->aina[0].s_addr;
        if (st != WSAEINPROGRESS) xDnsFree(NET_CALLER, d);
    }
    if (!ip && !s_netStop) ip = NetAsk(host, 0x01010101);
    if (!ip && !s_netStop) ip = NetAsk(host, 0x08080808);
    Log("network: %s is %u.%u.%u.%u (lookup %d, %d)", host, ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, r, st);
    return ip;
}

static BOOL NetConnect(const char *host)
{
    struct sockaddr_in a;
    DWORD first = (DWORD)(s_way - NET_WAYS), i, n = sizeof NET_WAYS / sizeof NET_WAYS[0];
    if (!NetStart()) return FALSE;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET, a.sin_port = 443;
    s_netErr = s_netHub ? "cannot find GitHub. Check your internet connection" : "cannot find GameBanana. Check your internet connection";
    if ((a.sin_addr.s_addr = NetAddress(host)) == 0) return FALSE;
    s_netErr = s_netHub ? "cannot connect to GitHub" : "cannot connect to GameBanana";
    for (i = 0; i < n && !s_netStop; i++) {
        int r, w = 0;
        s_way = NET_WAYS + (first + i) % n;
        if (!NetStart()) continue;
        if ((s_sock = NetSocket(SOCK_STREAM, IPPROTO_TCP)) == INVALID_SOCKET) continue;
        r = xConnect(NET_CALLER, s_sock, &a, sizeof a);
        if (r) r = xError(NET_CALLER);
        if (!r || r == WSAEWOULDBLOCK || r == WSAEINPROGRESS) w = NetWait(s_sock, TRUE, 6);
        Log("network: %s, caller %u options %u (%d, %d): connect %d, wait %d", host, s_way->caller, s_way->opts, s_netOpt[0], s_netOpt[1], r, w);
        if (w == 1) {
            s_netErr = "";
            return TRUE;
        }
        xClose(NET_CALLER, s_sock);
        s_sock = INVALID_SOCKET;
    }
    s_way = NET_WAYS + first;
    return FALSE;
}
static int NetSend(const void *p, int n)
{
    int done = 0;
    while (done < n) {
        int k;
        if (NetWait(s_sock, TRUE, 15) != 1) return done;
        k = xSend(NET_CALLER, s_sock, (const char *)p + done, n - done, 0);
        if (k <= 0) return done;
        done += k;
    }
    return done;
}
static int NetRecv(void *p, int n)
{
    if (NetWait(s_sock, FALSE, 20) != 1) return 0;
    return xRecv(NET_CALLER, s_sock, p, n, 0);
}
static void NetClose(void)
{
    if (s_sock != INVALID_SOCKET) xClose(NET_CALLER, s_sock);
    s_sock = INVALID_SOCKET;
}

#ifdef DOA4_RECOMP
/* the bridge (plugin\recomp\web.h) asks for pages through Windows */
#define NET_WEB
static NetFn xWebOpen, xWebRead, xWebClose;
static void WebClose(void) { xWebClose(0); }
static int WebOpen(const char *host, const char *path, char *head, DWORD size)
{
    static NetFn *const fn[] = {&xWebOpen, &xWebRead, &xWebClose};
    HANDLE xam;
    DWORD i;
    if (!xWebClose && !XexGetModuleHandle("xam.xex", &xam))
        for (i = 0; i < 3; i++) XexGetProcedureAddress(xam, 0xD4010000 + i, (PVOID *)fn[i]);
    if (xWebClose && xWebOpen((DWORD)host, path, head, size, s_netBody, s_netBodyN)) return s_netErr = "", 1;
    s_netErr = s_netHub ? "cannot connect to GitHub" : "cannot connect to GameBanana";
    return 0;
}
static DWORD WebRead(BYTE *p, DWORD n)
{
    n = (DWORD)xWebRead((DWORD)p, n);
    if (n == 0xFFFFFFFF) s_netErr = "the connection was lost", n = 0;
    return n;
}
#elif defined DOA4_XENIA
/* 1.29: Xenia Edge keeps a game's sockets on its own Xbox Live network, they never reach a web server. Its XHttp
 * asks for pages through Windows. Everything is asked for and then waited for: XHttpDoWork calls WebCall on this
 * thread. Xenia Canary has no XHttp (its XHttpOpen gives 0), but its sockets are real ones: -1, the usual way */
#define NET_WEB
#define WEB_OPENED 0x00400000    /* sent */
#define WEB_HEAD   0x00020000    /* the answer's head is there */
#define WEB_DATA   0x00080000    /* some of the page */
#define WEB_ERROR  0x00200000
static struct { DWORD ses, con, req; } s_web;
static volatile DWORD s_webGot, s_webN, s_webErr;
static NetFn xWebStart, xWebOpen, xWebClose, xWebConnect, xWebCall, xWebAsk, xWebSend, xWebAnswer, xWebHead, xWebRead, xWebWork;

static void WebCall(DWORD handle, DWORD context, DWORD status, const DWORD *info, DWORD n)
{
    (void)handle, (void)context;
    if (status == WEB_DATA) s_webN = n;
    if (status == WEB_ERROR) s_webErr = info[1];
    s_webGot |= status;
}

static BOOL WebWait(DWORD what)
{
    DWORD t0 = GetTickCount();
    while (!(s_webGot & (what | WEB_ERROR)) && !s_netStop && GetTickCount() - t0 < 30000)
        if (!xWebWork(1, s_web.ses, 2)) break;
    return (s_webGot & (what | WEB_ERROR)) == what;
}

static void WebClose(void)
{
    if (s_web.req) xWebClose(1, s_web.req);
    if (s_web.con) xWebClose(1, s_web.con);
    if (s_web.ses) xWebClose(1, s_web.ses);
    memset(&s_web, 0, sizeof s_web);
}

static int WebOpen(const char *host, const char *path, char *head, DWORD size)
{
    static const struct { DWORD ord; NetFn *fn; } imp[] = {
        {201, &xWebStart}, {203, &xWebOpen}, {204, &xWebClose}, {205, &xWebConnect}, {206, &xWebCall}, {207, &xWebAsk},
        {209, &xWebSend}, {210, &xWebAnswer}, {211, &xWebHead}, {212, &xWebRead}, {216, &xWebWork}};
    static int have;             /* 1 all of them are there, -1 not */
    static const char ask[] = "Accept: */*\r\nAccept-Encoding: identity\r\n";
    HANDLE xam;
    DWORD i, n = size;
    BOOL ok = FALSE;
    if (!have) {
        have = XexGetModuleHandle("xam.xex", &xam) ? -1 : 1;
        for (i = 0; have > 0 && i < sizeof imp / sizeof imp[0]; i++)
            if (XexGetProcedureAddress(xam, imp[i].ord, (PVOID *)imp[i].fn) != 0) have = -1;
    }
    if (have < 0) return -1;
    s_webGot = s_webErr = 0;
    xWebStart(1, 0, 0);
    if ((s_web.ses = xWebOpen(1, "Mozilla/5.0", 0, NULL, NULL, 0x10000000)) == 0) return -1;
    xWebCall(1, s_web.ses, WebCall, 0xFFFFFFFF, 0);              /* (the two below take it over) */
    if ((s_web.con = xWebConnect(1, s_web.ses, host, 443, 0x00800000)) != 0 &&
        (s_web.req = xWebAsk(1, s_web.con, s_netBody ? "POST" : "GET", path, NULL, NULL, NULL, 0)) != 0 &&
        xWebSend(1, s_web.req, ask, sizeof ask - 1, s_netBody, s_netBody ? s_netBodyN : 0, s_netBody ? s_netBodyN : 0, 0) && WebWait(WEB_OPENED) &&
        xWebAnswer(1, s_web.req, NULL) && WebWait(WEB_HEAD)) {
        ok = xWebHead(1, s_web.req, 22, NULL, head, &n, NULL);   /* all lines */
        if (!ok) s_webErr = GetLastError();
    }
    Log("network: %s through Xenia: %s (error %u)", host, ok ? "answered" : "failed", s_webErr);
    if (ok) {
        s_netErr = "";
        return 1;
    }
    WebClose();
    s_netErr = s_netHub ? "cannot connect to GitHub" : "cannot connect to GameBanana";
    return 0;
}

static DWORD WebRead(BYTE *p, DWORD n)
{
    s_webGot = s_webN = 0;
    if (xWebRead(1, s_web.req, p, n, NULL) && WebWait(WEB_DATA)) return s_webN;
    s_netErr = "the connection was lost";
    return 0;
}
#endif

/* a file of the game's folder (its .afs archives, for view_core.h and art_core.h) */
static BOOL OsOpenGame(const char *name, OsFile *f)
{
    char path[96];
    HANDLE h;
    DM_IOSB io;
    DM_NETINFO net;
    _snprintf(path, sizeof path, "%s%s", DRIVES[NUM_DRIVES - 1], name);
    path[sizeof path - 1] = 0;
    if (RawOpenPath(path, GENERIC_READ, 1, &h) < 0) return FALSE;
    memset(&net, 0, sizeof net);
    if (NtQueryInformationFile(h, &io, &net, sizeof net, 34) < 0 || net.EndOfFile.QuadPart >= 0xFFFFFFFF) {
        NtClose(h);
        return FALSE;
    }
    f->h = h, f->size = (DWORD)net.EndOfFile.QuadPart;
    return TRUE;
}
static const BYTE *GameImage(DWORD a) { return (const BYTE *)a; }

static void NetSeed(BYTE out[32]);
#ifndef DOA4_TITLE   /* the DashLaunch build has 0xE0000 bytes: what need not be fast is made small */
#pragma optimize("s", on)
#endif
#include "net_core.h"
#include "pack_core.h"
#include "mod_core.h"
#include "update.c"
#pragma optimize("", on)
#include "view_core.h"
#include "nik_core.h"
#if defined DOA4_TITLE || defined DOA4_XENIA || !defined _XBOX
#define NIK_HAS_ROOM   /* (the DashLaunch build has no space left for it) */
#include "nik_room.h"
#endif
#define ART_ALLOC(n) XPhysicalAlloc(n, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE)
#define ART_FREE(p) XPhysicalFree(p)
#define ART_PHYS(p) MmGetPhysicalAddress((void *)(p))
#include "art_core.h"

static void NetSeed(BYTE out[32])
{
    Hash h;
    struct { BYTE r[32]; LARGE_INTEGER t; DWORD k, p; } s;
    XeCryptRandom(s.r, 32);
    QueryPerformanceCounter(&s.t);
    s.k = GetTickCount(), s.p = (DWORD)&h;
    HashInit(&h, FALSE), HashAdd(&h, &s, sizeof s), HashEnd(&h, out);
}

/* plugin thread, before doa4lr.ini is read: files of mods removed in an earlier run go, unless the
 * file names them again */
static void ModsCleanup(void)
{
    DWORD cap, n = 0;
    char *l, *t, *p;
    if (!OsExists(MD_LATER)) return;
    l = MmText(MD_LATER, 0, &cap), t = MmText(g_ini, 0, &cap);
    if (l && t) {
        for (p = strtok(l, "\r\n"); p; p = strtok(NULL, "\r\n")) {
            if (strpbrk(p, "/\\:") || !PackWant(p) || MmNames(t, p, NULL)) continue;
            OsDelete(p);
            n++;
        }
        OsDelete(MD_LATER);
        Log("mods: %u file(s) of removed mods deleted", n);
    }
    MemFree(l), MemFree(t);
}

/* ---- jobs */
enum { JOB_NONE, JOB_LOAD, JOB_TOGGLE, JOB_UP, JOB_HEADS, JOB_WEAR, JOB_CUT, JOB_LIST, JOB_DETAILS, JOB_INSTALL, JOB_REMOVE };
static volatile DWORD s_mdJob, s_mdBusy;   /* asked for, asked for or running */
static char s_mdArg[48], s_mdArg2[48];
static DWORD s_mdMod, s_mdFile;            /* a mod's id, the file's number */
static volatile DWORD s_mdMsgAge;          /* frames the last result still shows */
static BOOL s_mdMsgBad;
static char s_mdMsg[200];

static int s_mdTab, s_mdRow[2], s_mdTop[2], s_mdFileRow, s_mdFocus;
static BOOL s_mdSure;                      /* Y was pressed once */
#define MD_ROWS 10   /* rows of the INSTALLED tab */
#define GB_ROWS 4    /* of GAMEBANANA */

static void ModsAsk(DWORD job)
{
    if (s_mdBusy) return;
    if (job >= JOB_LIST) s_netStop = TRUE;   /* a picture being fetched makes room; the thread clears it before it looks for a job */
    s_mdBusy = job;
    __lwsync();
    s_mdJob = job;
}

static const GbMod *ModById(DWORD id)
{
    DWORD i;
    for (i = 0; i < s_gbN; i++) if (s_gb[i].id == id) return &s_gb[i];
    return NULL;
}

static void ModsRun(DWORD job)
{
    /* (runs on the plugin thread below JOB_LIST, else on the page's "net" thread) */
    BOOL ok = FALSE;
    const GbMod *m = ModById(s_mdMod);
    char name[64];
    _snprintf(name, sizeof name, "%s", m ? m->name : "");
    name[63] = 0;
    if (job >= JOB_LIST) s_netDone = s_netTotal = s_packDone = s_packTotal = 0;
    s_mmErr[0] = s_mmNote[0] = 0;
    s_mmIni = g_ini;
    s_mmBackup = s_iniBackedUp;
    if (job == JOB_LOAD) ok = MmLoad();
    else if (job == JOB_TOGGLE) ok = MmEdit(0, s_mdArg, NULL);
    else if (job == JOB_UP) ok = MmEdit(1, s_mdArg, s_mdArg2);
    else if (job == JOB_HEADS) ok = MmHeads(s_mdArg);
    else if (job == JOB_WEAR) ok = MmWear(s_mdArg);
    else if (job == JOB_CUT) ok = MmCut(s_mdArg);
    else if (job == JOB_LIST) ok = GbList();
    else if (job == JOB_DETAILS) ok = GbDetails(s_mdMod);
    else if (job == JOB_REMOVE) ok = MmRemoveMod(s_mdMod);
    else if (job == JOB_INSTALL && m && s_gfMod == s_mdMod && s_mdFile < s_gfN) {
        MEMORYSTATUS ms;
        DWORD pages;
        GlobalMemoryStatus(&ms);
        /* the unpacking cache: up to 2 MB, and 4 MB stay free */
        pages = ms.dwAvailPhys > 0x400000 ? ((DWORD)ms.dwAvailPhys - 0x400000) >> PF_SHIFT : 0;
        if (pages > (DWORD)(SysAlloc() ? 16 : 64)) pages = SysAlloc() ? 16 : 64;
        if (pages < 4) pages = 4;
        Log("mods: downloading %s (%u bytes), %u KB free, cache %u KB", s_gf[s_mdFile].name, s_gf[s_mdFile].size,
            (DWORD)ms.dwAvailPhys >> 10, pages << (PF_SHIFT - 10));
        ok = MmInstall(m, &s_gf[s_mdFile], pages);
    } else MmFail("the list has changed. Try again");
    s_iniBackedUp = s_mmBackup;
    s_mdMsg[0] = 0;
    if (!ok) _snprintf(s_mdMsg, sizeof s_mdMsg, "%s%s%s", name[0] && job >= JOB_INSTALL ? name : "", name[0] && job >= JOB_INSTALL ? ": " : "", s_mmErr);
    else if (job == JOB_INSTALL) _snprintf(s_mdMsg, sizeof s_mdMsg, "%s: %s. Restart the game to use it", name, s_mmNote);
    else if (job == JOB_WEAR) _snprintf(s_mdMsg, sizeof s_mdMsg, "%s: heads changed. Restart the game to see them", s_mdArg);
    else if (job == JOB_CUT) _snprintf(s_mdMsg, sizeof s_mdMsg, "%s and %s deleted. Restart the game to finish", s_mdArg, s_mmNote);
    else if (job == JOB_REMOVE) _snprintf(s_mdMsg, sizeof s_mdMsg, "%s was removed. Restart the game to finish", name);
    s_mdMsg[sizeof s_mdMsg - 1] = 0;
    s_mdMsgBad = !ok;
    s_mdMsgAge = s_mdMsg[0] ? (ok ? 600 : 420) : 0;
    if (!ok && job < JOB_LIST) NkAsk(NK_CANNOT, 0);
    else if (job == JOB_TOGGLE || job == JOB_WEAR || job == JOB_CUT) NkAsk(NK_THANKS, 0);
    if (!ok || job >= JOB_CUT) Log("mods: job %u %s%s%s", job, ok ? "done" : "failed: ", s_mmErr, s_mmNote);
    __lwsync();
    s_mdBusy = JOB_NONE;
}

#ifndef DOA4_TITLE   /* the DashLaunch build has 0xE0000 bytes: what need not be fast is made small */
#pragma optimize("s", on)
#endif
#include "mods_draw.c"
#include "gallery.c"
#include "news.c"
#pragma optimize("", on)
