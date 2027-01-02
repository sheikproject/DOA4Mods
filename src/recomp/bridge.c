/* doa4mods in the PC Recomp of DOA4 (github.com/Dwreckgg/doa4-online).
 * The Recomp is the game's code compiled for the PC; its functions keep the console's registers in one structure (Ctx) and
 * the console's memory in one block. This DLL (winmm.dll next to dead_or_alive_4.exe, it hands the functions the Recomp
 * asks of the real one on) puts the plugin's own console program into that memory and runs it with the interpreter of
 * src/ppc. Where the plugin changes the game's code, the compiled function gets a jump to the interpreter, which runs the
 * changed console code; calls to unchanged functions go to the compiled ones. A function that only has a hook at its start
 * still ends in the compiled one, so what the Recomp added to it stays.
 *   doa4mods\doa4mods.bin   the plugin (tools/make_recomp.py)
 *   doa4mods\folder.txt     the folder that has DOA4Mods in it (missing: doa4mods itself)
 *   doa4mods\bridge.log     what went wrong */
#include <windows.h>
#include <stdarg.h>
#include "ppc/ppc_ops.h"
#include "x64len.h"

#define CODE_LO 0x822F0000u
#define CODE_HI 0x82B70000u
#define GAME_ENTRY 0x827929B0u          /* where the game's first thread starts */
#define TABLE_AT 0x8E000000u            /* the Recomp's table of the plugin's functions */
#define RET_MAGIC 0xD0A40BACu

typedef union { __m128i m; u32 u[4]; } HVec;
typedef struct __declspec(align(64)) {      /* PPCContext, include/rex/ppc/context.h */
    u64 r3, r0, r1, r2, r4_31[28];
    u64 lr, ctr;
    u8 xer[3];
    u64 reserved;
    u32 msr;
    u8 cr[8][4];
    u32 fpscr;
    u32 vscr, last;
    void *thread, *frame;
    double f[32];
    HVec v[128];
} Ctx;
typedef void (*HostFn)(Ctx *ctx, u8 *base);
typedef struct { PpcCpu c; Ctx *h; u32 ra; u64 rv; } Cpu;
typedef struct { u64 guest; HostFn host; } Pair;

u8 *g_ppc_base;
static const Pair *s_fn;                /* the Recomp's functions in the order of their addresses */
static u32 s_fnN;
static u8 *s_flags;                     /* 1 its start is changed, 2 the rest, 4 always the console's code */
static HostFn *s_orig;                  /* the compiled one when its start has the jump */
static u8 *s_jumped, *s_pristine;
static u8 *s_near, *s_nearAt, *s_nearEnd;
static u32 s_base, s_size, s_entry, s_text, s_textEnd, s_thunkN;
static struct { u32 at; HostFn fn; char name[48]; } s_thunk[128];
static wchar_t s_dir[MAX_PATH], s_mods[MAX_PATH];
static void *s_disp;
static HostFn (*pGetFunction)(void *, u32);
static int (*pSetFunction)(void *, u32, HostFn);

static void Log(const char *f, ...)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static FILE *o;
    static LONG lines;
    va_list a;
    wchar_t p[MAX_PATH];
    if (InterlockedIncrement(&lines) > 4000) return;
    AcquireSRWLockExclusive(&lock);
    if (!o) swprintf(p, MAX_PATH, L"%s\\bridge.log", s_dir), o = _wfopen(p, L"w");
    if (o) {
        va_start(a, f);
        fprintf(o, "%8u %5u  ", GetTickCount(), GetCurrentThreadId());
        vfprintf(o, f, a);
        va_end(a);
        fputc('\n', o), fflush(o);
    }
    ReleaseSRWLockExclusive(&lock);
}

