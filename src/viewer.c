/* Photo Mode of doa4mods (0.53 model viewer, stage 1 v4; 0.94 renamed, HUD from the game's own sprites; 0.95 lens: depth of field), included by menu.c (it uses the editor's
 * font, pad, sprite and camera hooks).
 *
 * In a match: click both sticks together to open / close it. The match stands still: the
 * game's own freeze switch (82FCCC3F, the one its hit-stops use) is held on, so the fight
 * task (824145C0) skips the motion step (82415FA8) and the fight logic, while it still
 * builds each fighter's root every frame from position (fighter setup 83033B00 + p * 0x9C,
 * +0x44 x / +0x48 y / +0x4C z) and facing (830BC248 + p * 4, copied from 830BB5F0 while
 * frozen: 824165F0 / 82416780).
 *
 * Camera: the game's camera build (8231A4D8: from a camera's eye +0xA8 and target +0xB8 it
 * makes the view +0x190, projection +0x1D0, view x projection +0x210 and the culling
 * frustum +0x400) gets the viewer's eye and target for every camera in use, so what is
 * drawn and what is culled follow the free camera.
 * Physics: CHR_PhysFrame (82337708, per fighter each frame) copies the freeze switch into
 * the physics state (832582B8) and the chain / sheet solvers stand while it is set; with
 * physics on, the switch is off for that call only. MULTI_CLOTH (82370270, from EFF_Update)
 * reads the switch itself (82370290): with physics on that read becomes li rD, 0.
 * Tilt: the fighter's root (82416780) is built in the world matrix 8319F2C0 as translation,
 * then facing (82731DA0); the viewer's pitch / roll go in right after the facing.
 *
 *   Y            camera / fighter control       BACK  HUD: hidden / hidden, no panel / shown
 *   camera:      left stick fly, right stick look, LT down, RT up (hold RB: faster)
 *   fighter:     left stick move (relative to the camera), right stick turn, LT / RT down / up
 *   A            the other fighter         X  play / pause its animation
 *   D-pad right  one frame of its animation (paused)
 *   D-pad up     physics on / off
 *   START        takes a picture (photo.c)
 *   both sticks  close
 * 1.33: the Pause Menu has a Photo Mode entry as well (pause.c) */

#define G_BODY_NODES  T(0x83032938)  /* + p * 0x200: places of 15 bones, 16 bytes each: 0 the waist, 1 the neck */
#define G_FREEZE      T(0x82FCCC3F)  /* the game's freeze switch (hit-stop) */
#define G_GAME_MODE   T(0x830318FB)
#define G_GAME_MODE2  T(0x82FCC952)
#define G_FACING_COPY T(0x830BB5F0)  /* + p * 4: facing + 0x4000, what the frozen pose uses */
#define G_ANIM_CLOCK  T(0x830BB644)  /* + p * 0x34: frame (float) */
#define G_CAM_EYE_X   T(0x83033A74)  /* the frame camera's eye and target (8231D750 copies) */
#define G_CAM_EYE_Y   T(0x83036910)
#define G_CAM_EYE_Z   T(0x83031934)
#define G_CAM_TGT_X   T(0x830367CC)
#define G_CAM_TGT_Y   T(0x83031090)
#define G_CAM_TGT_Z   T(0x83031418)
#define FS_POS        0x44
#define FS_FACING     0x54
#define FS_ACTIVE     0x60
#define G_WORLD       T(0x8319F2C0)  /* the game's current world matrix */
#define CLOTH_FREEZE  0x82370290     /* MULTI_CLOTH step: lbz rD, freeze switch */

static volatile BOOL s_viewOpen;
static DWORD s_viewOwner, s_viewFighter, s_viewUndrawn, s_viewMode;  /* mode 0 camera, 1 fighter */
static DWORD s_viewHud;              /* 0 HUD hidden + panel, 1 hidden, no panel, 2 HUD shown + panel */
static BOOL s_viewPhysics = TRUE;    /* cloth / hair simulate while frozen */
static volatile BYTE s_viewPlay[2], s_viewStep[2];
static volatile BYTE s_viewHead[2];     /* the fighter was moved: the head follows the body */
static BOOL s_headOk;
static void WetFeel(DWORD p);
static WORD s_viewPrev[4];
static float s_fcEye[3], s_fcYaw, s_fcPitch;
static float s_viewTilt[2][2];       /* fighter pitch, roll (radians) */
static volatile int s_rootP = -1;    /* fighter whose root is being built, tilt pending */
static DWORD s_clothWord;            /* the game's word at CLOTH_FREEZE (0: not patchable) */
static BOOL s_clothOn;

/* MULTI_CLOTH runs while frozen (TRUE) or as the game has it */
static void ViewerCloth(BOOL on)
{
    if (!s_clothWord || on == s_clothOn) return;
    s_clothOn = on;
    WriteCode(T(CLOTH_FREEZE), on ? 0x38000000 | (s_clothWord & 0x03E00000) : s_clothWord);
}

static BOOL ViewerFighterOk(DWORD p)
{
    return G8(G_FIGHTER_SETUP + p * 0x9C + FS_ACTIVE) && G32(G_MODEL_RES + G8(G_FIGHTER_SETUP + p * 0x9C + 0x61) * 4);
}

static float FGet(DWORD a) { return *(volatile float *)a; }

static void ViewerForward(float *f)
{
    float cp = cosf(s_fcPitch);
    f[0] = sinf(s_fcYaw) * cp, f[1] = sinf(s_fcPitch), f[2] = cosf(s_fcYaw) * cp;
}

#define PM_ARROW   252
#define PM_K       0.75f

/* ---- Lens (0.95; 1.33 works): the game's own camera lens, the one its Watch-mode snapshot uses.
 * 82453430(0x270F, 1) asks for it (831A608C = 1 and the post-effect switch 8357A148 = 1); the main render does
 * that at 824F4A50 while a snapshot is taken, Photo Mode right after it (82308A10 is the next call). The lens
 * pass 824524A8 then blurs by the aperture index 831013DC (f-number x10, table 82C3ADF0), the focal length the
 * zoom gives (824F4140) and the focus distance 830C55FC, which it measures itself at the centre of the screen
 * while 831A60CC is 1. 831013E8, used before 1.33, is only a time stamp. ---- */
