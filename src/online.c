/* 1.37 online mode: DOA4Mods\doa4online.xex (Dwreckgg's d4ro_360, built from plugin/online) brings DOA ONLINE back and lets
 * the Xbox play against the PC Recomp. It is loaded right after the game is patched, before the game starts.
 *
 * In a room both games run the same fight, so everything both of them read has to be DOA4's own: the costume and stage
 * lists, the character grid, the broken pieces. The fighter's model is the one thing only this console sees: LB / RB on
 * character select choose an added costume for the fighter under the own cursor, and it is put in when the fight takes its
 * fighters from the room (833FBF68). The others get the costume that was picked from the game's list.
 *
 * Alpha-152 can be picked in a lobby whose host allowed her (RB on Create Lobby), the same option as the Recomp's. */
#ifdef HAS_NET
typedef struct NetApi { DWORD size; volatile LONG hooked; int (*in_room)(void); ULONGLONG (*xuid)(void);
                          int (*room_alpha)(void); void (*host_alpha)(int yes); int (*refused)(void); } NetApi;
#define NET_ROOM   0x833FBF68   /* +4 mode (2: everybody picks alone), +53 bit 0 sides swapped, +58 players, +62 them: 12 bytes, xuid first */
#define NET_Y      600.0f
#define NET_TAG    0x8303683A   /* 1: a tag fight */
#define NET_SITES  (sizeof STAGE_SITES / sizeof STAGE_SITES[0])
static const NetApi *s_netApi;
static WORD s_netPick[NUM_CHARS];        /* 1 + the costume this console sees (its number in s_list), 0 none */
static BOOL s_netHostAlpha;              /* Create Lobby: Alpha-152 */
static DWORD s_netChr, s_netTick, s_netWords[NET_SITES];
static volatile LONG s_netSay;

static DWORD Un32(DWORD a) { return (DWORD)G8(a) << 24 | (DWORD)G8(a + 1) << 16 | (DWORD)G8(a + 2) << 8 | G8(a + 3); }
static BOOL NetMine(DWORD a)             /* the 8 bytes at a are this player's number */
{
    ULONGLONG x = s_netApi->xuid();
    return x && Un32(a) == (DWORD)(x >> 32) && Un32(a + 4) == (DWORD)x;
}

/* an added costume: not one of the game's list */
static BOOL NetAdded(DWORD c, DWORD at)
{
    DWORD i;
    for (i = 0; i < s_ret_len[c]; i++)
        if (G8(s_ret_map[c] + i) == v_map[c][at]) return FALSE;
    return TRUE;
}

static BYTE NetModel(DWORD xuid, DWORD c, BYTE model)
{
    if (c >= NUM_CHARS || model == 0xFF || !s_modded[c] || !s_netPick[c] || !NetMine(xuid)) return model;
    return (BYTE)(s_netPick[c] - 1);
}

/* the game's own lists in a room, ours outside. Game thread */
static void NetSwitch(BOOL on)
{
    DWORD c, i;
    s_netIn = on;
    s_netAlpha = on && s_netApi->room_alpha();
    for (c = 0; c < NUM_CHARS; c++)
        if (s_modded[c] && v_map_len[c]) PointGame(c);
    for (i = 0; s_stage_list_on && i < NET_SITES; i++) WriteCode(T(STAGE_SITES[i][0]), on ? STAGE_SITES[i][1] : s_netWords[i]);
    SetDebris(s_opt_debris && !on);
    ApplyAlphaGrid();
    if (!on) s_vis_dirty = TRUE;
    s_netTick = 0;
    InterlockedExchange(&s_netSay, on ? 1 : 2);
}

static void NetFrame(void)               /* every frame, before the pads are read */
{
    BOOL in = s_netApi && s_netApi->in_room();
    if (in != s_netIn) NetSwitch(in);
    else if (in && !s_netAlpha && s_netApi->room_alpha()) s_netAlpha = TRUE, ApplyAlphaGrid();
}

static BOOL NetShown(void) { return s_netIn && s_on_select && s_netTick && GetTickCount() - s_netTick < 100; }

/* the panel of a player is drawn: is it this console's? */
static void NetPanel(DWORD player, DWORD chr)
{
    DWORD m = G8(NET_ROOM + 53) & 1 ? player ^ 1 : player;
    if (!s_netIn || G8(NET_TAG) || chr >= NUM_CHARS || !s_modded[chr]) return;
    if (G8(NET_ROOM + 4) != 2 && (player > 1 || m >= Un32(NET_ROOM + 58) || !NetMine(NET_ROOM + 62 + m * 12))) return;
    s_netChr = chr, s_netTick = GetTickCount();
}

