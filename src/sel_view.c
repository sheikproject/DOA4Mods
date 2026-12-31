/* 1.8: the costume viewer of the MODS page is the character select screen itself (Rev 1 only, as the page).
 * "Model" goes into Story's character select the way a press of A on STORY does; there the pick (8252BC40) is
 * answered with the costume asked for, so the game's own tasks load it (8252B248), move it and draw it
 * (8252ADF0 / 8252B020: its lights, reflections, normal maps, hidden parts, face and cloth). The plugin only
 * hides that screen's sprites (as its costume editor there does), turns the camera and writes the names.
 * B goes back the way B does there, and the page opens again.
 * The costume needs no restart: its section is read again into one of two list entries past the last one of
 * the fighter, which no table offers (SvBuild); two, so that another head is another costume to the loader. */
#define SV_SELECT_UPDATE 0x82522950   /* scene record +4 of character select */
#define SV_REC(p)  (0x82E762BC + (p) * 0x24)   /* the screen's record per player: +0x10 x, y, w, h of its window */
#define SV_REQ(p)  (0x831035D4 + (p) * 8)      /* its load request: +5 = 2 and +6 = 0 once the model is there */
static char s_svHead[96];              /* the head to put on, "": as it is set, "none": no head */
static volatile DWORD s_svJob;         /* plugin thread: 1 open, 2 another head */
static volatile DWORD s_svChr, s_svIdx, s_svSlot;
static volatile BOOL s_svNew;          /* s_svIdx is another entry now */
static BOOL s_svSpin, s_svWear, s_svFit, s_svSaid;
static float s_svLook = 0.9f, s_svFeet;   /* the height in the middle of the screen, the floor */
static float s_svMid, s_svTall;           /* the fighter the picture is made for: its middle and its height */
static DWORD s_svAge, s_svUndrawn, s_svBase, s_svMat0, s_svLook0;
static BOOL s_svHeld;                  /* s_svBase / s_svMat0 are set: entries to be taken back */

/* the section of a costume, switched on, with one head at most, as text for ParseManifest */
static char *SvSection(const char *name, const char *head, DWORD *chr)
{
    DWORD cap;
    char *t = MmText(g_ini, 0, &cap), *b = NULL, *o, c[44];
    const char *p, *end;
    MmSec s;
    if (!t || !MmFind(t, name, &s)) MmFail("it is no longer in doa4lr.ini");
    else if (MmSetting(t, &s, "char", c, sizeof c), (*chr = strtoul(c, NULL, 0)) >= NUM_CHARS || !c[0]) MmFail("doa4lr.ini does not say which fighter it is for");
    else if ((b = o = (char *)CoreAlloc(s.end - s.first + 160)) != NULL) {
        for (p = t + s.first, end = t + s.end; p < end;) {
            const char *e = p + strcspn(p, "\r\n"), *q = p;
            DWORD k;
            while (q < e && (*q == ' ' || *q == '\t')) q++;
            if (e - q >= 4 && !strncmp(q, ";off", 4)) q += 4;
            while (q < e && (*q == ' ' || *q == '\t')) q++;
            k = (DWORD)strcspn(q, " \t=");
            if (!head[0] || !((k == 4 && !_strnicmp(q, "hair", 4)) || (k == 5 && !_strnicmp(q, "extra", 5)) ||
                              (k == 9 && !_strnicmp(q, "extra_", 6)))) {
                const char *to = e;
                if (k == 4 && !_strnicmp(q, "hair", 4)) to = q + strcspn(q, ",\r\n");   /* the first of them */
                memcpy(o, q, to - q), o += to - q, *o++ = '\n';
            }
            for (p = e; p < end && (*p == '\r' || *p == '\n');) p++;
        }
        *o = 0;
        if (head[0] && strcmp(head, "none")) sprintf(o, "hair = %.95s\n", head);
    } else MmFail("the console is out of memory");
    CoreFree(t);
    return b;
}

/* takes the two entries back (nothing shows them any more) */
static void SvDrop(void)
{
    DWORD k, c = s_svChr;
    if (!s_svHeld) return;
    s_num_mat = s_svMat0, s_num_looks = s_svLook0;
    for (k = 0; k < 2 && s_svBase + k < MAX_COSTUMES; k++)
        s_look_idx[c][s_svBase + k] = 0, s_look_flag[(c << 8) + s_svBase + k] = 0, s_entry_sec[c][s_svBase + k] = 0;
    s_svHeld = FALSE;
}

