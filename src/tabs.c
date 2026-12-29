/* 1.19: the costume list of character select, sorted by game: left / right goes to the next game's costumes */
static void SelSound(DWORD id) { ((SeVolFn)T(0x82543010))(id, 1.0f); }


/* 1.19: left / right goes to the first costume of the previous / next game, then does what the game does
 * after a step up or down (825252A4 - 825252F4). menu +4 = 8 has its own steps (82526960) */
static BOOL TabStep(DWORD menu, DWORD cursor)
{
    DWORD chr = G8(cursor + 0x1D), pad = G32(cursor + 0x18), pl = G8(cursor + 8), n, lo, hi, game, to, used = 0;
    int dir;
    if (!s_opt_tabs || chr >= NUM_CHARS || pl >= 4) return FALSE;
    n = G8(T(0x83103000) + pl * 0x19 + chr);
    if (!CosTab(chr, G8(cursor + 0x70 + chr), n, &lo, &hi, &game)) return FALSE;
    if ((int)((Fn8)T(0x82537270))(pad, 0, 0, 0, 0, 0, 0, 0)) return FALSE;        /* up / down first */
    dir = (int)((Fn8)T(0x825372E0))(pad, 0, 0, 0, 0, 0, 0, 0);
    if (!dir) return FALSE;
    /* Team Battle: a fighter who is in the team already keeps that costume (the game's own step does this too) */
    if (G32(menu + 4) == 8 && (int)((Fn8)T(0x82526960))(cursor, G8(cursor + 0x1C), (DWORD)&used, 0, 0, 0, 0, 0)) return FALSE;
    if (n > v_costumes[chr]) n = v_costumes[chr];
    if (dir > 0) to = hi < n ? hi : 0;
    else {
        CosTab(chr, lo ? lo - 1 : n - 1, n, &lo, &hi, &game);
        to = lo;
    }
    G8(cursor + 0x70 + chr) = (BYTE)to;
    ((Fn8)T(0x825265E0))(cursor, 0, 0, 0, 0, 0, 0, 0);
    SelSound(9);
    ((Fn8)T(0x82526CF0))(cursor, 0, 0, 0, 0, 0, 0, 0);
    G32(cursor + 0x14) = 0;
    G32(cursor + 0x2C) = G8(cursor + 0x70 + chr);
    return TRUE;
}

/* 82525200(task, menu, cursor), every frame of the costume step */
static DWORD Hook_SelCostume(DWORD a, DWORD menu, DWORD cursor, DWORD d, DWORD e, DWORD f, DWORD g, DWORD h)
{
    if (TabStep(menu, cursor)) return 0;
    return ((Fn8)Tramp_SelCostume)(a, menu, cursor, d, e, f, g, h);
}

static BOOL TabShown(DWORD p) { return s_on_select && s_tabName[p].tick && GetTickCount() - s_tabName[p].tick < 100; }
static BOOL TabsOn(void) { return TabShown(0) || TabShown(1) || TabShown(2) || TabShown(3); }

/* the game's name right of the player's plate, over the costume list */
static void TabsDraw(void)
{
    static const char *const name[8] = {"DOA4", "DOA1U", "DOA2HC", "DOA2U", "DOA3", "Mods", "Mods"
        };
    DWORD p;
    for (p = 0; p < 4; p++) {
        const TabName *t = &s_tabName[p];
        const char *s = name[t->game % 8];
        float x = t->x + 134, w = BaseTextW(s, 0.75f);
        if (!TabShown(p)) continue;
        if (t->picking && t->game != 7) {
            SprQuad(PM_ARROW + 2, x, 95, 0.6f, 0.6f, COL_SEL);
            SprQuad(PM_ARROW + 3, x + 26 + 74, 95, 0.6f, 0.6f, COL_SEL);
        }
        UpdText(x + 26 + (74 - w) * 0.5f, 96, s, t->picking ? 0xFFFFFFFF : 0xFF90A0A4, 0.75f);
    }
}
