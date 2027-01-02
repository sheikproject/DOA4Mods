/* DOA4 Crossplay Step 2 - Xbox 360 xam.xex caller-2 networking, DNS, storage, & logging.
 * Plain C89 for VS2010 Xbox 360 XDK (/TC).
 *
 * Uses the exact xam.xex system-caller-2 + XNET_STARTUP_BYPASS_SECURITY + setsockopt 0x5801
 * path verified on real RGH Xbox 360 hardware in Step 0.
 */
#include "d4ro_360_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

/* ---- Kernel / XAM imports ---- */
typedef struct { USHORT Length; USHORT MaximumLength; PCHAR Buffer; } D4_ANSI_STRING;
typedef struct { LONG Status; ULONG Information; } D4_IOSB;
typedef struct { HANDLE RootDirectory; D4_ANSI_STRING *ObjectName; ULONG Attributes; } D4_OBJATTR;

extern LONG  NtCreateFile(PHANDLE handle, DWORD access, D4_OBJATTR *attrs, D4_IOSB *io, PLARGE_INTEGER allocSize,
                          DWORD fileAttributes, DWORD share, DWORD disposition, DWORD options);
extern LONG  NtReadFile(HANDLE handle, HANDLE event, PVOID apc, PVOID apcContext, D4_IOSB *io,
                        PVOID buffer, DWORD length, PLARGE_INTEGER offset);
extern LONG  NtWriteFile(HANDLE handle, HANDLE event, PVOID apc, PVOID apcContext, D4_IOSB *io,
                         PVOID buffer, DWORD length, PLARGE_INTEGER offset);
extern LONG  NtFlushBuffersFile(HANDLE handle, D4_IOSB *io);
extern LONG  NtClose(HANDLE handle);
extern VOID  XeCryptRandom(PBYTE pb, DWORD cb);
extern LONG  XexGetModuleHandle(PCSTR moduleName, PHANDLE module);
extern LONG  XexGetProcedureAddress(HANDLE module, DWORD ordinal, PVOID *address);

/* ---- Toast notifier (xam.xex ordinal 656) ---- */
typedef VOID (*XNotifyQueueUiFn)(DWORD type, DWORD userIndex, ULONGLONG areas, PWCHAR text, PVOID context);
static XNotifyQueueUiFn s_notify_fn = NULL;

void d4_360_notify(const char *msg)
{
    WCHAR w[128];
    int i;
    if (!msg) return;
    if (!s_notify_fn) {
        HANDLE xam;
        if (XexGetModuleHandle("xam.xex", &xam) == 0) {
            XexGetProcedureAddress(xam, 656, (PVOID *)&s_notify_fn);
        }
    }
    if (!s_notify_fn) return;
    for (i = 0; i < 127 && msg[i]; i++) w[i] = (WCHAR)(unsigned char)msg[i];
    w[i] = 0;
    s_notify_fn(14, 0xFF, 2, w, NULL);
}

/* ---- Raw NT storage helpers (Game dir D:\ -> USB -> HDD) ---- */
static const char *const k_drives[] = {
    "\\??\\D:\\",
    "\\Device\\Mass0\\",
    "\\Device\\Mass1\\",
    "\\Device\\Harddisk0\\Partition1\\",
    "\\??\\game:\\"
};
#define D4_NUM_DRIVES 5

static CRITICAL_SECTION s_log_cs;
static volatile LONG    s_log_cs_ready = 0;
static int   s_write_drive = -1;
static char  s_log_path[96];
static DWORD s_log_pos = 0;
static char  s_log_buf[8192];
static DWORD s_log_buf_len = 0;

static LONG raw_open(const char *path, DWORD access, DWORD disp, HANDLE *out)
{
    D4_ANSI_STRING s;
    D4_OBJATTR oa;
    D4_IOSB io;
    s.Buffer = (PCHAR)path;
    s.Length = (USHORT)strlen(path);
    s.MaximumLength = (USHORT)(s.Length + 1u);
    oa.RootDirectory = NULL;
    oa.ObjectName = &s;
    oa.Attributes = 0x40; /* OBJ_CASE_INSENSITIVE */
    return NtCreateFile(out, access | 0x00100000u, &oa, &io, NULL,
                        FILE_ATTRIBUTE_NORMAL, 7, disp, 0x60);
}

