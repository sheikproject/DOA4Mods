/* DOA4 Crossplay Step 2 - Xbox 360 Rev 1 import-thunk hooks & Live stand-in.
 * Plain C89 for VS2010 Xbox 360 XDK (/TC).
 *
 * Hooks ONLY DOA4 Rev 1's own 16-byte import thunks (never system-wide XAM patches),
 * plus sub_824F4498 (frame top) and sub_82334C60 (0xFFB4 live fight-state desync check).
 */
#include "d4ro_360_internal.h"
#include "d4ro_boards.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_M_PPCBE)
void *_ReturnAddress(void);
#pragma intrinsic(_ReturnAddress)
#endif

/* ---- Low-level PPC cache flush & 4-instruction detour (proven in step0_360.c) ---- */
__declspec(naked) static void ppc_icbi(DWORD addr)
{
    __asm {
        icbi r0, r3
        blr
    }
}

static void flush_line(DWORD addr)
{
    __dcbst(0, (void *)addr);
    __sync();
    ppc_icbi(addr);
    __sync();
    __emit(0x4C00012C); /* isync */
}

static void write_code(DWORD addr, DWORD word)
{
    *(volatile DWORD *)addr = word;
    flush_line(addr);
}

static DWORD ppc_lis(DWORD r, DWORD v) { return 0x3C000000u | (r << 21) | ((v >> 16) & 0xFFFFu); }
static DWORD ppc_ori(DWORD r, DWORD v) { return 0x60000000u | (r << 21) | (r << 16) | (v & 0xFFFFu); }
static DWORD ppc_mtctr(DWORD r)        { return 0x7C0903A6u | (r << 21); }
#define PPC_BCTR  0x4E800420u
#define PPC_BCTRL 0x4E800421u

static void install_hook(DWORD func, DWORD hook, DWORD tramp)
{
    DWORD w[24], n = 0, i;
    volatile DWORD *p = (volatile DWORD *)func;
    for (i = 0; i < 4u; i++) {
        DWORD x = *(volatile DWORD *)(func + i * 4u);
        if ((x >> 26) == 18u && (x & 3u) == 1u) {
            long disp = (long)(x & 0x03FFFFFCu);
            DWORD target;
            if (disp & 0x02000000L) disp -= 0x04000000L;
            target = func + i * 4u + (DWORD)disp;
            w[n++] = ppc_lis(0, target);
            w[n++] = ppc_ori(0, target);
            w[n++] = ppc_mtctr(0);
            w[n++] = PPC_BCTRL;
        } else {
            w[n++] = x;
        }
    }
    w[n++] = ppc_lis(0, func + 16u);
    w[n++] = ppc_ori(0, func + 16u);
    w[n++] = ppc_mtctr(0);
    w[n++] = PPC_BCTR;
    for (i = 0; i < n; i++) write_code(tramp + i * 4u, w[i]);

    p[3] = PPC_BCTR;
    p[2] = ppc_mtctr(11);
    p[1] = ppc_ori(11, hook);
    p[0] = ppc_lis(11, hook);
    flush_line(func);
    flush_line(func + 12u);
}

/* Dedicated 24-NOP naked trampolines (explicit multi-line __asm blocks matching step0/step1 XDK syntax;
 * unique `li r3, <id>` prevents COMDAT folding under /OPT:ICF). */
__declspec(naked) static void Tramp_FrameTop(void)           { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 201
    blr
} }
__declspec(naked) static void Tramp_MtReseed(void)           { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 202
    blr
} }
__declspec(naked) static void Tramp_XNotifyGetNext(void)     { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 203
    blr
} }
__declspec(naked) static void Tramp_XamNotifyCreate(void)    { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 204
    blr
} }
__declspec(naked) static void Tramp_XamUserSigninState(void) { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 205
    blr
} }
__declspec(naked) static void Tramp_XamUserGetXUID(void)     { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 206
    blr
} }
__declspec(naked) static void Tramp_XamUserGetName(void)     { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 207
    blr
} }
__declspec(naked) static void Tramp_XamUserCheckPriv(void)   { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 208
    blr
} }
__declspec(naked) static void Tramp_XamShowSigninUI(void)    { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 209
    blr
} }
__declspec(naked) static void Tramp_XamStatsEnum(void)       { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 210
    blr
} }
__declspec(naked) static void Tramp_XamEnumerate(void)       { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 211
    blr
} }
__declspec(naked) static void Tramp_XMsgStartIO(void)        { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 212
    blr
} }
__declspec(naked) static void Tramp_XMsgStartIOEx(void)      { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 213
    blr
} }
__declspec(naked) static void Tramp_XMsgCancelIO(void)       { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 214
    blr
} }
__declspec(naked) static void Tramp_XMsgInProcess(void)      { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 215
    blr
} }
__declspec(naked) static void Tramp_XNetQosRelease(void)     { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 216
    blr
} }
__declspec(naked) static void Tramp_MigPacket0C(void)        { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 217
    blr
} }
__declspec(naked) static void Tramp_RosterRemove(void)       { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 218
    blr
} }
__declspec(naked) static void Tramp_MatchStart(void)         { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 219
    blr
} }
__declspec(naked) static void Tramp_MatchEnd(void)           { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 220
    blr
} }
__declspec(naked) static void Tramp_StageListInit(void)      { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 221
    blr
} }
__declspec(naked) static void Tramp_StageNassau(void)        { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 222
    blr
} }
__declspec(naked) static void Tramp_StageBiolab(void)        { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 223
    blr
} }
__declspec(naked) static void Tramp_StageTatami(void)        { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 224
    blr
} }
__declspec(naked) static void Tramp_SelectSnapshot(void)     { __asm {
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    li r3, 225
    blr
} }

/* ---- XOVERLAPPED completion helper ---- */
static void complete_overlapped(DWORD ov_addr, DWORD result)
{
    volatile DWORD *ov;
    HANDLE ev;
    if (!ov_addr) return;
    ov = (volatile DWORD *)ov_addr;
    ov[1] = 0u;      /* InternalHigh = length */
    ov[6] = result;  /* dwExtendedError */
    __lwsync();
    ov[0] = result;  /* InternalLow = result */
    ev = (HANDLE)ov[3];
    if (ev != NULL) SetEvent(ev);
}

/* ---- Synthetic Notification Queue (Live connection + SigninUI) ---- */
typedef struct {
    HANDLE handle;
    d4_u64 mask;
} D4Listener;

typedef struct {
    DWORD id;
    DWORD param;
} D4Notif;

static D4Listener s_listeners[16];
static size_t     s_listener_cnt = 0;
static D4Notif    s_notif_q[16];
static size_t     s_notif_head = 0;
static size_t     s_notif_cnt = 0;
static int        s_live_notif_sent = 0;
static int        s_signin_ui_pending = 0;
static DWORD      s_signin_ui_due_frame = 0;
static DWORD      s_frame_counter = 0;

static void push_notif(DWORD id, DWORD param)
{
    size_t idx;
    if (s_notif_cnt >= 16u) return;
    idx = (s_notif_head + s_notif_cnt) % 16u;
    s_notif_q[idx].id = id;
    s_notif_q[idx].param = param;
    s_notif_cnt++;
}

static int listener_has_mask(HANDLE h, d4_u64 bit)
{
    size_t i;
    for (i = 0; i < s_listener_cnt; i++) {
        if (s_listeners[i].handle == h && (s_listeners[i].mask & bit) != 0u) return 1;
    }
    return 0;
}

/* ---- Remembered XUserSetContext / XUserSetProperty ---- */
typedef struct {
    d4_u32 id;
    d4_u32 val;
} D4CtxItem;

typedef struct {
    d4_u32 id;
    d4_u8  len;
    d4_u8  bytes[8];
} D4PropItem;

static D4CtxItem  s_ctxs[32];
static size_t     s_ctx_cnt = 0;
static D4PropItem s_props[32];
static size_t     s_prop_cnt = 0;

static void set_ctx(d4_u32 id, d4_u32 val)
{
    size_t i;
    for (i = 0; i < s_ctx_cnt; i++) {
        if (s_ctxs[i].id == id) { s_ctxs[i].val = val; return; }
    }
    if (s_ctx_cnt < 32u) {
        s_ctxs[s_ctx_cnt].id = id;
        s_ctxs[s_ctx_cnt].val = val;
        s_ctx_cnt++;
    }
}

static void set_prop(d4_u32 id, const d4_u8 *data, d4_u8 len)
{
    size_t i;
    if (len != 4u && len != 8u) return;
    for (i = 0; i < s_prop_cnt; i++) {
        if (s_props[i].id == id) {
            s_props[i].len = len;
            memcpy(s_props[i].bytes, data, len);
            return;
        }
    }
    if (s_prop_cnt < 32u) {
        s_props[s_prop_cnt].id = id;
        s_props[s_prop_cnt].len = len;
        memcpy(s_props[s_prop_cnt].bytes, data, len);
        s_prop_cnt++;
    }
}

/* ---- Session Object Table (object -> room/local sid) ---- */
typedef struct {
    int    used;
    d4_u32 object;
    int    is_room;
    int    is_host;
    int    left;
    d4_u8  sid[8];
} D4SessEntry;

static D4SessEntry s_sessions[16];

static D4SessEntry *find_session(d4_u32 obj)
{
    size_t i;
    if (!obj) return NULL;
    for (i = 0; i < 16u; i++) {
        if (s_sessions[i].used && s_sessions[i].object == obj) return &s_sessions[i];
    }
    return NULL;
}

static D4SessEntry *alloc_session(d4_u32 obj)
{
    size_t i;
    D4SessEntry *e = find_session(obj);
    if (e) return e;
    for (i = 0; i < 16u; i++) {
        if (!s_sessions[i].used) {
            memset(&s_sessions[i], 0, sizeof s_sessions[i]);
            s_sessions[i].used = 1;
            s_sessions[i].object = obj;
            return &s_sessions[i];
        }
    }
    memset(&s_sessions[0], 0, sizeof s_sessions[0]);
    s_sessions[0].used = 1;
    s_sessions[0].object = obj;
    return &s_sessions[0];
}

static int has_active_joined_session(d4_u32 exclude_obj, const d4_u8 sid[8])
{
    size_t i;
    for (i = 0u; i < 16u; i++) {
        if (s_sessions[i].used && s_sessions[i].is_room && !s_sessions[i].is_host &&
            !s_sessions[i].left && s_sessions[i].object != exclude_obj &&
            memcmp(s_sessions[i].sid, sid, 8u) == 0) {
            return 1;
        }
    }
    return 0;
}

static void mark_joined_sessions_left(d4_u32 exclude_obj, const d4_u8 sid[8])
{
    size_t i;
    for (i = 0u; i < 16u; i++) {
        if (s_sessions[i].used && s_sessions[i].is_room && !s_sessions[i].is_host &&
            !s_sessions[i].left && s_sessions[i].object != exclude_obj &&
            memcmp(s_sessions[i].sid, sid, 8u) == 0) {
            s_sessions[i].left = 1;
        }
    }
}

/* Must be called with g_d4_cs held. Leaves any active joined sessions other than except_sid. */
static void leave_joined_sessions_before_create(d4_u32 exclude_obj, const d4_u8 *except_sid)
{
    size_t i;
    for (i = 0u; i < 16u; i++) {
        if (s_sessions[i].used && s_sessions[i].is_room && !s_sessions[i].is_host &&
            !s_sessions[i].left && s_sessions[i].object != exclude_obj) {
            if (except_sid && memcmp(s_sessions[i].sid, except_sid, 8u) == 0) {
                continue;
            }
            s_sessions[i].left = 1;
            d4_proto_room_leave(&g_d4_proto, s_sessions[i].sid);
        }
    }
}

/* ---- Cached Search Results (for XNetQosLookup & XSessionSearchByID) ---- */
static D4RoomEntry s_cached_rooms[D4_MAX_SEARCH_ROOMS];
static size_t      s_cached_room_cnt = 0;

static const D4RoomEntry *find_cached_room(const d4_u8 sid[8])
{
    size_t i;
    for (i = 0; i < s_cached_room_cnt; i++) {
        if (memcmp(s_cached_rooms[i].sid, sid, 8) == 0) return &s_cached_rooms[i];
    }
    return NULL;
}

/* doa4mods: rpo_alpha152, the Recomp's lobby option that lets everybody pick Alpha-152 */
static volatile LONG s_host_alpha = 0;     /* Create Lobby: Yes */
static volatile LONG s_room_alpha = 0;     /* the room we are in has it */
static volatile LONG s_alpha_refused = 0;  /* the server did not take a lobby with it */

static int record_alpha(const d4_u8 *buf, size_t len)
{
    D4Record rec;
    const char *v;
    return len > 0u && d4_record_decode(buf, len, &rec) && (v = d4_record_get(&rec, "rpo_alpha152")) != NULL && strcmp(v, "1") == 0;
}

static int api_in_room(void)
{
    return g_d4_online_ready && *(volatile int *)&g_d4_proto.has_room;
}
static ULONGLONG api_xuid(void)
{
    d4_u64 x;
    EnterCriticalSection(&g_d4_cs);
    x = g_d4_proto.self_xuid;
    LeaveCriticalSection(&g_d4_cs);
    return x;
}
static int api_room_alpha(void) { return api_in_room() && !g_d4_proto.req_join.done && s_room_alpha; }   /* done: the new room is not looked at yet */
static void api_host_alpha(int yes) { InterlockedExchange(&s_host_alpha, yes ? 1 : 0); }
static int api_refused(void) { return InterlockedExchange(&s_alpha_refused, 0) != 0; }
NetApi g_d4_api = {sizeof(NetApi), 0, api_in_room, api_xuid, api_room_alpha, api_host_alpha, api_refused};