#ifdef TRACE        /* the last jumps of the interpreter, shown when something goes wrong */
static __declspec(thread) struct { u32 from, to, sp; } s_way[256];
static __declspec(thread) u32 s_wayN;
static void Way(const char *why)
{
    u32 i;
    Log("%s; the last jumps:", why);
    for (i = s_wayN > 60 ? s_wayN - 60 : 0; i < s_wayN; i++) Log("   %08X -> %08X  r1 %08X", s_way[i & 255].from, s_way[i & 255].to, s_way[i & 255].sp);
}
static LONG CALLBACK Fault(EXCEPTION_POINTERS *e)
{
    static LONG once;
    u8 *a = (u8 *)e->ExceptionRecord->ExceptionAddress;
    u64 to = (u64)e->ExceptionRecord->ExceptionInformation[1] - (u64)(ULONG_PTR)g_ppc_base;
    if (e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && s_wayN && (to < 0x10000 || to - 0x82000000u < 0x1400000 || to > 0xFFFFFFFFu) && InterlockedIncrement(&once) < 4) {
        u32 i, best = 0;
        for (i = 0; i < s_fnN; i++) if ((u8 *)s_fn[i].host <= a && (u8 *)s_fn[i].host > (u8 *)s_fn[best].host) best = i;
        Log("fault at %p (function %08X + %X), address %llX", a, (u32)s_fn[best].guest, (u32)(a - (u8 *)s_fn[best].host), (u64)(e->ExceptionRecord->ExceptionInformation[1] - (ULONG_PTR)g_ppc_base));
        Way("fault");
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void Ppc_Fill(u32 a, u8 v, u32 n) { if (a >= 0x10000) memset(g_ppc_base + a, v, n); }

/* ---- registers from and to the Recomp */
static void Load(Cpu *b)
{
    const Ctx *h = b->h;
    PpcCpu *c = &b->c;
    u32 i;
    c->r[0] = h->r0, c->r[1] = h->r1, c->r[2] = h->r2, c->r[3] = h->r3;
    memcpy(c->r + 4, h->r4_31, sizeof h->r4_31);
    memcpy(c->f, h->f, sizeof h->f);
    for (i = 0; i < 128; i++) c->v[i].m = _mm_castsi128_ps(_mm_shuffle_epi32(h->v[i].m, 0x1B));
}
static void Store(Cpu *b)
{
    Ctx *h = b->h;
    const PpcCpu *c = &b->c;
    u32 i;
    h->r0 = c->r[0], h->r1 = c->r[1], h->r2 = c->r[2], h->r3 = c->r[3];
    memcpy(h->r4_31, c->r + 4, sizeof h->r4_31);
    memcpy(h->f, c->f, sizeof h->f);
    for (i = 0; i < 128; i++) h->v[i].m = _mm_shuffle_epi32(_mm_castps_si128(c->v[i].m), 0x1B);
}
#ifdef TRACE        /* the time the interpreter itself needs, for the game's main thread */
static __declspec(thread) LONGLONG s_t0;
static __declspec(thread) u32 s_cur;
static __declspec(thread) struct { u32 pc, n; LONGLONG t; } s_time[256];
static LONGLONG Now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
#define T_IN() (s_t0 = Now())
static void TimeOut(void)
{
    u32 i = s_cur >> 2 & 255, k;
    for (k = 0; k < 256 && s_time[i].pc && s_time[i].pc != s_cur; k++) i = (i + 1) & 255;
    s_time[i].pc = s_cur, s_time[i].t += Now() - s_t0, s_time[i].n++;
}
#define T_OUT() TimeOut()
static void Times(u32 frames)
{
    LARGE_INTEGER f;
    LONGLONG all = 0;
    u32 i, k, best;
    QueryPerformanceFrequency(&f);
    for (i = 0; i < 256; i++) all += s_time[i].t;
    Log("the interpreter needs %.2f ms a picture", all * 1000.0 / f.QuadPart / frames);
    for (k = 0; k < 6; k++) {
        for (i = best = 0; i < 256; i++) if (s_time[i].t > s_time[best].t) best = i;
        Log("   %08X: %.2f ms, %u times", s_time[best].pc, s_time[best].t * 1000.0 / f.QuadPart / frames, s_time[best].n / frames), s_time[best].t = 0;
    }
    memset(s_time, 0, sizeof s_time);
}
#else
#define T_IN() ((void)0)
#define T_OUT() ((void)0)
#endif
static void CallHost(Cpu *b, HostFn fn)
{
    u32 lr = b->c.lr;
    Store(b);
    b->h->lr = lr;
    T_OUT();
    fn(b->h, g_ppc_base);
    T_IN();
    Load(b);
    b->c.pc = b->c.lr = lr;
}

/* ---- the game's functions */
static int Find(u32 a)                  /* the function that holds the address, -1 none */
{
    int lo = 0, hi = (int)s_fnN - 1;
    if (a < CODE_LO || a >= CODE_HI) return -1;
    while (lo < hi) {
        int m = (lo + hi + 1) / 2;
        if (s_fn[m].guest <= a) lo = m;
        else hi = m - 1;
    }
    return s_fn[lo].guest <= a ? lo : -1;
}
static u32 End(int f) { return f + 1 < (int)s_fnN ? (u32)s_fn[f + 1].guest : CODE_HI; }

static void Enter(Ctx *ctx, u8 *base, u32 pc);
static u8 *NearCode(u32 n)
{
    u8 *p = s_nearAt;
    if (p + n > s_nearEnd) return NULL;
    s_nearAt += (n + 15) & ~15u;
    return p;
}
static void Abs(u8 *p, const void *to) { p[0] = 0xFF, p[1] = 0x25, memset(p + 2, 0, 4), memcpy(p + 6, &to, 8); }

/* the compiled function gets a jump to the interpreter; s_orig runs it without the jump */
static void Jump(int f)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    u8 *p = (u8 *)s_fn[f].host, *stub, *back;
    u32 n = 0, k, guest = (u32)s_fn[f].guest;
    s32 rel;
    DWORD old;
    LONG64 word;
    AcquireSRWLockExclusive(&lock);
    if (!s_jumped[f]) {
        stub = NearCode(20), back = NearCode(48);
        if (!stub || !back) Log("no room for %08X", guest);
        else {
            stub[0] = 0x41, stub[1] = 0xB8, memcpy(stub + 2, &guest, 4), Abs(stub + 6, (const void *)Enter);
            while (n < 5 && (k = X64Len(p + n)) != 0) n += k;
            if (n >= 5) memcpy(back, p, n), Abs(back + n, p + n), s_orig[f] = (HostFn)back;
            else Log("%08X: its start cannot be moved, the console's code runs", guest);
            rel = (s32)(stub - (p + 5));
            memcpy(&word, p, 8);
            ((u8 *)&word)[0] = 0xE9, memcpy((u8 *)&word + 1, &rel, 4);
            VirtualProtect(p, 8, PAGE_EXECUTE_READWRITE, &old);
            InterlockedExchange64((volatile LONG64 *)p, word);
            VirtualProtect(p, 8, old, &old);
            FlushInstructionCache(GetCurrentProcess(), p, 8);
            MemoryBarrier();
            s_jumped[f] = 1;
        }
    }
    ReleaseSRWLockExclusive(&lock);
}

/* the plugin has written code at a */
typedef struct { Op fn; u32 w; } Entry;
static Entry *s_cache[0x10000];
static void Changed(u32 a)
{
    u32 line = a & ~127u, i;
    Entry *page = s_cache[line >> 16];
    int f;
    if (page) for (i = 0; i < 32; i++) page[((line & 0xFFFF) >> 2) + i].fn = NULL;
    for (f = Find(line); f < (int)s_fnN && (f < 0 ? line + 128 > CODE_LO : (u32)s_fn[f].guest < line + 128); f++) {
        u32 at, end;
        u8 is;
        if (f < 0) { if (line >= CODE_HI) return; continue; }
        at = (u32)s_fn[f].guest, end = End(f);
        is = memcmp(g_ppc_base + at, s_pristine + at - CODE_LO, end - at < 16 ? end - at : 16) != 0;
        if (end - at > 16 && memcmp(g_ppc_base + at + 16, s_pristine + at + 16 - CODE_LO, end - at - 16)) is |= 2;
        if (is && !s_jumped[f]) Jump(f);
        s_flags[f] = (u8)(is | (s_flags[f] & 4));
    }
}

/* ---- what the interpreter does not do itself */
static void OpStart(PpcCpu *c, u32 f)   /* a function of the game starts here */
{
    HostFn fn = s_jumped[f] ? s_orig[f] : s_fn[f].host;
    if (!s_flags[f] && fn) CallHost((Cpu *)c, fn);
    else {
        u32 w = rd32(c->pc - 4);
        decode(w)(c, w);
    }
}
static void OpTramp(PpcCpu *c, u32 f)   /* the plugin calls what it has hooked */
{
    if (!(s_flags[f] & 2) && s_orig[f]) CallHost((Cpu *)c, s_orig[f]);
    else {
        u32 w = rd32(c->pc - 4);
        decode(w)(c, w);
    }
}
#ifdef TRACE
static void Pad(Ctx *c, u8 *base, u32 user, u32 out);
#endif
static void OpImport(PpcCpu *c, u32 k)
{
#ifdef TRACE
    u32 user = (u32)c->r[3], out = (u32)c->r[5];
    CallHost((Cpu *)c, s_thunk[k].fn);
    if (!strcmp(s_thunk[k].name, "XamInputGetState")) Store((Cpu *)c), Pad(((Cpu *)c)->h, g_ppc_base, user, out), Load((Cpu *)c);
#else
    CallHost((Cpu *)c, s_thunk[k].fn);
#endif
}
static HostFn WebAt(u32 at);
static void OpWeb(PpcCpu *c, u32 at) { CallHost((Cpu *)c, WebAt(at)); }
static void OpOther(PpcCpu *c, u32 pc)
{
    HostFn fn = pGetFunction(s_disp, pc);
    if (fn && fn != (HostFn)Enter) CallHost((Cpu *)c, fn);
    else {
        Log("call to %08X (from %08X): nothing is there", pc, c->lr);
        c->r[3] = 0, c->pc = c->lr;
    }
}
static void OpSys(PpcCpu *c, u32 w)     /* of op_x31: what several threads need */
{
    Cpu *b = (Cpu *)c;
    u32 a = (RA ? (u32)c->r[RA] : 0) + (u32)c->r[RB], rd = RD;
    switch ((w >> 1) & 0x3FF) {
    case 20: b->ra = a, b->rv = *(volatile u32 *)(g_base + a), c->r[rd] = _byteswap_ulong((u32)b->rv); return;
    case 84: b->ra = a, b->rv = *(volatile u64 *)(g_base + a), c->r[rd] = _byteswap_uint64(b->rv); return;
    case 150: {
        int ok = b->ra == a && (u32)InterlockedCompareExchange((volatile LONG *)(g_base + a), (LONG)_byteswap_ulong((u32)c->r[rd]), (LONG)(u32)b->rv) == (u32)b->rv;
        b->ra = 0, set_cr_field(c, 0, 0, 0, ok);
        return;
    }
    case 214: {
        int ok = b->ra == a && (u64)InterlockedCompareExchange64((volatile LONG64 *)(g_base + a), (LONG64)_byteswap_uint64(c->r[rd]), (LONG64)b->rv) == b->rv;
        b->ra = 0, set_cr_field(c, 0, 0, 0, ok);
        return;
    }
    case 598: case 854: MemoryBarrier(); return;
    case 982: Changed(a); return;
    case 371: {
        static LARGE_INTEGER f;
        LARGE_INTEGER t;
        if (!f.QuadPart) QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t);
        c->r[rd] = (u64)((double)t.QuadPart * 49875000.0 / (double)f.QuadPart);
        return;
    }
    }
    op_x31(c, w);
}
static void OpBad(PpcCpu *c, u32 w)
{
    Log("unknown instruction %08X at %08X", w, c->pc - 4);
#ifdef TRACE
    { static LONG once; if (InterlockedIncrement(&once) == 1) Way("bad"); }
#endif
}

