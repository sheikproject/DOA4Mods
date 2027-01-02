/* DOA4 Crossplay Step 3 - Internal shared header for Xbox 360 plugin files.
 * Plain C89 for VS2010 Xbox 360 XDK (/TC).
 */
#ifndef D4RO_360_INTERNAL_H
#define D4RO_360_INTERNAL_H

#include <xtl.h>
#include "d4ro_types.h"
#include "d4ro_config.h"
#include "d4ro_wire.h"
#include "d4ro_match_guard.h"
#include "d4ro_proto.h"

#define D4_DOA4_TITLE_ID       0x544307D1u
#define D4_ADDR_FRAME_TOP      0x824F4498u
#define D4_EXPECTED_FRAME_W0   0x7D8802A6u /* mflr r12 */
#define D4_ADDR_MT_RESEED      0x82334C60u
#define D4_ADDR_FIGHT_SITE_RA  0x82403F4Cu

/* Verified DOA4 Rev 1 host-migration, match-attestation, & stage-unlock addresses */
#define D4_ADDR_MIG_PKT_0C          0x8242CCD0u
#define D4_ADDR_ROSTER_REMOVE       0x8242D1B0u
#define D4_ADDR_WAITLIST_PRUNE      0x8244B248u
#define D4_ADDR_MGR_PTR             0x82E6EC10u
#define D4_ADDR_MEM_LIST_BASE       0x833F81D0u
#define D4_ADDR_MEM_LIST_COUNT      0x833F9A90u

#define D4_ADDR_MATCH_START_FN      0x823E95E0u
#define D4_ADDR_MATCH_END_FN        0x823E98D8u
#define D4_OFF_MGR_TRACK            0x01DCu
#define D4_ADDR_MATCH_MODE          0x833FBF6Cu
#define D4_ADDR_MATCH_ROUNDS_RAW    0x833FBF6Eu
#define D4_ADDR_ROSTER_SIDE0        0x833FBF9Du
#define D4_ADDR_ROSTER_COUNT        0x833FBFA2u
#define D4_ADDR_ROSTER_BASE         0x833FBFA6u
#define D4_ADDR_MATCH_TAG_FLAG      0x8303683Au
#define D4_ADDR_TEAM_HUMAN_TAG      0x830318F0u
#define D4_ADDR_SLOT_TO_PAD         0x830B8C80u
#define D4_ADDR_LOCAL_LEADER_STATE  0x830AD344u
#define D4_ADDR_MATCH_ACTIVE_FLAG   0x831A5FA4u
#define D4_ADDR_MATCH_DROP_MASK     0x830C1B70u
#define D4_ADDR_MATCH_REMOTE_ABORT  0x831A5F98u
#define D4_ADDR_MATCH_WINNER_SIDE   0x830366A5u

#define D4_ADDR_STAGE_LIST_INIT     0x82537458u
#define D4_ADDR_STAGE_NASSAU        0x82524490u
#define D4_ADDR_STAGE_BIOLAB        0x82524540u
#define D4_ADDR_STAGE_TATAMI        0x82537350u
#define D4_ADDR_SELECT_SNAP_FN      0x82523A38u
#define D4_ADDR_TAG_STAGE_TABLE     0x82C32AF8u
#define D4_ADDR_BIOLAB_FLAGS        0x831030DCu
#define D4_ADDR_TATAMI_FLAGS        0x83103214u
#define D4_ADDR_SELECT_SNAPSHOT     0x831035B0u

