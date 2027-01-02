/* DOA4 Crossplay Step 3 - Standalone Xbox 360 Rev 1 Crossplay Plugin Entry Point.
 * Plain C89 for VS2010 Xbox 360 XDK (/TC).
 *
 * Load as a standalone title DLL via patched Rev 1 default.xex (NO doa4mods loaded).
 * Connects to DOA4 Online (D4RO protocol 3 + D4RM UDP relay) for vanilla PC <-> Xbox 360
 * crossplay with delay-based lockstep, all 17 retail stages, host migration, unranked
 * match attestation, and live 0xFFB4 desync checks.
 */
#include "d4ro_360_internal.h"
#include <stdio.h>
#include <string.h>

extern DWORD ExCreateThread(PHANDLE handle, DWORD stackSize, LPDWORD threadId, PVOID apiStartup,
                            LPTHREAD_START_ROUTINE start, LPVOID param, DWORD flags);
extern VOID  XapiThreadStartup(VOID (__cdecl *start)(VOID *), VOID *param, DWORD flags);
extern DWORD XamGetCurrentTitleId(void);

CRITICAL_SECTION g_d4_cs;
D4Proto          g_d4_proto;
D4IniConfig      g_d4_cfg;
volatile LONG    g_d4_running = 0;
volatile LONG    g_d4_online_ready = 0;

static void on_proto_log(void *ctx, const char *line)
{
    (void)ctx;
    d4_360_log("proto: %s", line);
}

static void on_proto_desync(void *ctx, d4_u32 tick, d4_u64 ours, d4_u64 theirs)
{
    char msg[96];
    (void)ctx;
    d4_360_log("DESYNC CONFIRMED tick=%u ours=%08X%08X theirs=%08X%08X",
               (unsigned)tick,
               (unsigned)(ours >> 32), (unsigned)(ours & 0xFFFFFFFFu),
               (unsigned)(theirs >> 32), (unsigned)(theirs & 0xFFFFFFFFu));
    _snprintf(msg, sizeof msg, "DOA4 DESYNC at tick %u! Check d4ro_360.log", (unsigned)tick);
    msg[sizeof msg - 1] = '\0';
    d4_360_notify(msg);
}

static DWORD WINAPI d4_worker_thread(LPVOID param)
{
    D4ProtoConfig pcfg;
    d4_u8 seed[32];
    (void)param;

    while (XamGetCurrentTitleId() != D4_DOA4_TITLE_ID) Sleep(100);
    Sleep(500);

    /* Verify DOA4 Rev 1 executable */
    if (*(volatile DWORD *)D4_ADDR_FRAME_TOP != D4_EXPECTED_FRAME_W0) {
        d4_360_notify("d4ro_360: not Rev 1 default.xex!");
        return 0;
    }

    InitializeCriticalSection(&g_d4_cs);
    d4_360_storage_init();
    d4_360_log("d4ro_360 Step 3 starting (Rev 1 verified)");
    {
        d4_u64 h = d4_xxh64_empty();
        d4_360_log("XXH64(\"\") self-test = %08X%08X (expect EF46DB3751D8E999)",
                   (unsigned)(h >> 32), (unsigned)(h & 0xFFFFFFFFu));
    }

    if (!d4_360_load_config(&g_d4_cfg)) {
        d4_360_log("invalid server configuration");
        d4_360_notify("d4ro_360: invalid config!");
        return 0;
    }

    /* Auto-read signed-in console profile Gamertag via unhooked XamUserGetName
     * before hooks install (and re-checked via Tramp_XamUserGetName in d4_360_net_step()
     * if the user signs in manually after launch), unless overridden in d4ro_360.ini.
     */
    if (!g_d4_cfg.has_custom_gamertag && !d4_360_refresh_profile_gamertag(NULL)) {
        d4_360_log("console profile gamertag unavailable; using '%s' (will retry on sign-in)",
                   g_d4_cfg.gamertag);
    }

    d4_360_load_or_create_seed(seed);
    d4_360_log("config loaded: server=%s:%u build=%s tag=%s",
               g_d4_cfg.server_host, (unsigned)g_d4_cfg.server_port,
               g_d4_cfg.build_id, g_d4_cfg.gamertag);

    memset(&pcfg, 0, sizeof pcfg);
    strncpy(pcfg.build_id, g_d4_cfg.build_id, D4_MAX_BUILD_ID);
    strncpy(pcfg.name, g_d4_cfg.gamertag, D4_MAX_NAME);
    memcpy(pcfg.player_seed, seed, 32u);
    memcpy(pcfg.server_pub, g_d4_cfg.server_pub, 32u);
    pcfg.tcp_send = d4_360_tcp_send_cb;
    pcfg.udp_send = d4_360_udp_send_cb;
    pcfg.now_ms = d4_360_now_ms_cb;
    pcfg.rand_bytes = d4_360_rand_bytes;
    pcfg.log_fn = on_proto_log;
    pcfg.on_desync = on_proto_desync;
    pcfg.ctx = NULL;

    EnterCriticalSection(&g_d4_cs);
    d4_proto_init(&g_d4_proto, &pcfg);
    LeaveCriticalSection(&g_d4_cs);

    /* doa4mods: the hooks first. The game's main waits for them (looking the server up can take seconds without a network) */
    d4_360_hooks_install();
    InterlockedExchange(&g_d4_api.hooked, 1);

    if (!d4_360_net_init()) {
        d4_360_notify("d4ro_360: network init failed (check d4ro_360.log)");
        return 0;
    }

    d4_360_log("hooks installed; starting network loop");
    d4_360_notify("Connecting to DOA4 Online...");

    InterlockedExchange(&g_d4_running, 1);
    while (XamGetCurrentTitleId() == D4_DOA4_TITLE_ID) {
        d4_360_net_step();
        Sleep(4);
    }

    InterlockedExchange(&g_d4_running, 0);
    d4_360_net_shutdown();
    d4_360_log("d4ro_360 exiting");
    d4_360_log_flush();
    return 0;
}

/* ordinal 1 */
const NetApi *OnlineApi(void) { return &g_d4_api; }

BOOL APIENTRY DllMain(HANDLE module, DWORD reason, LPVOID reserved)
{
    (void)module;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE th;
        DWORD tid;
        if (ExCreateThread(&th, 65536u, &tid, (PVOID)XapiThreadStartup,
                           d4_worker_thread, NULL, CREATE_SUSPENDED) == 0) {
            XSetThreadProcessor(th, 4);
            ResumeThread(th);
            CloseHandle(th);
        }
    }
    return TRUE;
}