static int read_file_any_drive(const char *name, d4_u8 *buf, DWORD cap, DWORD *got_out)
{
    int i;
    char path[96];
    for (i = 0; i < D4_NUM_DRIVES; i++) {
        HANDLE h;
        D4_IOSB io;
        LARGE_INTEGER pos;
        _snprintf(path, sizeof path, "%s%s", k_drives[i], name);
        path[sizeof path - 1] = '\0';
        if (raw_open(path, GENERIC_READ, 1 /* FILE_OPEN */, &h) < 0) continue;
        pos.QuadPart = 0;
        memset(&io, 0, sizeof io);
        if (NtReadFile(h, NULL, NULL, NULL, &io, buf, cap, &pos) >= 0) {
            NtClose(h);
            if (got_out) *got_out = io.Information;
            return 1;
        }
        NtClose(h);
    }
    return 0;
}

static int write_file_drive(int drive_idx, const char *name, const d4_u8 *data, DWORD len)
{
    char path[96];
    HANDLE h;
    D4_IOSB io;
    LARGE_INTEGER pos;
    if (drive_idx < 0 || drive_idx >= D4_NUM_DRIVES) return 0;
    _snprintf(path, sizeof path, "%s%s", k_drives[drive_idx], name);
    path[sizeof path - 1] = '\0';
    if (raw_open(path, GENERIC_WRITE, 5 /* FILE_OVERWRITE_IF */, &h) < 0) return 0;
    pos.QuadPart = 0;
    if (NtWriteFile(h, NULL, NULL, NULL, &io, (PVOID)data, len, &pos) < 0) {
        NtClose(h);
        return 0;
    }
    NtFlushBuffersFile(h, &io);
    NtClose(h);
    return 1;
}

int d4_360_storage_init(void)
{
    int i;
    int ok = 0;
    if (!s_log_cs_ready) {
        InitializeCriticalSection(&s_log_cs);
        InterlockedExchange(&s_log_cs_ready, 1);
    }
    EnterCriticalSection(&s_log_cs);
    s_write_drive = -1;
    s_log_path[0] = '\0';
    s_log_pos = 0;
    s_log_buf_len = 0;
    for (i = 0; i < D4_NUM_DRIVES; i++) {
        HANDLE h;
        _snprintf(s_log_path, sizeof s_log_path, "%sd4ro_360.log", k_drives[i]);
        s_log_path[sizeof s_log_path - 1] = '\0';
        if (raw_open(s_log_path, GENERIC_WRITE, 5 /* FILE_OVERWRITE_IF */, &h) >= 0) {
            NtClose(h);
            s_write_drive = i;
            ok = 1;
            break;
        }
    }
    if (!ok) {
        s_log_path[0] = '\0';
    }
    LeaveCriticalSection(&s_log_cs);
    return ok;
}

/* Must be called with s_log_cs held (strict leaf lock: never acquires g_d4_cs). */
static void log_flush_locked(void)
{
    HANDLE h;
    D4_IOSB io;
    LARGE_INTEGER pos;
    if (!s_log_path[0] || s_log_buf_len == 0) return;
    if (raw_open(s_log_path, GENERIC_WRITE, 3 /* FILE_OPEN_IF */, &h) >= 0) {
        pos.QuadPart = (LONGLONG)s_log_pos;
        if (NtWriteFile(h, NULL, NULL, NULL, &io, s_log_buf, s_log_buf_len, &pos) >= 0) {
            s_log_pos += s_log_buf_len;
        }
        NtFlushBuffersFile(h, &io);
        NtClose(h);
    }
    s_log_buf_len = 0;
}

void d4_360_log_flush(void)
{
    if (!s_log_cs_ready) return;
    EnterCriticalSection(&s_log_cs);
    log_flush_locked();
    LeaveCriticalSection(&s_log_cs);
}

void d4_360_log(const char *fmt, ...)
{
    char line[384];
    va_list ap;
    int n, pfx;
    if (!s_log_cs_ready) return;
    pfx = _snprintf(line, sizeof line - 4, "[%08u] ", (unsigned)GetTickCount());
    if (pfx < 0) pfx = 0;
    va_start(ap, fmt);
    n = _vsnprintf(line + pfx, sizeof line - (size_t)pfx - 3u, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)(pfx + n) >= sizeof line - 3u) n = (int)(sizeof line - (size_t)pfx - 3u);
    n += pfx;
    line[n++] = '\n';
    line[n] = '\0';

    EnterCriticalSection(&s_log_cs);
    if (s_log_path[0]) {
        if (s_log_buf_len + (DWORD)n > sizeof s_log_buf) {
            log_flush_locked();
        }
        if ((DWORD)n <= sizeof s_log_buf) {
            memcpy(s_log_buf + s_log_buf_len, line, (DWORD)n);
            s_log_buf_len += (DWORD)n;
        }
        log_flush_locked();
    }
    LeaveCriticalSection(&s_log_cs);
}