/* plugin thread */
static BOOL SvBuild(const char *name, const char *head)
{
    DWORD c, i, idx, map, cos, secs;
    long n;
    char *b = SvSection(name, head, &c);
    if (!b) return FALSE;
    CopyTables(c);
    if (!s_svHeld) s_svChr = c, s_svBase = s_list_len[c], s_svMat0 = s_num_mat, s_svLook0 = s_num_looks, s_svIdx = s_svBase + 1, s_svHeld = TRUE;
    idx = s_svIdx == s_svBase ? s_svBase + 1 : s_svBase;
    if (idx >= MAX_COSTUMES || c != s_svChr) {
        CoreFree(b);
        return MmFail("this fighter has too many costumes");
    }
    for (i = s_svMat0; i < s_num_mat; i++) if (s_mat[i].chr == c && s_mat[i].idx == idx) s_mat[i].chr = 0xFF;
    s_look_idx[c][idx] = 0, s_look_flag[(c << 8) + idx] = 0;
    s_num_looks = s_svLook0 + (idx != s_svBase);   /* one Alpha look per entry */
    map = s_map_len[c], cos = s_costumes[c], secs = s_num_secs;
    s_list_len[c] = (BYTE)idx;
    s_svThread = GetCurrentThreadId();   /* the game's file sizes are not to be asked for from here (PartSize) */
    n = ParseManifest(b, TRUE);
    s_svThread = 0;
    s_list_len[c] = (BYTE)s_svBase, s_map_len[c] = (BYTE)map, s_costumes[c] = (BYTE)cos, s_num_secs = secs;
    CoreFree(b);
    if (n != 1) return MmFail("a file is missing or too big. See doa4mods_log.txt");
    __lwsync();
    s_svIdx = idx;
    s_vis_dirty = TRUE;   /* select points the game at the plugin's tables as it opens */
    return TRUE;
}

static void SvService(void)
{
    DWORD job = s_svJob;
    BOOL ok;
    if (!job) return;
    s_mmIni = g_ini;
    s_mmErr[0] = 0;
    if (job == 1) MmHeads(s_vwName), s_hdRow = s_hdOnN ? s_hdOn[0] : 0;   /* the cursor on the head it wears */
    ok = SvBuild(s_vwName, job == 1 ? "" : s_svHead);
    Log("mods: %s%s%s on character select: %s", s_vwName, job == 1 ? "" : " with ", job == 1 ? "" : s_svHead, ok ? "ready" : s_mmErr);
    if (!ok) _snprintf(s_vwErr, sizeof s_vwErr, "%s", s_mmErr), s_vwErr[sizeof s_vwErr - 1] = 0;
    __lwsync();
    if (job == 1) s_vwState = ok ? 3 : 2;
    else if (ok) s_svNew = TRUE;
    s_svJob = 0;
}

/* the page: a costume is to be shown */
static void ViewOpen(const char *name, BOOL ask)
{
    strcpy(s_vwName, name);
    s_vwState = 0, s_vwErr[0] = 0, s_svHead[0] = 0;
    s_hdN = 0, s_hdRow = s_hdTop = 0, s_hdWait = 0, s_hdNew = s_hdFull = FALSE, s_hdAsk = ask;
    s_svNew = s_svSpin = FALSE;
    s_vwOpen = TRUE;
    __lwsync();
    s_svJob = 1;
}

static DWORD SvScene(void)   /* the update function of the scene that runs, 0 while one makes room for another */
{
    signed char scene = *(volatile signed char *)MM_SCENES;
    DWORD recs = G32(MM_SCENES + 0x44);
    if (scene < 0 || G32(MM_SCENES + 0x28) != 1 || !MmIsAddressValid((void *)(recs + scene * 36 + 4))) return 0;
    return G32(recs + scene * 36 + 4);
}

static void SvTo(int state) { s_sv = state, s_svAge = 0; }

/* the page is ready to be left (game thread) */
static void SvGo(void)
{
    s_vwOpen = FALSE;
    s_svUser = s_optOwner;
    s_svSlot = 0xFF;
    s_svUndrawn = 0;
    s_camYaw = s_camLift = 0, s_camZoom = 2.5f;
    s_svLook = 0.9f, s_svFeet = 0, s_svFit = TRUE, s_svSaid = FALSE;
    SvTo(SV_GO);
    OptionsClose();
}
static void SvQuit(const char *why)
{
    Log("mods: the viewer ended: %s", why);
    PageSongEnd();
    s_menuBlock[s_svUser] = TRUE;
    s_sv = SV_OFF;
}