#define LENS_ASK   0x82453430
#define LENS_NEXT  0x82308A10
#define LENS_AP    0x831013DC
#define LENS_AF    0x831A60CC
#define LENS_DIST  0x830C55FC
#define LENS_FSTOP 0x82C3ADF0
#define LENS_FOCAL 0x824F4140
#define LENS_OWN   9            /* the table entry that holds the chosen f-number (f2.8 in the game) */
#define LENS_NAP   12
static const BYTE LENS_BLUR[LENS_NAP] = {160, 110, 80, 56, 40, 28, 20, 14, 10, 7, 4, 2};     /* f-number x10, weak to strong */
enum { LN_DOF, LN_AP, LN_FOCUS, LN_DIST, LN_SEL, LN_FOCAL = LN_SEL, LN_ROWS };
static BOOL s_dofOk, s_lensOpen, s_dofOn;
static volatile BOOL s_lensAsk;
static int s_lensRow, s_dofFocus, s_lensAp = 7, s_lensMm;   /* focus: 0 auto, 1 P1, 2 P2, 3 manual */
static float s_dofDist = 4.0f;
static DWORD s_dofSave[4];

static BOOL s_lensHook;
static void DofSave(void)
{
    s_dofOk = s_lensHook && CodeIs(0x824F4BFC, 0x4BF5D325) && CodeIs(0x824F4C04, 0x4BF5D8A5)
        && CodeIs(LENS_FOCAL + 0x10, 0x3D608303) && G32(LENS_FSTOP + LENS_OWN * 4) == 28;
    if (!s_dofOk) return;
    s_dofSave[0] = G32(LENS_AP), s_dofSave[1] = G32(LENS_AF), s_dofSave[2] = G32(LENS_DIST);
}

static void DofRestore(void)
{
    if (!s_dofOk) return;
    G32(LENS_AP) = s_dofSave[0], G32(LENS_AF) = s_dofSave[1], G32(LENS_DIST) = s_dofSave[2];
    G32(LENS_FSTOP + LENS_OWN * 4) = 28;
}

__declspec(naked) static void Tramp_LensNext(void)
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
        li r3, 210   /* never runs; keeps the slots distinct */
        blr
    }
}

/* 82308A10, called by the main render right after its own question for the lens */
static DWORD Hook_LensNext(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    if (s_viewOpen && s_lensAsk && !G32(0x83036354)) ((void (*)(int, int))LENS_ASK)(0x270F, 1);
    return ((Fn8)Tramp_LensNext)(a, b, c, d, e, f, g, h);
}

/* the middle of a fighter's head: from the waist past the neck */
static BOOL HeadPlace(DWORD p, float *h)
{
    const volatile float *n = (const volatile float *)(G_BODY_NODES + p * 0x200), *pos = (const volatile float *)(G_FIGHTER_SETUP + p * 0x9C + FS_POS);
    float far2 = 0;
    DWORD k;
    for (k = 0; k < 3; k++) h[k] = n[4 + k] + (n[4 + k] - n[k]) * 0.6f, far2 += (h[k] - pos[k]) * (h[k] - pos[k]);
    return far2 < 16;
}

/* game thread, every Photo Mode frame */
static void DofFrame(void)
{
    BOOL af;
    if (!s_dofOk) return;
    s_lensMm = ((int (*)(void))LENS_FOCAL)();
    if (s_dofFocus == 0) {
        s_dofDist = *(volatile float *)LENS_DIST;       /* show what the autofocus found */
    } else if (s_dofFocus < 3 && ViewerFighterOk((DWORD)(s_dofFocus - 1))) {
        volatile float *pos = (volatile float *)(G_FIGHTER_SETUP + (s_dofFocus - 1) * 0x9C + FS_POS);
        float f[3], h[3], d;
        ViewerForward(f);
        d = (pos[0] - s_fcEye[0]) * f[0] + (pos[1] + 1.2f - s_fcEye[1]) * f[1] + (pos[2] - s_fcEye[2]) * f[2];
        if (HeadPlace((DWORD)(s_dofFocus - 1), h)) d = (h[0] - s_fcEye[0]) * f[0] + (h[1] - s_fcEye[1]) * f[1] + (h[2] - s_fcEye[2]) * f[2];
        s_dofDist = d < 0.3f ? 0.3f : d;
    }
    af = FALSE;
    if (s_dofOn && !s_dofFocus) {
        /* Auto: the fighter nearest to the middle of the picture. The game's own autofocus takes what is in the very middle,
         * often the wall between the two, so it is only used for a picture without fighters. */
        float h[3], f[3], best = 0.6f, d = 0;
        DWORD p;
        ViewerForward(f);
        for (p = 0; p < 2; p++) {
            float to, off;
            if (!ViewerFighterOk(p) || !HeadPlace(p, h)) continue;
            h[0] -= s_fcEye[0], h[1] -= s_fcEye[1], h[2] -= s_fcEye[2];
            to = h[0] * f[0] + h[1] * f[1] + h[2] * f[2];
            if (to < 0.3f) continue;      /* beside the camera or behind it */
            off = (h[0] * h[0] + h[1] * h[1] + h[2] * h[2]) / (to * to) - 1;
            if (off < best) best = off, d = to;
        }
        if (d > 0) s_dofDist = *(volatile float *)LENS_DIST = s_lensAsk ? s_dofDist + (d - s_dofDist) * 0.2f : d;
        else af = TRUE;
    }
    s_lensAsk = s_dofOn;
    if (!s_dofOn) return;
    G32(LENS_FSTOP + LENS_OWN * 4) = LENS_BLUR[s_lensAp];
    G32(LENS_AP) = LENS_OWN;
    G32(LENS_AF) = af;
    if (s_dofFocus) *(volatile float *)LENS_DIST = s_dofDist;
}

/* B opens / closes the lens panel; while open the D-pad is its own */
static void LensInput(WORD b, WORD pressed)
{
    static DWORD held;
    WORD lr = (WORD)(b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT));
    int dir = (b & XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 1;
    BOOL step;
    held = lr ? held + 1 : 0;
    step = (pressed & lr) || (held > 18 && !(held & 1));
    if (pressed & XINPUT_GAMEPAD_DPAD_UP) s_lensRow = (s_lensRow + LN_SEL - 1) % LN_SEL;
    if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) s_lensRow = (s_lensRow + 1) % LN_SEL;
    if (!step) return;
    switch (s_lensRow) {
    case LN_DOF: if (pressed & lr) s_dofOn = !s_dofOn; break;
    case LN_FOCUS: if (pressed & lr) s_dofFocus = (s_dofFocus + 4 + dir) % 4; break;
    case LN_DIST: s_dofFocus = 3, s_dofDist = Clamp(s_dofDist + dir * (s_dofDist < 5 ? 0.05f : 0.2f), 0.3f, 60.0f); break;
    case LN_AP: if (pressed & lr || !(held & 7)) s_lensAp = s_lensAp + dir < 0 ? 0 : s_lensAp + dir >= LENS_NAP ? LENS_NAP - 1 : s_lensAp + dir; break;
    }
}

