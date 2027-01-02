/* 1.35: the news of the main menu (included by mods_page.c, after mods_draw.c). A line of text slides through the
 * bar at the top: update/news.txt of the repo on GitHub, or the names of the newest mods. Under it a card shows the
 * newest mods of GameBanana one after the other; LB and RB change it, X opens it in the MODS page. The pictures
 * are only in memory while the main menu is on the screen. The thread of the update window fetches everything. */
#define NW_PW 320            /* a picture's place in the texture, one under the other; its width is the texture's */
#define NW_PH 180
#define NW_X 80.0f           /* the card */
#define NW_Y 104.0f
#define NW_W 322.0f
#define NW_H 284.0f
#define NW_TX 78.0f          /* the sliding text */
#define NW_TW 680.0f
#define NW_TY 47.0f
#define NW_TK 0.85f
#define NW_STAY 7000         /* ms each mod stays */
static char s_nwText[1200];
static volatile DWORD s_nwLen;
static DWORD *s_nwPix;
static volatile WORD s_nwSize[NW_N][2];
static DWORD s_nwRec[10], s_nwAt, s_nwAge;

static DWORD NewsCount(void) { return !s_gb ? 0 : s_gbN < NW_N ? s_gbN : NW_N; }

/* one item more for the sliding text: letters the game's font has, the others without their accents */
static void NewsAdd(const char *s, DWORD n)
{
    static const char plain[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    DWORD at = s_nwLen, i, old = at;
    if (at) for (i = 0; i < 12 && at < sizeof s_nwText - 1; i++) s_nwText[at++] = i == 6 ? '-' : ' ';
    for (i = 0; i < n && s[i] && at < sizeof s_nwText - 1; i++) {
        BYTE c = (BYTE)s[i];
        if (c == 0xC3 && i + 1 < n && ((BYTE)s[i + 1] & 0xC0) == 0x80) c = plain[s[++i] & 63];
        if (c >= 32 && c < 127) s_nwText[at++] = (char)c;
    }
    s_nwText[at] = 0;
    __lwsync();
    s_nwLen = at > old ? at : old;
}

static void NewsLines(void)
{
    char *b = (char *)CoreAlloc(2048), line[160];
    UpdMem m;
    DWORD i, n;
    s_nwLen = 0;
    if (b) {
        m.b = b, m.n = 0, m.most = 2047;
        if (HttpGet(UPD_SITE "update/news.txt", UpdSinkMem, &m)) {
            const char *p = b;
            b[m.n] = 0;
            while (*p) {
                n = (DWORD)strcspn(p, "\r\n");
                if (n && *p != '#') NewsAdd(p, n);
                p += n, p += strspn(p, "\r\n");
            }
        }
        CoreFree(b);
    }
    if (s_updNew) {
        _snprintf(line, sizeof line, "doa4mods %s is out! Press Y to update", s_updVer);
        line[sizeof line - 1] = 0, NewsAdd(line, sizeof line);
    }
    for (i = 0; i < 3 && i < NewsCount(); i++) {
        _snprintf(line, sizeof line, "New mod: %s by %s", s_gb[i].name, s_gb[i].by);
        line[sizeof line - 1] = 0, NewsAdd(line, sizeof line);
    }
}

/* the update window's thread, once its own work is done */
static void NewsFetch(void)
{
    DWORD i;
    s_nwRun = TRUE;
    if (!s_gbN && !GbList()) Log("news: no list of mods: %s", s_mmErr);
    if (!s_netStop && !s_nwLen) NewsLines();
    if (!s_netStop && s_gbN && !s_nwPix && (s_nwPix = PicMem(NW_PW, NW_PH * NW_N)) != NULL) {
        memset((void *)s_nwSize, 0, sizeof s_nwSize);
        PicTemplate();
        PicRec(s_nwRec, s_nwPix, NW_PW, NW_PH * NW_N);
        s_fontHandles[SP_NEWS * 2] = (DWORD)s_nwRec, s_fontHandles[SP_NEWS * 2 + 1] = 0;
        __sync();
        s_nwOn = TRUE;
    }
    for (i = 0; s_nwPix && i < NewsCount() && !s_netStop; i++) {
        DWORD w = 0, h = 0, *at = s_nwPix + i * NW_PH * NW_PW;
        if (s_nwSize[i][0]) continue;
        if (!GbFetch(s_gb[i].pic, at, NW_PW, NW_PW, NW_PH, &w, &h) && (s_netStop || !GbFetch(s_gb[i].thumb, at, NW_PW, NW_PW, NW_PH, &w, &h))) continue;
        s_nwSize[i][1] = (WORD)h;
        __sync();
        s_nwSize[i][0] = (WORD)w;
    }
    s_nwDone = !s_netStop && s_gbN;
    s_nwTries++;
    if (s_nwDone) Log("news: %u mods in the main menu, %u letters of text", NewsCount(), s_nwLen);
    __lwsync();
    s_nwRun = FALSE;
}

/* plugin thread: the pictures go when the main menu is left */
static __declspec(noinline) void NewsService(void)
{
    DWORD t = GetTickCount() - s_nwSeen;
    if (s_nwRun && (s_mdOpen || s_glOpen || s_updWant || t > 1500)) s_netStop = TRUE;
    if (!s_nwPix || s_updRun || s_nwRun) return;
    if (t <= 1500) s_nwOn = TRUE;    /* back in time */
    else {
        if (s_nwOn) {
            s_nwOn = FALSE;
            __sync();
            return;              /* the next round: nothing draws them any more */
        }
        PhysFree(s_nwPix);
        s_nwPix = NULL, s_nwDone = FALSE, s_nwTries = 0;
    }
}

/* game thread, the main menu waits: LB and RB. TRUE for X: the MODS page opens with this mod */
static BOOL NewsInput(WORD pressed)
{
    DWORD n = NewsCount();
    if (!n || !s_nwOn) return FALSE;
    if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) s_nwAt = (s_nwAt + n - 1) % n, s_nwAge = 0;
    if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) s_nwAt = (s_nwAt + 1) % n, s_nwAge = 0;
    if (!(pressed & XINPUT_GAMEPAD_X) || s_nwAt >= n) return FALSE;
    s_mdTab = 1, s_mdRow[1] = (int)s_nwAt, s_mdTop[1] = 0;
    return TRUE;
}