/* A on STORY: the cursor goes there first */
static BOOL SvOnStory(void)
{
    const DWORD *it = (const DWORD *)G32(MM_OBJ + 0x14);
    DWORD k;
    int at = -1;
    if (SvScene() != MM_UPDATE || G32(MM_OBJ) != 0 || (DWORD)it != (DWORD)s_mmItems) return FALSE;
    for (k = 0; k < 14 + MM_OWN; k++, it += 7) {
        if (it[6]) at++;
        if (it[0] == 0) break;
    }
    if (k == 14 + MM_OWN || at < 0) return FALSE;
    G32(MM_OBJ + 4) = (DWORD)at;
    G32(MM_OBJ + 0xC) = 0;
    return TRUE;
}

static float SvStick(SHORT v)
{
    float f = v / 32767.0f;
    if (f > -0.25f && f < 0.25f) return 0;
    return f > 0 ? (f - 0.25f) / 0.75f : (f + 0.25f) / 0.75f;
}

/* 8231D750 has built the camera's view (G_VIEW) and projection: the height s_svLook goes to the middle of the
 * screen whatever the zoom. How tall the fighter stands (its bones' places, 83032938) and
 * how far away, for a first picture with all of it. */
#define SV_BONES(p) (0x83032938 + (p) * 0x200)   /* 15 x 16 bytes, x y z in the game's metres */
static void SvCamera(DWORD base)
{
    const volatile float *v = (const volatile float *)G_VIEW, *pr = (const volatile float *)T(0x8321B0B0);
    const volatile float *t = (const volatile float *)(base + 0xB8);
    const float mid = -0.03f;    /* a little under the middle: the name is above, the buttons below */
    float ay = t[0] * v[1] + t[2] * v[9] + v[13], az = t[0] * v[2] + t[2] * v[10] + v[14], k, d, a;
    a = mid - pr[9];
    if (s_svSlot < 4) {
        /* Followed all the time: a fighter that has just loaded is not standing there yet, and the numbers are still
         * the last one's. The floor of this screen is 1 metre up. */
        float lo = 1e9f, hi = -1e9f, z = az + t[1] * v[6], tall, by;
        BOOL there = G8(SV_REQ(s_svSlot) + 5) == 2 && !G8(SV_REQ(s_svSlot) + 6);
        DWORD i;
        for (i = 0; i < 15; i++) {
            float y = GF(SV_BONES(s_svSlot) + i * 16 + 4);
            if (y < lo) lo = y;
            if (y > hi) hi = y;
        }
        if (!(hi - lo > 0.9f && hi - lo < 2.6f && lo > 0.6f && lo < 1.8f)) lo = 1.1f, hi = 2.5f, there = FALSE;
        lo -= 0.1f, hi += 0.2f;   /* the soles, the hair */
        by = (lo + hi) * 0.5f - s_svMid, tall = hi - lo;
        if (s_svFit) {
            s_svLook = s_svMid = (lo + hi) * 0.5f, s_svTall = tall, s_svFeet = lo;
            if (z > 0.3f && z < 50.0f && pr[5] > 0.5f) s_camZoom = Clamp(tall * pr[5] * 360.0f / (530.0f * z), 1.0f, 4.5f);
            s_svFit = FALSE;
        } else if (there && (by > 0.02f || by < -0.02f || tall - s_svTall > 0.03f || s_svTall - tall > 0.03f)) {
            by *= 0.3f, tall = s_svTall + (tall - s_svTall) * 0.3f;
            s_svMid += by, s_svLook += by, s_svFeet = lo;
            s_camZoom = Clamp(s_camZoom * tall / s_svTall, 0.2f, 4.5f);
            s_svTall = tall;
        }
        if (there && !s_svSaid) {
            s_svSaid = TRUE;
            Log("mods: viewer camera: fighter %d to %d mm, %d mm away, zoom %d/1000", (int)(lo * 1000), (int)(hi * 1000), (int)(z * 1000), (int)(s_camZoom * 1000));
        }
    }
    k = 1.0f / s_camZoom;
    d = pr[5] * v[5] - a * v[6];
    if (d > 0.01f || d < -0.01f) s_camLift = k * s_svLook + t[1] * (1 - k) - (a * az - pr[5] * ay) / d;
}

/* this screen's own drawing goes, all but its background (sprites of slot 7) and the fighter (the callback
 * 8252B020): its windows, frames and button help are no sprites (packets of other kinds), 1.8 left them */