/* is this the plugin's way to a function it has hooked (InstallHook, doa4mods.c)? its number, -1 no */
static int Tramp(u32 pc)
{
    u32 w[16], n = 0, i, at = 0;
    int f;
    for (i = 1; i < 13 && !at; i++)
        if (rd32(pc + i * 4 + 8) == 0x7C0903A6 && rd32(pc + i * 4 + 12) == 0x4E800420 && rd32(pc + i * 4) >> 16 == 0x3C00 && rd32(pc + i * 4 + 4) >> 16 == 0x6000)
            at = (rd32(pc + i * 4) << 16) | (rd32(pc + i * 4 + 4) & 0xFFFF);
    if (!at || (f = Find(at -= 16)) < 0 || s_fn[f].guest != at) return -1;
    for (i = 0; i < 4; i++) {
        u32 x = _byteswap_ulong(*(u32 *)(s_pristine + at - CODE_LO + i * 4));
        if (x >> 26 == 18 && (x & 3) == 1) {
            u32 t = at + i * 4 + (u32)((s32)(x << 6) >> 6 & ~3);
            w[n++] = 0x3C000000 | t >> 16, w[n++] = 0x60000000 | (t & 0xFFFF), w[n++] = 0x7C0903A6, w[n++] = 0x4E800421;
        } else w[n++] = x;
    }
    for (i = 0; i < n; i++) if (rd32(pc + i * 4) != w[i]) return -1;
    return f;
}

