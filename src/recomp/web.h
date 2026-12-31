/* Pages of the internet for the plugin, asked for through Windows (https only). The plugin gets the three functions
 * from XexGetProcedureAddress with the numbers WEB_ORD.., at addresses behind its image (mods_page.c, DOA4_RECOMP):
 *   int open(const char *host, const char *path, char *head, DWORD size, const void *body, DWORD bytes)
 *   DWORD read(void *to, DWORD n)      0 the end, 0xFFFFFFFF the connection was lost
 *   void close(void)
 * and two for .jpg pictures, which take the interpreter 8 seconds: to make one (photo.c) and to read one (jpg_core.h):
 *   DWORD photo(const void *memory, DWORD fetch0, DWORD fetch1, DWORD fetch2, BYTE *out, DWORD cap, int quality)
 *   BOOL fit(...)                       like JpgFit */
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#define WEB_ORD 0xD4010000u
#define WEB_AT (s_base + s_size + 0x100)
static HINTERNET s_wSes, s_wCon, s_wReq;
static HostFn s_procReal;

static void WebEnd(void)
{
    if (s_wReq) WinHttpCloseHandle(s_wReq);
    if (s_wCon) WinHttpCloseHandle(s_wCon);
    if (s_wSes) WinHttpCloseHandle(s_wSes);
    s_wReq = s_wCon = s_wSes = NULL;
}
static void WebClose(Ctx *c, u8 *base) { (void)base, WebEnd(), c->r3 = 0; }

static void WebOpen(Ctx *c, u8 *base)
{
    wchar_t host[128], path[1024], wide[4096];
    u32 head = ArgAt(c, 2), size = ArgAt(c, 3), body = ArgAt(c, 4), bytes = body ? ArgAt(c, 5) : 0;
    DWORD n = sizeof wide, i, no = WINHTTP_DISABLE_REDIRECTS;
    WebEnd();
    if (!MultiByteToWideChar(CP_UTF8, 0, (char *)base + ArgAt(c, 0), -1, host, 128) || !MultiByteToWideChar(CP_UTF8, 0, (char *)base + ArgAt(c, 1), -1, path, 1024)) goto fail;
    s_wSes = WinHttpOpen(L"Mozilla/5.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!s_wSes) goto fail;
    WinHttpSetTimeouts(s_wSes, 15000, 15000, 30000, 30000);
    s_wCon = WinHttpConnect(s_wSes, host, 443, 0);
    if (s_wCon) s_wReq = WinHttpOpenRequest(s_wCon, body ? L"POST" : L"GET", path, NULL, NULL, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_ESCAPE_DISABLE_QUERY);
    if (!s_wReq || !WinHttpSetOption(s_wReq, WINHTTP_OPTION_DISABLE_FEATURE, &no, 4)) goto fail;
    if (!WinHttpSendRequest(s_wReq, L"Accept-Encoding: identity\r\n", (DWORD)-1, body ? base + body : NULL, bytes, bytes, 0) || !WinHttpReceiveResponse(s_wReq, NULL)) goto fail;
    if (!WinHttpQueryHeaders(s_wReq, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, wide, &n, NULL)) goto fail;
    n /= 2;
    if (n >= size) n = size - 1;
    for (i = 0; i < n; i++) base[head + i] = wide[i] < 128 ? (u8)wide[i] : '?';
    base[head + n] = 0;
    c->r3 = 1;
    return;
fail:
    Log("internet: error %u", GetLastError());
    WebEnd();
    c->r3 = 0;
}

static void WebRead(Ctx *c, u8 *base)
{
    DWORD got = 0;
    if (!s_wReq || !WinHttpReadData(s_wReq, base + ArgAt(c, 0), ArgAt(c, 1), &got)) got = 0xFFFFFFFFu;
    c->r3 = got;
}

#define CoreAlloc(n) malloc(n)
#define CoreFree(p) free(p)
#if __has_include("../doa4mods/photo_core.h")
#include "../doa4mods/jpg_core.h"
#include "../doa4mods/jpg_save.h"
#define PH_READ(at) _byteswap_ulong(s_phFrom[at])
static const DWORD *s_phFrom;
#include "../doa4mods/photo_core.h"
#else                   /* the public source's folders */
#include "../jpg_core.h"
#include "../jpg_save.h"
#define PH_READ(at) _byteswap_ulong(s_phFrom[at])
static const DWORD *s_phFrom;
#include "../photo_core.h"
#endif
static void Photo(Ctx *c, u8 *base)
{
    static JpgWork work;
    static DWORD lines[8192 * 8];
    s_phFrom = (const DWORD *)(base + ArgAt(c, 0));
    PhSet(ArgAt(c, 1), ArgAt(c, 2), ArgAt(c, 3));
    c->r3 = JpgMake(base + ArgAt(c, 4), ArgAt(c, 5), s_pic.w, s_pic.h, (int)ArgAt(c, 6), PhLine, &work, lines);
}

static void Fit(Ctx *c, u8 *base)
{
    u32 to = ArgAt(c, 2), pitch = ArgAt(c, 3), bw = ArgAt(c, 4), bh = ArgAt(c, 5), x, y;
    DWORD w = 0, h = 0, *t = (DWORD *)malloc((size_t)bw * bh * 4);
    u32 from = ArgAt(c, 0);     /* (the result goes to the same place) */
    c->r3 = 0;
    if (!t) return;
    for (y = 0; y < bh; y++) for (x = 0; x < bw; x++) t[y * bw + x] = rd32(to + (y * pitch + x) * 4);
    if (JpgFit(base + from, ArgAt(c, 1), t, bw, bw, bh, &w, &h)) {
        for (y = 0; y < bh; y++) for (x = 0; x < bw; x++) wr32(to + (y * pitch + x) * 4, t[y * bw + x]);
        wr32(ArgAt(c, 6), w), wr32(ArgAt(c, 7), h), c->r3 = 1;
    }
    free(t);
}

static HostFn WebAt(u32 at) { u32 k = at - WEB_AT; return k == 0 ? WebOpen : k == 16 ? WebRead : k == 32 ? WebClose : k == 48 ? Photo : k == 64 ? Fit : NULL; }

static void MyProc(Ctx *c, u8 *base)
{
    u32 k = ArgAt(c, 1) - WEB_ORD;
    if (k > 4) { s_procReal(c, base); return; }
    wr32(ArgAt(c, 2), WEB_AT + k * 16), c->r3 = 0;
}
static HostFn WebHook(const char *name, HostFn fn) { return fn && !strcmp(name, "XexGetProcedureAddress") ? s_procReal = fn, MyProc : fn; }
