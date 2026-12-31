/* 1.33: Photo Mode in the Pause Menu (included by menu.c).
 * The pause state is at 830B8CE4: +0 paused, +1 the page (0 the list), +3 the cursor, +0xC how many entries, +0x10 the
 * entries' actions (bytes, 0xFF ends), +0x20 = 1 closes it. The names are a list of their own, {name, description}
 * message ids ended by -1, one of nine at 82C66F74 picked by 823D1E58. Both lists get one entry more, in front of the
 * last one (Quit), as copies. Its action is one the game doesn't know, so the plugin acts on it. Online: left alone. */
#define PZ            0x830B8CE4
#define PZ_NAMES      0x82C66F74
#define PZ_ONLINE     0x830EB784
#define PZ_ACT        0x40
#define PZ_MOST       10
static DWORD s_pzNames[9], s_pzName[(PZ_MOST + 2) * 2], s_pzMsg[3 * 8], s_pzId[2];
static BYTE s_pzAct[PZ_MOST + 2];
static BOOL s_pzOn;
static volatile DWORD s_pzAsk, s_pzAge;     /* the controller that chose it + 1 */

__declspec(naked) static void Tramp_PauseOpen(void)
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
        li r3, 211   /* never runs; keeps the slots distinct */
        blr
    }
}

__declspec(naked) static void Tramp_PauseRun(void)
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
        li r3, 212
        blr
    }
}

/* 82407248: the match is paused, the lists are chosen */
static DWORD Hook_PauseOpen(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r = ((Fn8)Tramp_PauseOpen)(a, b, c, d, e, f, g, h), n = G8(PZ + 0xC), list, k;
    const DWORD *name;
    const BYTE *act = (const BYTE *)G32(PZ + 0x10);
    s_pzAsk = 0;
    for (k = 0; k < 9; k++) G32(PZ_NAMES + k * 4) = s_pzNames[k];
    if (G32(PZ_ONLINE) || n < 2 || n > PZ_MOST || (list = ((DWORD (*)(void))0x823D1E58)()) > 8) return r;
    name = (const DWORD *)s_pzNames[list];
    for (k = 0; k <= PZ_MOST && name[k * 2] != 0xFFFFFFFF; k++) {}
    if (k != n) return r;
    memcpy(s_pzName, name, (n - 1) * 8), memcpy(s_pzAct, act, n - 1);
    s_pzName[(n - 1) * 2] = s_pzId[0], s_pzName[(n - 1) * 2 + 1] = s_pzId[1], s_pzAct[n - 1] = PZ_ACT;
    memcpy(s_pzName + n * 2, name + (n - 1) * 2, 16), memcpy(s_pzAct + n, act + n - 1, 2);
    G32(PZ_NAMES + list * 4) = (DWORD)s_pzName;
    G32(PZ + 0x10) = (DWORD)s_pzAct, G8(PZ + 0xC) = (BYTE)(n + 1);
    return r;
}

/* 824074A8: the Pause Menu, once a frame */
static DWORD Hook_PauseRun(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    BOOL list = G8(PZ) && !G8(PZ + 1) && !G32(PZ + 0x20) && G32(PZ + 0x10) == (DWORD)s_pzAct;
    DWORD r = ((Fn8)Tramp_PauseRun)(a, b, c, d, e, f, g, h), pad = G8(0x830B8C80 + (int)(signed char)G8(0x82FCC92B));
    if (list && !r && pad < 4 && !G8(PZ + 1) && !G32(PZ + 0x20) && G8(PZ + 3) <= PZ_MOST && s_pzAct[G8(PZ + 3)] == PZ_ACT &&
        G32(0x831011E0 + pad * 0x2C + 8) & 0x110) {
        ((void (*)(DWORD, float))0x82543010)(0x3C, 1.0f);
        G32(PZ + 0x20) = 1;         /* as Continue does */
        s_pzAge = 0;
        s_pzAsk = pad + 1;
    }
    return r;
}

/* the match goes on after Photo Mode was chosen: open it */
static BOOL PauseAsked(DWORD user)
{
    if (s_pzAsk != user + 1) return FALSE;
    if (G8(PZ) && ++s_pzAge < 120) return FALSE;
    s_pzAsk = 0;
    return !G8(PZ);
}

static void PauseInstall(void)
{
    static const WCHAR *const NAME[5] = {L"Photo Mode", L"Mode Photo", L"Fotomodus", L"Modalit\x00E0 foto", L"Modo Foto"};
    static const WCHAR *const DESC[5] = {L"Stop the match and take pictures.", L"Arr\x00EAtez le combat et prenez des photos.",
        L"H\x00E4lt den Kampf an, um Fotos zu machen.", L"Ferma l'incontro e scatta foto.", L"Det\x00E9n el combate y haz fotos."};
    DWORD base, k, n, *m;
    s_pzOn = g_build == BUILD_REV1 && CodeIs(0x82407248, 0x7D8802A6) && CodeIs(0x82407250, 0x9421FF80) &&
             CodeIs(0x824074A8, 0x7D8802A6) && CodeIs(0x824074B0, 0xDBE1FFA8) && CodeIs(0x823D1E58, 0x7D8802A6) && G32(PZ_NAMES) == 0x82C671D8;
    if (!s_pzOn) {
        Log("photo mode: no entry in the Pause Menu (only on Rev 1)");
        return;
    }
    for (k = 0; k < 9; k++) s_pzNames[k] = G32(PZ_NAMES + k * 4);
    base = ((DWORD)s_pzMsg & ~31u) + (MM_MSGS & 31);
    if (base < (DWORD)s_pzMsg) base += 32;
    for (n = 0; n < 2; n++) {
        const WCHAR *const *t = n ? DESC : NAME;
        m = (DWORD *)(base + n * 32);
        m[0] = m[1] = m[6] = m[7] = (DWORD)t[0];
        for (k = 1; k < 5; k++) m[k + 1] = (DWORD)t[k];
        s_pzId[n] = ((DWORD)m - MM_MSGS) >> 5;
    }
    InstallHook(0x82407248, (DWORD)Hook_PauseOpen, (DWORD)Tramp_PauseOpen);
    InstallHook(0x824074A8, (DWORD)Hook_PauseRun, (DWORD)Tramp_PauseRun);
}