static void SvHide(void)
{
    DWORD buckets = G32(G_SPR_QUEUE), tails = G32(G_SPR_QUEUE + 4), n = G32(G_SPR_QUEUE + 0x10), b;
    if (!buckets || !tails || n > 64) return;
    for (b = 0; b < n; b++) {
        DWORD link = buckets + b * 8, node = G32(link), guard = 0;
        while (node && guard++ < 8192) {
            DWORD next = G32(node), pkt = G32(node + 4), kind = pkt ? G8(pkt) : 0;
            if ((kind == 0x10 && (G32(pkt + 0x1C) >> 16) == 7) || (kind == 3 && G32(pkt + 4) == T(0x8252B020))) link = node;
            else G32(link) = next;
            node = next;
        }
        G32(tails + b * 4) = link;
    }
}

/* what the pad does while the costume is there */
static void SvShown(WORD b, WORD pressed, const XINPUT_GAMEPAD *pad)
{
    static DWORD held;
    WORD dirs = (WORD)(b & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN));
    float turn = SvStick(pad->sThumbLX), zoom = SvStick(pad->sThumbRY);
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) turn = -1;
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) turn = 1;
    if (pressed & XINPUT_GAMEPAD_A) s_svSpin = !s_svSpin;
    s_camYaw += turn != 0 ? turn * 0.045f : s_svSpin ? 0.012f : 0;
    s_camZoom = Clamp(s_camZoom * (1 - zoom * 0.025f), 0.2f, 4.5f);
    s_svLook = Clamp(s_svLook + SvStick(pad->sThumbLY) * 0.012f * s_camZoom, s_svFeet - 0.2f, s_svFeet + 2.4f);
    if (s_hdN) {
        int by;
        held = dirs ? held + 1 : 0;
        by = dirs && ((pressed & dirs) || (held > 18 && !(held & 3))) ? dirs == XINPUT_GAMEPAD_DPAD_UP ? -1 : dirs == XINPUT_GAMEPAD_DPAD_DOWN : 0;
        if (by) s_hdRow = (s_hdRow + by + (int)s_hdN) % (int)s_hdN, s_hdWait = 20, s_hdFull = FALSE;
        ModsList(s_hdN, HD_ROWS, &s_hdRow, &s_hdTop);
        if (pressed & XINPUT_GAMEPAD_X) {
            s_hdFull = !HdFlip((DWORD)s_hdRow);
            if (!s_hdFull) s_hdNew = TRUE, s_hdWait = 1;
        }
        /* one at a time: the files of the last one are read first */
        if (s_hdWait > 1) s_hdWait--;
        else if (s_hdWait && !s_svJob && !s_svNew && G8(SV_REQ(s_svSlot) + 5) == 2 && !G8(SV_REQ(s_svSlot) + 6)) {
            s_hdWait = 0;
            if (_stricmp(s_svHead, s_hd[s_hdRow])) {
                strcpy(s_svHead, s_hd[s_hdRow]);
                __lwsync();
                s_svJob = 2;
            }
        }
    }
    if (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK)) SvTo(SV_LEAVE);
}

/* every pad, every frame while s_sv is on: the game gets nothing but the presses made here */
static void SvInput(DWORD user, XINPUT_GAMEPAD *pad)
{
    static WORD prev;
    XINPUT_GAMEPAD in = *pad;
    WORD pressed, out = 0;
    DWORD scene;
    memset(pad, 0, sizeof *pad);
    if (user != s_svUser) return;
    pressed = (WORD)(in.wButtons & ~prev);
    prev = in.wButtons;
    scene = SvScene();
    s_svAge++;
    if (s_sv == SV_GO) {
        if (scene == SV_SELECT_UPDATE) SvTo(SV_WAIT);
        else if (SvOnStory()) out = (s_svAge % 24) < 3 ? XINPUT_GAMEPAD_A : 0;
        if (s_svAge > 900) SvQuit("character select did not open"), SvDrop();
    } else if (s_sv == SV_WAIT) {
        if (scene == SV_SELECT_UPDATE && s_svSlot < 4) SvTo(SV_SHOW);
        else if (s_svAge > 900) SvTo(SV_LEAVE);
    } else if (s_sv == SV_SHOW) {
        if (++s_svUndrawn > 90) SvTo(SV_LEAVE);   /* never a hidden pad-eater */
        else if (scene == SV_SELECT_UPDATE) SvShown(in.wButtons, pressed, &in);
        else SvTo(SV_LEAVE);
    }
    if (s_sv == SV_LEAVE) {
        if (scene == SV_SELECT_UPDATE && !s_svJob) out = (s_svAge % 24) < 3 ? XINPUT_GAMEPAD_B : 0;
        else if (scene == MM_UPDATE) SvTo(SV_BACK);
        if (s_svAge > 1800) SvQuit("character select did not close");
    }
    if (s_sv == SV_BACK) {
        if (MainMenuOn(MM_ID_MODS)) {
            SvDrop();
            s_svWear = s_hdNew;
            s_sv = SV_OFF;
            s_optOpen = TRUE;
            s_optOwner = user;
            s_optRow = 0;
            s_optUndrawn = 0;
            s_menuBlock[user] = TRUE;
            s_muFromMain = TRUE;
            s_muAnim = 0;
            s_muClosing = FALSE;
            s_songHold = FALSE;
            ModsOpen();
        } else if (s_svAge > 600) SvQuit("could not return to the Mods page"), SvDrop();
    }
    pad->wButtons = out;
}