static void NetStep(int dir)
{
    DWORD c = s_netChr, n = (DWORD)v_map_len[c] + 1, at, k;
    for (at = v_map_len[c]; at && v_map[c][at - 1] + 1 != s_netPick[c]; at--) {}
    for (k = 0; k < n; k++) {
        at = (at + n + dir) % n;
        if (!at || NetAdded(c, at - 1)) break;
    }
    s_netPick[c] = at ? v_map[c][at - 1] + 1 : 0;
    SelSound(9);
}

static BOOL NetCreate(void);
static void NetDraw(void)
{
    char s[80];
    DWORD c = s_netChr, i, n = 0, me = 0, sec;
    float w;
    if (NetCreate()) {                   /* right of the list's lower arrow */
        GameBox(900, 594, 250, 40, 0xC0);
        UpdText(916, 604, "RB", 0xFFB8C4C8, 0.8f);
        UpdText(956, 604, s_netHostAlpha ? "Alpha-152: Yes" : "Alpha-152: No", s_netHostAlpha ? COL_SEL : 0xFFFFFFFF, 0.8f);
        return;
    }
    if (!NetShown()) return;
    for (i = 0; i < v_map_len[c]; i++)
        if (NetAdded(c, i)) {
            n++;
            if (v_map[c][i] + 1 == s_netPick[c]) me = n;
        }
    if (!n) return;
    if (!me) strcpy(s, "LB / RB: wear one of your added costumes");
    else {
        sec = s_entry_sec[c][s_netPick[c] - 1];
        _snprintf(s, sizeof s - 1, "%u/%u  %s", me, n, sec ? s_sec_names[sec - 1] : "Unplayable Costume");
        s[sizeof s - 1] = 0;
    }
    w = BaseTextW(s, 0.8f);
    GameBox(640 - w * 0.5f - 16, NET_Y, w + 32, 34, 0xC0);
    UpdText(640 - w * 0.5f, NET_Y + 8, s, me ? 0xFFFFFFFF : 0xFFB8C4C8, 0.8f);
}

/* Create Lobby: the page 82E6FDE4 is the one shown, its form is not in a list or a text, no change of page */
static BOOL NetCreate(void)
{
    return s_netApi && s_alphaGridOk && !s_netIn && G32(0x830CA808) == 0x82E6FDE4 && G8(0x82E6FDE4 + 0x10) && !G32(0x830CA810) && !G8(0x830C1CAC);
}

static BOOL NetOn(void) { return NetShown() || NetCreate(); }

static BOOL NetInput(DWORD user, WORD pressed, WORD *buttons)
{
    if (NetCreate()) {
        if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) {
            s_netHostAlpha = !s_netHostAlpha;
            s_netApi->host_alpha(s_netHostAlpha);
            SelSound(9);
        }
        *buttons &= ~XINPUT_GAMEPAD_RIGHT_SHOULDER;   /* A, B, X and Y are the page's own */
        return FALSE;
    }
    if (!s_netIn) return FALSE;
    if (NetShown() && (pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))) NetStep(pressed & XINPUT_GAMEPAD_LEFT_SHOULDER ? -1 : 1);
    return TRUE;                         /* no editors in a room */
}

/* 823E8AF8: the fight takes its fighters from the room: +254, character and model of each place */
static void Hook_NetFight(void)
{
    DWORD p, at;
    BYTE old[2];
    BOOL on = s_netIn && !G8(NET_TAG);
    for (p = 0; on && p < 2; p++) {
        DWORD m = G8(NET_ROOM + 53) & 1 ? p ^ 1 : p;
        at = NET_ROOM + 254 + p * 2, old[p] = G8(at + 1);
        if (m < Un32(NET_ROOM + 58)) G8(at + 1) = NetModel(NET_ROOM + 62 + m * 12, G8(at), old[p]);
    }
    ((void (*)(void))Tramp_NetFight)();
    for (p = 0; on && p < 2; p++) G8(NET_ROOM + 254 + p * 2 + 1) = old[p];
}

/* 823EE790: the same for the two teams of a Team Battle: +299, 15 places of 13 bytes each (xuid, .., character, model) */
static void Hook_NetTeam(void)
{
    BYTE old[30];
    DWORD t, i, n[2] = {0, 0};
    for (t = 0; s_netIn && t < 2; t++) {
        n[t] = Un32(NET_ROOM + 283 + t * 4);
        if (n[t] > 15) n[t] = 15;
        for (i = 0; i < n[t]; i++) {
            DWORD at = NET_ROOM + 299 + t * 195 + i * 13;
            old[t * 15 + i] = G8(at + 12);
            G8(at + 12) = NetModel(at, G8(at + 11), G8(at + 12));
        }
    }
    ((void (*)(void))Tramp_NetTeam)();
    for (t = 0; t < 2; t++)
        for (i = 0; i < n[t]; i++) G8(NET_ROOM + 299 + t * 195 + i * 13 + 12) = old[t * 15 + i];
}