/* the text in the top bar: letters come in at the right end and fade out at the left one */
static void NewsLine(DWORD dt, float t)
{
    static float pos, all;
    static DWORD len;
    const short *r = (const short *)G32(G_SPR_RECTS);
    const char *s = s_nwText;
    float x;
    if (!s_nwLen) return;
    if (len != s_nwLen) len = s_nwLen, pos = 0, all = BaseTextW(s_nwText, NW_TK);
    pos += dt * 0.075f;
    if (pos > all + NW_TW) pos = 0;
    for (x = NW_TX + NW_TW - pos; *s && x < NW_TX + NW_TW; s++) {
        int g = BaseGlyph(*s);
        float w = g < 0 ? 8 * NW_TK : (r[g * 6 + 2] - r[g * 6]) * NW_TK, a = (x - NW_TX) / 60, b = (NW_TX + NW_TW - x - w) / 60;
        if (b < a) a = b;
        if (a > 1) a = 1;
        if (g >= 0 && a > 0) {
            SprQuad((DWORD)g, x - 1, NW_TY - 1, NW_TK, NW_TK, Fade(0xFF202020, a * t));
            SprQuad((DWORD)g, x, NW_TY, NW_TK, NW_TK, Fade(0xFFFFFFFF, a * t));
        }
        x += w;
    }
}

/* text cut to the card's width, with two dots */
static void NewsCut(float x, float y, const char *s, float w, DWORD argb, float k)
{
    char v[80];
    DWORD n;
    _snprintf(v, sizeof v - 3, "%s", s);
    v[sizeof v - 4] = 0, n = (DWORD)strlen(v);
    if (BaseTextW(v, k) > w)
        while (n) {
            v[--n] = 0;
            if (n && v[n - 1] == ' ') continue;
            strcpy(v + n, "..");
            if (BaseTextW(v, k) <= w) break;
        }
    UpdText(x, y, v, argb, k);
}