static Entry DecodeAt(u32 pc)
{
    Entry e;
    u32 i;
    int f;
    if (WebAt(pc)) return e.fn = OpWeb, e.w = pc, e;
    if (pc - s_base < s_size) {
        for (i = 0; i < s_thunkN; i++) if (s_thunk[i].at == pc) return e.fn = OpImport, e.w = i, e;
        if ((f = Tramp(pc)) >= 0) return e.fn = OpTramp, e.w = (u32)f, e;
    } else if ((f = Find(pc)) >= 0) {
        if (s_fn[f].guest == pc) return e.fn = OpStart, e.w = (u32)f, e;
    } else return e.fn = OpOther, e.w = pc, e;
    e.w = rd32(pc), e.fn = decode(e.w);
    if (e.fn == op_x31) {
        u32 xo = (e.w >> 1) & 0x3FF;
        if (xo == 20 || xo == 84 || xo == 150 || xo == 214 || xo == 598 || xo == 854 || xo == 982 || xo == 371) e.fn = OpSys;
    }
    if (e.fn == op_unknown) e.fn = OpBad;
    return e;
}

static void Run(Cpu *b, u32 stop)
{
    PpcCpu *c = &b->c;
    u32 sp = (u32)c->r[1];
    for (;;) {
        u32 pc = c->pc;
        Entry *page, *e, n;
        if (pc == stop && (u32)c->r[1] == sp) return;
        page = s_cache[pc >> 16];
        if (!page) {
            page = calloc(0x4000, sizeof(Entry));
            if (InterlockedCompareExchangePointer((void **)&s_cache[pc >> 16], page, NULL)) free(page), page = s_cache[pc >> 16];
        }
        e = &page[(pc & 0xFFFF) >> 2];
        n = *(volatile Entry *)e;
        if (!n.fn) n = DecodeAt(pc), e->w = n.w, MemoryBarrier(), e->fn = n.fn;
        c->pc = pc + 4;
        n.fn(c, n.w);
#ifdef TRACE
        if (c->pc != pc + 4) s_way[s_wayN & 255].from = pc, s_way[s_wayN & 255].to = c->pc, s_way[s_wayN++ & 255].sp = (u32)c->r[1];
#endif
    }
}