static void LensDraw(void)
{
    static const char *const lab[LN_ROWS] = {"Depth of Field", "Blur", "Focus", "Distance", "Focal Length"};
    static const char *const foc[4] = {"Auto", "P1", "P2", "Manual"};
    char v[32];
    int i, n;
    float x = 860, y = 92;
    GameBox(x - 20, y - 12, 400, 24 + LN_ROWS * 32 + 8, 0xC0);
    for (i = 0; i < LN_ROWS; i++) {
        float ry = y + i * 32;
        DWORD col = i == s_lensRow ? 0xFFFFD24A : i == LN_FOCAL ? 0xFFB0B0B0 : 0xFFFFFFFF;
        if (!s_dofOk) _snprintf(v, sizeof v, "-");
        else if (i == LN_DOF) _snprintf(v, sizeof v, s_dofOn ? "On" : "Off");
        else if (i == LN_FOCUS) _snprintf(v, sizeof v, "%s", foc[s_dofFocus & 3]);
        else if (i == LN_AP) n = LENS_BLUR[s_lensAp], _snprintf(v, sizeof v, "%d   f%d.%d", s_lensAp + 1, n / 10, n % 10);
        else if (i == LN_FOCAL) _snprintf(v, sizeof v, "%d mm", s_lensMm);
        else n = (int)(s_dofDist * 100 + 0.5f), _snprintf(v, sizeof v, "%d.%02d", n / 100, n % 100);
        v[sizeof v - 1] = 0;
        if (i == s_lensRow) SprQuad(PM_ARROW + 3, x - 22, ry - 2, 0.6f, 0.6f, col);
        BaseText(x, ry - 1, lab[i], 0xFF202020, PM_K);
        BaseText(x + 1, ry, lab[i], col, PM_K);
        BaseText(x + 350 - BaseTextW(v, PM_K) - 1, ry - 1, v, 0xFF202020, PM_K);
        BaseText(x + 350 - BaseTextW(v, PM_K), ry, v, col, PM_K);
    }
}

/* ---- Pose (0.96): the chosen fighter's face and motion.
 * Face: 82372CB0(player, code, blend frames; -1 = 10) is the move scripts' expression call; codes 0..7
 * (list 82CE86F8, 0/2/3/7 the same neutral face) and 0x2000..0x2009 (list 82CE88F0). The request
 * counts only in the frame it was made (frame 830369F0), so it is sent twice.
 * Motion: 824140B8(player, id) starts a motion; id < 0x2000 = the character's .mot, 0x2000+ = comon.mot.
 * Its table is found as that function does: modes 2/3 with 830335E8 == 0: 83035E3C[setup+0x22],
 * else program record 830AD870 + 0x84 * 823E6218(setup+0x98), +0x58; comon: 83035D54. Tables hold
 * motion addresses; the first entry is the empty motion, which unused ids share, and the table
 * ends where that motion starts. ---- */
#define FACE_SET   0x82372CB0      /* expression request (player, code, blend): eyes / mouth lists */
#define FACE_UPD   0x82371DC0      /* hand / face / eye update per fighter */
#define FACE_FRZ   0x82FCC8DF      /* the face code's copy of the freeze switch (82354DF8) */
#define MOT_START  0x824140B8
#define MOT_PROG   0x823E6218
#define MOVE_START 0x8240AFB8      /* move change: reads setup +0x30, runs the move's script */
#define SETUP2     0x83033B40      /* the base 824140B8 uses (+0x9C per player) */
#define FACE_W     0x2F030002
#define MOT_W      0x396BA450
#define PROG_W     0x896B683A
#define HAND_SET   0x82372370      /* hand request (player, side, pose, blend) */
#define HAND_ST(slot, side) (0x8302E828 + ((slot) * 2 + (side)) * 0xB0)
enum { PS_FACE, PS_HANDL, PS_HANDR, PS_BANK, PS_MOTION, PS_LOOP, PS_ROWS };
static const WORD FACE_CODE[] = {0, 1, 4, 5, 6, 0x2000, 0x2001, 0x2002, 0x2003, 0x2004, 0x2005, 0x2006, 0x2007, 0x2008, 0x2009};
#define FACE_N (sizeof FACE_CODE / sizeof FACE_CODE[0])
static BOOL s_poseOpen, s_poseOk, s_loop;
static int s_poseRow, s_face[2], s_faceSend[2], s_hand[2][2], s_handSend[2][2], s_motBank, s_motIdx[2] = {1, 1}, s_motSel = -1;
static DWORD s_motHeld, s_loopId = 0xFFFF, s_loopP;
static volatile DWORD s_moveAsk[2];     /* a move to start + 1 */

static DWORD *MotTable(DWORD p, int bank, DWORD *count)
{
    DWORD *t, n, k;
    if (bank) t = (DWORD *)G32(0x83035D54);
    else if ((G8(0x830318FB) == 2 || G8(0x830318FB) == 3) && G32(0x830335E8) == 0)
        t = (DWORD *)G32(0x83035E3C + G8(SETUP2 + p * 0x9C + 0x22) * 4);
    else
        t = (DWORD *)G32(0x830AD870 + 0x58 + 0x84 * ((DWORD (*)(DWORD))MOT_PROG)(G8(SETUP2 + p * 0x9C + 0x98)));
    *count = 0;
    if (!t || !MmIsAddressValid(t) || t[0] <= (DWORD)t || (t[0] - (DWORD)t) & 3) return NULL;
    n = (t[0] - (DWORD)t) / 4;
    if (n > 0x400) n = 0x400;               /* ids are 10 bits */
    /* the table ends at its first entry that is not a motion (about 1000 in the shipped files) */
    for (k = 1; k < n; k++)
        if (t[k] < t[0] || t[k] - (DWORD)t > 0x2000000) break;
    *count = k;
    return t;
}