/* ---- Config (built-in defaults + optional d4ro_360.ini), Profile Gamertag, & Identity ---- */
static int    s_profile_tag_loaded = 0;
static d4_u32 s_last_tag_poll_ms = 0u;

int d4_360_load_config(D4IniConfig *out)
{
    d4_u8 buf[2048];
    DWORD got = 0;

    d4_config_init_defaults(out);
    if (read_file_any_drive("d4ro_360.ini", buf, sizeof buf - 1u, &got) && got > 0u) {
        buf[got] = '\0';
        d4_config_apply_ini(out, (const char *)buf);
        d4_360_log("applied optional d4ro_360.ini overrides");
    } else {
        d4_360_log("no d4ro_360.ini found; using built-in production defaults");
    }
    return out->server_host[0] != '\0' && out->has_server_pub;
}

/* Reads the signed-in user-0 Xbox 360 profile gamertag safely both before and
 * after d4_360_hooks_install() via d4_360_read_live_profile_gamertag().
 */
int d4_360_read_console_gamertag(char *out, size_t cap)
{
    return d4_360_read_live_profile_gamertag(out, cap);
}

/* Queries the live console profile gamertag when no custom .ini gamertag is set
 * and a signed-in profile name has not been loaded yet. Returns 1 if a live
 * profile gamertag was read; sets *changed_out = 1 if it replaced the current tag.
 */
int d4_360_refresh_profile_gamertag(int *changed_out)
{
    char raw_tag[64];
    char clean_tag[D4_MAX_NAME + 1];
    int changed = 0;

    if (changed_out) *changed_out = 0;
    if (g_d4_cfg.has_custom_gamertag || s_profile_tag_loaded) return 0;
    if (!d4_360_read_live_profile_gamertag(raw_tag, sizeof raw_tag)) return 0;

    d4_sanitize_gamertag(raw_tag, clean_tag);
    s_profile_tag_loaded = 1;

    EnterCriticalSection(&g_d4_cs);
    if (strcmp(g_d4_cfg.gamertag, clean_tag) != 0) {
        changed = 1;
    }
    strncpy(g_d4_cfg.gamertag, clean_tag, D4_MAX_NAME);
    g_d4_cfg.gamertag[D4_MAX_NAME] = '\0';
    strncpy(g_d4_proto.cfg.name, clean_tag, D4_MAX_NAME);
    g_d4_proto.cfg.name[D4_MAX_NAME] = '\0';
    LeaveCriticalSection(&g_d4_cs);

    if (changed_out) *changed_out = changed;
    d4_360_log("console profile gamertag: '%s'", clean_tag);
    return 1;
}

int d4_360_rand_bytes(void *ctx, d4_u8 *buf, size_t len)
{
    (void)ctx;
    if (!buf || len == 0u) return 1;
    XeCryptRandom((PBYTE)buf, (DWORD)len);
    return 1;
}

int d4_360_load_or_create_seed(d4_u8 seed_out[32])
{
    DWORD got = 0;
    if (read_file_any_drive("d4ro_identity.bin", seed_out, 32u, &got) && got == 32u) {
        return 1;
    }
    d4_360_rand_bytes(NULL, seed_out, 32u);
    if (s_write_drive >= 0) {
        write_file_drive(s_write_drive, "d4ro_identity.bin", seed_out, 32u);
    }
    return 1;
}

/* ---- xam.xex System-Caller-2 Sockets ---- */
typedef int (*NetVarFn)(DWORD caller, ...);
typedef int (*NetSendFn)(DWORD caller, SOCKET s, const void *buf, int len, int flags);
typedef int (*NetRecvFn)(DWORD caller, SOCKET s, void *buf, int len, int flags);
typedef int (*NetSendToFn)(DWORD caller, SOCKET s, const void *buf, int len, int flags, const void *to, int tolen);
typedef int (*NetRecvFromFn)(DWORD caller, SOCKET s, void *buf, int len, int flags, void *from, int *fromlen);