/* the Recomp calls a function of the plugin, or one the plugin has changed */
static void Enter(Ctx *ctx, u8 *base, u32 pc)
{
    __declspec(align(16)) Cpu b;
    (void)base;
    b.h = ctx, b.ra = 0;
    b.c.cr = b.c.ca = b.c.ctr = 0, b.c.steps = 0;
    Load(&b);
    b.c.lr = (u32)ctx->lr, b.c.pc = pc;
#ifdef TRACE
    {
        u32 was = s_cur;
        s_cur = pc, T_IN();
        Run(&b, b.c.lr);
        T_OUT(), s_cur = was;
    }
#else
    Run(&b, b.c.lr);
#endif
    Store(&b);
}

#include "files.h"
#include "web.h"

#ifdef TRACE        /* pad.txt in doa4mods: "<seconds since the start> <buttons, hex> <frames>" a line; pressed for the first player */
static void Pad(Ctx *c, u8 *base, u32 user, u32 out)     /* what the game's function has read */
{
    static struct { double at; u32 b, n; } key[256];
    static u32 n, t0, packet;
    u32 i, b = 0;
    double t;
    if (!t0) {
        wchar_t p[MAX_PATH];
        FILE *f;
        t0 = GetTickCount(), swprintf(p, MAX_PATH, L"%s\\pad.txt", s_dir);
        if ((f = _wfopen(p, L"r")) != NULL) {
            while (n < 256 && fscanf(f, "%lf %x %u", &key[n].at, &key[n].b, &key[n].n) == 3) n++;
            fclose(f);
        }
    }
    (void)base;
    if (!user) { static u32 calls; if (++calls % 200 == 0) Times(200); }
    if (user || !out || !n) return;
    t = (GetTickCount() - t0) / 1000.0;
    for (i = 0; i < n; i++) if (key[i].n && key[i].b >> 28 >= 10 && t >= key[i].at) {  /* A picture, B end, C the clock waits for a match, D for the main menu */
        u32 k = key[i].b >> 28, ok = k < 12 || (k == 12 ? rd32(0x83033B60u) >> 24 && rd32(0x83033BFCu) >> 24 : rd32(0x831037A0u) == 0 && rd32(0x831037B4u) != 0);
        if (!ok) { t0 = GetTickCount() - (u32)(key[i].at * 1000); return; }
        key[i].n = 0;
        if (k == 14) { wr32(0x82C348C0u + 7 * 4, rd32(0x82C348C0u)), wr32(0x82C34928u + 7 * 4, rd32(0x82C34928u)), wr8(0x82C348A4u + 7, 6); }  /* E: like a click on Helena's box */
        Log(k == 10 ? "TEST picture" : k == 11 ? "TEST end" : "TEST goes on");
    }
    for (i = 0; i < n; i++) if (t >= key[i].at && t < key[i].at + key[i].n / 60.0) {
        static u32 turn;
        if (!(key[i].b >> 31)) b |= key[i].b;
        else if (rd32(0x831037ACu) != (key[i].b & 255) && turn++ % 8 < 3) b |= 8;      /* 800000xx: to the entry xx of the main menu */
    }
    {
        static u32 was, calls;
        if (b != was) Log("pad: %05X at %.1f s after %u calls; menu %08X, item %u, its items %08X, slowest frame -", b, t, calls, rd32(0x831037A0u), rd32(0x831037ACu), rd32(0x831037B4u)), was = b, calls = 0;
        calls++;
    }
    wr32(out, ++packet), Ppc_Fill(out + 4, 0, 12), wr16(out + 4, b & 0xFFFF), wr8(out + 6, b >> 16 & 1 ? 255 : 0), wr8(out + 7, b >> 17 & 1 ? 255 : 0);
    c->r3 = 0;
}
#endif

/* ---- start */
static int Fail(const char *why) { Log("doa4mods does not run: %s", why); return 0; }

static int FindTable(void)
{
    const u8 *exe = (const u8 *)GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(exe + ((const IMAGE_DOS_HEADER *)exe)->e_lfanew);
    const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    u32 i, n;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        const u8 *p = exe + s[i].VirtualAddress, *end = p + s[i].Misc.VirtualSize;
        if (s[i].Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_WRITE)) continue;
        for (; p + 0x10000 < end; p += 8) {
            const Pair *t = (const Pair *)p;
            if (t->guest != CODE_LO || t[1].guest - CODE_LO > 0x10000 || t[1].guest <= t->guest) continue;
            for (n = 1; (const u8 *)(t + n + 1) <= end && t[n].guest > t[n - 1].guest && t[n].guest < CODE_HI; n++) {}
            if (n > 20000) return s_fn = t, s_fnN = n, 1;
        }
    }
    return 0;
}