/* the move's script, found as 8240AFB8 does (0 = none) */
static DWORD MoveScript(DWORD p, DWORD id)
{
    DWORD s = SETUP2 + p * 0x9C, list, e;
    BYTE m = G8(0x830318FB);
    if (id >= 0x2000) list = G32(0x830AD870 + 0x264);
    else list = G32(0x830AD870 + 0x54 + 0x84 * ((m == 2 || m == 3) && G8(0x82FCC93A) == 2 ? G8(s + 0x21) : G8(s + 0x98)));
    if (!list || !MmIsAddressValid((void *)list)) return 0;
    e = G32(list + (id & 0x3FF) * 4);
    return e && MmIsAddressValid((void *)e) ? e : 0;
}

/* next real motion from i in direction dir (skips ids that share the empty motion) */
static int MotNext(DWORD *t, DWORD n, int i, int dir)
{
    DWORD k;
    for (k = 0; k < n; k++) {
        i = (i + dir + (int)n) % (int)n;
        if (i && t[i] != t[0] && MmIsAddressValid((void *)t[i])) return i;
    }
    return 0;
}

static void PoseCheck(void)
{
    s_poseOk = g_build == BUILD_REV1 && CodeIs(FACE_SET + 0x10, FACE_W) && CodeIs(MOT_START + 0x2C, MOT_W)
        && CodeIs(MOT_PROG + 4, PROG_W) && G32(0x82CE86F8) == 8 && G32(0x82CE88F0) == 10
        && CodeIs(MOVE_START, 0x7D8802A6) && CodeIs(MOVE_START + 0x1C, 0x1F5E009C)
        && CodeIs(FACE_UPD + 0x10, 0x9421FF90) && CodeIs(0x82354DF8, 0x9949C8DF)
        && CodeIs(HAND_SET, 0x7D8802A6) && CodeIs(HAND_SET + 8, 0x2F030002);
}

__declspec(naked) static void Tramp_FaceUpd(void)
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
    }
}

/* 82371DC0: the face driver stands while the game is frozen (its copy 82FCC8DF of the switch).
 * In Photo Mode it runs when a face or a hand is picked or a fighter plays; what was picked is asked for
 * right here, in the frame the driver reads it, whenever the fighter shows something else (a motion has its own). */
/* the hand poses the fighter has: list of {pose, key} at +0x8C, count at +0x90; 0 = none picked */
/* side 0 is the right hand, 1 the left one */
static int HandPose(DWORD p, int side, int i)
{
    DWORD st = HAND_ST(G8(SETUP2 + p * 0x9C + 0x21), side), list = G32(st + 0x8C);
    return i > 0 && i <= (int)G32(st + 0x90) && list && MmIsAddressValid((void *)list) ? (signed char)G8(list + (i - 1) * 2) : -1;
}

static BOOL PoseAsk(DWORD p)
{
    DWORD slot = G8(SETUP2 + p * 0x9C + 0x21), f = 0x8302BC98 + slot * 0x244, code;
    int k;
    BOOL run = s_viewPlay[p] || s_viewStep[p];
    if (s_face[p] || s_faceSend[p]) {
        code = FACE_CODE[s_face[p]];
        if (G32(f + 4) != code) ((void (*)(DWORD, DWORD, int))FACE_SET)(p, code, 6);
        if (s_face[p]) G32(f + 0x21C) = 0x3C;       /* how long the game keeps it */
        run = TRUE;
    }
    for (k = 0; k < 2; k++) {
        int pose = s_hand[p][k] ? HandPose(p, k, s_hand[p][k]) : 0;
        if (pose < 0 || (!s_hand[p][k] && !s_handSend[p][k])) continue;
        if (s_hand[p][k] ? G32(HAND_ST(slot, k) + 4) != (DWORD)pose : s_handSend[p][k] == 20)
            ((void (*)(DWORD, int, int, int))HAND_SET)(p, k, pose, 6);
        run = TRUE;
    }
    return run;
}

static DWORD Hook_FaceUpd(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r, p;
    BYTE was, wasf;
    if (!s_viewOpen || !s_poseOk) return ((Fn8)Tramp_FaceUpd)(a, b, c, d, e, f, g, h);
    for (p = 0; p < 2 && !(ViewerFighterOk(p) && G8(SETUP2 + p * 0x9C + 0x21) == (BYTE)b); p++) {}
    if (p > 1 || !PoseAsk(p)) return ((Fn8)Tramp_FaceUpd)(a, b, c, d, e, f, g, h);
    was = G8(G_FREEZE), wasf = G8(FACE_FRZ);
    G8(G_FREEZE) = 0, G8(FACE_FRZ) = 0;
    r = ((Fn8)Tramp_FaceUpd)(a, b, c, d, e, f, g, h);
    G8(G_FREEZE) = was, G8(FACE_FRZ) = wasf;
    return r;
}

/* a move starts in the next step of the fighter (Hook_PoseStep) */
static void MoveRequest(DWORD p, DWORD id)
{
    s_moveAsk[p] = id + 1;
    s_viewStep[p] = 1;
}

/* right before the motion step 82415FA8: setup +0x30 = the move, +0x40 = 1 makes the step start it with its script
 * (8240AFB8), which moves the hands, the face and the mouth. Set earlier, the standing fight logic takes it back */
static void MoveStart(DWORD p)
{
    DWORD id = s_moveAsk[p] - 1, s = SETUP2 + p * 0x9C;
    s_moveAsk[p] = 0;
    if (MoveScript(p, id)) G16(s + 0x30) = (WORD)id, G8(s + 0x40) = 1;
    else ((void (*)(DWORD, DWORD))MOT_START)(p, id);
}

/* game thread, every Photo Mode frame */
static void PoseFrame(void)
{
    DWORD p = s_viewFighter, k;
    if (!s_poseOk) return;
    for (k = 0; k < 2; k++) {
        if (s_faceSend[k]) s_faceSend[k]--;
        if (s_handSend[k][0]) s_handSend[k][0]--;
        if (s_handSend[k][1]) s_handSend[k][1]--;
    }
    if (s_motSel >= 0 && !s_motHeld) {          /* start the picked move once the D-pad is let go */
        DWORD n, *t = MotTable(p, s_motBank, &n), id = (DWORD)s_motSel | (s_motBank ? 0x2000 : 0);
        DWORD cn, *ct = MotTable(p, 1, &cn);
        /* 824140B8 takes the common table also for a character id while a common motion plays */
        if (!s_motBank && G16(SETUP2 + p * 0x9C + 0x30) >= 0x2000 && (!ct || (DWORD)s_motSel >= cn))
            t = NULL;
        if (t && (DWORD)s_motSel < n && t[s_motSel] != t[0]) {
            MoveRequest(p, id);
            s_loopId = id, s_loopP = p;
        }
        s_motSel = -1;
    } else if (s_loop && s_loopId != 0xFFFF && ViewerFighterOk(s_loopP) &&
               G16(0x830BA450 + s_loopP * 2) != (WORD)s_loopId)
        MoveRequest(s_loopP, s_loopId);         /* the move ended: again */
}