static NetVarFn      s_xWsaStartup;
static NetVarFn      s_xSocket;
static NetVarFn      s_xClose;
static NetVarFn      s_xIoctl;
static NetVarFn      s_xSetOpt;
static NetVarFn      s_xBind;
static NetVarFn      s_xConnect;
static NetRecvFn     s_xRecv;
static NetRecvFromFn s_xRecvFrom;
static NetSendFn     s_xSend;
static NetSendToFn   s_xSendTo;
static NetVarFn      s_xError;
static NetVarFn      s_xNetStartup;
static NetVarFn      s_xDnsLookup;
static NetVarFn      s_xDnsRelease;
static NetVarFn      s_xTitleXnAddr;

#define D4_CALLER 2u

static SOCKET             s_tcp_sock = INVALID_SOCKET;
static SOCKET             s_udp_sock = INVALID_SOCKET;
static int                s_tcp_connected = 0;
static int                s_tcp_tried_once = 0;
static d4_u32             s_tcp_last_try_ms = 0;
static d4_u32             s_tcp_retry_ms = 3000u;
static int                s_tcp_reconnect_halted = 0;
static int                s_has_shown_refusal = 0;
static d4_u8              s_last_refuse_code = 0u;
static char               s_last_refuse_text[D4_MAX_REFUSE_TEXT + 1];
static d4_u32             s_srv_ip_be = 0; /* Xbox 360 is big-endian == network order */
static struct sockaddr_in s_srv_udp_addr;

static int parse_ipv4_be(const char *s, d4_u32 *out_be)
{
    unsigned a = 0, b = 0, c = 0, d = 0;
    char extra = 0;
    if (sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) == 4 &&
        a < 256u && b < 256u && c < 256u && d < 256u) {
        *out_be = (d4_u32)((a << 24) | (b << 16) | (c << 8) | d);
        return 1;
    }
    return 0;
}