/* doa4mods.bin: "D4RC", base, size, start, text, its end, thunks {address, name[44]}, words {address, value}, the image */
static int LoadImage4(void)
{
    wchar_t p[MAX_PATH];
    FILE *f;
    u32 h[8], i, a[2];
    HMODULE k = GetModuleHandleW(L"rexkernel.dll");
    char name[60];
    swprintf(p, MAX_PATH, L"%s\\doa4mods.bin", s_dir);
    if ((f = _wfopen(p, L"rb")) == NULL) return Fail("doa4mods.bin is missing");
    if (fread(h, 4, 8, f) != 8 || h[0] != 0x43523444 || h[6] > 128) return fclose(f), Fail("doa4mods.bin is damaged");
    s_base = h[1], s_size = h[2], s_entry = h[3], s_text = h[4], s_textEnd = h[5], s_thunkN = h[6];
    if (!VirtualAlloc(g_ppc_base + s_base, s_size + 0x10000, MEM_COMMIT, PAGE_READWRITE)) return fclose(f), Log("VirtualAlloc: %u", GetLastError()), Fail("its memory is taken");
    for (i = 0; i < s_thunkN; i++) {
        struct { u32 at; char name[44]; } t;
        if (fread(&t, sizeof t, 1, f) != 1) return fclose(f), Fail("doa4mods.bin is damaged");
        s_thunk[i].at = t.at, memcpy(s_thunk[i].name, t.name, 44);
        _snprintf(name, sizeof name, "__imp__%s%s", strncmp(t.name, "Tls", 3) ? "" : "Ke", t.name);
        s_thunk[i].fn = WebHook(t.name, FileHook(t.name, (HostFn)GetProcAddress(k, name)));
        if (!s_thunk[i].fn) Log("the Recomp has no %s", t.name), s_thunk[i].fn = Nothing;
    }
    {
        u32 *w = calloc(h[7] + 1, 8);
        fread(w, 8, h[7], f);
        if (fread(g_ppc_base + s_base, 1, s_size, f) != s_size) return fclose(f), Fail("doa4mods.bin is damaged");
        for (i = 0; i < h[7]; i++) {        /* 0: nothing there, an address in the game: what the game got, else as it is */
            a[0] = w[i * 2], a[1] = w[i * 2 + 1];
            wr32(a[0], !a[1] ? s_base + s_size : a[1] - 0x82000000u < 0x10000 ? rd32(a[1]) : a[1]);
        }
        free(w);
    }
    fclose(f);
    return 1;
}