/* game thread, every frame of the main menu. pics: the sprite slot with the pictures is there */
static void NewsDraw(BOOL pics)
{
    static DWORD last, age;
    DWORD now = GetTickCount(), dt = now - last, n = NewsCount(), at, days = 0;
    const GbMod *m;
    float t, a;
    char v[80];
    FILETIME ft;
    last = now, s_nwSeen = now;
    if (dt > 500) age = 0, dt = 0;
    age += dt;
    t = age < 600 ? 0 : age < 900 ? (age - 600) / 300.0f : 1.0f;
    if (t <= 0) return;
    NewsLine(dt, t);
    if (!n || !pics) return;
    s_nwAge += dt;
    if (s_nwAge >= NW_STAY || s_nwAt >= n) s_nwAt = (s_nwAt + 1) % n, s_nwAge = 0;
    at = s_nwAt, m = &s_gb[at];
    a = (s_nwAge < 250 ? s_nwAge / 250.0f : s_nwAge > NW_STAY - 250 ? (NW_STAY - s_nwAge) / 250.0f : 1.0f) * t;
    GameBox(NW_X, NW_Y, NW_W, NW_H, (DWORD)(0xC0 * t));
    if (s_nwSize[at][0]) {
        SprRectEntry *r = &s_fontRects[NEWS_GLYPH + at];
        float w = s_nwSize[at][0], h = s_nwSize[at][1], k = 300 / w < 169 / h ? 300 / w : 169 / h;
        r->u0 = 0, r->v0 = (short)(at * NW_PH), r->u1 = (short)w, r->v1 = (short)(r->v0 + h);
        r->sprite = s_menuSlot << 16 | SP_NEWS;
        MenuQuad(NEWS_GLYPH + at, NW_X + 11 + (300 - w * k) * 0.5f, NW_Y + 11 + (169 - h * k) * 0.5f, k, k, Fade(0xFFFFFFFF, a));
    } else UpdText(NW_X + NW_W * 0.5f - BaseTextW(s_nwDone ? "No picture" : "Loading", 0.75f) * 0.5f, NW_Y + 82, s_nwDone ? "No picture" : "Loading", Fade(0xFFB8C4C8, a), 0.75f);
    NewsCut(NW_X + 14, NW_Y + 186, m->name, NW_W - 28, Fade(0xFF7CFC7C, a), 0.75f);
    _snprintf(v, sizeof v, "by %s", m->by), v[sizeof v - 1] = 0;
    NewsCut(NW_X + 14, NW_Y + 213, v, 160, Fade(0xFFFFFFFF, a), 0.6f);
    GetSystemTimeAsFileTime(&ft);
    {
        unsigned __int64 s = (((unsigned __int64)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000000;
        s = s > 11644473600ui64 ? s - 11644473600ui64 : 0;
        if (m->added && s >= m->added) days = (DWORD)(s - m->added) / 86400 + 1;
    }
    if (days && days < 7000) {       /* else the console's clock is wrong */
        if (days == 1) strcpy(v, "Today");
        else _snprintf(v, sizeof v, days == 2 ? "%u day ago" : "%u days ago", days - 1);
        UpdText(NW_X + NW_W - 14 - BaseTextW(v, 0.6f), NW_Y + 213, v, Fade(0xFFB8C4C8, a), 0.6f);
    }
    _snprintf(v, sizeof v, m->likes == 1 ? "%u like    %u views" : "%u likes    %u views", m->likes, m->views);
    UpdText(NW_X + 14, NW_Y + 248, v, Fade(0xFFB8C4C8, a), 0.6f);
    SprQuad(BASE_BTN_RING, NW_X + NW_W - 98, NW_Y + 240, 0.7f, 0.7f, Fade(0xFFFFFFFF, t));
    SprQuad(BASE_BTN_X, NW_X + NW_W - 98, NW_Y + 240, 0.7f, 0.7f, Fade(0xFFFFFFFF, t));
    UpdText(NW_X + NW_W - 60, NW_Y + 245, "Open", Fade(0xFFFFFFFF, t), 0.7f);
    if (n > 1) {
        SprQuad(PM_ARROW + 2, NW_X - 40, NW_Y + 82, 1.1f, 1.1f, Fade(0xFFFFFFFF, t)), SprQuad(194, NW_X - 46, NW_Y + 118, 0.55f, 0.55f, Fade(0xFFFFFFFF, t));
        SprQuad(PM_ARROW + 3, NW_X + NW_W + 9, NW_Y + 82, 1.1f, 1.1f, Fade(0xFFFFFFFF, t)), SprQuad(195, NW_X + NW_W + 3, NW_Y + 118, 0.55f, 0.55f, Fade(0xFFFFFFFF, t));
    }
}