static void PoseInput(WORD b, WORD pressed)
{
    static DWORD held;
    WORD lr = (WORD)(b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT));
    int dir = (b & XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 1, p = (int)s_viewFighter;
    BOOL step;
    held = lr ? held + 1 : 0;
    s_motHeld = held;
    step = (pressed & lr) || (held > 18 && !(held & 1));
    if (pressed & XINPUT_GAMEPAD_DPAD_UP) s_poseRow = (s_poseRow + PS_ROWS - 1) % PS_ROWS;
    if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) s_poseRow = (s_poseRow + 1) % PS_ROWS;
    if (!step || !s_poseOk) return;
    if (s_poseRow == PS_FACE) {
        s_face[p] = (s_face[p] + FACE_N + dir) % FACE_N;
        s_faceSend[p] = 21;
    } else if (s_poseRow == PS_HANDL || s_poseRow == PS_HANDR) {
        int side = s_poseRow == PS_HANDL, n = (int)G32(HAND_ST(G8(SETUP2 + p * 0x9C + 0x21), side) + 0x90) + 1;
        if (n < 1 || n > 64) n = 1;
        s_hand[p][side] = (s_hand[p][side] + n + dir) % n;
        s_handSend[p][side] = 21;
    } else if (s_poseRow == PS_BANK) {
        if (pressed & lr) s_motBank ^= 1, s_motIdx[0] = s_motIdx[1] = 1;
    } else if (s_poseRow == PS_LOOP) {
        if (pressed & lr) s_loop = !s_loop;
    } else {
        DWORD n, *t = MotTable((DWORD)p, s_motBank, &n);
        int i = t ? MotNext(t, n, s_motIdx[s_motBank], dir) : 0;
        if (i) s_motIdx[s_motBank] = i, s_motSel = i;
    }
}

static void PoseDraw(void)
{
    static const char *const lab[PS_ROWS] = {"Expression", "Left Hand", "Right Hand", "Motions", "Motion", "Loop"};
    char v[32];
    int i, n, p = (int)s_viewFighter;
    float x = 860, y = 92;
    GameBox(x - 20, y - 12, 400, 24 + PS_ROWS * 32 + 8, 0xC0);
    for (i = 0; i < PS_ROWS; i++) {
        float ry = y + i * 32;
        DWORD col = i == s_poseRow ? 0xFFFFD24A : 0xFFFFFFFF;
        if (!s_poseOk) _snprintf(v, sizeof v, "-");
        else if (i == PS_FACE) {
            if (s_face[p]) _snprintf(v, sizeof v, "Face %d", s_face[p]);
            else _snprintf(v, sizeof v, "Default");
        } else if (i == PS_HANDL || i == PS_HANDR) {
            n = s_hand[p][i == PS_HANDL];
            if (n) _snprintf(v, sizeof v, "Hand %d", n);
            else _snprintf(v, sizeof v, "Default");
        } else if (i == PS_BANK) _snprintf(v, sizeof v, s_motBank ? "Common" : "Character");
        else if (i == PS_LOOP) _snprintf(v, sizeof v, s_loop ? "On" : "Off");
        else _snprintf(v, sizeof v, "%s %03X", s_motBank ? "C" : "M", s_motIdx[s_motBank]);
        v[sizeof v - 1] = 0;
        if (i == s_poseRow) SprQuad(PM_ARROW + 3, x - 22, ry - 2, 0.6f, 0.6f, col);
        BaseText(x, ry - 1, lab[i], 0xFF202020, PM_K);
        BaseText(x + 1, ry, lab[i], col, PM_K);
        BaseText(x + 350 - BaseTextW(v, PM_K) - 1, ry - 1, v, 0xFF202020, PM_K);
        BaseText(x + 350 - BaseTextW(v, PM_K), ry, v, col, PM_K);
    }
}

static void ViewerOpen(DWORD user)
{
    float d[3], n;
    s_viewOpen = TRUE;
    s_lensOpen = s_poseOpen = FALSE;
    s_face[0] = s_face[1] = s_faceSend[0] = s_faceSend[1] = 0;
    memset(s_hand, 0, sizeof s_hand), memset(s_handSend, 0, sizeof s_handSend);
    s_moveAsk[0] = s_moveAsk[1] = 0;
    s_motSel = -1, s_loopId = 0xFFFF;
    PoseCheck();
    Log("pose: panel %s", s_poseOk ? "on" : "off (code differs)");
    DofSave();
    s_viewOwner = user;
    s_viewUndrawn = 0;
    s_viewFighter = 0;
    s_viewMode = 0;
    s_viewPlay[0] = s_viewPlay[1] = 0;
    s_viewStep[0] = s_viewStep[1] = 0;
    s_viewHead[0] = s_viewHead[1] = 0;
    memset(s_viewTilt, 0, sizeof s_viewTilt);
    /* the camera starts where the game's camera is */
    s_fcEye[0] = FGet(G_CAM_EYE_X), s_fcEye[1] = FGet(G_CAM_EYE_Y), s_fcEye[2] = FGet(G_CAM_EYE_Z);
    d[0] = FGet(G_CAM_TGT_X) - s_fcEye[0], d[1] = FGet(G_CAM_TGT_Y) - s_fcEye[1], d[2] = FGet(G_CAM_TGT_Z) - s_fcEye[2];
    n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (n < 0.001f) d[0] = 0, d[1] = 0, d[2] = 1, n = 1;
    s_fcYaw = atan2f(d[0], d[2]);
    s_fcPitch = asinf(d[1] / n);
    G8(G_FREEZE) = 1;
    s_menuBlock[user] = TRUE;
    Trace(TRACE_MENU, 9, user, G8(G_GAME_MODE), G8(G_GAME_MODE2));
}