static u8 *NearBlock(u32 n)
{
    u8 *at = (u8 *)s_fn[0].host;
    s64 d;
    for (d = 0x4000000; d < 0x70000000; d += 0x100000) {
        u8 *p = VirtualAlloc((void *)(((ULONG_PTR)at - d) & ~(ULONG_PTR)0xFFFF), n, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!p) p = VirtualAlloc((void *)(((ULONG_PTR)at + d) & ~(ULONG_PTR)0xFFFF), n, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}

/* the Recomp locks the game's fixed data after the start; the plugin changes some of it later: the page is unlocked */
static u8 *s_me, *s_meEnd;
static LONG CALLBACK Unlock(EXCEPTION_POINTERS *e)
{
    const EXCEPTION_RECORD *r = e->ExceptionRecord;
    u8 *pc = (u8 *)r->ExceptionAddress, *to;
    DWORD old;
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || pc < s_me || pc >= s_meEnd || r->ExceptionInformation[0] != 1) return EXCEPTION_CONTINUE_SEARCH;
    to = (u8 *)r->ExceptionInformation[1];
    if (to < g_ppc_base + 0x82000000u || to >= g_ppc_base + 0x83400000u) return EXCEPTION_CONTINUE_SEARCH;
    return VirtualProtect(to, 1, PAGE_READWRITE, &old) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

static HostFn s_start;
static void Start(Ctx *ctx, u8 *base)
{
    static LONG once;
    HMODULE k = GetModuleHandleW(L"rexkernel.dll");
    void *(*runtime)(void) = (void *(*)(void))GetProcAddress(k, "?GetProcessRuntime@kernel@rex@@YAPEAVTitleRuntime@12@XZ");
    void *(*disp)(void *) = (void *(*)(void *))GetProcAddress(k, "?GetFunctionDispatcher@kernel@rex@@YAAEAVFunctionDispatcher@12@AEAVTitleRuntime@12@@Z");
    int (*table)(void *, u32, u32, u32, u32, int, u32) = (int (*)(void *, u32, u32, u32, u32, int, u32))GetProcAddress(k, "?InitializeFunctionTable@FunctionDispatcher@kernel@rex@@QEAA_NIIII_NI@Z");
    DWORD old;
    u32 a;
    u8 *st;
    if (InterlockedExchange(&once, 1)) {
        s_start(ctx, base);
        return;
    }
    g_ppc_base = base;
    pGetFunction = (HostFn (*)(void *, u32))GetProcAddress(k, "?GetFunction@FunctionDispatcher@kernel@rex@@QEAAP6AXAEAUPPCContext@@PEAE@ZI@Z");
    pSetFunction = (int (*)(void *, u32, HostFn))GetProcAddress(k, "?SetFunction@FunctionDispatcher@kernel@rex@@UEAA_NIP6AXAEAUPPCContext@@PEAE@Z@Z");
    if (!runtime || !disp || !table || !pGetFunction || !pSetFunction) Fail("this version of the Recomp is not known");
    else if (rd32(GAME_ENTRY) == 0) Fail("the game's code is not in the memory");
    else if (LoadImage4()) {
        s_disp = disp(runtime());
        s_pristine = malloc(CODE_HI - CODE_LO), s_flags = calloc(s_fnN, 1), s_jumped = calloc(s_fnN, 1), s_orig = calloc(s_fnN, sizeof *s_orig);
        memcpy(s_pristine, base + CODE_LO, CODE_HI - CODE_LO);
        for (a = 0; a < s_fnN; a++) {       /* the end that functions share (__restgprlr): it returns for them */
            u32 at = (u32)s_fn[a].guest;
            while (rd32(at) >> 26 == 58 && (rd32(at) >> 16 & 31) == 1) at += 4;
            if (rd32(at) == 0x8181FFF8 && rd32(at + 4) == 0x7D8803A6 && rd32(at + 8) == 0x4E800020) s_flags[a] = 4;
        }
        VirtualProtect(base + 0x82000000u, 0x1400000, PAGE_READWRITE, &old);
        if (!(table(s_disp, s_text, s_base + s_size - s_text, s_base, s_size, 0, TABLE_AT) & 255)) Fail("the Recomp has no room for its functions");
        else if ((st = VirtualAlloc(NULL, (s_textEnd - s_text) / 4 * 16 + 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)) != NULL) {
            __declspec(align(64)) Ctx c = *ctx;
            Abs(st, (const void *)Enter);
            for (a = s_text; a < s_textEnd; a += 4) {       /* each place of the plugin's code can be called */
                u8 *q = st + 16 + (a - s_text) / 4 * 16;
                s32 rel = (s32)(st - (q + 11));
                q[0] = 0x41, q[1] = 0xB8, memcpy(q + 2, &a, 4), q[6] = 0xE9, memcpy(q + 7, &rel, 4);
                pSetFunction(s_disp, a, (HostFn)q);
            }
            Log("doa4mods is loaded at %08X, %u functions of the game", s_base, s_fnN);
            c.r3 = s_base, c.r4_31[0] = 1, c.r4_31[1] = 0, c.lr = RET_MAGIC;
            c.r1 = (u32)c.r1 - 0x400;
            Enter(&c, base, s_entry);
            Log("it has started: %u", (u32)c.r3);
        }
    }
    AddVectoredExceptionHandler(1, Unlock);
#ifdef TRACE
    AddVectoredExceptionHandler(0, Fault);
#endif
    s_start(ctx, base);
}

/* the Recomp's own costumes, stages and labels are left out (its option for that): they use the same lists as ours.
 * So do its three boxes of extra costumes: with one on, doa4mods finds changed tables and does not start.
 * doa4mods has those costumes itself (hidden_costumes) */
#define VANILLA L" --doa4_vanilla_only=true --doa4_helena_opera=false --doa4_kokoro_kimonos=false --doa4_christie_costume=false"
static wchar_t *s_line;
static wchar_t *WINAPI MyLine(void) { return s_line; }
static void LineOf(u8 *mod)              /* a module that asks for the command line gets ours */
{
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(mod + ((IMAGE_DOS_HEADER *)mod)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(mod + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    DWORD old;
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA64 *n = (IMAGE_THUNK_DATA64 *)(mod + d->OriginalFirstThunk), *t = (IMAGE_THUNK_DATA64 *)(mod + d->FirstThunk);
        if (!d->OriginalFirstThunk) continue;
        for (; n->u1.AddressOfData; n++, t++)
            if (!(n->u1.Ordinal >> 63) && !strcmp((char *)mod + n->u1.AddressOfData + 2, "GetCommandLineW")) {
                VirtualProtect(t, 8, PAGE_READWRITE, &old);
                t->u1.Function = (ULONGLONG)MyLine;
                VirtualProtect(t, 8, old, &old);
            }
    }
}
static void OwnContentOff(void)
{
    static const wchar_t *const M[] = {NULL, L"rexapp.dll", L"rexbase.dll", L"rexui.dll", L"SDL3.dll"};
    const wchar_t *is = GetCommandLineW();
    u32 i;
    if ((s_line = calloc(wcslen(is) + wcslen(VANILLA) + 1, sizeof *s_line)) == NULL) return;
    wcscpy(s_line, is), wcscat(s_line, VANILLA);
    for (i = 0; i < sizeof M / sizeof M[0]; i++) {
        HMODULE m = GetModuleHandleW(M[i]);
        if (m) LineOf((u8 *)m);
    }
}

/* an online match runs in a process of its own (it has a DOA4_NP... variable): doa4mods stays out of it */
static int OnlineMatch(void)
{
    wchar_t *all = GetEnvironmentStringsW(), *p = all;
    int is = 0;
    for (; p && *p; p += wcslen(p) + 1) if (!_wcsnicmp(p, L"DOA4_NP", 7) && _wcsnicmp(p, L"DOA4_NP_AFTER_SESSION", 21)) is = 1;
    if (all) FreeEnvironmentStringsW(all);
    return is;
}

/* what the Recomp says about DOA ONLINE (its versions after 0.4.52 have these two functions). It keeps DOA ONLINE closed
 * while mods are on; DOA4_NO_MODS=1 or --no-doa4mods starts the game without them, so online works with winmm.dll in place */
#define ONLINE_FLAGS "Doa4OnlineFlags"
#define ONLINE_MODS  "Doa4SetModActive"
#define ONLINE_SESSION 0x02u      /* an online match runs in this process */
#define ONLINE_NO_MODS 0x04u
static int NoMods(void)
{
    u32 (*flags)(void) = (u32 (*)(void))GetProcAddress(GetModuleHandleW(NULL), ONLINE_FLAGS);
    wchar_t v[4];
    if (flags && (flags() & (ONLINE_SESSION | ONLINE_NO_MODS))) return 1;
    if (GetEnvironmentVariableW(L"DOA4_NO_MODS", v, 4) == 1 && v[0] == L'1') return 1;
    return wcsstr(GetCommandLineW(), L"--no-doa4mods") != NULL || OnlineMatch();
}
static void ModsActive(u32 on)
{
    void (*set)(u32) = (void (*)(u32))GetProcAddress(GetModuleHandleW(NULL), ONLINE_MODS);
    if (set) set(on);
}

static int Install(void)          /* 1: doa4mods starts with the game */
{
    wchar_t *e;
    u8 *p, *stub, *back;
    u32 n = 0, k;
    int f;
    DWORD old;
    s32 rel;
    GetModuleFileNameW(NULL, s_dir, MAX_PATH);
    if ((e = wcsrchr(s_dir, L'\\')) == NULL || _wcsicmp(e + 1, L"dead_or_alive_4.exe")) return 0;
    wcscpy(e, L"\\doa4mods");
    if (GetFileAttributesW(s_dir) == INVALID_FILE_ATTRIBUTES || NoMods()) return 0;
    ModsFolder();
    if (!FindTable()) { Fail("this version of the Recomp is not known"); return 0; }
    f = Find(GAME_ENTRY);
    if (f < 0 || s_fn[f].guest != GAME_ENTRY || (s_near = NearBlock(0x100000)) == NULL) { Fail("the start of the game was not found"); return 0; }
    s_nearAt = s_near, s_nearEnd = s_near + 0x100000;
    p = (u8 *)s_fn[f].host, stub = NearCode(20), back = NearCode(48);
    while (n < 5 && (k = X64Len(p + n)) != 0) n += k;
    if (n < 5) { Fail("the start of the game cannot be changed"); return 0; }
    memcpy(back, p, n), Abs(back + n, p + n), s_start = (HostFn)back;
    Abs(stub, (const void *)Start);
    rel = (s32)(stub - (p + 5));
    VirtualProtect(p, 8, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9, memcpy(p + 1, &rel, 4);
    VirtualProtect(p, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 8);
    OwnContentOff();
    return 1;
}

/* ---- the real winmm.dll: each of its functions is here as a jump to it (the Recomp and SDL3.dll use more with each version) */
#pragma section(".jump", execute, read)
#define W(n) __declspec(allocate(".jump")) extern const u8 T_##n[16] = {0x31, 0xC0, 0xC3}; /* xor eax, eax; ret: when Windows does not have it */ \
    __pragma(comment(linker, "/EXPORT:" #n "=T_" #n))
#include "winmm.h"
#undef W
static void RealWinmm(void)
{
#define W(n) {#n, T_##n},
    static const struct { const char *name; const u8 *at; } ALL[] = {
#include "winmm.h"
    };
#undef W
    wchar_t p[MAX_PATH];
    HMODULE m;
    DWORD old, i;
    GetSystemDirectoryW(p, MAX_PATH - 12), wcscat(p, L"\\winmm.dll");
    if ((m = LoadLibraryW(p)) == NULL) return;
    for (i = 0; i < sizeof ALL / sizeof ALL[0]; i++) {
        FARPROC f = GetProcAddress(m, ALL[i].name);
        u8 *t = (u8 *)ALL[i].at;
        if (!f || !VirtualProtect(t, 16, PAGE_READWRITE, &old)) continue;
        t[0] = 0xFF, t[1] = 0x25, memset(t + 2, 0, 4), memcpy(t + 6, &f, 8);   /* jmp [the next 8 bytes] */
        VirtualProtect(t, 16, old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
}

BOOL WINAPI DllMain(HINSTANCE me, DWORD why, LPVOID r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH) {
        s_me = (u8 *)me, s_meEnd = s_me + ((IMAGE_NT_HEADERS64 *)(s_me + ((IMAGE_DOS_HEADER *)me)->e_lfanew))->OptionalHeader.SizeOfImage;
        DisableThreadLibraryCalls(me), RealWinmm(), ModsActive((u32)Install());
    }
    return TRUE;
}