static int is_known_player_number(d4_u32 n)
{
    size_t i;
    if (!d4_valid_number(n)) return 0;
    if (n == g_d4_proto.self_number) return 1;
    if (d4_proto_is_member(&g_d4_proto, n)) return 1;
    for (i = 0; i < s_cached_room_cnt; i++) {
        if (s_cached_rooms[i].host_number == n) return 1;
    }
    return 0;
}

/* ---- Pending Async XMsg Operations ---- */
#define D4_ASYNC_IMMEDIATE   1
#define D4_ASYNC_CREATE      2
#define D4_ASYNC_JOIN        3
#define D4_ASYNC_SEARCH      4

typedef struct {
    int    used;
    int    kind;
    DWORD  ov_addr;
    DWORD  result_code;
    DWORD  due_frame;
    /* Search writeback params */
    DWORD  results_ptr;
    DWORD  results_size;
    DWORD  num_results;
    /* Host create / claim deferred writeback & join cleanup */
    d4_u32 create_obj;
    DWORD  create_info_ptr;
    DWORD  create_nonce_ptr;
    d4_u8  create_nonce[8];
    int    is_claim;
    d4_u8  claim_orig_sid[8];
} D4AsyncOp;

static D4AsyncOp s_async_ops[16];

static D4AsyncOp *enqueue_async(int kind, DWORD ov_addr, DWORD result_code, DWORD due_frame,
                                DWORD results_ptr, DWORD results_size, DWORD num_results)
{
    size_t i;
    for (i = 0; i < 16u; i++) {
        if (!s_async_ops[i].used) {
            memset(&s_async_ops[i], 0, sizeof s_async_ops[i]);
            s_async_ops[i].used = 1;
            s_async_ops[i].kind = kind;
            s_async_ops[i].ov_addr = ov_addr;
            s_async_ops[i].result_code = result_code;
            s_async_ops[i].due_frame = due_frame;
            s_async_ops[i].results_ptr = results_ptr;
            s_async_ops[i].results_size = results_size;
            s_async_ops[i].num_results = num_results;
            if (ov_addr) {
                volatile DWORD *ov = (volatile DWORD *)ov_addr;
                ov[0] = 0x3E5u; /* ERROR_IO_PENDING */
                ov[1] = 0u;
                ov[6] = 0u;
            }
            return &s_async_ops[i];
        }
    }
    return NULL;
}