/* 823ED878: the next challenger's model is read during the fight (the third player of the list) */
static void Hook_NetNext(void)
{
    DWORD at = NET_ROOM + 62 + 24;
    BYTE old = G8(at + 9);
    BOOL on = s_netIn && !G8(NET_TAG) && Un32(NET_ROOM + 58) > 2;
    if (on) G8(at + 9) = NetModel(at, G8(at + 8), old);
    ((void (*)(void))Tramp_NetNext)();
    if (on) G8(at + 9) = old;
}

static void NetService(void)             /* plugin thread */
{
    LONG say = InterlockedExchange(&s_netSay, 0);
    if (say == 1 && s_netAlpha) Notify("Alpha-152 is allowed in this lobby");
    if (s_netApi && s_netApi->refused()) {
        s_netHostAlpha = FALSE;
        Log("online: the server does not allow Alpha-152 in this lobby");
        Notify("The server does not allow Alpha-152 lobbies for Xbox 360 yet");
    }
    if (say) Log(say == 1 ? "online: in a room, the game's own costume and stage lists are in" : "online: left the room, the added costumes and stages are back");
}

static BOOL NetHooks(void)
{
    static const ExpectedCode want[3] = {
        {0x823E8AF8, {0x7D8802A6, 0x4861A2F5, 0x9421FF70, 0x3D608303}},
        {0x823EE790, {0x7D8802A6, 0x48614665, 0x3D608303, 0x38800000}},
        {0x823ED878, {0x7D8802A6, 0x9181FFF8, 0xFBE1FFF0, 0x9421FF90}}};
    DWORD i, k;
    if (g_build != BUILD_REV1) return FALSE;
    for (i = 0; i < 3; i++)
        for (k = 0; k < 4; k++)
            if (!CodeIs(want[i].addr + k * 4, want[i].words[k])) return FALSE;
    for (i = 0; i < NET_SITES; i++) s_netWords[i] = G32(STAGE_SITES[i][0]);
    InstallHook(0x823E8AF8, (DWORD)Hook_NetFight, (DWORD)Tramp_NetFight);
    InstallHook(0x823EE790, (DWORD)Hook_NetTeam, (DWORD)Tramp_NetTeam);
    InstallHook(0x823ED878, (DWORD)Hook_NetNext, (DWORD)Tramp_NetNext);
    return TRUE;
}
#endif

#ifdef DOA4_TITLE
#define NET_FILE "doa4online.xex"
LONG XexLoadImage(PCSTR name, DWORD flags, DWORD version, PHANDLE module);

/* plugin thread, the game's main still waits. No file: no online mode */
static void NetLoad(void)
{
    char path[128];
    DWORD size, k;
    HANDLE m = NULL, h;
    LONG r;
    const NetApi *(*get)(void) = NULL;
    /* the mods folder first, then each DOA4Mods folder: the mods can be on the hard disk and this file in the game's folder */
    for (k = 0; k <= NUM_DRIVES; k++) {
        _snprintf(path, sizeof path - 1, k ? "%sDOA4Mods\\" : "%s", k ? DRIVES[k - 1] : g_modsDir);
        path[sizeof path - 1] = 0;
        if (DirOpen(path, NET_FILE, GENERIC_READ, 1, &h) >= 0) break;
    }
    if (k > NUM_DRIVES) {
        Log("online: no " NET_FILE " in a DOA4Mods folder, no online mode");
        return;
    }
    NtClose(h);
    strcat(path, NET_FILE);
    if (!NetHooks()) {
        Log("online: the game's code differs, " NET_FILE " is not loaded");
        return;
    }
    r = XexLoadImage(path, 9, 0, &m);          /* 9: a title's DLL */
    Log("online: %s: %08X", path, r);
    if (r < 0 || XexGetProcedureAddress(m, 1, (PVOID *)&get) != 0 || !get) {
        Log("online: " NET_FILE " could not be loaded");
        return;
    }
    s_netApi = get();
    if (!s_netApi || s_netApi->size != sizeof(NetApi)) {
        s_netApi = NULL;
        Log("online: " NET_FILE " is from another version");
        return;
    }
    for (k = 0; k < 800 && !s_netApi->hooked; k++) Sleep(10);      /* its hooks too go in before the game runs */
    Log("online: on%s", s_netApi->hooked ? "" : ", but it is still starting");
    if (AfsOpen(AFS_ANM, &h) >= 0) {           /* the fighters' moves: both sides need the disc's */
        DM_IOSB io;
        DM_NETINFO net;
        memset(&net, 0, sizeof net);
        size = NtQueryInformationFile(h, &io, &net, sizeof net, 34) >= 0 ? (DWORD)net.EndOfFile.QuadPart : 2949120;
        if (size != 2949120) {
            Log("online: anm.afs is %u bytes, not the disc's 2949120: fights will go out of sync", size);
            Notify("doa4mods: DOA ONLINE needs the anm.afs of the disc");
        }
        NtClose(h);
    }
}
#endif