static void ViewerClose(void)
{
    DofRestore();
    s_lensAsk = FALSE;
    s_viewOpen = FALSE;
    ViewerCloth(FALSE);
    G8(G_FREEZE) = 0;
    s_menuBlock[s_viewOwner] = TRUE;
    Trace(TRACE_MENU, 10, 0, 0, 0);
}

static float Stick(short v) { return (v > 8000 || v < -8000) ? (float)v / 32768.0f : 0.0f; }

/* game thread, once per pad per frame (from MenuInput); TRUE when the viewer has the pads */
static void HeadFree(DWORD p);
static BOOL PauseAsked(DWORD user);
static BOOL ViewerInput(DWORD user, XINPUT_GAMEPAD *pad)
{
    WORD b = pad->wButtons, pressed = (WORD)(b & ~s_viewPrev[user]);
    const WORD both = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    BOOL combo = (b & both) == both && (pressed & both);
    s_viewPrev[user] = b;
    if (!s_viewOpen) {
        combo = combo || PauseAsked(user);
        if (!s_on_select && !s_menuOpen && combo && !s_fontFailed && ViewerFighterOk(0)) ViewerOpen(user);
        return s_viewOpen;
    }
    if (user != s_viewOwner) return TRUE;
    if ((s_viewHud != 1 && ++s_viewUndrawn > 90) || s_on_select || !ViewerFighterOk(0) || combo) {
        ViewerClose();
        return TRUE;
    }
    G8(G_FREEZE) = 1;  /* held: the game's own code clears it after its hit-stops */
    ViewerCloth(s_viewPhysics);
    DofFrame();
    PoseFrame();
    {
        DWORD p = s_viewFighter, fs = G_FIGHTER_SETUP + p * 0x9C;
        float lx = Stick(pad->sThumbLX), ly = Stick(pad->sThumbLY), rx = Stick(pad->sThumbRX), ry = Stick(pad->sThumbRY);
        float lt = pad->bLeftTrigger > 30 ? pad->bLeftTrigger / 255.0f : 0, rt = pad->bRightTrigger > 30 ? pad->bRightTrigger / 255.0f : 0;
        float fx = sinf(s_fcYaw), fz = cosf(s_fcYaw), gx = -fz, gz = fx;  /* forward / right on the floor */
        if (pressed & XINPUT_GAMEPAD_B) {        /* B: lens -> pose -> off */
            BOOL l = s_lensOpen;
            s_lensOpen = !s_lensOpen && !s_poseOpen;
            s_poseOpen = l;
        }
        if (s_lensOpen || s_poseOpen) {
            if (s_lensOpen) LensInput(b, pressed);
            else PoseInput(b, pressed);
            pressed &= (WORD)~(XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
        }
        if (pressed & XINPUT_GAMEPAD_START) PhotoTake();
        if (pressed & XINPUT_GAMEPAD_Y) s_viewMode ^= 1;
        if (pressed & XINPUT_GAMEPAD_BACK) s_viewHud = (s_viewHud + 1) % 3;
        if (pressed & XINPUT_GAMEPAD_DPAD_UP) s_viewPhysics = !s_viewPhysics;
        if (pressed & XINPUT_GAMEPAD_A) {
            DWORD q = p ^ 1;
            if (ViewerFighterOk(q)) s_viewFighter = q;
        }
        if (pressed & XINPUT_GAMEPAD_X) s_viewPlay[p] ^= 1;
        if ((pressed & XINPUT_GAMEPAD_DPAD_RIGHT) && !s_viewPlay[p]) s_viewStep[p] = 1;
        if (s_viewMode == 0) {
            float sp = (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 0.15f : 0.04f, f[3];
            s_fcYaw -= rx * 0.04f;
            s_fcPitch = Clamp(s_fcPitch + ry * 0.03f, -1.5f, 1.5f);
            ViewerForward(f);
            s_fcEye[0] += (f[0] * ly + gx * lx) * sp;
            s_fcEye[1] += f[1] * ly * sp + (rt - lt) * sp;
            s_fcEye[2] += (f[2] * ly + gz * lx) * sp;
        } else {
            volatile float *pos = (volatile float *)(fs + FS_POS);
            if (lx != 0 || ly != 0) {
                pos[0] += (gx * lx + fx * ly) * 0.03f;
                pos[2] += (gz * lx + fz * ly) * 0.03f;
            }
            if (lt != 0 || rt != 0) pos[1] += (rt - lt) * 0.02f;
            if (rx != 0 || ry != 0 || (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))) HeadFree(p);
            if (rx != 0) {
                DWORD a = (G32(G_FACING_COPY + p * 4) + (DWORD)(long)(rx * -0x300)) & 0xFFFF;
                G32(G_FACING_COPY + p * 4) = a;
                G32(fs + FS_FACING) = (a - 0x4000) & 0xFFFF;
            }
            /* tilt: right stick up / down pitch, LB / RB roll, D-pad down upright again */
            s_viewTilt[p][0] = Clamp(s_viewTilt[p][0] - ry * 0.03f, -3.1f, 3.1f);
            if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) s_viewTilt[p][1] = Clamp(s_viewTilt[p][1] + 0.03f, -3.1f, 3.1f);
            if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) s_viewTilt[p][1] = Clamp(s_viewTilt[p][1] - 0.03f, -3.1f, 3.1f);
            if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) s_viewTilt[p][0] = s_viewTilt[p][1] = 0;
        }
    }
    return TRUE;
}

/* 8241BF48(player): how the head turns this frame: 0 as in the motion, 3 to the opponent, -1 while the game is frozen = the last
 * direction, kept in the world: in Photo Mode the head stood still while the body moved. A fighter that plays, or was turned or
 * tilted, gets the motion's head; the game's own blend (830BC268 + player * 0x60: +0x58 start, +0x5A frames) leads there. */
#define G_HEAD        T(0x830BC268)
__declspec(naked) static void Tramp_HeadWay(void)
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
        li r3, 209   /* never runs; keeps the slots distinct */
        blr
    }
}

static int Hook_HeadWay(DWORD p)
{
    if (s_viewOpen && p < 2 && s_viewHead[p]) return 0;
    return ((int (*)(DWORD))Tramp_HeadWay)(p);
}

static void HeadFree(DWORD p)
{
    DWORD h = G_HEAD + p * 0x60;
    if (p > 1 || s_viewHead[p] || !s_headOk) return;
    s_viewHead[p] = 1;
    if (G8(h + 0x5B) != 0xFF) G8(h + 0x5A) = 10, G8(h + 0x58) = 1;
}