/* ---- Build XSessionSearch big-endian reply (matches rp_session.h byte-for-byte) ---- */
static int parse_hex_u32(const char *s, d4_u32 *out)
{
    d4_u32 v = 0;
    size_t i;
    if (!s || !*s) return 0;
    for (i = 0; s[i]; i++) {
        char c = s[i];
        d4_u32 d;
        if (c >= '0' && c <= '9') d = (d4_u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (d4_u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (d4_u32)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    *out = v;
    return 1;
}

static int parse_hex_bytes(const char *s, d4_u8 *out, size_t max_bytes, size_t *len_out)
{
    size_t slen = strlen(s), i;
    if ((slen & 1u) != 0u || slen / 2u > max_bytes) return 0;
    for (i = 0; i < slen / 2u; i++) {
        d4_u32 hi, lo;
        char c0 = s[i * 2u], c1 = s[i * 2u + 1u];
        if (c0 >= '0' && c0 <= '9') hi = (d4_u32)(c0 - '0');
        else if (c0 >= 'a' && c0 <= 'f') hi = (d4_u32)(c0 - 'a' + 10);
        else if (c0 >= 'A' && c0 <= 'F') hi = (d4_u32)(c0 - 'A' + 10);
        else return 0;
        if (c1 >= '0' && c1 <= '9') lo = (d4_u32)(c1 - '0');
        else if (c1 >= 'a' && c1 <= 'f') lo = (d4_u32)(c1 - 'a' + 10);
        else if (c1 >= 'A' && c1 <= 'F') lo = (d4_u32)(c1 - 'A' + 10);
        else return 0;
        out[i] = (d4_u8)((hi << 4) | lo);
    }
    *len_out = slen / 2u;
    return 1;
}

static DWORD write_search_results(DWORD results_ptr, DWORD results_size, DWORD max_asked,
                                  const D4RoomEntry *entries, size_t count, int compact_by_id)
{
    d4_u8 *base;
    size_t fit = 0, i, k;
    DWORD data_off;
    static const d4_u32 k_compact_ctxs[4] = { 3u, 4u, 5u, 0x0000800Au };

    if (!results_ptr || results_size < 8u) return 0x80070057u;
    base = (d4_u8 *)results_ptr;
    memset(base, 0, results_size);

    /* Determine how many results fit cleanly in results_size */
    for (i = 0; i < count && fit < max_asked; i++) {
        D4Record rec;
        size_t n_ctx = 0, n_prop = 0, j;
        DWORD need = (DWORD)(8u + (fit + 1u) * 0x5Cu);
        if (entries[i].host_number == g_d4_proto.self_number && !compact_by_id) continue;
        if (entries[i].record_len > 0 && d4_record_decode(entries[i].record, entries[i].record_len, &rec)) {
            for (j = 0; j < rec.count; j++) {
                if (strncmp(rec.pairs[j].key, "ctx_", 4) == 0) {
                    d4_u32 cid = 0;
                    if (parse_hex_u32(rec.pairs[j].key + 4, &cid)) {
                        if (!compact_by_id || cid == k_compact_ctxs[0] || cid == k_compact_ctxs[1] ||
                            cid == k_compact_ctxs[2] || cid == k_compact_ctxs[3]) {
                            n_ctx++;
                        }
                    }
                } else if (strncmp(rec.pairs[j].key, "prop_", 5) == 0) {
                    d4_u32 pid = 0;
                    if (parse_hex_u32(rec.pairs[j].key + 5, &pid)) {
                        if (!compact_by_id || pid == 0x10000001u) n_prop++;
                    }
                }
            }
        }
        need = (need + 7u) & ~7u;
        need += (DWORD)(n_ctx * 8u);
        need = (need + 7u) & ~7u;
        need += (DWORD)(n_prop * 0x18u);
        if (need > results_size) break;
        fit++;
    }

    if (fit == 0u) {
        d4_put_be32(base + 0, 0u);
        d4_put_be32(base + 4, 0u);
        return 0u;
    }

    d4_put_be32(base + 0, (d4_u32)fit);
    d4_put_be32(base + 4, results_ptr + 8u);
    data_off = (DWORD)((8u + fit * 0x5Cu + 7u) & ~7u);

    k = 0;
    for (i = 0; i < count && k < fit; i++) {
        const D4RoomEntry *e = &entries[i];
        d4_u8 *r;
        d4_u8 xn[36];
        D4Record rec;
        int has_rec;
        d4_u32 open_pub, open_priv, filled_pub, filled_priv;
        size_t j, n_ctx = 0, n_prop = 0;
        DWORD ctx_off = 0, prop_off = 0;

        if (e->host_number == g_d4_proto.self_number && !compact_by_id) continue;
        r = base + 8u + k * 0x5Cu;
        k++;

        /* XSESSION_INFO (0x3C bytes at +0) */
        memcpy(r + 0, e->sid, 8u);
        d4_xnaddr_of(e->host_number, xn);
        memcpy(r + 8, xn, 36u);
        for (j = 0; j < 16u; j++) r[44u + j] = (d4_u8)j;

        has_rec = (e->record_len > 0 && d4_record_decode(e->record, e->record_len, &rec));
        filled_pub = e->filled;
        open_pub = e->total > e->filled ? (d4_u32)(e->total - e->filled) : 0u;
        open_priv = 0u;
        filled_priv = 0u;
        if (has_rec) {
            const char *v;
            if ((v = d4_record_get(&rec, "open_private")) != NULL) open_priv = (d4_u32)atoi(v);
            if ((v = d4_record_get(&rec, "filled_private")) != NULL) filled_priv = (d4_u32)atoi(v);
        }
        d4_put_be32(r + 60, open_pub);
        d4_put_be32(r + 64, open_priv);
        d4_put_be32(r + 68, filled_pub);
        d4_put_be32(r + 72, filled_priv);

        if (has_rec) {
            /* Contexts */
            data_off = (data_off + 7u) & ~7u;
            ctx_off = data_off;
            for (j = 0; j < rec.count; j++) {
                d4_u32 cid = 0, cval = 0;
                if (strncmp(rec.pairs[j].key, "ctx_", 4) != 0) continue;
                if (!parse_hex_u32(rec.pairs[j].key + 4, &cid)) continue;
                if (compact_by_id && cid != k_compact_ctxs[0] && cid != k_compact_ctxs[1] &&
                    cid != k_compact_ctxs[2] && cid != k_compact_ctxs[3]) continue;
                if (!parse_hex_u32(rec.pairs[j].val, &cval)) continue;
                if (data_off + 8u > results_size) break;
                d4_put_be32(base + data_off + 0, cid);
                d4_put_be32(base + data_off + 4, cval);
                data_off += 8u;
                n_ctx++;
            }
            /* Properties */
            data_off = (data_off + 7u) & ~7u;
            prop_off = data_off;
            for (j = 0; j < rec.count; j++) {
                d4_u32 pid = 0;
                d4_u8 pbytes[8];
                size_t plen = 0;
                if (strncmp(rec.pairs[j].key, "prop_", 5) != 0) continue;
                if (!parse_hex_u32(rec.pairs[j].key + 5, &pid)) continue;
                if (compact_by_id && pid != 0x10000001u) continue;
                if (!parse_hex_bytes(rec.pairs[j].val, pbytes, 8u, &plen)) continue;
                if (plen != 4u && plen != 8u) continue;
                if (data_off + 0x18u > results_size) break;
                memset(base + data_off, 0, 0x18u);
                d4_put_be32(base + data_off + 0, pid);
                base[data_off + 8] = (d4_u8)(pid >> 28);
                memcpy(base + data_off + 16, pbytes, plen);
                data_off += 0x18u;
                n_prop++;
            }
        }
        d4_put_be32(r + 76, (d4_u32)n_prop);
        d4_put_be32(r + 80, (d4_u32)n_ctx);
        d4_put_be32(r + 84, n_prop > 0u ? (results_ptr + prop_off) : 0u);
        d4_put_be32(r + 88, n_ctx > 0u ? (results_ptr + ctx_off) : 0u);
    }
    return 0u;
}

/* ---- XUserReadStats (0x000B0021): minimal valid reply with View 0x0D col 1 = 1 ---- */
static DWORD handle_stats_read(DWORD buf_addr, DWORD buf_len)
{
    const d4_u8 *req;
    d4_u32 xuids_cnt, xuids_ptr, specs_cnt, specs_ptr, res_size, res_ptr;
    d4_u8 *out;
    DWORD off, v, u;

    if (!buf_addr || buf_len < 0x1Cu) return 0x80070057u;
    req = (const d4_u8 *)buf_addr;
    xuids_cnt = d4_get_be32(req + 4);
    xuids_ptr = d4_get_be32(req + 8);
    specs_cnt = d4_get_be32(req + 12);
    specs_ptr = d4_get_be32(req + 16);
    res_size  = d4_get_be32(req + 20);
    res_ptr   = d4_get_be32(req + 24);

    if (xuids_cnt == 0u || xuids_cnt > 101u || !xuids_ptr ||
        specs_cnt == 0u || specs_cnt > 64u || !specs_ptr || !res_ptr) {
        return 0x80070057u;
    }
    if (res_size < 8u + specs_cnt * 0x10u) return 0x80070057u;

    out = (d4_u8 *)res_ptr;
    memset(out, 0, res_size);
    d4_put_be32(out + 0, specs_cnt);
    d4_put_be32(out + 4, res_ptr + 8u);
    off = (8u + specs_cnt * 0x10u + 7u) & ~7u;

    for (v = 0; v < specs_cnt; v++) {
        const d4_u8 *spec = (const d4_u8 *)(specs_ptr + v * 0x88u);
        d4_u32 view_id = d4_get_be32(spec + 0);
        d4_u32 num_cols = d4_get_be32(spec + 4);
        d4_u8 *vw = out + 8u + v * 0x10u;
        DWORD rows_off, rows_written = 0;

        if (num_cols > 64u) num_cols = 64u;
        d4_put_be32(vw + 0, view_id);
        d4_put_be32(vw + 4, 0u);

        off = (off + 7u) & ~7u;
        rows_off = off;
        for (u = 0; u < xuids_cnt; u++) {
            d4_u64 xuid = d4_get_be64((const d4_u8 *)(xuids_ptr + u * 8u));
            d4_u8 *row;
            if (off + 0x30u > res_size) break;
            row = out + off;
            d4_put_be64(row + 0, xuid);
            d4_put_be32(row + 8, view_id == 0x0Du ? 1u : 0u); /* rank 1 for 0x0D own row */
            d4_put_be64(row + 16, 0u);
            off += 0x30u;
            rows_written++;
        }
        d4_put_be32(vw + 8, rows_written);
        d4_put_be32(vw + 12, rows_written > 0u ? (res_ptr + rows_off) : 0u);

        /* View 0x0D column 1 (property 0x2000000D, INT64 = 1) stops battle-stats reset nag */
        if (view_id == 0x0Du && rows_written > 0u && num_cols > 0u) {
            for (u = 0; u < rows_written; u++) {
                DWORD c, cols_off;
                d4_u8 *row = out + rows_off + u * 0x30u;
                off = (off + 7u) & ~7u;
                if (off + num_cols * 0x18u > res_size) break;
                cols_off = off;
                for (c = 0; c < num_cols; c++) {
                    d4_u16 cid = d4_get_be16(spec + 8u + c * 2u);
                    d4_u8 *col = out + off;
                    d4_put_be16(col + 0, cid);
                    if (cid == 1u) {
                        col[8] = 2u; /* INT64 */
                        d4_put_be64(col + 16, 1u);
                    } else {
                        col[8] = 0xFFu; /* UNSET */
                    }
                    off += 0x18u;
                }
                d4_put_be32(row + 40, num_cols);
                d4_put_be32(row + 44, res_ptr + cols_off);
            }
        }
    }
    return 0u;
}

/* ---- XStorageBuildServerPath (0xFC / 0x00058035) ---- */
static DWORD handle_storage_build_path(DWORD buf_addr)
{
    const d4_u8 *req = (const d4_u8 *)buf_addr;
    d4_u32 facility, fname_ptr, out_ptr, len_ptr, len_in;
    char fname[128], path_ascii[256];
    size_t i, plen;
    if (!buf_addr) return 0x80070057u;
    facility  = d4_get_be32(req + 16);
    fname_ptr = d4_get_be32(req + 28);
    out_ptr   = d4_get_be32(req + 32);
    len_ptr   = d4_get_be32(req + 36);
    if (!len_ptr || !fname_ptr) return 0x80070057u;

    for (i = 0; i < sizeof fname - 1u; i++) {
        d4_u16 ch = d4_get_be16((const d4_u8 *)(fname_ptr + i * 2u));
        if (ch == 0u) break;
        fname[i] = (ch < 128u) ? (char)ch : '?';
    }
    fname[i] = '\0';
    if (facility == 2u) {
        _snprintf(path_ascii, sizeof path_ascii, "//title.%08x/t:%08x/%s", D4_DOA4_TITLE_ID, D4_DOA4_TITLE_ID, fname);
    } else if (facility == 3u) {
        d4_u64 xuid = g_d4_proto.self_xuid ? g_d4_proto.self_xuid : d4_xuid_of(1u);
        _snprintf(path_ascii, sizeof path_ascii, "//tuser.%08x/u:%08x%08x/%08x/%s",
                  D4_DOA4_TITLE_ID, (unsigned)(xuid >> 32), (unsigned)(xuid & 0xFFFFFFFFu),
                  D4_DOA4_TITLE_ID, fname);
    } else {
        return 0x8015C009u;
    }
    path_ascii[sizeof path_ascii - 1] = '\0';
    plen = strlen(path_ascii);
    len_in = d4_get_be32((const d4_u8 *)len_ptr);
    if (len_in < (d4_u32)((plen + 1u) * 2u)) return 0x80070057u;
    if (out_ptr) {
        for (i = 0; i <= plen; i++) {
            d4_put_be16((d4_u8 *)(out_ptr + i * 2u), (d4_u16)(unsigned char)path_ascii[i]);
        }
    }
    d4_put_be32((d4_u8 *)len_ptr, (d4_u32)(plen + 1u));
    return 0u;
}

/* ---- XStorageEnumerate (0xFC / 0x0005000A) ---- */
static DWORD handle_storage_enum(DWORD buf_addr)
{
    d4_u32 task_ptr, res_ptr, res_size;
    d4_u8 *out;
    if (!buf_addr) return 0x80070057u;
    task_ptr = d4_get_be32((const d4_u8 *)buf_addr);
    if (!task_ptr) return 0x80070057u;
    res_ptr  = d4_get_be32((const d4_u8 *)(task_ptr + 0x2Cu));
    res_size = d4_get_be32((const d4_u8 *)(task_ptr + 0x30u));
    if (!res_ptr || res_size < 0xCu) return 0x80070057u;
    out = (d4_u8 *)res_ptr;
    memset(out, 0, res_size);
    d4_put_be32(out + 8, res_ptr + 0xCu);
    return 0u;
}

/* ---- XStringVerify (0xFC / 0x0005000D) ---- */
static DWORD handle_string_verify(DWORD buf_addr)
{
    d4_u32 task_ptr, req_ptr, req_size, res_ptr, res_size;
    d4_u16 num_strings;
    d4_u8 *out;
    if (!buf_addr) return 0x80070057u;
    task_ptr = d4_get_be32((const d4_u8 *)buf_addr);
    if (!task_ptr) return 0x80070057u;
    req_ptr  = d4_get_be32((const d4_u8 *)(task_ptr + 0x18u));
    req_size = d4_get_be32((const d4_u8 *)(task_ptr + 0x1Cu));
    res_ptr  = d4_get_be32((const d4_u8 *)(task_ptr + 0x2Cu));
    res_size = d4_get_be32((const d4_u8 *)(task_ptr + 0x30u));
    if (!req_ptr || req_size < 12u || !res_ptr) return 0x80070057u;
    /* Marshalled request is little-endian (see rp_verify.h LR34) */
    num_strings = d4_get_le16((const d4_u8 *)(req_ptr + 10u));
    if (res_size < (d4_u32)(6u + num_strings * 4u)) return 0x8007007Au;
    out = (d4_u8 *)res_ptr;
    memset(out, 0, res_size);
    d4_put_be16(out + 0, num_strings);
    d4_put_be32(out + 2, res_ptr + 6u);
    return 0u;
}

/* ---- XMsg dispatcher (0xFB XGI & 0xFC XLiveBase) ---- */
static int dispatch_xmsg(DWORD app, DWORD msg, DWORD ov_addr, DWORD buf_addr, DWORD buf_len, DWORD *sync_ret)
{
    DWORD rc = 0u;
    int async_kind = D4_ASYNC_IMMEDIATE;
    DWORD res_ptr = 0, res_size = 0, num_res = 0;
    d4_u32 create_obj = 0u;
    DWORD create_info_ptr = 0u, create_nonce_ptr = 0u;
    d4_u8 create_nonce[8];
    int create_is_claim = 0;
    d4_u8 create_claim_sid[8];

    memset(create_nonce, 0, sizeof create_nonce);
    memset(create_claim_sid, 0, sizeof create_claim_sid);

    if (app == 0xFBu) {
        switch (msg) {
        case 0x000B0006u: /* XUserSetContext */
            if (buf_addr && buf_len >= 0x18u) {
                set_ctx(d4_get_be32((const d4_u8 *)(buf_addr + 16u)),
                        d4_get_be32((const d4_u8 *)(buf_addr + 20u)));
            }
            break;
        case 0x000B0007u: /* XUserSetProperty */
            if (buf_addr && buf_len >= 0x20u) {
                d4_u32 pid  = d4_get_be32((const d4_u8 *)(buf_addr + 16u));
                d4_u32 pdat = d4_get_be32((const d4_u8 *)(buf_addr + 24u));
                d4_u32 typ  = (pid >> 28) & 0xFu;
                if (pdat && typ != 4u && typ != 6u) {
                    d4_u8 sz = (typ == 0u || typ == 1u || typ == 5u) ? 4u : 8u;
                    set_prop(pid, (const d4_u8 *)pdat, sz);
                }
            }
            break;
        case 0x000B0010u: { /* XSessionCreate */
            const d4_u8 *b = (const d4_u8 *)buf_addr;
            d4_u32 obj, flags, pub_s, priv_s, info_p, nonce_p;
            D4SessEntry *se;
            if (!buf_addr || buf_len < 0x1Cu) { rc = 0x80070057u; break; }
            obj     = d4_get_be32(b + 0);
            flags   = d4_get_be32(b + 4);
            pub_s   = d4_get_be32(b + 8);
            priv_s  = d4_get_be32(b + 12);
            info_p  = d4_get_be32(b + 20);
            nonce_p = d4_get_be32(b + 24);
            se = alloc_session(obj);
            if ((flags & 1u) != 0u) {
                /* Host create or host-migration ROOM_CLAIM (defer info & nonce writeback until completion) */
                d4_u8 sid[8], nonce[8];
                D4Record rec;
                d4_u8 rec_buf[2048];
                size_t rec_len, i;
                char tmp[32];
                int ok_req = 0;

                if (!ov_addr || !info_p || !nonce_p) {
                    se->used = 0;
                    rc = 0x80070057u;
                    break;
                }

                d4_360_rand_bytes(NULL, sid, 8u);
                sid[0] = (d4_u8)(0x80u | (sid[0] & 0x7Fu));
                d4_360_rand_bytes(NULL, nonce, 8u);

                EnterCriticalSection(&g_d4_cs);
                d4_record_clear(&rec);
                _snprintf(tmp, sizeof tmp, "%u", (unsigned)(g_d4_proto.self_number ? g_d4_proto.self_number : 1u));
                d4_record_set(&rec, "host", tmp);
                _snprintf(tmp, sizeof tmp, "%08X", (unsigned)flags);
                d4_record_set(&rec, "flags", tmp);
                _snprintf(tmp, sizeof tmp, "%u", (unsigned)pub_s);
                d4_record_set(&rec, "public", tmp);
                d4_record_set(&rec, "open_public", tmp);
                _snprintf(tmp, sizeof tmp, "%u", (unsigned)priv_s);
                d4_record_set(&rec, "private", tmp);
                d4_record_set(&rec, "open_private", tmp);
                d4_record_set(&rec, "filled_public", "0");
                d4_record_set(&rec, "filled_private", "0");
                _snprintf(tmp, sizeof tmp, "%02X%02X%02X%02X%02X%02X%02X%02X",
                          nonce[0], nonce[1], nonce[2], nonce[3], nonce[4], nonce[5], nonce[6], nonce[7]);
                d4_record_set(&rec, "nonce", tmp);
                d4_record_set(&rec, "rpo_crossplay", "1");
                /* a new lobby: what the host chose; taking over a lobby (the host left): what it had */
                if (!(g_d4_proto.has_room && !g_d4_proto.hosting && has_active_joined_session(obj, g_d4_proto.room_sid)))
                    InterlockedExchange(&s_room_alpha, s_host_alpha);
                if (s_room_alpha) d4_record_set(&rec, "rpo_alpha152", "1");

                for (i = 0; i < s_ctx_cnt; i++) {
                    char kbuf[16], vbuf[16];
                    _snprintf(kbuf, sizeof kbuf, "ctx_%08x", (unsigned)s_ctxs[i].id);
                    _snprintf(vbuf, sizeof vbuf, "%08X", (unsigned)s_ctxs[i].val);
                    d4_record_set(&rec, kbuf, vbuf);
                }
                for (i = 0; i < s_prop_cnt; i++) {
                    char kbuf[16], vbuf[20];
                    size_t j;
                    _snprintf(kbuf, sizeof kbuf, "prop_%08x", (unsigned)s_props[i].id);
                    for (j = 0; j < s_props[i].len; j++) {
                        _snprintf(vbuf + j * 2u, 3u, "%02x", (unsigned)s_props[i].bytes[j]);
                    }
                    vbuf[s_props[i].len * 2u] = '\0';
                    d4_record_set(&rec, kbuf, vbuf);
                }
                rec_len = d4_record_encode(&rec, rec_buf, sizeof rec_buf);

                if (g_d4_proto.has_room && !g_d4_proto.hosting &&
                    has_active_joined_session(obj, g_d4_proto.room_sid)) {
                    create_is_claim = 1;
                    memcpy(create_claim_sid, g_d4_proto.room_sid, 8u);
                    leave_joined_sessions_before_create(obj, create_claim_sid);
                    se->is_room = 1; se->is_host = 1; se->left = 0;
                    memcpy(se->sid, create_claim_sid, 8u);
                    ok_req = d4_proto_room_claim(&g_d4_proto, create_claim_sid, sid,
                                                 (d4_u8)pub_s, (d4_u8)priv_s,
                                                 rec_buf, rec_len, NULL, 0u);
                } else {
                    leave_joined_sessions_before_create(obj, NULL);
                    se->is_room = 1; se->is_host = 1; se->left = 0;
                    memcpy(se->sid, sid, 8u);
                    ok_req = d4_proto_room_create(&g_d4_proto, sid, (d4_u8)pub_s, (d4_u8)priv_s,
                                                  rec_buf, rec_len, NULL, 0u);
                }
                LeaveCriticalSection(&g_d4_cs);

                if (ok_req) {
                    async_kind = D4_ASYNC_CREATE;
                    create_obj = obj;
                    create_info_ptr = info_p;
                    create_nonce_ptr = nonce_p;
                    memcpy(create_nonce, nonce, 8u);
                } else {
                    se->used = 0;
                    rc = 0x80004005u;
                }
                d4_360_log("XSessionCreate HOST pub=%u priv=%u claim=%d",
                           (unsigned)pub_s, (unsigned)priv_s, create_is_claim);
            } else if ((flags & 8u) != 0u) {
                /* Joiner create */
                d4_u8 sid[8];
                if (!info_p) { se->used = 0; rc = 0x80070057u; break; }
                memcpy(sid, (const d4_u8 *)info_p, 8u);
                se->is_room = 1; se->is_host = 0; se->left = 0;
                memcpy(se->sid, sid, 8u);
                EnterCriticalSection(&g_d4_cs);
                if (d4_proto_room_join(&g_d4_proto, sid)) {
                    async_kind = D4_ASYNC_JOIN;
                    create_obj = obj;
                } else {
                    se->used = 0;
                    rc = 0x80004005u;
                }
                LeaveCriticalSection(&g_d4_cs);
                d4_360_log("XSessionCreate JOIN");
            } else {
                /* Local stats-only session */
                se->is_room = 0;
            }
            break;
        }
        case 0x000B0011u: { /* XSessionDelete */
            if (buf_addr && buf_len >= 4u) {
                D4SessEntry *se = find_session(d4_get_be32((const d4_u8 *)buf_addr));
                if (se && se->is_room && !se->left) {
                    EnterCriticalSection(&g_d4_cs);
                    if (se->is_host) d4_proto_room_delete(&g_d4_proto, se->sid);
                    else d4_proto_room_leave(&g_d4_proto, se->sid);
                    LeaveCriticalSection(&g_d4_cs);
                }
                if (se) se->used = 0;
            }
            break;
        }
        case 0x000B0012u: /* XSessionJoinLocal / Remote */
            break;
        case 0x000B0013u: { /* XSessionLeaveLocal / Remote */
            if (buf_addr && buf_len >= 12u) {
                D4SessEntry *se = find_session(d4_get_be32((const d4_u8 *)buf_addr));
                d4_u32 cnt = d4_get_be32((const d4_u8 *)(buf_addr + 4u));
                d4_u32 arr = d4_get_be32((const d4_u8 *)(buf_addr + 8u));
                int leaves_self = 0;
                d4_u32 i;
                if (arr && cnt > 0u && cnt <= 16u) {
                    for (i = 0; i < cnt; i++) {
                        if (d4_get_be64((const d4_u8 *)(arr + i * 8u)) == g_d4_proto.self_xuid) {
                            leaves_self = 1;
                            break;
                        }
                    }
                }
                if (se && se->is_room && !se->is_host && !se->left && leaves_self) {
                    EnterCriticalSection(&g_d4_cs);
                    if (g_d4_proto.claim.active &&
                        memcmp(g_d4_proto.claim.orig_sid, se->sid, 8u) == 0) {
                        /* Same-frame XSessionLeaveLocal during host migration claim:
                         * suppress without marking se->left so XSessionDelete still cleans up if claim aborts. */
                        d4_proto_room_leave(&g_d4_proto, se->sid);
                    } else {
                        se->left = 1;
                        d4_proto_room_leave(&g_d4_proto, se->sid);
                    }
                    LeaveCriticalSection(&g_d4_cs);
                }
            }
            break;
        }
        case 0x000B0014u: { /* XSessionStart */
            if (buf_addr && buf_len >= 4u) {
                D4SessEntry *se = find_session(d4_get_be32((const d4_u8 *)buf_addr));
                if (se && se->is_room) {
                    EnterCriticalSection(&g_d4_cs);
                    d4_proto_room_start(&g_d4_proto, se->sid);
                    LeaveCriticalSection(&g_d4_cs);
                }
            }
            break;
        }
        case 0x000B0015u: { /* XSessionEnd */
            if (buf_addr && buf_len >= 4u) {
                D4SessEntry *se = find_session(d4_get_be32((const d4_u8 *)buf_addr));
                if (se && se->is_room) {
                    EnterCriticalSection(&g_d4_cs);
                    d4_proto_room_end(&g_d4_proto, se->sid);
                    LeaveCriticalSection(&g_d4_cs);
                }
            }
            break;
        }
        case 0x000B0016u: { /* XSessionSearch */
            if (!buf_addr || buf_len < 0x20u) { rc = 0x80070057u; break; }
            num_res  = d4_get_be32((const d4_u8 *)(buf_addr + 8u));
            res_size = d4_get_be32((const d4_u8 *)(buf_addr + 24u));
            res_ptr  = d4_get_be32((const d4_u8 *)(buf_addr + 28u));
            EnterCriticalSection(&g_d4_cs);
            if (d4_proto_room_search(&g_d4_proto, (d4_u8)(num_res > 25u ? 25u : (num_res ? num_res : 1u)))) {
                async_kind = D4_ASYNC_SEARCH;
            } else {
                rc = write_search_results(res_ptr, res_size, num_res, NULL, 0u, 0);
            }
            LeaveCriticalSection(&g_d4_cs);
            break;
        }
        case 0x000B001Bu: { /* XSessionSearchByID */
            d4_u8 sid[8];
            const D4RoomEntry *e;
            if (!buf_addr || buf_len < 0x14u) { rc = 0x80070057u; break; }
            memcpy(sid, (const d4_u8 *)(buf_addr + 4u), 8u);
            res_size = d4_get_be32((const d4_u8 *)(buf_addr + 12u));
            res_ptr  = d4_get_be32((const d4_u8 *)(buf_addr + 16u));
            EnterCriticalSection(&g_d4_cs);
            e = find_cached_room(sid);
            rc = write_search_results(res_ptr, res_size, 1u, e, e ? 1u : 0u, 1);
            LeaveCriticalSection(&g_d4_cs);
            break;
        }
        case 0x000B0021u: /* XUserReadStats */
            rc = handle_stats_read(buf_addr, buf_len);
            break;
        case 0x000B0025u: /* XSessionWriteStats (unranked Step 2 no-op) */
        case 0x000B0026u: /* XSessionFlushStats */
            rc = 0u;
            break;
        default:
            return 0; /* pass through unknown XGI message */
        }
    } else if (app == 0xFCu) {
        switch (msg) {
        case 0x00058035u: /* XStorageBuildServerPath */
            rc = handle_storage_build_path(buf_addr);
            break;
        case 0x0005000Au: /* XStorageEnumerate */
            rc = handle_storage_enum(buf_addr);
            break;
        case 0x0005000Du: /* XStringVerify */
            rc = handle_string_verify(buf_addr);
            break;
        case 0x0005800Eu: /* XUserMuteListQuery */
            rc = 0u;
            break;
        default:
            return 0; /* pass through unknown XLiveBase message */
        }
    } else {
        return 0;
    }

    if (ov_addr) {
        D4AsyncOp *op = enqueue_async(async_kind, ov_addr, rc, s_frame_counter + 2u, res_ptr, res_size, num_res);
        if (op) {
            op->create_obj = create_obj;
            op->create_info_ptr = create_info_ptr;
            op->create_nonce_ptr = create_nonce_ptr;
            memcpy(op->create_nonce, create_nonce, 8u);
            op->is_claim = create_is_claim;
            memcpy(op->claim_orig_sid, create_claim_sid, 8u);
            *sync_ret = 0x3E5u; /* ERROR_IO_PENDING */
        } else {
            complete_overlapped(ov_addr, rc);
            *sync_ret = 0u;
        }
    } else {
        *sync_ret = rc;
    }
    return 1;
}

/* ---- XNQOS Static Pool + Live RTT Refresh ---- */
#define D4_QOS_SLOTS   16u
#define D4_QOS_BYTES   4096u

typedef struct {
    int    used;
    d4_u32 count;
    d4_u32 player_nums[32];
    d4_u8  buf[D4_QOS_BYTES];
} D4QosSlot;

static D4QosSlot s_qos_pool[D4_QOS_SLOTS];

static void refresh_qos_rtts(void)
{
    size_t s, i;
    EnterCriticalSection(&g_d4_cs);
    for (s = 0; s < D4_QOS_SLOTS; s++) {
        if (!s_qos_pool[s].used) continue;
        for (i = 0; i < s_qos_pool[s].count && i < 32u; i++) {
            d4_u32 pnum = s_qos_pool[s].player_nums[i];
            d4_u32 ms = 0;
            if (d4_proto_peer_ping_ms(&g_d4_proto, pnum, &ms)) {
                d4_u8 *info = s_qos_pool[s].buf + 8u + i * 0x18u;
                d4_u16 clamped = (d4_u16)(ms > 999u ? 999u : (ms < 1u ? 1u : ms));
                d4_put_be16(info + 12u, clamped);
                d4_put_be16(info + 14u, clamped);
            }
        }
    }
    LeaveCriticalSection(&g_d4_cs);
}

/* ---- Hooked Functions ---- */
typedef DWORD (*XMsgStartIOFn)(DWORD app, DWORD msg, DWORD ov, DWORD buf, DWORD len);
typedef DWORD (*XMsgStartIOExFn)(DWORD app, DWORD msg, DWORD ov, DWORD buf, DWORD len, DWORD unk);
typedef DWORD (*XMsgCancelIOFn)(DWORD ov, DWORD wait);
typedef DWORD (*XMsgInProcFn)(DWORD app, DWORD msg, DWORD arg1, DWORD arg2);
typedef HANDLE (*XamNotifyCreateFn)(ULONGLONG mask, DWORD max_ver);
typedef BOOL  (*XNotifyGetNextFn)(HANDLE h, DWORD match_id, DWORD *id_out, DWORD *param_out);
typedef DWORD (*XamUserSigninFn)(DWORD user);
typedef DWORD (*XamUserXuidFn)(DWORD user, DWORD type_mask, d4_u64 *out);
typedef DWORD (*XamUserNameFn)(DWORD user, char *buf, DWORD len);
typedef DWORD (*XamUserPrivFn)(DWORD user, DWORD mask, DWORD *out);
typedef DWORD (*XamEnumFn)(HANDLE h, DWORD flags, void *buf, DWORD buf_len, DWORD *items, DWORD ov);
typedef DWORD (*XNetQosRelFn)(DWORD caller, void *qos);
typedef void  (*FrameTopFn)(double dt);
typedef void  (*MtReseedFn)(DWORD mt_addr, DWORD seed);
typedef void  (*MigPacket0CFn)(DWORD pkt, DWORD from_in_addr, DWORD len);
typedef void  (*RosterRemoveFn)(d4_u64 a0, d4_u64 removed_xuid);
typedef void  (*WaitlistPruneFn)(d4_u64 removed_xuid);
typedef void  (*VoidFn)(void);
typedef DWORD (*StageListInitFn)(DWORD init_stage);
typedef DWORD (*StageRule0Fn)(void);
typedef DWORD (*StageRule1Fn)(DWORD stage);

static DWORD Hook_XMsgStartIORequest(DWORD app, DWORD msg, DWORD ov, DWORD buf, DWORD len)
{
    DWORD ret = 0;
    if (dispatch_xmsg(app, msg, ov, buf, len, &ret)) return ret;
    return ((XMsgStartIOFn)Tramp_XMsgStartIO)(app, msg, ov, buf, len);
}

static DWORD Hook_XMsgStartIORequestEx(DWORD app, DWORD msg, DWORD ov, DWORD buf, DWORD len, DWORD unk)
{
    DWORD ret = 0;
    if (dispatch_xmsg(app, msg, ov, buf, len, &ret)) return ret;
    return ((XMsgStartIOExFn)Tramp_XMsgStartIOEx)(app, msg, ov, buf, len, unk);
}

static DWORD Hook_XMsgInProcessCall(DWORD app, DWORD msg, DWORD arg1, DWORD arg2)
{
    DWORD ret = 0;
    if (dispatch_xmsg(app, msg, 0u, arg1, arg2, &ret)) return ret;
    return ((XMsgInProcFn)Tramp_XMsgInProcess)(app, msg, arg1, arg2);
}

static int boards_cancel(DWORD ov);
static DWORD Hook_XMsgCancelIORequest(DWORD ov, DWORD wait)
{
    size_t i;
    if (boards_cancel(ov)) {
        complete_overlapped(ov, 0x800704C7u); /* ERROR_CANCELLED */
        return 0u;
    }
    for (i = 0; i < 16u; i++) {
        if (s_async_ops[i].used && s_async_ops[i].ov_addr == ov) {
            if (s_async_ops[i].kind == D4_ASYNC_CREATE) {
                int fell_back = 0;
                D4SessEntry *se = find_session(s_async_ops[i].create_obj);
                if (se) se->used = 0;
                EnterCriticalSection(&g_d4_cs);
                fell_back = g_d4_proto.claim.fell_back;
                d4_proto_cancel_create(&g_d4_proto);
                LeaveCriticalSection(&g_d4_cs);
                if (s_async_ops[i].is_claim && fell_back) {
                    mark_joined_sessions_left(s_async_ops[i].create_obj, s_async_ops[i].claim_orig_sid);
                }
            } else if (s_async_ops[i].kind == D4_ASYNC_JOIN) {
                D4SessEntry *se = find_session(s_async_ops[i].create_obj);
                if (se) se->used = 0;
            }
            s_async_ops[i].used = 0;
            complete_overlapped(ov, 0x800704C7u); /* ERROR_CANCELLED */
            return 0u;
        }
    }
    return ((XMsgCancelIOFn)Tramp_XMsgCancelIO)(ov, wait);
}

static HANDLE Hook_XamNotifyCreateListener(ULONGLONG mask, DWORD max_ver)
{
    HANDLE h = ((XamNotifyCreateFn)Tramp_XamNotifyCreate)(mask, max_ver);
    if (h && s_listener_cnt < 16u) {
        s_listeners[s_listener_cnt].handle = h;
        s_listeners[s_listener_cnt].mask = (d4_u64)mask;
        s_listener_cnt++;
    }
    return h;
}

static BOOL Hook_XNotifyGetNext(HANDLE h, DWORD match_id, DWORD *id_out, DWORD *param_out)
{
    /* Learn DOA4's boot-created main listener (mask 0x2F, created at 0x82449DD8 before hooks install) */
    if (h != NULL && (DWORD)_ReturnAddress() == 0x82445328u && !listener_has_mask(h, 0x2u)) {
        if (s_listener_cnt < 16u) {
            s_listeners[s_listener_cnt].handle = h;
            s_listeners[s_listener_cnt].mask = 0x2Fu;
            s_listener_cnt++;
        }
    }
    if (s_notif_cnt > 0u) {
        DWORD nid = s_notif_q[s_notif_head].id;
        int want = (match_id == 0u || match_id == nid);
        int is_live = (nid == 0x02000001u);
        if (want && (!is_live || listener_has_mask(h, 0x2u))) {
            if (id_out) *id_out = nid;
            if (param_out) *param_out = s_notif_q[s_notif_head].param;
            s_notif_head = (s_notif_head + 1u) % 16u;
            s_notif_cnt--;
            return TRUE;
        }
    }
    return ((XNotifyGetNextFn)Tramp_XNotifyGetNext)(h, match_id, id_out, param_out);
}

static DWORD Hook_XamUserGetSigninState(DWORD user)
{
    if (user == 0u) return g_d4_online_ready ? 2u : 1u; /* 2 = Live once WELCOME arrives, 1 = local while connecting */
    return ((XamUserSigninFn)Tramp_XamUserSigninState)(user);
}

static DWORD Hook_XamUserGetXUID(DWORD user, DWORD type_mask, d4_u64 *out)
{
    if (user == 0u && out != NULL) {
        d4_u64 xuid;
        EnterCriticalSection(&g_d4_cs);
        xuid = g_d4_proto.self_xuid ? g_d4_proto.self_xuid : d4_xuid_of(1u);
        LeaveCriticalSection(&g_d4_cs);
        *out = xuid;
        return 0u;
    }
    return ((XamUserXuidFn)Tramp_XamUserGetXUID)(user, type_mask, out);
}

static volatile LONG s_xam_getname_hooked = 0;

static DWORD Hook_XamUserGetName(DWORD user, char *buf, DWORD len)
{
    if (user == 0u && buf != NULL && len > 0u) {
        EnterCriticalSection(&g_d4_cs);
        strncpy(buf, g_d4_cfg.gamertag, len - 1u);
        LeaveCriticalSection(&g_d4_cs);
        buf[len - 1u] = '\0';
        return 0u;
    }
    return ((XamUserNameFn)Tramp_XamUserGetName)(user, buf, len);
}

int d4_360_read_live_profile_gamertag(char *out, size_t cap)
{
    XamUserNameFn fn;
    if (!out || cap < 2u) return 0;
    memset(out, 0, cap);
    fn = s_xam_getname_hooked ? (XamUserNameFn)Tramp_XamUserGetName
                              : (XamUserNameFn)D4_IMP_XamUserGetName;
    if (fn(0u, out, (DWORD)cap) != 0u) {
        out[0] = '\0';
        return 0;
    }
    out[cap - 1u] = '\0';
    return out[0] != '\0';
}

static DWORD Hook_XamUserCheckPrivilege(DWORD user, DWORD mask, DWORD *out)
{
    if ((user == 0u || user == 0xFFu) && out != NULL) {
        *out = 1u; /* Granted */
        return 0u;
    }
    return ((XamUserPrivFn)Tramp_XamUserCheckPriv)(user, mask, out);
}

static DWORD Hook_XamShowSigninUI(DWORD unk, DWORD mask)
{
    (void)unk; (void)mask;
    if (!s_signin_ui_pending) {
        s_signin_ui_pending = 1;
        s_signin_ui_due_frame = s_frame_counter + 12u;
        push_notif(0x9u, 1u);
    }
    return 0u;
}

/* doa4mods: the rankings.  A page is asked from the server and the game's request stays pending until it is here.
   The game reads the first row's rank without a check (0x824BBFD0), so a reply always has a row, and a by-rank reply
   whose first rank is not 1 is asked for again forever (0x824A89FC). */
#define D4_STATS_ENUM_BASE  0xD4E00001u
#define D4_STATS_ENUM_SLOTS 8u
#define D4_STATS_MAX_SPECS  64u
#define D4_BOARD_WAIT_MS    10000u
typedef struct {
    DWORD type, specs, rows, size, columns;
    d4_u64 pivot;
    DWORD view[D4_STATS_MAX_SPECS];
    d4_u16 column[D4_STATS_MAX_SPECS];     /* of the first view */
} D4StatsEnum;
typedef struct {
    D4StatsEnum e;
    DWORD ov, buf, buf_len, asked_ms;
    int read;                              /* its place in req_board */
    int top;                               /* asked for the first page: this player is not in the list */
} D4BoardWait;
static D4StatsEnum s_stats_enum[D4_STATS_ENUM_SLOTS];
static volatile LONG s_stats_enum_next = 0;
static D4BoardWait s_board_wait[D4_MAX_BOARD_READS];

static DWORD Hook_XamUserCreateStatsEnumerator(DWORD title, DWORD type, d4_u64 pivot, DWORD rows,
                                               DWORD specs_cnt, DWORD specs_ptr, DWORD *size_out, HANDLE *h_out)
{
    D4StatsEnum *e;
    DWORD slot, i, n;
    (void)title;
    if (!h_out) return 0x57u;
    *h_out = NULL;
    if (!size_out) return 0x57u;
    *size_out = 0u;
    if (!specs_ptr || specs_cnt == 0u || specs_cnt > D4_STATS_MAX_SPECS || rows == 0u || rows > 100u || type > 3u)
        return 0x57u;
    slot = (DWORD)(InterlockedIncrement(&s_stats_enum_next) - 1) % D4_STATS_ENUM_SLOTS;
    e = &s_stats_enum[slot];
    memset(e, 0, sizeof *e);
    e->type = type;
    e->pivot = pivot;
    e->specs = specs_cnt;
    e->rows = rows;
    e->size = 8u + specs_cnt * (0x10u + 0x30u * rows);
    for (i = 0; i < specs_cnt; i++) {
        const d4_u8 *spec = (const d4_u8 *)(specs_ptr + i * 0x88u);
        e->view[i] = d4_get_be32(spec);
        n = d4_get_be32(spec + 4);
        if (n > D4_STATS_MAX_SPECS) n = D4_STATS_MAX_SPECS;
        e->size += 0x1Cu * rows * n;
        if (i) continue;
        e->columns = n;
        for (n = 0; n < e->columns; n++) e->column[n] = d4_get_be16(spec + 8u + n * 2u);
    }
    *size_out = e->size;
    *h_out = (HANDLE)(D4_STATS_ENUM_BASE + slot);
    return 0u;
}

/* One row for each view: the player asked for, or this player */
static DWORD stats_enum_own(const D4StatsEnum *e, d4_u8 *buf, DWORD buf_len)
{
    DWORD i, at = (DWORD)buf;
    d4_u64 me = g_d4_proto.self_xuid ? g_d4_proto.self_xuid : d4_xuid_of(1u);
    d4_u64 who = e->type == 0u && e->pivot ? e->pivot : me;
    if (!buf || buf_len < e->size) return 0x7Au;
    memset(buf, 0, buf_len);
    d4_put_be32(buf, e->specs);
    d4_put_be32(buf + 4, at + 8u);
    for (i = 0; i < e->specs; i++) {
        d4_u8 *view = buf + 8u + i * 0x10u;
        DWORD row_off = 8u + e->specs * 0x10u + i * 0x30u;
        d4_u8 *row = buf + row_off;
        d4_put_be32(view, e->view[i]);
        d4_put_be32(view + 4, 1u);
        d4_put_be32(view + 8, 1u);
        d4_put_be32(view + 12, at + row_off);
        d4_put_be64(row, who);
        d4_put_be32(row + 8, e->type == 1u || e->type == 2u ? 1u : 0u);
        if (who == me) strncpy((char *)row + 24, g_d4_cfg.gamertag, 15u);
    }
    return 0u;
}

/* The property of a column of a view (65534: the one it is sorted by); FALSE: the view has no such column */
static int board_property(DWORD view, d4_u16 column, d4_u32 *property)
{
    DWORD i;
    for (i = 0; i < sizeof k_board_columns / sizeof k_board_columns[0]; i++)
        if (k_board_columns[i].view == view && k_board_columns[i].column == column) {
            *property = k_board_columns[i].property;
            return 1;
        }
    return 0;
}
static d4_u16 board_wire_id(d4_u32 property) { return (d4_u16)((property >> 28) << 12 | (property & 0xFFFu)); }
static int board_value(const D4BoardRow *row, d4_u32 property, d4_u64 *value)
{
    d4_u32 i;
    for (i = 0; i < row->props; i++)
        if (row->prop[i].id == board_wire_id(property)) {
            *value = row->prop[i].value;
            return 1;
        }
    return 0;
}

/* The server's page as the game reads it */
static DWORD stats_enum_page(const D4StatsEnum *e, const D4BoardPage *page, d4_u8 *buf, DWORD buf_len)
{
    DWORD i, c, at = (DWORD)buf, rows = page->rows < e->rows ? page->rows : e->rows, cols = 24u + rows * 0x30u;
    d4_u32 property;
    d4_u64 value;
    if (buf_len < e->size) return 0x7Au;
    memset(buf, 0, buf_len);
    d4_put_be32(buf, 1u);
    d4_put_be32(buf + 4, at + 8u);
    d4_put_be32(buf + 8, e->view[0]);
    d4_put_be32(buf + 12, page->total > rows ? page->total : rows);
    d4_put_be32(buf + 16, rows);
    d4_put_be32(buf + 20, at + 24u);
    for (i = 0; i < rows; i++) {
        const D4BoardRow *from = &page->row[i];
        d4_u8 *row = buf + 24u + i * 0x30u;
        d4_put_be64(row, from->xuid);
        d4_put_be32(row + 8, from->rank);
        if (board_property(e->view[0], 65534u, &property) && board_value(from, property, &value)) d4_put_be64(row + 16, value);
        memcpy(row + 24, from->name, 15u);
        if (!e->columns) continue;
        d4_put_be32(row + 40, e->columns);
        d4_put_be32(row + 44, at + cols);
        for (c = 0; c < e->columns; c++, cols += 0x18u) {
            d4_u8 *col = buf + cols;
            d4_put_be16(col, e->column[c]);
            col[8] = 0xFFu;                  /* no value */
            if (!board_property(e->view[0], e->column[c], &property) || !board_value(from, property, &value)) continue;
            col[8] = (d4_u8)(property >> 28);
            if (property >> 28 == 2u) d4_put_be64(col + 16, value);
            else d4_put_be32(col + 16, (d4_u32)value);
        }
    }
    return 0u;
}

static int board_ask(D4BoardWait *w, int top)
{
    const D4StatsEnum *e = &w->e;
    d4_u32 property;
    d4_u8 rows = (d4_u8)(e->rows < D4_MAX_BOARD_ROWS ? e->rows : D4_MAX_BOARD_ROWS);
    int around = e->type == 0u && !top;
    d4_u32 start = around ? 0u : top || e->pivot == 0u ? 1u : e->pivot > 0xFFFFFFFFu ? 0xFFFFFFFFu : (d4_u32)e->pivot;
    if (!board_property(e->view[0], 65534u, &property)) return 0;
    EnterCriticalSection(&g_d4_cs);
    w->read = d4_proto_board_read(&g_d4_proto, e->view[0], board_wire_id(property),
                                  (d4_u8)(around ? D4_BOARD_AROUND : D4_BOARD_FROM_RANK), start, around ? e->pivot : 0u, rows);
    LeaveCriticalSection(&g_d4_cs);
    w->top = top;
    w->asked_ms = GetTickCount();
    return w->read >= 0;
}

static void board_forget(D4BoardWait *w)
{
    EnterCriticalSection(&g_d4_cs);
    if (w->read >= 0) g_d4_proto.req_board[w->read].state = D4_BOARD_FREE;
    LeaveCriticalSection(&g_d4_cs);
    w->ov = 0u;
}

/* The scores of the Easy difficulty stay on each console: the server has no list for them */
static int board_local(DWORD view) { return view == 0x03u || view == 0x07u || view == 0x1Bu || view == 0x20u || view == 0x30u; }

/* Every frame, on the game's own thread */
static void boards_step(void)
{
    static D4BoardPage page;
    DWORD i, k;
    for (i = 0; i < D4_MAX_BOARD_READS; i++) {
        D4BoardWait *w = &s_board_wait[i];
        volatile DWORD *ov = (volatile DWORD *)w->ov;
        DWORD rc = 0x80004005u;
        int state;
        if (!w->ov) continue;
        /* the game let go of the request: its object no longer holds the buffer (ov is object + 4, the buffer +0x30) */
        if (ov[0] != 0x3E5u || ov[0x2C / 4] != w->buf) { board_forget(w); continue; }
        EnterCriticalSection(&g_d4_cs);
        state = g_d4_proto.req_board[w->read].state;
        if (state == D4_BOARD_READY) page = g_d4_proto.req_board[w->read].page;
        LeaveCriticalSection(&g_d4_cs);
        if (state == D4_BOARD_WAITING && GetTickCount() - w->asked_ms < D4_BOARD_WAIT_MS) continue;
        if (state == D4_BOARD_READY && page.view == w->e.view[0]) {
            for (k = 0; k < page.rows && page.row[k].rank; k++) {}
            if (k < page.rows) rc = 0x80004005u;         /* the server ranks from 1 */
            else if (page.rows) rc = stats_enum_page(&w->e, &page, (d4_u8 *)w->buf, w->buf_len);
            else if (page.total && !w->top && w->e.type == 0u) {
                DWORD keep = w->ov;
                board_forget(w);
                if (board_ask(w, 1)) { w->ov = keep; continue; }
                complete_overlapped(keep, 0x80004005u);
                continue;
            } else rc = stats_enum_own(&w->e, (d4_u8 *)w->buf, w->buf_len);
        }
        d4_360_log("RANKING: view 0x%02X type %u from %u: %s, %u of %u players", (unsigned)w->e.view[0], (unsigned)w->e.type,
                   (unsigned)w->e.pivot, rc ? "failed" : "ok", state == D4_BOARD_READY ? (unsigned)page.rows : 0u,
                   state == D4_BOARD_READY ? (unsigned)page.total : 0u);
        k = w->ov;
        board_forget(w);
        complete_overlapped(k, rc);
    }
}

static int boards_cancel(DWORD ov)
{
    DWORD i;
    for (i = 0; i < D4_MAX_BOARD_READS; i++)
        if (ov && s_board_wait[i].ov == ov) {
            board_forget(&s_board_wait[i]);
            return 1;
        }
    return 0;
}

static DWORD Hook_XamEnumerate(HANDLE h, DWORD flags, void *buf, DWORD buf_len, DWORD *items, DWORD ov)
{
    DWORD slot = (DWORD)h - D4_STATS_ENUM_BASE, i, rc;
    if (slot < D4_STATS_ENUM_SLOTS) {
        const D4StatsEnum *e = &s_stats_enum[slot];
        if (!buf || buf_len < e->size) return 0x7Au;
        if (ov && e->specs == 1u && e->type != 3u && !board_local(e->view[0])) {
            boards_cancel(ov);
            for (i = 0; i < D4_MAX_BOARD_READS && s_board_wait[i].ov; i++) {}
            if (i < D4_MAX_BOARD_READS) {
                D4BoardWait *w = &s_board_wait[i];
                w->e = *e;
                w->buf = (DWORD)buf;
                w->buf_len = buf_len;
                if (board_ask(w, 0)) {
                    ((volatile DWORD *)ov)[0] = 0x3E5u;
                    ((volatile DWORD *)ov)[1] = 0u;
                    ((volatile DWORD *)ov)[6] = 0u;
                    w->ov = ov;
                    return 0x3E5u;
                }
            }
            complete_overlapped(ov, 0x80004005u);        /* no connection: the game says so itself */
            return 0x3E5u;
        }
        rc = stats_enum_own(e, (d4_u8 *)buf, buf_len);
        if (items) *items = rc == 0u ? 1u : 0u;
        if (ov) {
            complete_overlapped(ov, rc);
            return 0x3E5u;
        }
        return rc;
    }
    return ((XamEnumFn)Tramp_XamEnumerate)(h, flags, buf, buf_len, items, ov);
}

/* ---- Virtual NetDll_* Hooks (DOA4 game socket -> D4RM UDP Relay) ---- */
#define D4_VIRT_SOCKET ((SOCKET)0xD4501000u)
static int s_last_wsa_err = 0;

static DWORD Hook_NetDll_XNetStartup(DWORD caller, void *params) { (void)caller; (void)params; return 0u; }
static DWORD Hook_NetDll_WSAStartup(DWORD caller, DWORD ver, void *wsa)
{
    (void)caller; (void)ver;
    if (wsa) memset(wsa, 0, sizeof(WSADATA));
    return 0u;
}
static DWORD Hook_NetDll_XNetRandom(DWORD caller, d4_u8 *buf, DWORD len)
{
    (void)caller;
    d4_360_rand_bytes(NULL, buf, len);
    return 0u;
}
static DWORD Hook_NetDll_XNetLogonGetTitleID(void) { return D4_DOA4_TITLE_ID; }

static DWORD Hook_NetDll_XNetGetTitleXnAddr(DWORD caller, d4_u8 *out36)
{
    d4_u32 self_n;
    (void)caller;
    if (!out36) return 0u;
    EnterCriticalSection(&g_d4_cs);
    self_n = g_d4_proto.self_number ? g_d4_proto.self_number : 1u;
    LeaveCriticalSection(&g_d4_cs);
    d4_xnaddr_of(self_n, out36);
    return 0xE4u; /* STATIC | GATEWAY | DNS | ONLINE */
}

static DWORD Hook_NetDll_XNetXnAddrToInAddr(DWORD caller, const d4_u8 *xnaddr, const void *xid, d4_u32 *in_addr_out)
{
    d4_u32 n = 0;
    int ok;
    (void)caller; (void)xid;
    if (!xnaddr || !in_addr_out) return 1u;
    if (!d4_number_of_xnaddr(xnaddr, &n)) return 1u;
    EnterCriticalSection(&g_d4_cs);
    ok = is_known_player_number(n);
    LeaveCriticalSection(&g_d4_cs);
    if (!ok) return 1u;
    *in_addr_out = d4_game_addr_of(n); /* Xbox 360 is big-endian == network order */
    return 0u;
}

static DWORD Hook_NetDll_XNetInAddrToXnAddr(DWORD caller, d4_u32 in_addr_val, d4_u8 *xnaddr_out, void *xid)
{
    d4_u32 n = 0;
    int ok;
    (void)caller; (void)xid;
    if (!xnaddr_out) return 1u;
    if (!d4_number_of_game_addr(in_addr_val, &n)) return 1u;
    EnterCriticalSection(&g_d4_cs);
    ok = is_known_player_number(n);
    LeaveCriticalSection(&g_d4_cs);
    if (!ok) return 1u;
    d4_xnaddr_of(n, xnaddr_out);
    return 0u;
}

static SOCKET Hook_NetDll_socket(DWORD caller, int af, int type, int proto)
{
    (void)caller; (void)af; (void)type; (void)proto;
    s_last_wsa_err = 0;
    return D4_VIRT_SOCKET;
}
static int Hook_NetDll_closesocket(DWORD caller, SOCKET s) { (void)caller; (void)s; s_last_wsa_err = 0; return 0; }
static int Hook_NetDll_ioctlsocket(DWORD caller, SOCKET s, long cmd, u_long *argp)
{
    (void)caller; (void)s; (void)cmd; (void)argp;
    s_last_wsa_err = 0;
    return 0;
}
static int Hook_NetDll_bind(DWORD caller, SOCKET s, const void *addr, int len)
{
    (void)caller; (void)s; (void)addr; (void)len;
    s_last_wsa_err = 0;
    return 0;
}
static int Hook_NetDll_WSAGetLastError(void) { return s_last_wsa_err; }

static int Hook_NetDll_sendto(DWORD caller, SOCKET s, const d4_u8 *buf, int len, int flags,
                              const struct sockaddr_in *to, int tolen)
{
    d4_u32 dest_num = 0;
    (void)caller; (void)s; (void)flags;
    s_last_wsa_err = 0;
    if (!buf || len <= 0 || !to || tolen < 8) return len > 0 ? len : 0;
    if (d4_number_of_game_addr((d4_u32)to->sin_addr.s_addr, &dest_num)) {
        EnterCriticalSection(&g_d4_cs);
        d4_proto_send_game(&g_d4_proto, dest_num, buf, (size_t)len);
        LeaveCriticalSection(&g_d4_cs);
    }
    return len; /* Always report len sent so DOA4 never falsely drops a member */
}

static int Hook_NetDll_recvfrom(DWORD caller, SOCKET s, d4_u8 *buf, int len, int flags,
                                struct sockaddr_in *from, int *fromlen)
{
    d4_u32 from_num = 0;
    size_t got = 0;
    (void)caller; (void)s; (void)flags;

    if (!buf || len <= 0) {
        s_last_wsa_err = WSAEWOULDBLOCK;
        return -1;
    }

    for (;;) {
        int have;
        d4_u32 nm_members = 0;
        d4_u64 nm_ids[4];
        size_t i;

        EnterCriticalSection(&g_d4_cs);
        have = d4_proto_recv_game(&g_d4_proto, &from_num, buf, (size_t)len, &got);
        LeaveCriticalSection(&g_d4_cs);
        if (!have) {
            s_last_wsa_err = WSAEWOULDBLOCK;
            return -1;
        }

        /* Protect retail executable from malformed start packets & PC delay markers (>10) */
        nm_members = d4_get_be32((const d4_u8 *)(D4_ADDR_NETMATCH + 4u));
        for (i = 0; i < 4u; i++) {
            nm_ids[i] = d4_get_be64((const d4_u8 *)(D4_ADDR_NETMATCH + 24u + i * 8u));
        }
        if (!d4_game_may_take(buf, got, nm_members, nm_ids)) {
            continue; /* drop unsafe packet and try next */
        }

        if (from && fromlen && *fromlen >= 16) {
            memset(from, 0, 16);
            from->sin_family = AF_INET;
            from->sin_port = D4_GAME_PORT;
            from->sin_addr.s_addr = d4_game_addr_of(from_num);
            *fromlen = 16;
        }
        s_last_wsa_err = 0;
        return (int)got;
    }
}

static DWORD Hook_NetDll_XNetQosListen(DWORD caller, const d4_u8 *xnkid, const d4_u8 *data,
                                       DWORD data_size, DWORD bps, DWORD flags)
{
    (void)caller; (void)xnkid; (void)bps;
    if ((flags & 0x04u) != 0u && data != NULL && data_size > 0u) {
        EnterCriticalSection(&g_d4_cs);
        if (g_d4_proto.has_room && g_d4_proto.hosting) {
            d4_proto_set_hosted_qos(&g_d4_proto, data, data_size);
        }
        LeaveCriticalSection(&g_d4_cs);
    }
    return 0u;
}

static DWORD Hook_NetDll_XNetQosLookup(DWORD caller, DWORD cina, const d4_u32 *apxna, const d4_u32 *apxnkid,
                                       const d4_u32 *apxnkey, DWORD cina_gw, const void *aina_gw,
                                       const void *adw_svc, DWORD cprobes, DWORD bps, DWORD flags,
                                       HANDLE hEvent, void **ppxnqos)
{
    size_t slot_idx, i;
    D4QosSlot *sl = NULL;
    DWORD data_off;
    (void)caller; (void)apxnkey; (void)cina_gw; (void)aina_gw; (void)adw_svc; (void)bps; (void)flags;

    if (!ppxnqos || cina == 0u || cina > 32u) return 10013u;
    for (slot_idx = 0; slot_idx < D4_QOS_SLOTS; slot_idx++) {
        if (!s_qos_pool[slot_idx].used) { sl = &s_qos_pool[slot_idx]; break; }
    }
    if (!sl) return 10013u;

    memset(sl, 0, sizeof *sl);
    sl->used = 1;
    sl->count = cina;
    d4_put_be32(sl->buf + 0, cina);
    d4_put_be32(sl->buf + 4, 0u); /* 0 pending so game finishes immediately */
    data_off = 8u + cina * 0x18u;

    EnterCriticalSection(&g_d4_cs);
    for (i = 0; i < cina; i++) {
        d4_u8 *info = sl->buf + 8u + i * 0x18u;
        const D4RoomEntry *re = NULL;
        d4_u32 pnum = 0, ping_ms = 40u;
        d4_u8 iflags = 0x01u | 0x02u; /* COMPLETE | CONTACTED */

        if (apxna && apxna[i]) {
            d4_number_of_xnaddr((const d4_u8 *)apxna[i], &pnum);
        }
        sl->player_nums[i] = pnum;
        if (apxnkid && apxnkid[i]) {
            re = find_cached_room((const d4_u8 *)apxnkid[i]);
        }
        if (pnum && d4_proto_peer_ping_ms(&g_d4_proto, pnum, &ping_ms)) {
            /* measured live peer RTT */
        } else if (re && re->host_rtt_ms > 0u) {
            d4_u32 srv_ms = 0;
            d4_proto_server_rtt_ms(&g_d4_proto, &srv_ms);
            ping_ms = (d4_u32)re->host_rtt_ms + srv_ms;
        }
        if (ping_ms < 1u) ping_ms = 1u;
        if (ping_ms > 999u) ping_ms = 999u;

        info[0] = iflags;
        d4_put_be16(info + 2, (d4_u16)(cprobes ? cprobes : 4u));
        d4_put_be16(info + 4, (d4_u16)(cprobes ? cprobes : 4u));
        d4_put_be16(info + 12, (d4_u16)ping_ms);
        d4_put_be16(info + 14, (d4_u16)ping_ms);
        d4_put_be32(info + 16, 5u * 1024u * 1024u);
        d4_put_be32(info + 20, 5u * 1024u * 1024u);

        if (re && re->qos_len > 0u && data_off + re->qos_len <= D4_QOS_BYTES) {
            info[0] = (d4_u8)(iflags | 0x08u); /* DATA_RECEIVED */
            d4_put_be16(info + 6, (d4_u16)re->qos_len);
            d4_put_be32(info + 8, (d4_u32)(sl->buf + data_off));
            memcpy(sl->buf + data_off, re->qos, re->qos_len);
            data_off += (DWORD)re->qos_len;
        }
    }
    LeaveCriticalSection(&g_d4_cs);

    *ppxnqos = sl->buf;
    if (hEvent) SetEvent(hEvent);
    return 0u;
}

static DWORD Hook_NetDll_XNetQosRelease(DWORD caller, void *qos)
{
    size_t i;
    for (i = 0; i < D4_QOS_SLOTS; i++) {
        if (s_qos_pool[i].used && qos == (void *)s_qos_pool[i].buf) {
            s_qos_pool[i].used = 0;
            return 0u;
        }
    }
    return ((XNetQosRelFn)Tramp_XNetQosRelease)(caller, qos);
}

/* ---- Frame Top Hook (sub_824F4498): drives async completions, Live notif, & QoS refresh ---- */
static void Hook_FrameTop(double dt)
{
    size_t i;
    s_frame_counter++;

    /* Deliver Live sign-in + connection notifications once TCP WELCOME is complete */
    if (!s_live_notif_sent && g_d4_online_ready && s_listener_cnt > 0u) {
        for (i = 0; i < s_listener_cnt; i++) {
            if ((s_listeners[i].mask & 0x2u) != 0u) {
                s_live_notif_sent = 1;
                push_notif(0xAu, 1u);
                push_notif(0x02000001u, 0x001510F0u);
                break;
            }
        }
    }

    /* Delayed SigninUI completion */
    if (s_signin_ui_pending && s_frame_counter >= s_signin_ui_due_frame) {
        s_signin_ui_pending = 0;
        push_notif(0xAu, 1u);
        push_notif(0x9u, 0u);
    }

    boards_step();

    /* Poll pending async XMsg operations */
    for (i = 0; i < 16u; i++) {
        D4AsyncOp *op = &s_async_ops[i];
        if (!op->used) continue;
        if (op->kind == D4_ASYNC_IMMEDIATE) {
            if (s_frame_counter >= op->due_frame) {
                DWORD ov = op->ov_addr, rc = op->result_code;
                op->used = 0;
                complete_overlapped(ov, rc);
            }
        } else if (op->kind == D4_ASYNC_CREATE) {
            int done = 0, fell_back = 0;
            d4_u8 st = 0xFFu;
            d4_u8 final_sid[8];
            d4_u32 self_n = 1u;
            memset(final_sid, 0, sizeof final_sid);
            EnterCriticalSection(&g_d4_cs);
            if (g_d4_proto.req_create.done) {
                done = 1;
                st = g_d4_proto.req_create.status;
                memcpy(final_sid, g_d4_proto.req_create.sid, 8u);
                fell_back = g_d4_proto.claim.fell_back;
                self_n = g_d4_proto.self_number ? g_d4_proto.self_number : 1u;
                g_d4_proto.req_create.done = 0;
            }
            LeaveCriticalSection(&g_d4_cs);
            if (done) {
                DWORD ov = op->ov_addr;
                d4_u32 cobj = op->create_obj;
                DWORD info_p = op->create_info_ptr;
                DWORD nonce_p = op->create_nonce_ptr;
                d4_u8 nonce[8];
                int is_claim = op->is_claim;
                d4_u8 orig_sid[8];
                D4SessEntry *se;
                memcpy(nonce, op->create_nonce, 8u);
                memcpy(orig_sid, op->claim_orig_sid, 8u);
                op->used = 0;
                if (st == 0u) {
                    d4_u8 xn[36];
                    size_t j;
                    d4_xnaddr_of(self_n, xn);
                    if (info_p) {
                        d4_u8 *info = (d4_u8 *)info_p;
                        memcpy(info + 0, final_sid, 8u);
                        memcpy(info + 8, xn, 36u);
                        for (j = 0u; j < 16u; j++) info[44u + j] = (d4_u8)j;
                    }
                    if (nonce_p) memcpy((d4_u8 *)nonce_p, nonce, 8u);
                    se = find_session(cobj);
                    if (se) memcpy(se->sid, final_sid, 8u);
                    if (is_claim) mark_joined_sessions_left(cobj, orig_sid);
                    d4_360_log("XSessionCreate HOST ok (claim=%d fell_back=%d)", is_claim, fell_back);
                } else {
                    if (is_claim && fell_back) mark_joined_sessions_left(cobj, orig_sid);
                    se = find_session(cobj);
                    if (se) se->used = 0;
                    if (s_room_alpha && st == D4_STATUS_REFUSED) {
                        InterlockedExchange(&s_alpha_refused, 1);
                        InterlockedExchange(&s_host_alpha, 0);
                    }
                    d4_360_log("XSessionCreate HOST failed status=%u (claim=%d)", (unsigned)st, is_claim);
                }
                complete_overlapped(ov, st == 0u ? 0u : 0x80004005u);
            }
        } else if (op->kind == D4_ASYNC_JOIN) {
            int done = 0;
            d4_u8 st = 0xFFu;
            EnterCriticalSection(&g_d4_cs);
            if (g_d4_proto.req_join.done) {
                done = 1;
                st = g_d4_proto.req_join.status;
                if (st == 0u) {
                    const D4RoomEntry *e = find_cached_room(g_d4_proto.req_join.sid);
                    InterlockedExchange(&s_room_alpha, e && record_alpha(e->record, e->record_len));
                }
                g_d4_proto.req_join.done = 0;
            }
            LeaveCriticalSection(&g_d4_cs);
            if (done) {
                DWORD ov = op->ov_addr;
                d4_u32 jobj = op->create_obj;
                op->used = 0;
                if (st != 0u) {
                    D4SessEntry *se = find_session(jobj);
                    if (se) se->used = 0;
                }
                complete_overlapped(ov, st == 0u ? 0u : 0x80004005u);
            }
        } else if (op->kind == D4_ASYNC_SEARCH) {
            int done = 0;
            DWORD rc = 0u;
            EnterCriticalSection(&g_d4_cs);
            if (g_d4_proto.req_search.done) {
                done = 1;
                s_cached_room_cnt = g_d4_proto.req_search.count;
                if (s_cached_room_cnt > D4_MAX_SEARCH_ROOMS) s_cached_room_cnt = D4_MAX_SEARCH_ROOMS;
                if (s_cached_room_cnt > 0u) {
                    memcpy(s_cached_rooms, g_d4_proto.req_search.entries,
                           s_cached_room_cnt * sizeof(D4RoomEntry));
                }
                g_d4_proto.req_search.done = 0;
                rc = write_search_results(op->results_ptr, op->results_size, op->num_results,
                                          s_cached_rooms, s_cached_room_cnt, 0);
            }
            LeaveCriticalSection(&g_d4_cs);
            if (done) {
                DWORD ov = op->ov_addr;
                op->used = 0;
                complete_overlapped(ov, rc);
            }
        }
    }

    if ((s_frame_counter & 15u) == 0u) {
        refresh_qos_rtts();
    }

    ((FrameTopFn)Tramp_FrameTop)(dt);
}

/* ---- Live 0xFFB4 Fight-State Desync Hook (sub_82334C60 at return addr 0x82403F4C) ---- */
static d4_u32 s_last_desync_tick = 0xFFFFFFFFu;
static d4_u64 s_last_desync_mid  = 0u;

static void Hook_MtReseed(DWORD mt_addr, DWORD seed)
{
    DWORD ra = (DWORD)_ReturnAddress();
    if (ra == D4_ADDR_FIGHT_SITE_RA && mt_addr == D4_ADDR_MT_MAIN) {
        d4_u32 nm_state = d4_get_be32((const d4_u8 *)(D4_ADDR_NETMATCH + 0u));
        if (nm_state == 3u) {
            d4_u32 tick = d4_get_be32((const d4_u8 *)(D4_ADDR_NETMATCH + 64u));
            d4_u64 mid  = d4_get_be64((const d4_u8 *)(D4_ADDR_NETMATCH + 8u));
            if (mid != s_last_desync_mid) {
                s_last_desync_mid = mid;
                s_last_desync_tick = 0xFFFFFFFFu;
            }
            if (tick > 0u && (tick % D4_DESYNC_EVERY_TICKS) == 0u && tick != s_last_desync_tick) {
                d4_u32 members = d4_get_be32((const d4_u8 *)(D4_ADDR_NETMATCH + 4u));
                d4_u32 cap = members < 4u ? members : 4u;
                d4_u32 i;
                int is_fighter = 0;
                for (i = 0; i < cap; i++) {
                    if (d4_get_be64((const d4_u8 *)(D4_ADDR_NETMATCH + 24u + i * 8u)) == g_d4_proto.self_xuid) {
                        is_fighter = 1;
                        break;
                    }
                }
                if (is_fighter) {
                    D4DesyncCheck chk;
                    s_last_desync_tick = tick;
                    chk.match_key = d4_desync_match_key(mid);
                    chk.tick = tick;
                    chk.state = d4_compute_fight_state_hash((const d4_u8 *)D4_ADDR_SIDE0,
                                                            (const d4_u8 *)D4_ADDR_SIDE1,
                                                            (const d4_u8 *)D4_ADDR_MT_MAIN);
                    EnterCriticalSection(&g_d4_cs);
                    d4_proto_note_and_send_desync(&g_d4_proto, &chk);
                    LeaveCriticalSection(&g_d4_cs);
                }
            }
        }
    }
    ((MtReseedFn)Tramp_MtReseed)(mt_addr, seed);
}

/* ---- Host Migration Hooks (sub_8242CCD0 same-SID 0x0C, sub_8242D1B0 wait-list prune) ---- */
static void Hook_MigPacket0C(DWORD pkt, DWORD from_in_addr, DWORD len)
{
    int update_host_addr = 0;
    d4_u32 mgr = 0u;
    d4_u32 host_num = 0u;

    if (g_d4_online_ready && pkt != 0u && len >= 58u && len <= 1210u) {
        mgr = d4_get_be32((const d4_u8 *)D4_ADDR_MGR_PTR);
        if (mgr != 0u && d4_number_of_game_addr((d4_u32)from_in_addr, &host_num)) {
            if (d4_should_update_migrated_host_addr((const d4_u8 *)pkt, (size_t)len,
                                                    (d4_u32)from_in_addr,
                                                    d4_get_be64((const d4_u8 *)(mgr + 32u)),
                                                    d4_get_be32((const d4_u8 *)(mgr + 468u)),
                                                    d4_get_be32((const d4_u8 *)(mgr + 472u)),
                                                    d4_get_be32((const d4_u8 *)(mgr + 100u)),
                                                    d4_get_be32((const d4_u8 *)(mgr + 96u)))) {
                update_host_addr = 1;
            }
        }
    }

    ((MigPacket0CFn)Tramp_MigPacket0C)(pkt, from_in_addr, len);

    if (update_host_addr) {
        d4_u32 old_addr = d4_get_be32((const d4_u8 *)(mgr + 104u));
        d4_u8 xn[36];
        d4_u32 count, i;
        d4_put_be32((d4_u8 *)(mgr + 104u), (d4_u32)from_in_addr);
        d4_xnaddr_of(host_num, xn);
        memcpy((d4_u8 *)(mgr + 40u), xn, 36u);
        count = d4_get_be32((const d4_u8 *)D4_ADDR_MEM_LIST_COUNT);
        if (count > 16u) count = 16u;
        for (i = 0u; i < count; i++) {
            d4_u32 entry = D4_ADDR_MEM_LIST_BASE + i * 396u;
            d4_put_be32((d4_u8 *)(entry + 384u), 0u);
            d4_put_be32((d4_u8 *)(entry + 388u), 0u);
            d4_put_be32((d4_u8 *)(entry + 392u), 0u);
        }
        if (old_addr != (d4_u32)from_in_addr) {
            d4_360_log("same-SID 0x0C migration: guest host in_addr 0x%08X -> 0x%08X (player %u)",
                       (unsigned)old_addr, (unsigned)from_in_addr, (unsigned)host_num);
        }
    }
}

static void Hook_RosterRemove(d4_u64 a0, d4_u64 removed_xuid)
{
    ((RosterRemoveFn)Tramp_RosterRemove)(a0, removed_xuid);
    if (g_d4_online_ready && removed_xuid != 0u) {
        d4_u32 mgr = d4_get_be32((const d4_u8 *)D4_ADDR_MGR_PTR);
        if (mgr != 0u && d4_get_be32((const d4_u8 *)(mgr + 4264u)) == 6u) {
            ((WaitlistPruneFn)D4_ADDR_WAITLIST_PRUNE)(removed_xuid);
        }
    }
}

/* ---- Unranked Match Attestation Hooks (sub_823E95E0 / sub_823E98D8) ---- */
typedef struct {
    int    valid;
    d4_u8  sid[8];
    d4_u32 match_seq;
    d4_u8  local_team;
} D4ActiveMatch;

static D4ActiveMatch s_active_match;
static d4_u32        s_next_match_seq = 0u;

static d4_u64 roster_xuid_for_slot(d4_u8 slot, d4_u8 side0, int tag,
                                   d4_u8 side0_human_tag, d4_u32 roster_count)
{
    d4_u32 idx = 0u;
    if ((slot & 1u) != side0) {
        idx = (tag && side0_human_tag != 0u) ? 2u : 1u;
    }
    if ((slot & 2u) != 0u) {
        idx++;
    }
    if (idx >= roster_count) return 0u;
    return d4_get_be64((const d4_u8 *)(D4_ADDR_ROSTER_BASE + idx * 12u));
}

static void append_team_xuid(d4_u64 team[2], d4_u8 *cnt, d4_u64 xuid)
{
    d4_u8 i;
    if (xuid == 0u || *cnt >= 2u) return;
    for (i = 0u; i < *cnt; i++) {
        if (team[i] == xuid) return;
    }
    team[*cnt] = xuid;
    (*cnt)++;
}

static int teams_are_disjoint(const d4_u64 *a, d4_u8 na, const d4_u64 *b, d4_u8 nb)
{
    d4_u8 i, j;
    if (na == 0u || nb == 0u || na > 2u || nb > 2u) return 0;
    for (i = 0u; i < na; i++) {
        for (j = 0u; j < nb; j++) {
            if (a[i] == b[j]) return 0;
        }
    }
    return 1;
}

static void Hook_MatchStart(void)
{
    d4_s32 leader_state;
    d4_u32 mgr;
    int has_room = 0;
    d4_u8 sid[8];
    d4_u8 local_team = 0xFFu;
    d4_u8 s, side0, team0_tag, team1_tag, side0_human_tag, track, mode, rounds;
    d4_u32 roster_count, seq;
    int tag;
    d4_u64 team_a[2], team_b[2];
    d4_u8 na = 0u, nb = 0u;

    ((VoidFn)Tramp_MatchStart)();

    if (!g_d4_online_ready) return;

    leader_state = (d4_s32)d4_get_be32((const d4_u8 *)D4_ADDR_LOCAL_LEADER_STATE);
    mgr = d4_get_be32((const d4_u8 *)D4_ADDR_MGR_PTR);
    EnterCriticalSection(&g_d4_cs);
    has_room = g_d4_proto.has_room;
    if (has_room) memcpy(sid, g_d4_proto.room_sid, 8u);
    LeaveCriticalSection(&g_d4_cs);

    if (leader_state == -1 || !has_room || mgr == 0u) {
        EnterCriticalSection(&g_d4_cs);
        memset(&s_active_match, 0, sizeof s_active_match);
        LeaveCriticalSection(&g_d4_cs);
        return;
    }

    for (s = 0u; s < 4u; s++) {
        if (*(const d4_u8 *)(D4_ADDR_SLOT_TO_PAD + s) != 0xFFu) {
            local_team = (d4_u8)(s & 1u);
            break;
        }
    }
    if (local_team > 1u) {
        EnterCriticalSection(&g_d4_cs);
        memset(&s_active_match, 0, sizeof s_active_match);
        LeaveCriticalSection(&g_d4_cs);
        return;
    }

    side0 = (d4_u8)((*(const d4_u8 *)D4_ADDR_ROSTER_SIDE0) & 1u);
    roster_count = d4_get_be32((const d4_u8 *)D4_ADDR_ROSTER_COUNT);
    tag = (*(const d4_u8 *)D4_ADDR_MATCH_TAG_FLAG) != 0u;
    team0_tag = *(const d4_u8 *)D4_ADDR_TEAM_HUMAN_TAG;
    team1_tag = *(const d4_u8 *)(D4_ADDR_TEAM_HUMAN_TAG + 1u);
    side0_human_tag = (side0 == 0u) ? team0_tag : team1_tag;

    append_team_xuid(team_a, &na, roster_xuid_for_slot(0u, side0, tag, side0_human_tag, roster_count));
    if (tag && team0_tag != 0u) {
        append_team_xuid(team_a, &na, roster_xuid_for_slot(2u, side0, tag, side0_human_tag, roster_count));
    }
    append_team_xuid(team_b, &nb, roster_xuid_for_slot(1u, side0, tag, side0_human_tag, roster_count));
    if (tag && team1_tag != 0u) {
        append_team_xuid(team_b, &nb, roster_xuid_for_slot(3u, side0, tag, side0_human_tag, roster_count));
    }

    if (!teams_are_disjoint(team_a, na, team_b, nb)) {
        EnterCriticalSection(&g_d4_cs);
        memset(&s_active_match, 0, sizeof s_active_match);
        LeaveCriticalSection(&g_d4_cs);
        return;
    }

    track = (d4_get_be32((const d4_u8 *)(mgr + D4_OFF_MGR_TRACK)) != 0u) ? 1u : 0u;
    mode = *(const d4_u8 *)D4_ADDR_MATCH_MODE;
    rounds = (d4_u8)(((*(const d4_u8 *)D4_ADDR_MATCH_ROUNDS_RAW) & 0x7Fu) + 1u);
    if (rounds < 1u) rounds = 1u;
    if (rounds > 5u) rounds = 5u;

    EnterCriticalSection(&g_d4_cs);
    s_next_match_seq++;
    if (s_next_match_seq == 0u) s_next_match_seq = 1u;
    seq = s_next_match_seq;
    s_active_match.valid = 1;
    memcpy(s_active_match.sid, sid, 8u);
    s_active_match.match_seq = seq;
    s_active_match.local_team = local_team;
    d4_proto_match_start(&g_d4_proto, sid, seq, track, mode, rounds, team_a, na, team_b, nb);
    LeaveCriticalSection(&g_d4_cs);

    d4_360_log("MATCH_START seq=%u track=%u mode=%u rounds=%u team_a=%u team_b=%u",
               (unsigned)seq, (unsigned)track, (unsigned)mode, (unsigned)rounds,
               (unsigned)na, (unsigned)nb);
}

static void Hook_MatchEnd(void)
{
    d4_u32 active_flag, drop_mask, remote_abort;
    d4_s32 leader_state;
    d4_u8 winner_side;
    D4ActiveMatch info;

    if (!g_d4_online_ready) {
        ((VoidFn)Tramp_MatchEnd)();
        return;
    }

    /* Snapshot globals BEFORE sub_823E98D8 clears active_flag (0x831A5FA4) */
    active_flag  = d4_get_be32((const d4_u8 *)D4_ADDR_MATCH_ACTIVE_FLAG);
    leader_state = (d4_s32)d4_get_be32((const d4_u8 *)D4_ADDR_LOCAL_LEADER_STATE);
    drop_mask    = d4_get_be32((const d4_u8 *)D4_ADDR_MATCH_DROP_MASK);
    remote_abort = d4_get_be32((const d4_u8 *)D4_ADDR_MATCH_REMOTE_ABORT);
    winner_side  = *(const d4_u8 *)D4_ADDR_MATCH_WINNER_SIDE;

    memset(&info, 0, sizeof info);
    if (active_flag != 0u) {
        EnterCriticalSection(&g_d4_cs);
        info = s_active_match;
        memset(&s_active_match, 0, sizeof s_active_match);
        LeaveCriticalSection(&g_d4_cs);
    }

    ((VoidFn)Tramp_MatchEnd)();

    if (active_flag != 0u && leader_state != -1 && info.valid) {
        int forfeit_by_other = ((drop_mask & 1u) != 0u) || (remote_abort != 0u);
        int draw = !forfeit_by_other && (winner_side >= 2u);
        int local_won = !forfeit_by_other && !draw && (winner_side == info.local_team);
        d4_u8 outcome = d4_build_match_outcome(info.local_team, local_won, draw, forfeit_by_other, 0);
        if (outcome != 0u) {
            EnterCriticalSection(&g_d4_cs);
            d4_proto_match_result(&g_d4_proto, info.sid, info.match_seq, outcome);
            LeaveCriticalSection(&g_d4_cs);
            d4_360_log("MATCH_RESULT seq=%u outcome=%u", (unsigned)info.match_seq, (unsigned)outcome);
        }
    }
}

/* ---- All 17 Retail Stages Online Hooks (0x82537458, 0x82524490, 0x82524540, 0x82537350, 0x82523A38) ---- */
static int in_online_room(void)
{
    int in_room;
    if (!g_d4_online_ready) return 0;
    EnterCriticalSection(&g_d4_cs);
    in_room = g_d4_proto.has_room;
    LeaveCriticalSection(&g_d4_cs);
    return in_room;
}

static DWORD Hook_StageListInit(DWORD init_stage)
{
    DWORD ret;
    d4_u8 *tbl;
    d4_u8 *tatami_flags;
    d4_u8 *biolab_flags;
    d4_u8 saved_tatami[4];
    d4_u8 saved_biolab[4];
    d4_u32 opened;
    if (!in_online_room()) {
        return ((StageListInitFn)Tramp_StageListInit)(init_stage);
    }
    /* Open only closed Tag stage flags (do NOT touch 0x82C32AF7 default cursor),
     * and temporarily open all 4 slots of inline Tatami (0x83103214) & Biolab (0x831030DC)
     * flags because online sub_82537458 reads 0x83103214[slot] directly before peer
     * snapshots populate it on a fresh save.
     */
    tbl = (d4_u8 *)D4_ADDR_TAG_STAGE_TABLE;
    tatami_flags = (d4_u8 *)D4_ADDR_TATAMI_FLAGS;
    biolab_flags = (d4_u8 *)D4_ADDR_BIOLAB_FLAGS;
    memcpy(saved_tatami, tatami_flags, 4u);
    memcpy(saved_biolab, biolab_flags, 4u);
    memset(tatami_flags, 1, 4u);
    memset(biolab_flags, 1, 4u);
    opened = d4_open_tag_stage_window(tbl, D4_TAG_STAGE_COUNT);
    ret = ((StageListInitFn)Tramp_StageListInit)(init_stage);
    d4_close_tag_stage_window(tbl, D4_TAG_STAGE_COUNT, opened);
    memcpy(tatami_flags, saved_tatami, 4u);
    memcpy(biolab_flags, saved_biolab, 4u);
    return ret;
}

static DWORD Hook_StageNassau(void)
{
    if (in_online_room()) return 1u;
    return ((StageRule0Fn)Tramp_StageNassau)();
}

static DWORD Hook_StageBiolab(DWORD stage)
{
    if ((stage == 12u || stage == 23u) && in_online_room()) return 1u;
    return ((StageRule1Fn)Tramp_StageBiolab)(stage);
}

static DWORD Hook_StageTatami(void)
{
    if (in_online_room()) return 1u;
    return ((StageRule0Fn)Tramp_StageTatami)();
}

static void Hook_SelectSnapshot(void)
{
    ((VoidFn)Tramp_SelectSnapshot)();
    if (in_online_room()) {
        d4_u8 *snap = (d4_u8 *)D4_ADDR_SELECT_SNAPSHOT;
        snap[25] = 1u; /* Tatami */
        snap[26] = 1u; /* Biolab Core */
        snap[22] = s_room_alpha ? *(volatile d4_u8 *)(0x82C34888u + 16u) : 0u; /* Alpha-152: her number of costumes */
    }
}

static void install_direct_jump(DWORD addr, DWORD hook)
{
    volatile DWORD *p = (volatile DWORD *)addr;
    p[3] = PPC_BCTR;
    p[2] = ppc_mtctr(11);
    p[1] = ppc_ori(11, hook);
    p[0] = ppc_lis(11, hook);
    flush_line(addr);
    flush_line(addr + 12u);
}

/* ---- Install all DOA4 Rev 1 import-thunk & fight hooks ---- */
void d4_360_hooks_install(void)
{
    /* XAM / XMsg / User */
    install_hook(D4_IMP_XNotifyGetNext,          (DWORD)Hook_XNotifyGetNext,               (DWORD)Tramp_XNotifyGetNext);
    install_hook(D4_IMP_XamNotifyCreateListener, (DWORD)Hook_XamNotifyCreateListener,      (DWORD)Tramp_XamNotifyCreate);
    install_hook(D4_IMP_XamUserGetSigninState,   (DWORD)Hook_XamUserGetSigninState,        (DWORD)Tramp_XamUserSigninState);
    install_hook(D4_IMP_XamUserGetXUID,          (DWORD)Hook_XamUserGetXUID,               (DWORD)Tramp_XamUserGetXUID);
    install_hook(D4_IMP_XamUserGetName,          (DWORD)Hook_XamUserGetName,               (DWORD)Tramp_XamUserGetName);
    InterlockedExchange(&s_xam_getname_hooked, 1);
    install_hook(D4_IMP_XamUserCheckPrivilege,   (DWORD)Hook_XamUserCheckPrivilege,        (DWORD)Tramp_XamUserCheckPriv);
    install_hook(D4_IMP_XamShowSigninUI,         (DWORD)Hook_XamShowSigninUI,              (DWORD)Tramp_XamShowSigninUI);
    install_hook(D4_IMP_XamUserCreateStatsEnum,  (DWORD)Hook_XamUserCreateStatsEnumerator, (DWORD)Tramp_XamStatsEnum);
    install_hook(D4_IMP_XamEnumerate,            (DWORD)Hook_XamEnumerate,                 (DWORD)Tramp_XamEnumerate);
    install_hook(D4_IMP_XMsgStartIORequest,      (DWORD)Hook_XMsgStartIORequest,           (DWORD)Tramp_XMsgStartIO);
    install_hook(D4_IMP_XMsgStartIORequestEx,    (DWORD)Hook_XMsgStartIORequestEx,         (DWORD)Tramp_XMsgStartIOEx);
    install_hook(D4_IMP_XMsgCancelIORequest,     (DWORD)Hook_XMsgCancelIORequest,          (DWORD)Tramp_XMsgCancelIO);
    install_hook(D4_IMP_XMsgInProcessCall,       (DWORD)Hook_XMsgInProcessCall,            (DWORD)Tramp_XMsgInProcess);

    /* NetDll_* virtual game socket & QoS */
    install_hook(D4_IMP_NetDll_XNetQosRelease,   (DWORD)Hook_NetDll_XNetQosRelease,        (DWORD)Tramp_XNetQosRelease);
    install_direct_jump(D4_IMP_NetDll_XNetStartup,       (DWORD)Hook_NetDll_XNetStartup);
    install_direct_jump(D4_IMP_NetDll_XNetRandom,        (DWORD)Hook_NetDll_XNetRandom);
    install_direct_jump(D4_IMP_NetDll_XNetXnAddrToInAddr,(DWORD)Hook_NetDll_XNetXnAddrToInAddr);
    install_direct_jump(D4_IMP_NetDll_XNetInAddrToXnAddr,(DWORD)Hook_NetDll_XNetInAddrToXnAddr);
    install_direct_jump(D4_IMP_NetDll_XNetQosListen,     (DWORD)Hook_NetDll_XNetQosListen);
    install_direct_jump(D4_IMP_NetDll_XNetQosLookup,     (DWORD)Hook_NetDll_XNetQosLookup);
    install_direct_jump(D4_IMP_NetDll_XNetGetTitleXnAddr,(DWORD)Hook_NetDll_XNetGetTitleXnAddr);
    install_direct_jump(D4_IMP_NetDll_WSAStartup,        (DWORD)Hook_NetDll_WSAStartup);
    install_direct_jump(D4_IMP_NetDll_socket,            (DWORD)Hook_NetDll_socket);
    install_direct_jump(D4_IMP_NetDll_closesocket,       (DWORD)Hook_NetDll_closesocket);
    install_direct_jump(D4_IMP_NetDll_ioctlsocket,       (DWORD)Hook_NetDll_ioctlsocket);
    install_direct_jump(D4_IMP_NetDll_bind,              (DWORD)Hook_NetDll_bind);
    install_direct_jump(D4_IMP_NetDll_recvfrom,          (DWORD)Hook_NetDll_recvfrom);
    install_direct_jump(D4_IMP_NetDll_sendto,            (DWORD)Hook_NetDll_sendto);
    install_direct_jump(D4_IMP_NetDll_WSAGetLastError,   (DWORD)Hook_NetDll_WSAGetLastError);
    install_direct_jump(D4_IMP_XNetLogonGetTitleID,      (DWORD)Hook_NetDll_XNetLogonGetTitleID);

    /* Frame top, 0xFFB4 fight-hash, host migration, match attestation, & all 17 retail stages */
    install_hook(D4_ADDR_MIG_PKT_0C,      (DWORD)Hook_MigPacket0C,    (DWORD)Tramp_MigPacket0C);
    install_hook(D4_ADDR_ROSTER_REMOVE,   (DWORD)Hook_RosterRemove,   (DWORD)Tramp_RosterRemove);
    install_hook(D4_ADDR_MATCH_START_FN,  (DWORD)Hook_MatchStart,     (DWORD)Tramp_MatchStart);
    install_hook(D4_ADDR_MATCH_END_FN,    (DWORD)Hook_MatchEnd,       (DWORD)Tramp_MatchEnd);
    install_hook(D4_ADDR_STAGE_LIST_INIT, (DWORD)Hook_StageListInit,  (DWORD)Tramp_StageListInit);
    install_hook(D4_ADDR_STAGE_NASSAU,    (DWORD)Hook_StageNassau,    (DWORD)Tramp_StageNassau);
    install_hook(D4_ADDR_STAGE_BIOLAB,    (DWORD)Hook_StageBiolab,    (DWORD)Tramp_StageBiolab);
    install_hook(D4_ADDR_STAGE_TATAMI,    (DWORD)Hook_StageTatami,    (DWORD)Tramp_StageTatami);
    install_hook(D4_ADDR_SELECT_SNAP_FN,  (DWORD)Hook_SelectSnapshot, (DWORD)Tramp_SelectSnapshot);
    install_hook(D4_ADDR_MT_RESEED,       (DWORD)Hook_MtReseed,       (DWORD)Tramp_MtReseed);
    install_hook(D4_ADDR_FRAME_TOP,       (DWORD)Hook_FrameTop,       (DWORD)Tramp_FrameTop);
}