/* Fallback raw UDP A-record query to 1.1.1.1:53 (same proven technique as DOA4Mods mods_page.c) */
static int dns_query_1111(const char *host, d4_u32 *out_be)
{
    SOCKET s;
    BOOL yes = TRUE;
    u_long nb = 1;
    struct sockaddr_in loc, dns, src;
    d4_u8 q[300], r[512];
    size_t pos = 12, i;
    const char *p = host;
    d4_u32 start_t;

    s = (SOCKET)s_xSocket(D4_CALLER, AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    s_xSetOpt(D4_CALLER, s, SOL_SOCKET, 0x5801, &yes, 4);
    s_xIoctl(D4_CALLER, s, FIONBIO, &nb);
    memset(&loc, 0, sizeof loc);
    loc.sin_family = AF_INET;
    s_xBind(D4_CALLER, s, &loc, sizeof loc);

    memset(q, 0, sizeof q);
    q[0] = 0xD4; q[1] = 0x04; /* ID */
    q[2] = 0x01; q[3] = 0x00; /* RD = 1 */
    q[5] = 0x01;              /* QDCOUNT = 1 */
    while (*p && pos + 66 < sizeof q) {
        const char *dot = strchr(p, '.');
        size_t len = dot ? (size_t)(dot - p) : strlen(p);
        if (len == 0 || len > 63) { s_xClose(D4_CALLER, s); return 0; }
        q[pos++] = (d4_u8)len;
        memcpy(q + pos, p, len);
        pos += len;
        if (!dot) break;
        p = dot + 1;
    }
    q[pos++] = 0;
    q[pos++] = 0; q[pos++] = 1; /* QTYPE = A */
    q[pos++] = 0; q[pos++] = 1; /* QCLASS = IN */

    memset(&dns, 0, sizeof dns);
    dns.sin_family = AF_INET;
    dns.sin_port = 53;
    dns.sin_addr.s_addr = 0x01010101u; /* 1.1.1.1 */

    s_xSendTo(D4_CALLER, s, q, (int)pos, 0, &dns, sizeof dns);
    start_t = (d4_u32)GetTickCount();
    while ((d4_u32)((d4_u32)GetTickCount() - start_t) < 2500u) {
        int flen = (int)sizeof src;
        int n = s_xRecvFrom(D4_CALLER, s, r, (int)sizeof r, 0, &src, &flen);
        if (n >= 16 && r[0] == 0xD4 && r[1] == 0x04) {
            size_t ancount = (size_t)d4_get_be16(r + 6);
            size_t off = pos;
            for (i = 0; i < ancount && off + 12 <= (size_t)n; i++) {
                d4_u16 typ, rdlen;
                if ((r[off] & 0xC0u) == 0xC0u) off += 2;
                else { while (off < (size_t)n && r[off] != 0) off += (size_t)r[off] + 1u; off++; }
                if (off + 10 > (size_t)n) break;
                typ = d4_get_be16(r + off);
                rdlen = d4_get_be16(r + off + 8);
                off += 10;
                if (typ == 1u && rdlen == 4u && off + 4 <= (size_t)n) {
                    *out_be = d4_get_be32(r + off);
                    s_xClose(D4_CALLER, s);
                    return 1;
                }
                off += rdlen;
            }
        }
        Sleep(20);
    }
    s_xClose(D4_CALLER, s);
    return 0;
}

static int resolve_server_ip(const char *host, d4_u32 *out_be)
{
    if (parse_ipv4_be(host, out_be)) return 1;
    if (s_xDnsLookup && s_xDnsRelease) {
        XNDNS *dns = NULL;
        HANDLE ev = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (s_xDnsLookup(D4_CALLER, host, ev, &dns) == 0 && dns != NULL) {
            d4_u32 t0 = (d4_u32)GetTickCount();
            while (dns->iStatus == WSAEINPROGRESS && (d4_u32)((d4_u32)GetTickCount() - t0) < 3000u) {
                Sleep(20);
            }
            if (dns->iStatus == 0 && dns->cina > 0) {
                *out_be = (d4_u32)dns->aina[0].s_addr;
                s_xDnsRelease(D4_CALLER, dns);
                if (ev) CloseHandle(ev);
                return 1;
            }
            s_xDnsRelease(D4_CALLER, dns);
        }
        if (ev) CloseHandle(ev);
    }
    return dns_query_1111(host, out_be);
}

int d4_360_net_init(void)
{
    HANDLE xam;
    XNetStartupParams xnp;
    WSADATA wsa;
    XNADDR xn;
    BOOL yes = TRUE;
    u_long nb = 1;
    struct sockaddr_in loc;

    if (XexGetModuleHandle("xam.xex", &xam) != 0) {
        d4_360_log("net_init: xam.xex handle failed");
        return 0;
    }
    if (XexGetProcedureAddress(xam,  1, (PVOID *)&s_xWsaStartup) != 0 ||
        XexGetProcedureAddress(xam,  3, (PVOID *)&s_xSocket) != 0 ||
        XexGetProcedureAddress(xam,  4, (PVOID *)&s_xClose) != 0 ||
        XexGetProcedureAddress(xam,  6, (PVOID *)&s_xIoctl) != 0 ||
        XexGetProcedureAddress(xam,  7, (PVOID *)&s_xSetOpt) != 0 ||
        XexGetProcedureAddress(xam, 11, (PVOID *)&s_xBind) != 0 ||
        XexGetProcedureAddress(xam, 12, (PVOID *)&s_xConnect) != 0 ||
        XexGetProcedureAddress(xam, 18, (PVOID *)&s_xRecv) != 0 ||
        XexGetProcedureAddress(xam, 20, (PVOID *)&s_xRecvFrom) != 0 ||
        XexGetProcedureAddress(xam, 22, (PVOID *)&s_xSend) != 0 ||
        XexGetProcedureAddress(xam, 24, (PVOID *)&s_xSendTo) != 0 ||
        XexGetProcedureAddress(xam, 27, (PVOID *)&s_xError) != 0 ||
        XexGetProcedureAddress(xam, 51, (PVOID *)&s_xNetStartup) != 0 ||
        XexGetProcedureAddress(xam, 73, (PVOID *)&s_xTitleXnAddr) != 0) {
        d4_360_log("net_init: missing xam socket ordinal");
        return 0;
    }
    XexGetProcedureAddress(xam, 67, (PVOID *)&s_xDnsLookup);
    XexGetProcedureAddress(xam, 68, (PVOID *)&s_xDnsRelease);

    memset(&xnp, 0, sizeof xnp);
    xnp.cfgSizeOfStruct = sizeof xnp;
    xnp.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
    s_xNetStartup(D4_CALLER, &xnp);
    s_xWsaStartup(D4_CALLER, 0x0202, &wsa);
    memset(&xn, 0, sizeof xn);
    s_xTitleXnAddr(D4_CALLER, &xn);

    s_srv_ip_be = 0u;
    if (resolve_server_ip(g_d4_cfg.server_host, &s_srv_ip_be)) {
        d4_360_log("net_init: resolved server %u.%u.%u.%u:%u",
                   (s_srv_ip_be >> 24) & 0xFFu, (s_srv_ip_be >> 16) & 0xFFu,
                   (s_srv_ip_be >> 8) & 0xFFu, s_srv_ip_be & 0xFFu,
                   (unsigned)g_d4_cfg.server_port);
    } else {
        s_srv_ip_be = 0u;
        d4_360_log("net_init: initial DNS resolve failed for '%s'; will retry in network loop",
                   g_d4_cfg.server_host);
    }

    s_udp_sock = (SOCKET)s_xSocket(D4_CALLER, AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_udp_sock == INVALID_SOCKET) {
        d4_360_log("net_init: UDP socket failed err=%d", s_xError(D4_CALLER));
        return 0;
    }
    s_xSetOpt(D4_CALLER, s_udp_sock, SOL_SOCKET, 0x5801, &yes, 4);
    s_xIoctl(D4_CALLER, s_udp_sock, FIONBIO, &nb);
    memset(&loc, 0, sizeof loc);
    loc.sin_family = AF_INET;
    s_xBind(D4_CALLER, s_udp_sock, &loc, sizeof loc);

    memset(&s_srv_udp_addr, 0, sizeof s_srv_udp_addr);
    s_srv_udp_addr.sin_family = AF_INET;
    s_srv_udp_addr.sin_addr.s_addr = s_srv_ip_be;
    s_srv_udp_addr.sin_port = g_d4_cfg.server_port;
    return 1;
}

void d4_360_net_shutdown(void)
{
    if (s_tcp_sock != INVALID_SOCKET) { s_xClose(D4_CALLER, s_tcp_sock); s_tcp_sock = INVALID_SOCKET; }
    if (s_udp_sock != INVALID_SOCKET) { s_xClose(D4_CALLER, s_udp_sock); s_udp_sock = INVALID_SOCKET; }
    s_tcp_connected = 0;
    s_srv_ip_be = 0u;
    s_srv_udp_addr.sin_addr.s_addr = 0u;
}

int d4_360_tcp_send_cb(void *ctx, const d4_u8 *buf, size_t len)
{
    int r;
    (void)ctx;
    if (s_tcp_sock == INVALID_SOCKET || !s_tcp_connected) return 0;
    r = s_xSend(D4_CALLER, s_tcp_sock, buf, (int)len, 0);
    if (r < 0) {
        int e = s_xError(D4_CALLER);
        if (e == WSAEWOULDBLOCK) return 0;
        return -1;
    }
    return r;
}

int d4_360_udp_send_cb(void *ctx, const d4_u8 *buf, size_t len)
{
    (void)ctx;
    if (s_udp_sock == INVALID_SOCKET || s_srv_ip_be == 0u) return 0;
    s_srv_udp_addr.sin_addr.s_addr = s_srv_ip_be;
    if (g_d4_proto.udp_port != 0u) {
        s_srv_udp_addr.sin_port = g_d4_proto.udp_port;
    }
    return s_xSendTo(D4_CALLER, s_udp_sock, buf, (int)len, 0, &s_srv_udp_addr, sizeof s_srv_udp_addr);
}

d4_u32 d4_360_now_ms_cb(void *ctx)
{
    (void)ctx;
    return (d4_u32)GetTickCount();
}

static void close_tcp_and_notify(const char *why)
{
    if (s_tcp_sock != INVALID_SOCKET) {
        s_xClose(D4_CALLER, s_tcp_sock);
        s_tcp_sock = INVALID_SOCKET;
    }
    s_tcp_connected = 0;
    s_srv_ip_be = 0u;
    s_srv_udp_addr.sin_addr.s_addr = 0u;
    InterlockedExchange(&g_d4_online_ready, 0);
    d4_proto_on_tcp_disconnected(&g_d4_proto, why);
    d4_360_log("tcp closed: %s", why);
}

void d4_360_net_step(void)
{
    d4_u32 now = (d4_u32)GetTickCount();
    d4_u8 buf[2048];
    int n;

    /* 0. If user signed in manually post-boot while connected outside a room, update Gamertag and re-signin */
    if (s_tcp_sock != INVALID_SOCKET && s_tcp_connected &&
        !g_d4_cfg.has_custom_gamertag && !s_profile_tag_loaded &&
        (s_last_tag_poll_ms == 0u || (d4_u32)(now - s_last_tag_poll_ms) >= 1000u)) {
        int tag_changed = 0;
        s_last_tag_poll_ms = now;
        if (d4_360_refresh_profile_gamertag(&tag_changed) && tag_changed) {
            int can_bounce = 0;
            EnterCriticalSection(&g_d4_cs);
            if (g_d4_proto.tcp_state == D4_TCP_READY &&
                !g_d4_proto.has_room &&
                !g_d4_proto.req_create.pending &&
                !g_d4_proto.req_join.pending &&
                !g_d4_proto.req_search.pending) {
                can_bounce = 1;
                close_tcp_and_notify("profile_gamertag_updated");
            }
            LeaveCriticalSection(&g_d4_cs);
            if (can_bounce) {
                s_tcp_tried_once = 0;
                s_tcp_last_try_ms = 0u;
                s_tcp_retry_ms = d4_reconnect_backoff_ms(0u);
            }
        }
    }

    /* 1. Maintain TCP connection (with DNS retry/re-resolve and refusal backoff/halt) */
    if (s_tcp_sock == INVALID_SOCKET && !s_tcp_reconnect_halted) {
        if (!s_tcp_tried_once || (d4_u32)(now - s_tcp_last_try_ms) >= s_tcp_retry_ms) {
            s_tcp_tried_once = 1;
            s_tcp_last_try_ms = now;
            if (s_srv_ip_be == 0u) {
                if (resolve_server_ip(g_d4_cfg.server_host, &s_srv_ip_be)) {
                    s_srv_udp_addr.sin_addr.s_addr = s_srv_ip_be;
                    d4_360_log("net_step: resolved server %u.%u.%u.%u:%u",
                               (s_srv_ip_be >> 24) & 0xFFu, (s_srv_ip_be >> 16) & 0xFFu,
                               (s_srv_ip_be >> 8) & 0xFFu, s_srv_ip_be & 0xFFu,
                               (unsigned)g_d4_cfg.server_port);
                } else {
                    s_srv_ip_be = 0u;
                    s_srv_udp_addr.sin_addr.s_addr = 0u;
                    s_tcp_last_try_ms = (d4_u32)GetTickCount();
                    d4_360_log("net_step: DNS resolve failed for '%s', retrying in %u ms",
                               g_d4_cfg.server_host, (unsigned)s_tcp_retry_ms);
                }
            }
            if (s_srv_ip_be != 0u) {
                SOCKET s;
                BOOL yes = TRUE;
                u_long nb = 1;
                struct sockaddr_in dst;
                d4_360_refresh_profile_gamertag(NULL);
                s = (SOCKET)s_xSocket(D4_CALLER, AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (s != INVALID_SOCKET) {
                    s_xSetOpt(D4_CALLER, s, SOL_SOCKET, 0x5801, &yes, 4);
                    memset(&dst, 0, sizeof dst);
                    dst.sin_family = AF_INET;
                    dst.sin_addr.s_addr = s_srv_ip_be;
                    dst.sin_port = g_d4_cfg.server_port;
                    if (s_xConnect(D4_CALLER, s, &dst, sizeof dst) == 0) {
                        s_xIoctl(D4_CALLER, s, FIONBIO, &nb);
                        s_tcp_sock = s;
                        s_tcp_connected = 1;
                        EnterCriticalSection(&g_d4_cs);
                        d4_proto_on_tcp_connected(&g_d4_proto);
                        LeaveCriticalSection(&g_d4_cs);
                        d4_360_log("tcp connected, HELLO queued");
                    } else {
                        d4_360_log("tcp connect failed err=%d", s_xError(D4_CALLER));
                        s_xClose(D4_CALLER, s);
                        s_srv_ip_be = 0u;
                        s_srv_udp_addr.sin_addr.s_addr = 0u;
                        s_tcp_last_try_ms = (d4_u32)GetTickCount();
                    }
                }
            }
        }
    }

    /* 2. Pump TCP receive */
    if (s_tcp_sock != INVALID_SOCKET && s_tcp_connected) {
        for (;;) {
            n = s_xRecv(D4_CALLER, s_tcp_sock, buf, (int)sizeof buf, 0);
            if (n > 0) {
                int ok;
                D4TcpState prev_st, cur_st;
                d4_u8 ref_code = 0u;
                char ref_text[D4_MAX_REFUSE_TEXT + 1];
                d4_u32 self_num = 0u;

                ref_text[0] = '\0';
                EnterCriticalSection(&g_d4_cs);
                prev_st = g_d4_proto.tcp_state;
                ok = d4_proto_on_tcp_bytes(&g_d4_proto, buf, (size_t)n);
                cur_st = g_d4_proto.tcp_state;
                self_num = g_d4_proto.self_number;
                if (cur_st == D4_TCP_REFUSED) {
                    ref_code = g_d4_proto.refuse_code;
                    strncpy(ref_text, g_d4_proto.refuse_text, D4_MAX_REFUSE_TEXT);
                    ref_text[D4_MAX_REFUSE_TEXT] = '\0';
                }
                if (!ok) {
                    close_tcp_and_notify(cur_st == D4_TCP_REFUSED ? "refused" : "proto_error");
                }
                LeaveCriticalSection(&g_d4_cs);

                if (ok && prev_st != D4_TCP_READY && cur_st == D4_TCP_READY) {
                    char msg[96];
                    s_tcp_retry_ms = d4_reconnect_backoff_ms(0u);
                    s_tcp_reconnect_halted = 0;
                    s_has_shown_refusal = 0;
                    s_last_refuse_code = 0u;
                    s_last_refuse_text[0] = '\0';
                    InterlockedExchange(&g_d4_online_ready, 1);
                    _snprintf(msg, sizeof msg, "DOA4 Online ready! Player #%u (%s)",
                              (unsigned)self_num, g_d4_cfg.gamertag);
                    msg[sizeof msg - 1] = '\0';
                    d4_360_log("%s", msg);
                    d4_360_notify(msg);
                } else if (cur_st == D4_TCP_REFUSED) {
                    d4_u32 backoff = d4_reconnect_backoff_ms(ref_code);
                    s_tcp_last_try_ms = now;
                    s_tcp_retry_ms = backoff;
                    if (backoff == 0u) s_tcp_reconnect_halted = 1;
                    d4_360_log("server refused: code=%u text='%s' backoff_ms=%u",
                               (unsigned)ref_code, ref_text, (unsigned)backoff);
                    if (!s_has_shown_refusal || ref_code != s_last_refuse_code ||
                        strcmp(ref_text, s_last_refuse_text) != 0) {
                        char msg[128];
                        const char *display = ref_text[0] != '\0' ? ref_text : "Server refused connection";
                        s_has_shown_refusal = 1;
                        s_last_refuse_code = ref_code;
                        strncpy(s_last_refuse_text, ref_text, D4_MAX_REFUSE_TEXT);
                        s_last_refuse_text[D4_MAX_REFUSE_TEXT] = '\0';
                        _snprintf(msg, sizeof msg, "DOA4 Online: %s", display);
                        msg[sizeof msg - 1] = '\0';
                        d4_360_notify(msg);
                    }
                    break;
                } else if (!ok) {
                    s_tcp_last_try_ms = now;
                    s_tcp_retry_ms = d4_reconnect_backoff_ms(0u);
                    break;
                }
            } else if (n == 0) {
                EnterCriticalSection(&g_d4_cs);
                close_tcp_and_notify("peer_closed");
                LeaveCriticalSection(&g_d4_cs);
                s_tcp_last_try_ms = now;
                s_tcp_retry_ms = d4_reconnect_backoff_ms(0u);
                break;
            } else {
                int e = s_xError(D4_CALLER);
                if (e != WSAEWOULDBLOCK) {
                    EnterCriticalSection(&g_d4_cs);
                    close_tcp_and_notify("recv_error");
                    LeaveCriticalSection(&g_d4_cs);
                    s_tcp_last_try_ms = now;
                    s_tcp_retry_ms = d4_reconnect_backoff_ms(0u);
                }
                break;
            }
        }
    }

    /* 3. Pump UDP receive */
    if (s_udp_sock != INVALID_SOCKET) {
        for (;;) {
            struct sockaddr_in src;
            int slen = (int)sizeof src;
            n = s_xRecvFrom(D4_CALLER, s_udp_sock, buf, (int)sizeof buf, 0, &src, &slen);
            if (n > 0) {
                if (s_srv_ip_be != 0u && src.sin_addr.s_addr == s_srv_ip_be) {
                    EnterCriticalSection(&g_d4_cs);
                    d4_proto_on_udp_datagram(&g_d4_proto, buf, (size_t)n);
                    LeaveCriticalSection(&g_d4_cs);
                }
            } else {
                break;
            }
        }
    }

    /* 4. Protocol timers (TCP flush, UDP hello/ping/probes, room heartbeat) */
    EnterCriticalSection(&g_d4_cs);
    d4_proto_tick(&g_d4_proto);
    LeaveCriticalSection(&g_d4_cs);
}