/* 824165F0(player): per fighter every frame, right after the motion step (skipped while
 * frozen). A playing fighter, or one frame on: its motion step here, unfrozen for it. */
static DWORD Hook_PoseStep(DWORD p, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    if (s_viewOpen && p < 2 && (s_viewPlay[p] || s_viewStep[p])) {
        BYTE was = G8(G_FREEZE);
        s_viewStep[p] = 0;
        HeadFree(p);
        if (s_moveAsk[p]) MoveStart(p);
        G8(G_FREEZE) = 0;
        ((Fn8)T(0x82415FA8))(p, 0, 0, 0, 0, 0, 0, 0);
        G8(G_FREEZE) = was;
    }
    WetFeel(p);
    return ((Fn8)Tramp_PoseStep)(p, b, c, d, e, f, g, h);
}

/* 82416780(player): builds the fighter's root in the world matrix; the first facing turn
 * of it (Hook_RotY) gets the viewer's tilt after it */
static DWORD Hook_PoseRoot(DWORD p, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r;
    s_rootP = (s_viewOpen && p < 2 && (s_viewTilt[p][0] != 0 || s_viewTilt[p][1] != 0)) ? (int)p : -1;
    r = ((Fn8)Tramp_PoseRoot)(p, b, c, d, e, f, g, h);
    s_rootP = -1;
    return r;
}

/* 82731DA0(matrix, angle): matrix = turn about y x matrix (8279B4F0). The tilt goes in the
 * same way, after the facing: about the fighter's own side and forward axes. */
static DWORD Hook_RotY(DWORD m, DWORD a, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    static __declspec(align(16)) float rm[16];
    DWORD r = ((Fn8)Tramp_RotY)(m, a, c, d, e, f, g, h);
    int p = s_rootP;
    if (p >= 0 && m == G_WORLD) {
        float cp = cosf(s_viewTilt[p][0]), sp = sinf(s_viewTilt[p][0]);
        float cr = cosf(s_viewTilt[p][1]), sr = sinf(s_viewTilt[p][1]);
        s_rootP = -1;
        /* roll about z, then pitch about x (row vectors, as D3DX) */
        rm[0] = cr,       rm[1] = sr,       rm[2] = 0,   rm[3] = 0;
        rm[4] = -sr * cp, rm[5] = cr * cp,  rm[6] = sp,  rm[7] = 0;
        rm[8] = sr * sp,  rm[9] = -cr * sp, rm[10] = cp, rm[11] = 0;
        rm[12] = 0,       rm[13] = 0,       rm[14] = 0,  rm[15] = 1;
        ((Fn8)T(0x8279B4F0))(m, (DWORD)rm, m, 0, 0, 0, 0, 0);
    }
    return r;
}

/* 82337708 CHR_PhysFrame(fighter, slot): physics on: not frozen for this call */
static DWORD Hook_PhysFrame(DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    DWORD r;
    BYTE was;
    if (!s_viewOpen || !s_viewPhysics) return ((Fn8)Tramp_PhysFrame)(a, b, c, d, e, f, g, h);
    was = G8(G_FREEZE);
    G8(G_FREEZE) = 0;
    r = ((Fn8)Tramp_PhysFrame)(a, b, c, d, e, f, g, h);
    G8(G_FREEZE) = was;
    return r;
}

/* 8231A4D8(camera): builds a camera's matrices and frustum from its eye and target. The
 * viewer's eye / target go in for this build (the game's own come back after it). */
static DWORD Hook_CamBuild(DWORD cam, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    float saved[6], fw[3];
    volatile float *eye, *tgt;
    DWORD r, k;
    if (!s_viewOpen && cam >= G_CAMERAS && cam < G_CAMERAS + 5 * 0x10F0)   /* 1.13: a breaking floor's own view */
        NsBreakCamera((volatile float *)(cam + 0xA8), (volatile float *)(cam + 0xB8));
    if (!s_viewOpen || cam < G_CAMERAS || cam >= G_CAMERAS + 5 * 0x10F0)
        return ((Fn8)Tramp_CamBuild)(cam, b, c, d, e, f, g, h);
    eye = (volatile float *)(cam + 0xA8);
    tgt = (volatile float *)(cam + 0xB8);
    for (k = 0; k < 3; k++) saved[k] = eye[k], saved[3 + k] = tgt[k];
    ViewerForward(fw);
    for (k = 0; k < 3; k++) eye[k] = s_fcEye[k], tgt[k] = s_fcEye[k] + fw[k] * 3.0f;
    r = ((Fn8)Tramp_CamBuild)(cam, b, c, d, e, f, g, h);
    for (k = 0; k < 3; k++) eye[k] = saved[k], tgt[k] = saved[3 + k];
    return r;
}

static const char *const CHAR_NAME[NUM_CHARS] = {
    "Zack", "Tina", "Jann Lee", "Ein", "Hayabusa", "Kasumi", "Gen Fu", "Helena", "Leon", "Bass", "Kokoro", "Hayate",
    "Lei Fang", "Ayane", "Eliot", "La Mariposa", "Alpha-152", "Tengu", "Spartan-458", "Brad Wong", "Christie", "Hitomi",
    "NPC", "Kasumi", "Bayman"};

/* ---- HUD (0.94): the game's own pieces of spBase (sprite slot 0, always loaded): the subtitle /
 * description black box (206 / 207, GameBox), its menu font (BaseText), the A B X Y buttons
 * (190-193), LB RB LT RT (194-197, 80x51), the analog stick (198), the dark key cap (205, BACK),
 * the arrows (252 down, 253 up, 254 left, 255 right) ---- */
#define PM_LB      194
#define PM_STICK   198
#define PM_KEYCAP  205
enum { PB_A, PB_B, PB_X, PB_Y, PB_LB, PB_RB, PB_LT, PB_RT, PB_LS, PB_RS, PB_UP, PB_DOWN, PB_LEFT, PB_RIGHT, PB_BACK, PB_START, PB_BOTH };