/* Verified DOA4 Rev 1 import thunk addresses (16-byte 4-insn thunks) */
#define D4_IMP_XNotifyGetNext             0x82B5E00Cu
#define D4_IMP_XMsgStartIORequest         0x82B5E0ACu
#define D4_IMP_XamUserGetName             0x82B5E0BCu
#define D4_IMP_XamUserGetSigninState      0x82B5E0CCu
#define D4_IMP_XamUserCheckPrivilege      0x82B5E0ECu
#define D4_IMP_XamUserCreateStatsEnum     0x82B5E0FCu
#define D4_IMP_XamUserGetXUID             0x82B5E11Cu
#define D4_IMP_XamShowSigninUI            0x82B5E12Cu
#define D4_IMP_XMsgCancelIORequest        0x82B5E1CCu
#define D4_IMP_XamNotifyCreateListener    0x82B5E1DCu
#define D4_IMP_NetDll_XNetStartup         0x82B5E99Cu
#define D4_IMP_NetDll_XNetRandom          0x82B5E9ACu
#define D4_IMP_NetDll_XNetXnAddrToInAddr  0x82B5E9BCu
#define D4_IMP_NetDll_XNetInAddrToXnAddr  0x82B5E9CCu
#define D4_IMP_NetDll_XNetQosListen       0x82B5E9DCu
#define D4_IMP_NetDll_XNetQosLookup       0x82B5E9ECu
#define D4_IMP_NetDll_XNetQosRelease      0x82B5E9FCu
#define D4_IMP_NetDll_XNetGetTitleXnAddr  0x82B5EA0Cu
#define D4_IMP_NetDll_WSAStartup          0x82B5EA1Cu
#define D4_IMP_NetDll_socket              0x82B5EA2Cu
#define D4_IMP_NetDll_closesocket         0x82B5EA3Cu
#define D4_IMP_NetDll_ioctlsocket         0x82B5EA4Cu
#define D4_IMP_NetDll_bind                0x82B5EA5Cu
#define D4_IMP_NetDll_recvfrom            0x82B5EA6Cu
#define D4_IMP_NetDll_sendto              0x82B5EA7Cu
#define D4_IMP_NetDll_WSAGetLastError     0x82B5EA8Cu
#define D4_IMP_XMsgInProcessCall          0x82B5EAACu
#define D4_IMP_XNetLogonGetTitleID        0x82B5EACCu
#define D4_IMP_XMsgStartIORequestEx       0x82B5EB4Cu
#define D4_IMP_XamEnumerate               0x82B5EB6Cu

/* Global shared state (guarded by g_d4_cs) */
extern CRITICAL_SECTION g_d4_cs;
extern D4Proto          g_d4_proto;
extern D4IniConfig      g_d4_cfg;
extern volatile LONG    g_d4_running;
extern volatile LONG    g_d4_online_ready;

/* ---- d4ro_360_net.c ---- */
void d4_360_notify(const char *msg);
void d4_360_log(const char *fmt, ...);
void d4_360_log_flush(void);
int  d4_360_storage_init(void);
int  d4_360_load_config(D4IniConfig *out);
int  d4_360_read_console_gamertag(char *out, size_t cap);
int  d4_360_refresh_profile_gamertag(int *changed_out);
int  d4_360_load_or_create_seed(d4_u8 seed_out[32]);
int  d4_360_rand_bytes(void *ctx, d4_u8 *buf, size_t len);
int  d4_360_net_init(void);
void d4_360_net_shutdown(void);
void d4_360_net_step(void);
int  d4_360_tcp_send_cb(void *ctx, const d4_u8 *buf, size_t len);
int  d4_360_udp_send_cb(void *ctx, const d4_u8 *buf, size_t len);
d4_u32 d4_360_now_ms_cb(void *ctx);

/* ---- d4ro_360_hooks.c ---- */
int  d4_360_read_live_profile_gamertag(char *out, size_t cap);
void d4_360_hooks_install(void);

/* doa4mods: what doa4mods.xex asks and sets (ordinal 1 gives it, plugin/doa4mods/online.c) */
typedef struct NetApi {
    DWORD size;
    volatile LONG hooked;
    int (*in_room)(void);
    ULONGLONG (*xuid)(void);
    int (*room_alpha)(void);
    void (*host_alpha)(int yes);
    int (*refused)(void);
} NetApi;
extern NetApi g_d4_api;

#endif /* D4RO_360_INTERNAL_H */