/* 8252BC40 CSEL_SetPick(chosen, player, char, costume): the screen shows what is asked for here */
static DWORD Hook_SetPick(DWORD a, DWORD p, DWORD c, DWORD cos, DWORD e, DWORD f, DWORD g, DWORD h)
{
    if (s_sv) {
        volatile float *win = (volatile float *)(SV_REC(p) + 0x10);
        if (p > 3 || (s_svSlot < 4 && s_svSlot != p)) return 0;
        s_svSlot = p;
        win[0] = 0, win[1] = 0, win[2] = 1280, win[3] = 720;   /* set again whenever the screen opens (8252B458) */
        a = 0, c = s_svChr, cos = s_svIdx;
    }
    return ((Fn8)Tramp_SetPick)(a, p, c, cos, e, f, g, h);
}

/* the select task, before it looks at its requests: another head */
static void SvTask(void)
{
    if (s_sv != SV_SHOW || !s_svNew || s_svSlot > 3) return;
    s_svNew = FALSE;
    ((Fn8)Tramp_SetPick)(0, s_svSlot, s_svChr, s_svIdx, 0, 0, 0, 0);
}

/* 8252DAB8: the main menu opens; after the viewer the cursor is on MODS */
static DWORD Hook_MenuInit(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    if (s_sv > SV_GO) G32(MM_OBJ + 0xC) = MM_ID_MODS;
    return ((Fn8)Tramp_MenuInit)(a, b, c, d, e, f, g, h);
}

static void SvDraw(void)
{
    s_svUndrawn = 0;
    if (s_sv != SV_SHOW) {
        MenuBox(0, 0, 1280, 720, 0xFF000000);
        if (s_sv < SV_SHOW) Waiting(640, 340, "Opening character select", 0xFFFFFFFF);
        return;
    }
    SvHide();
    {
        BOOL there = !s_svJob && !s_svNew && G8(SV_REQ(s_svSlot) + 5) == 2 && !G8(SV_REQ(s_svSlot) + 6);
        float n = GameTextWidth(s_vwName, 2.0f);
        Foot foot[3];
        DWORD nf = 0;
        FitShade(n < 700 ? 640 - n * 0.5f : 290, 44, s_vwName, 700, 0xFFFFFFFF, 2.0f);
        if (!there) Waiting(640, 340, "Loading", 0xFFFFFFFF);
        HeadsDraw(1);
        FitShade(1236 - GameTextWidth("Left stick: turn, up and down", 1.25f), 590, "Left stick: turn, up and down", 400, 0xFFE8E8E8, 1.25f);
        FitShade(1236 - GameTextWidth("Right stick: zoom", 1.25f), 613, "Right stick: zoom", 400, 0xFFE8E8E8, 1.25f);
        if (s_hdN) foot[nf].btn = BASE_BTN_X, foot[nf++].what = "Pick Head";
        foot[nf].btn = BASE_BTN_A, foot[nf++].what = s_svSpin ? "Stop" : "Turn";
        foot[nf].btn = BASE_BTN_B, foot[nf++].what = "Confirm";
        FootDraw(foot, nf, 1);
    }
}

static void SvInstall(void)
{
    static const DWORD pick[4] = {0x7D8802A6, 0x9181FFF8, 0xFBC1FFE8, 0xFBE1FFF0};
    if (!s_mmOn) return;
    if (!CodeIs(0x8252BC40, pick[0]) || !CodeIs(0x8252BC44, pick[1]) || !CodeIs(0x8252BC48, pick[2]) || !CodeIs(0x8252BC4C, pick[3]) ||
        !CodeIs(0x8252BC54, 0x2B050018) || !CodeIs(0x8252DAB8, 0x7D8802A6) || !CodeIs(0x8252DAC0, 0x9421FF80)) {
        Log("mods: character select's code differs, no costume viewer");
        return;
    }
    InstallHook(T(0x8252BC40), (DWORD)Hook_SetPick, (DWORD)Tramp_SetPick);
    InstallHook(T(0x8252DAB8), (DWORD)Hook_MenuInit, (DWORD)Tramp_MenuInit);
    s_svOk = TRUE;
}