/* one button glyph at x (text line y), returns its end */
static float PmButton(int b, float x, float y)
{
    switch (b) {
    case PB_A: case PB_B: case PB_X: case PB_Y:
        SprQuad(BASE_BTN_A + (b - PB_A), x, y - 5, 0.65f, 0.65f, 0xFFFFFFFF);
        return x + 30;
    case PB_LB: case PB_RB: case PB_LT: case PB_RT:
        SprQuad(PM_LB + (b - PB_LB), x, y - 4, 0.58f, 0.58f, 0xFFFFFFFF);
        return x + 46;
    case PB_LS: case PB_RS: case PB_BOTH:
        SprQuad(PM_STICK, x, y - 5, 0.65f, 0.65f, 0xFFFFFFFF);
        BaseText(x + 10, y + 2, b == PB_LS ? "L" : b == PB_RS ? "R" : "L", 0xFF202020, 0.6f);
        if (b != PB_BOTH) return x + 30;
        BaseText(x + 32, y, "-", 0xFFFFFFFF, PM_K);
        SprQuad(PM_STICK, x + 40, y - 5, 0.65f, 0.65f, 0xFFFFFFFF);
        BaseText(x + 50, y + 2, "R", 0xFF202020, 0.6f);
        return x + 70;
    case PB_UP: case PB_DOWN: case PB_LEFT: case PB_RIGHT:
        SprQuad(PM_ARROW + (b == PB_DOWN ? 0 : b == PB_UP ? 1 : b == PB_LEFT ? 2 : 3), x, y - 2, 0.8f, 0.8f, 0xFFFFFFFF);
        return x + 24;
    case PB_START:
        SprQuad(PM_KEYCAP, x, y - 5, 0.8f, 0.6f, 0xFFFFFFFF);
        BaseText(x + 32 - BaseTextW("START", 0.5f) * 0.5f, y + 4, "START", 0xFFFFFFFF, 0.5f);
        return x + 66;
    case PB_BACK:
        SprQuad(PM_KEYCAP, x, y - 5, 0.75f, 0.6f, 0xFFFFFFFF);
        BaseText(x + 30 - BaseTextW("BACK", 0.55f) * 0.5f, y + 3, "BACK", 0xFFFFFFFF, 0.55f);
        return x + 62;
    }
    return x;
}

typedef struct { signed char b1, b2; const char *what; } PmPrompt;

/* prompts with the game's dark shadow, wrapped at the right edge; returns the next line's y */
static float PmPrompts(const PmPrompt *p, int n, float y)
{
    float x = 70;
    int i;
    for (i = 0; i < n; i++) {
        float w = (p[i].b1 >= PB_LB && p[i].b1 <= PB_RT ? 46 : p[i].b1 == PB_BOTH ? 70 : p[i].b1 == PB_BACK ? 62 : p[i].b1 == PB_START ? 66 : 30) +
                  (p[i].b2 >= 0 ? 50 : 0) + 6 + BaseTextW(p[i].what, PM_K) + 26;
        if (x + w > 1215) x = 70, y += 34;
        x = PmButton(p[i].b1, x, y);
        if (p[i].b2 >= 0) x = PmButton(p[i].b2, x + 2, y);
        BaseText(x + 6 - 1, y - 1, p[i].what, 0xFF202020, PM_K);
        x = BaseText(x + 6, y, p[i].what, 0xFFFFFFFF, PM_K) + 26;
    }
    return y + 34;
}

/* sprite pass (from Hook_FlushQueue) */
static void ViewerDraw(void)
{
    static const PmPrompt cam[] = {
        {PB_LS, -1, "Fly"}, {PB_RS, -1, "Look"}, {PB_LT, PB_RT, "Down - Up"}, {PB_RB, -1, "Fast"},
        {PB_Y, -1, "Fighter"}, {PB_A, -1, "Switch"}, {PB_X, -1, "Play"}, {PB_UP, -1, "Physics"},
        {PB_B, -1, "Lens / Pose"}, {PB_START, -1, "Picture"}, {PB_BACK, -1, "HUD"}, {PB_BOTH, -1, "Exit"}};
    static const PmPrompt fig[] = {
        {PB_LS, -1, "Move"}, {PB_RS, -1, "Turn - Tilt"}, {PB_LB, PB_RB, "Roll"}, {PB_DOWN, -1, "Upright"},
        {PB_LT, PB_RT, "Down - Up"}, {PB_Y, -1, "Camera"}, {PB_A, -1, "Switch"}, {PB_X, -1, "Play"},
        {PB_RIGHT, -1, "Frame"}, {PB_UP, -1, "Physics"}, {PB_B, -1, "Lens / Pose"}, {PB_START, -1, "Picture"}, {PB_BACK, -1, "HUD"}, {PB_BOTH, -1, "Exit"}};
    char v[128];
    DWORD p = s_viewFighter, chr = G8(G_FIGHTER_SETUP + p * 0x9C + 0x41);
    float x;
    PhotoDraw();
    if (s_viewHud == 1) return;  /* clean picture */
    if (!BaseLoaded()) {  /* no spBase (should not happen): the plugin's own font */
        _snprintf(v, sizeof v, "Photo Mode   %s   P%u %s", s_viewMode ? "FIGHTER" : "CAMERA", p + 1,
                  chr < NUM_CHARS ? CHAR_NAME[chr] : "?");
        v[sizeof v - 1] = 0;
        MenuText(50, 40, v, COL_HEAD);
        return;
    }
    /* top: the black box, PHOTO MODE and the state */
    GameBox(40, 26, 1200, 50, 0xC0);
    BaseText(70 - 1, 39 - 1, "PHOTO MODE", 0xFF202020, 1.0f);
    x = BaseText(70, 39, "PHOTO MODE", 0xFFFFD24A, 1.0f) + 40;
    _snprintf(v, sizeof v, "%s   P%u %s   %s   Frame %d   Physics %s", s_viewMode ? "Fighter" : "Camera", p + 1,
              chr < NUM_CHARS ? CHAR_NAME[chr] : "-", s_viewPlay[p] ? "Playing" : "Paused",
              (int)*(volatile float *)(G_ANIM_CLOCK + p * 0x34), s_viewPhysics ? "On" : "Off");
    v[sizeof v - 1] = 0;
    BaseText(x - 1, 41 - 1, v, 0xFF202020, PM_K);
    BaseText(x, 41, v, 0xFFFFFFFF, PM_K);
    /* bottom: the black box and the buttons */
    if (s_lensOpen) LensDraw();
    else if (s_poseOpen) PoseDraw();
    GameBox(40, 720 - 104, 1200, 82, 0xC0);
    if (s_viewMode) PmPrompts(fig, sizeof fig / sizeof fig[0], 720 - 92);
    else PmPrompts(cam, sizeof cam / sizeof cam[0], 720 - 92);
}
