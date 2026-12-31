/* The in-game mod manager without its pages: the entries of doa4lr.ini (on / off, order), the
 * GameBanana list, and installing / removing a mod. The same rules and the same record file as
 * the PC tool (tools/modmanager: ini.py, mods.py, gamebanana.py), so both can be used on one
 * mods folder. Plain C over the calls net_core.h and pack_core.h name, plus
 *   BOOL OsExists(const char *name); void OsDelete(const char *name);   (names in the mods folder)
 *   void OsDeleteLater(const char *name);   (a removed mod's file, which the running game may use)
 * and ini_edit.h. tools/test_modcore.c runs it on the PC. */
#include "mod_data.h"
#include "light_data.h"
#include "jpg_core.h"
#ifdef DOA4_RECOMP      /* the bridge does the same at once (plugin\recomp\web.h) */
static BOOL WebFit(const BYTE *p, DWORD n, DWORD *out, DWORD pitch, DWORD boxW, DWORD boxH, DWORD *w, DWORD *h)
{
    static BOOL (*fit)(const BYTE *, DWORD, DWORD *, DWORD, DWORD, DWORD, DWORD *, DWORD *);
    HANDLE xam;
    if (!fit && !XexGetModuleHandle("xam.xex", &xam)) XexGetProcedureAddress(xam, 0xD4010004, (PVOID *)&fit);
    return fit ? fit(p, n, out, pitch, boxW, boxH, w, h) : JpgFit(p, n, out, pitch, boxW, boxH, w, h);
}
#define JpgFit WebFit
#endif
#define GB_API "https://gamebanana.com/apiv11/"
#define GB_GAME "26510"
#define GB_PAGE 15
#define GB_MAX 90
#define GB_FILES 6
#define MGR_MAX 400
#define MM_RECORD "doa4_mod_manager.json"
#define MM_TMP_PACK "_download.tmp"
#define MM_TMP_OUT "_unpack.tmp"
#define MM_OFF ";off "

typedef struct { DWORD id, likes; char name[64], by[32], thumb[56], pic[56]; DWORD views, added; BYTE installed; } GbMod;
typedef struct { DWORD id, size, added; char name[64], url[128], md5[36]; BYTE bad; } GbFile;
typedef struct { char name[48], what[44]; BYTE off, stage, chr; } MmItem;

static GbMod *s_gb;                  /* GB_MAX */
static DWORD s_gbN;
static GbFile *s_gf;                 /* GB_FILES (heap, like s_gbShot: the image size limit) */
static DWORD s_gfN, s_gfMod;         /* the mod s_gf / s_gbText are for */
static char s_gbText[720];
#define GB_PIC_W 832                 /* the large picture's box, and its row in memory */
#define GB_PIC_H 468
#define GB_SHOTS 24                  /* screenshots of a mod */
#define GB_TH_W 144                  /* the list's small pictures: TH_N places in one picture, TH_COLS a row */
#define GB_TH_H 81
#define TH_COLS 5
#define TH_N 15
#define TH_PITCH 736                 /* pixels, a multiple of 32 */
static char s_gbBase[80];            /* where the site keeps the pictures */
static char (*s_gbShot)[56];         /* GB_SHOTS: file names of the mod the details are for */
static char s_gbFirst[56];           /* the first one, 530 wide */
static DWORD s_gbShotN;
typedef struct { DWORD id, used; WORD w, h; volatile BYTE state; } GbThumb;   /* state: 0 free, 1 there, 2 has none */
static GbThumb s_th[TH_N];
static DWORD *s_thPix, *s_gbPic;     /* ARGB; given by the page (its pictures' own memory: only written to) */
static volatile DWORD s_gbPicMod, s_gbPicAt, s_gbPicW, s_gbPicH;   /* what s_gbPic holds: a mod, its picture's number (GB_SMALL: the 530 wide one) */
static volatile DWORD s_gbPicBad;    /* 1 + the number of the picture that could not be had */
#define GB_SMALL 0x100
static const char *s_gbPicErr = "";
static MmItem *s_mm;                 /* MGR_MAX */
static DWORD s_mmN;
static char s_mmErr[128];            /* why the last job failed */
static char s_mmNote[128];           /* what it did */
static volatile DWORD s_netDone, s_netTotal;
static const char *s_mmIni = "doa4lr.ini";

static BOOL MmFail(const char *why)
{
    _snprintf(s_mmErr, sizeof s_mmErr, "%s", why);
    s_mmErr[sizeof s_mmErr - 1] = 0;
    return FALSE;
}

/* ---- JSON: pointers into the text (checked for closing brackets once, JsOk) */
static const char *JsWs(const char *p)
{
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t' || *p == ',' || *p == ':') p++;
    return p;
}
static const char *JsSkip(const char *p)
{
    DWORD depth = 0;
    p = JsWs(p);
    do {
        if (*p == '"') {
            for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
            if (*p) p++;
        } else if (*p == '{' || *p == '[') depth++, p++;
        else if (*p == '}' || *p == ']') {
            if (!depth) return p;
            depth--, p++;
        } else if (!*p) return p;
        else if (depth && strchr(" ,:\r\n\t", *p)) p++;
        else while (*p && !strchr(",]}:\" \r\n\t", *p)) p++;
    } while (depth);
    return p;
}
static BOOL JsOk(const char *p)
{
    const char *e = JsSkip(p);
    char c = *JsWs(p);
    return (c == '{' || c == '[') && e > p && (e[-1] == '}' || e[-1] == ']');
}
/* the value of key in the object p, NULL when missing */
static const char *JsKey(const char *p, const char *key)
{
    DWORD n = (DWORD)strlen(key);
    if (!p) return NULL;
    p = JsWs(p);
    if (*p != '{') return NULL;
    for (p = JsWs(p + 1); *p == '"';) {
        BOOL hit = !strncmp(p + 1, key, n) && p[1 + n] == '"';
        p = JsWs(JsSkip(p));
        if (hit) return p;
        p = JsWs(JsSkip(p));
    }
    return NULL;
}
/* the first item of the array p, the item after p; NULL at the end */
static const char *JsFirst(const char *p)
{
    if (!p || *(p = JsWs(p)) != '[') return NULL;
    p = JsWs(p + 1);
    return *p && *p != ']' ? p : NULL;
}
static __declspec(noinline) const char *JsNext(const char *p)
{
    p = JsWs(JsSkip(p));
    return *p && *p != ']' ? p : NULL;
}
static DWORD JsNum(const char *p)
{
    if (!p) return 0;
    if (*p == '"') p++;
    return strtoul(p, NULL, 10);
}
/* a string as plain letters */
static void JsStr(const char *p, char *out, DWORD size)
{
    DWORD n = 0, c, k;
    out[0] = 0;
    if (!p || *p != '"') return;
    for (p++; *p && *p != '"' && n + 1 < size;) {
        c = (BYTE)*p++;
        if (c == '\\' && *p) {
            c = (BYTE)*p++;
            if (c == 'n' || c == 'r' || c == 't') c = ' ';
            else if (c == 'u') {
                for (c = 0, k = 0; k < 4 && *p; k++, p++)
                    c = c << 4 | (DWORD)((*p | 32) >= 'a' ? (*p | 32) - 'a' + 10 : *p - '0');
                c &= 0xFFFF;
                if (c == 0xA0) c = ' ';
                else if (c == 0x2018 || c == 0x2019) c = '\'';
                else if (c == 0x2013 || c == 0x2014) c = '-';
                else if (c >= 0xDC00 && c < 0xE000) continue;  /* second half of an emoji */
            }
        } else if (c >= 0x80) {
            while (((BYTE)*p & 0xC0) == 0x80) p++;
            c = 0x100;
        }
        out[n++] = (char)(c >= 32 && c < 127 ? c : '?');
    }
    out[n] = 0;
}
/* HTML to one line of text, in place */
static void TextClean(char *t)
{
    static const char *const ent[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&#039;", "'"}, {"&nbsp;", " "}};
    char *o = t, *b = t;
    BOOL tag = FALSE;
    DWORD i;
    for (; *t; t++) {
        char c = *t;
        if (c == '<') tag = TRUE, c = ' ';
        else if (c == '>' && tag) {
            tag = FALSE;
            continue;
        } else if (tag) continue;
        else if (c == '&')
            for (i = 0; i < sizeof ent / sizeof ent[0]; i++)
                if (!strncmp(t, ent[i][0], strlen(ent[i][0]))) {
                    c = ent[i][1][0], t += strlen(ent[i][0]) - 1;
                    break;
                }
        if (c == ' ' && (o == b || o[-1] == ' ')) continue;
        *o++ = c;
    }
    *o = 0;
}

/* ---- text files of the mods folder */
static char *MmText(const char *name, DWORD extra, DWORD *cap)
{
    OsFile f;
    char *b = NULL;
    if (!OsOpen(name, FALSE, &f)) return NULL;
    if (f.size < 0x400000 && (b = (char *)CoreAlloc(f.size + extra + 1)) != NULL) {
        if (f.size && !OsRead(&f, 0, b, f.size)) CoreFree(b), b = NULL;
        else b[f.size] = 0, *cap = f.size + extra + 1;
    }
    OsClose(&f);
    return b;
}
static BOOL MmPut(const char *name, const void *p, DWORD n)
{
    OsFile f;
    BOOL ok;
    if (!OsOpen(name, TRUE, &f)) return FALSE;
    ok = !n || OsWrite(&f, 0, p, n);
    OsClose(&f);
    return ok;
}

/* ---- doa4lr.ini: sections, also the switched-off ones (every line starts with ";off ") */
typedef struct { DWORD first, end; char name[48]; BYTE off; } MmSec;   /* text from .. past its last setting */

/* the next section from *at on; *at goes past its header. FALSE at the end */
static BOOL MmNextSec(const char *t, DWORD *at, MmSec *s, char *chr, char *stage, char *model)
{
    const char *p = t + *at;
    BOOL in = FALSE, blank = TRUE;
    chr[0] = stage[0] = model[0] = 0;
    while (*p) {
        const char *line = p, *e = p + strcspn(p, "\r\n"), *q = p;
        BOOL off;
        p = e;
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        while (q < e && (*q == ' ' || *q == '\t')) q++;
        off = e - q >= 4 && !strncmp(q, ";off", 4) && (e - q == 4 || q[4] == ' ');
        if (off) for (q += 4; q < e && (*q == ' ' || *q == '\t');) q++;
        if (q == e) {
            blank = TRUE;
            continue;
        }
        if (*q == ';') {
            if (blank && in) return TRUE;   /* the next group's comment */
            blank = FALSE;
            continue;
        }
        blank = FALSE;
        if (*q == '[') {
            DWORD n = 0;
            if (in) return TRUE;
            for (q++; q < e && *q != ']' && n < 47; q++) s->name[n++] = *q;
            s->name[n] = 0;
            s->first = (DWORD)(line - t), s->end = *at = (DWORD)(p - t), s->off = (BYTE)off;
            in = TRUE;
        } else if (in && s->off == (BYTE)off && memchr(q, '=', e - q)) {
            DWORD k = (DWORD)strcspn(q, " \t="), n = 0;
            const char *v = (const char *)memchr(q, '=', e - q) + 1;
            char *to = k == 4 && !_strnicmp(q, "char", 4) ? chr : k == 5 && !_strnicmp(q, "stage", 5) ? stage :
                       (k == 5 && !_strnicmp(q, "model", 5)) || (k == 3 && !_strnicmp(q, "tpr", 3)) ? model : NULL;
            if (to) {
                while (v < e && (*v == ' ' || *v == '\t')) v++;
                while (v < e && *v != ';' && n < 43) to[n++] = *v++;
                while (n && (to[n - 1] == ' ' || to[n - 1] == '\t')) n--;
                to[n] = 0;
            }
            s->end = (DWORD)(p - t);
        }
    }
    return in;
}

static BOOL MmFind(const char *t, const char *name, MmSec *s)
{
    DWORD at = 0;
    char a[44], b[44], c[44];
    while (MmNextSec(t, &at, s, a, b, c))
        if (!_stricmp(s->name, name)) return TRUE;
    return FALSE;
}

static int __cdecl MmCmp(const MmItem *a, const MmItem *b)
{
    int d = (int)a->stage - b->stage;
    return d ? d : (int)a->chr - b->chr;
}

static __declspec(noinline) BOOL MmNoMem(void) { return MmFail("the console is out of memory"); }

/* the list the page shows: costumes by character (in the file's order, the game's), then stages */
static BOOL MmList(const char *t)
{
    DWORD at = 0, n = 0, i, j;
    MmSec s;
    char chr[44], stage[44], model[44];
    if (!s_mm && (s_mm = (MmItem *)CoreAlloc(MGR_MAX * sizeof *s_mm)) == NULL) return MmNoMem();
    while (n < MGR_MAX && MmNextSec(t, &at, &s, chr, stage, model)) {
        MmItem it;
        if (!chr[0] && !stage[0]) continue;     /* options, bgm, song_names */
        memset(&it, 0, sizeof it);
        strcpy(it.name, s.name);
        strcpy(it.what, stage[0] ? stage : model);
        it.off = s.off, it.stage = stage[0] != 0, it.chr = (BYTE)(stage[0] ? 0 : strtoul(chr, NULL, 0));
        for (i = 0; i < n && !(MmCmp(&s_mm[i], &it) > 0); i++) {}
        for (j = n; j > i; j--) s_mm[j] = s_mm[j - 1];
        s_mm[i] = it;
        n++;
    }
    s_mmN = n;
    return TRUE;
}

static BOOL s_mmBackup;                 /* doa4lr.bak is of this session's start */
static BOOL MmSaveIni(const char *t, const char *old)
{
    if (!s_mmBackup) MmPut("doa4lr.bak", old, (DWORD)strlen(old)), s_mmBackup = TRUE;
    if (!MmPut(s_mmIni, t, (DWORD)strlen(t))) return MmFail("doa4lr.ini could not be written");
    return MmList(t);
}

/* the record of installed mods: which of the list's mods are in it */
static void MmMarks(void)
{
    DWORD cap, i;
    char *r = MmText(MM_RECORD, 0, &cap), id[16];
    for (i = 0; i < s_gbN; i++) {
        _snprintf(id, sizeof id, "%u", s_gb[i].id);
        s_gb[i].installed = (BYTE)(r && JsOk(r) && JsKey(r, id) != NULL);
    }
    CoreFree(r);
}

static BOOL MmLoad(void)
{
    DWORD cap;
    char *t = MmText(s_mmIni, 0, &cap);
    BOOL ok;
    if (!t) return MmFail("doa4lr.ini could not be read");
    ok = MmList(t);
    CoreFree(t);
    MmMarks();
    return ok;
}

/* op 0: on / off; 1: trades places with other; 2: out of the file (MmCut also takes its files) */
static BOOL MmEdit(DWORD op, const char *name, const char *other)
{
    DWORD cap, lines = 1, i, n;
    char *t = MmText(s_mmIni, 0, &cap), *o = NULL, *w;
    const char *p;
    MmSec a, b;
    BOOL ok = FALSE;
    if (!t) return MmFail("doa4lr.ini could not be read");
    n = (DWORD)strlen(t);
    for (i = 0; i < n; i++) lines += t[i] == '\n';
    if (!MmFind(t, name, &a) || (op == 1 && !MmFind(t, other, &b))) MmFail("it is no longer in doa4lr.ini");
    else if ((o = (char *)CoreAlloc(n + lines * 5 + 8)) == NULL) MmNoMem();
    else {
        memcpy(o, t, a.first);
        w = o + a.first;
        if (op == 0) {
            for (p = t + a.first; p < t + a.end;) {
                const char *e = p + strcspn(p, "\n");
                if (*e) e++;
                if (a.off) {
                    const char *q = p;
                    while (*q == ' ' || *q == '\t') q++;
                    if (!strncmp(q, ";off", 4)) p = q + (q[4] == ' ' ? 5 : 4);
                } else memcpy(w, MM_OFF, 5), w += 5;
                memcpy(w, p, e - p);
                w += e - p, p = e;
            }
            strcpy(w, t + a.end);
        } else if (op == 1) {
            if (b.first < a.first) {
                MmSec x = a;
                a = b, b = x;
            }
            w = o + a.first;
            memcpy(w, t + b.first, b.end - b.first), w += b.end - b.first;
            if (w[-1] != '\n') *w++ = '\r', *w++ = '\n';
            memcpy(w, t + a.end, b.first - a.end), w += b.first - a.end;
            memcpy(w, t + a.first, a.end - a.first), w += a.end - a.first;
            strcpy(w, t + b.end);
        } else {
            DWORD e = a.end;
            while (t[e] == ' ' || t[e] == '\t') e++;
            if (t[e] == '\r') e++;
            strcpy(w, t + (t[e] == '\n' ? e + 1 : a.end));  /* one blank line with it */
        }
        ok = MmSaveIni(o, t);
    }
    CoreFree(t), CoreFree(o);
    return ok;
}

/* ---- GameBanana */
typedef struct { char *b; DWORD n, cap; } MemSink;
static BOOL SinkMem(void *ctx, const BYTE *p, DWORD n, DWORD total)
{
    MemSink *m = (MemSink *)ctx;
    (void)total;
    if (m->n + n + 1 > m->cap) {
        s_netErr = "GameBanana sent too much data";
        return FALSE;
    }
    memcpy(m->b + m->n, p, n);
    m->b[m->n += n] = 0;
    return TRUE;
}

static char *GbGet(const char *path)
{
    MemSink m;
    char url[200];
    _snprintf(url, sizeof url, GB_API "%s", path);
    url[sizeof url - 1] = 0;
    m.n = 0, m.cap = 0x40000;
    if ((m.b = (char *)CoreAlloc(m.cap)) == NULL) {
        MmNoMem();
        return NULL;
    }
    m.b[0] = 0;
    if (!HttpGet(url, SinkMem, &m)) MmFail(s_netErr);
    else if (!JsOk(m.b)) MmFail("GameBanana sent something unexpected");
    else return m.b;
    CoreFree(m.b);
    return NULL;
}

/* the same few calls many times over: one copy of them (the DashLaunch image must stay within 0xE0000) */
static __declspec(noinline) DWORD JsKeyNum(const char *o, const char *key) { return JsNum(JsKey(o, key)); }
static __declspec(noinline) void JsKeyStr(const char *o, const char *key, char *out, DWORD n) { JsStr(JsKey(o, key), out, n); }

static __declspec(noinline) const char *JsPics(const char *o) { return JsFirst(JsKey(JsKey(o, "_aPreviewMedia"), "_aImages")); }

/* every mod of the game, newest first. The site can keep an old list for one page size (its count of the
 * mods is right): with mods missing, two other sizes are asked too and what they have is added */
static BOOL GbList(void)
{
    static const BYTE sizes[3] = {GB_PAGE, 20, 25};
    DWORD page, n = 0, k, want = 0;
    if (!s_gb && (s_gb = (GbMod *)CoreAlloc(GB_MAX * sizeof *s_gb)) == NULL) return MmNoMem();
    for (k = 0; k < 3 && (!k || (n < want && n < GB_MAX)); k++) for (page = 1; page <= (DWORD)GB_MAX / sizes[k]; page++) {
        char path[128], *b;
        const char *r, *meta, *q;
        BOOL more;
        _snprintf(path, sizeof path, "Mod/Index?_nPerpage=%u&_nPage=%u&_aFilters%%5BGeneric_Game%%5D=" GB_GAME, sizes[k], page);
        if ((b = GbGet(path)) == NULL) {
            if (k) break;
            return FALSE;
        }
        r = JsFirst(JsKey(b, "_aRecords"));
        more = r != NULL;
        for (; r && n < GB_MAX; r = JsNext(r)) {
            GbMod *m = s_gb;
            DWORD id = JsKeyNum(r, "_idRow");
            while (m < s_gb + n && m->id > id) m++;      /* a newer mod has a higher number */
            if (!id || (m < s_gb + n && m->id == id)) continue;
            memmove(m + 1, m, (BYTE *)(s_gb + n++) - (BYTE *)m);
            memset(m, 0, sizeof *m);
            m->id = id, m->likes = JsKeyNum(r, "_nLikeCount"), m->views = JsKeyNum(r, "_nViewCount"), m->added = JsKeyNum(r, "_tsDateAdded");
            JsKeyStr(r, "_sName", m->name, sizeof m->name);
            JsKeyStr(JsKey(r, "_aSubmitter"), "_sName", m->by, sizeof m->by);
            if ((q = JsPics(r)) != NULL) {
                JsKeyStr(q, "_sBaseUrl", s_gbBase, sizeof s_gbBase);
                JsKeyStr(q, "_sFile220", m->thumb, sizeof m->thumb);
                JsKeyStr(q, "_sFile530", m->pic, sizeof m->pic);
            }
        }
        meta = JsKey(b, "_aMetadata");
        want = JsKeyNum(meta, "_nRecordCount");
        meta = JsKey(meta, "_bIsComplete");
        if (!meta || *meta == 't') more = FALSE;
        CoreFree(b);
        if (!more) break;
    }
    s_gbN = n;
    MmMarks();
    return TRUE;
}

/* one mod's text and files */
static BOOL GbDetails(DWORD id)
{
    char path[48], *b;
    const char *f;
    char state[16];
    s_gfMod = s_gfN = 0, s_gbText[0] = 0;
    s_gbShotN = 0, s_gbFirst[0] = 0, s_gbPicBad = 0;
    if (!s_gf) s_gf = (GbFile *)CoreAlloc(GB_FILES * sizeof *s_gf);
    if (!s_gbShot) s_gbShot = (char (*)[56])CoreAlloc(GB_SHOTS * 56);
    if (!s_gf || !s_gbShot) return MmNoMem();
    _snprintf(path, sizeof path, "Mod/%u/ProfilePage", id);
    if ((b = GbGet(path)) == NULL) return FALSE;
    JsKeyStr(b, "_sDescription", s_gbText, sizeof s_gbText);
    if (strlen(s_gbText) < 40) JsKeyStr(b, "_sText", s_gbText, sizeof s_gbText);
    TextClean(s_gbText);
    for (f = JsFirst(JsKey(b, "_aFiles")); f && s_gfN < GB_FILES; f = JsNext(f)) {
        GbFile *g = &s_gf[s_gfN];
        memset(g, 0, sizeof *g);
        g->id = JsKeyNum(f, "_idRow"), g->size = JsKeyNum(f, "_nFilesize"), g->added = JsKeyNum(f, "_tsDateAdded");
        JsKeyStr(f, "_sFile", g->name, sizeof g->name);
        JsKeyStr(f, "_sDownloadUrl", g->url, sizeof g->url);
        JsKeyStr(f, "_sMd5Checksum", g->md5, sizeof g->md5);
        JsKeyStr(f, "_sAnalysisResult", state, sizeof state);
        g->bad = (BYTE)(state[0] && strcmp(state, "ok") && strcmp(state, "clean"));
        if (g->url[0]) s_gfN++;
    }
    for (f = JsPics(b); f && s_gbShotN < GB_SHOTS; f = JsNext(f)) {
        if (!s_gbShotN) {
            JsKeyStr(f, "_sBaseUrl", s_gbBase, sizeof s_gbBase);
            JsKeyStr(f, "_sFile530", s_gbFirst, sizeof s_gbFirst);
        }
        JsKeyStr(f, "_sFile", s_gbShot[s_gbShotN], sizeof s_gbShot[0]);
        if (s_gbShot[s_gbShotN][0]) s_gbShotN++;
    }
    s_gfMod = id;
    CoreFree(b);
    return TRUE;
}

/* a picture of the site, fitted into box pixels at out (pitch a row); FALSE: s_gbPicErr says why */
static BOOL GbFetch(const char *file, DWORD *out, DWORD pitch, DWORD boxW, DWORD boxH, DWORD *w, DWORD *h)
{
    MemSink m;
    char url[160];
    BOOL ok = FALSE;
    s_gbPicErr = "there is none";
    if (!file[0] || !s_gbBase[0] || !out) return FALSE;
    _snprintf(url, sizeof url, "%s/%s", s_gbBase, file);
    url[sizeof url - 1] = 0;
    m.n = 0, m.cap = strchr(file, '-') ? 0x40000 : 0x180000;   /* "530-90_...": a small one */
    s_gbPicErr = "the console is out of memory";
    if ((m.b = (char *)CoreAlloc(m.cap)) == NULL) return FALSE;
    if (!HttpGet(url, SinkMem, &m)) s_gbPicErr = s_netErr;
    else if (!JpgFit((const BYTE *)m.b, m.n, out, pitch, boxW, boxH, w, h)) s_gbPicErr = "this kind of picture is not supported";
    else s_gbPicErr = "", ok = TRUE;
    CoreFree(m.b);
    return ok;
}

/* picture number at of the mod GbDetails read (GB_SMALL: the first one, small) into s_gbPic */
static BOOL GbPicture(DWORD at)
{
    DWORD w = 0, h = 0;
    BOOL ok;
    s_gbPicW = 0;
    __lwsync();
    ok = GbFetch(at == GB_SMALL ? s_gbFirst[0] ? s_gbFirst : s_gbShotN ? s_gbShot[0] : "" : at < s_gbShotN ? s_gbShot[at] : "", s_gbPic,
                 GB_PIC_W, GB_PIC_W, GB_PIC_H, &w, &h);
    if (!ok) {
        if (!s_netStop) s_gbPicBad = at + 1;   /* stopped is not missing */
        return FALSE;
    }
    s_gbPicMod = s_gfMod, s_gbPicAt = at, s_gbPicH = h, s_gbPicBad = 0;
    __lwsync();
    s_gbPicW = w;
    return TRUE;
}

static GbThumb *GbThumbOf(DWORD id)
{
    DWORD i;
    for (i = 0; i < TH_N; i++) if (s_th[i].state && s_th[i].id == id) return &s_th[i];
    return NULL;
}
/* a mod's small picture into the place that was not looked at for the longest time */
static BOOL GbThumbGet(const GbMod *m)
{
    DWORD i, k = 0, w = 0, h = 0;
    GbThumb *t;
    BOOL ok;
    for (i = 0; i < TH_N; i++) {
        if (!s_th[i].state) {
            k = i;
            break;
        }
        if (s_th[i].used < s_th[k].used) k = i;
    }
    t = &s_th[k];
    t->state = 0;
    __lwsync();
    ok = GbFetch(m->thumb, s_thPix ? s_thPix + (k / TH_COLS) * GB_TH_H * TH_PITCH + (k % TH_COLS) * GB_TH_W : NULL, TH_PITCH, GB_TH_W, GB_TH_H, &w, &h);
    if (!ok && s_netStop) return FALSE;   /* stopped, not missing */
    t->id = m->id, t->w = (WORD)w, t->h = (WORD)h;
    __lwsync();
    t->state = (BYTE)(ok ? 1 : 2);
    return ok;
}

/* ---- installing */
typedef struct { OsFile f; DWORD at; Hash md5; BYTE *b; DWORD n; } FileSink;
#define FS_BUF 0x10000
static BOOL FsFlush(FileSink *s)
{
    if (s->n && !OsWrite(&s->f, s->at, s->b, s->n)) {
        s_netErr = "the drive is full or cannot be written to";
        return FALSE;
    }
    s->at += s->n, s->n = 0;
    return TRUE;
}
static BOOL SinkFile(void *ctx, const BYTE *p, DWORD n, DWORD total)
{
    FileSink *s = (FileSink *)ctx;
    if (total) s_netTotal = total;
    HashAdd(&s->md5, p, n);
    if (s->n + n > FS_BUF && !FsFlush(s)) return FALSE;
    memcpy(s->b + s->n, p, n);   /* n is at most 4096 */
    s->n += n, s_netDone += n;
    return TRUE;
}

static BOOL GbDownload(const GbFile *g)
{
    FileSink s;
    BYTE h[16];
    char hex[33];
    DWORD i;
    BOOL ok;
    s_netDone = 0, s_netTotal = g->size;
    memset(&s, 0, sizeof s);
    HashInit(&s.md5, TRUE);
    if ((s.b = (BYTE *)CoreAlloc(FS_BUF)) == NULL) return MmNoMem();
    if (!OsOpen(MM_TMP_PACK, TRUE, &s.f)) {
        CoreFree(s.b);
        return MmFail("cannot save files in the mods folder");
    }
    ok = HttpGet(g->url, SinkFile, &s) && FsFlush(&s);
    OsClose(&s.f);
    CoreFree(s.b);
    if (!ok) return MmFail(s_netErr);
    HashEnd(&s.md5, h);
    for (i = 0; i < 16; i++) _snprintf(hex + i * 2, 3, "%02x", h[i]);
    hex[32] = 0;
    if (g->md5[0] && _stricmp(hex, g->md5)) return MmFail("the download is damaged. Try again");
    return TRUE;
}

/* a file name's parts: folder (with its '/'), stem, extension */
static const char *MmBase(const char *n)
{
    const char *b = n;
    for (; *n; n++) if (*n == '/' || *n == '\\') b = n + 1;
    return b;
}
static void MmStem(const char *path, char *out, DWORD size)
{
    const char *b = MmBase(path);
    DWORD n = (DWORD)strlen(b) - 4, i;
    if (n >= size) n = size - 1;
    for (i = 0; i < n; i++) out[i] = (char)(b[i] >= 'A' && b[i] <= 'Z' ? b[i] + 32 : b[i]);
    out[n] = 0;
}
/* the file with the same folder and stem and this extension, -1 none */
static int MmMate(const PackFile *l, DWORD n, DWORD i, const char *ext)
{
    DWORD k, len = (DWORD)strlen(l[i].name) - 4;
    for (k = 0; k < n; k++)
        if (strlen(l[k].name) == len + 4 && !_strnicmp(l[k].name, l[i].name, len) && !_stricmp(l[k].name + len, ext)) return (int)k;
    return -1;
}
static int MmChar(const char *stem)
{
    int c;
    for (c = 0; c < MD_CHARS; c++)
        if (MD_PREFIX[c][0] && !strncmp(stem, MD_PREFIX[c], 3)) return c;
    return -1;
}
static BOOL MmIsPart(const char *stem)
{
    char k[16];
    if (strlen(stem) > 8) return FALSE;
    _snprintf(k, sizeof k, " %s ", stem);
    return strstr(MD_PARTS, k) != NULL;
}
static const char *MmHairOf(const char *stem)
{
    DWORD i, n = sizeof MD_HAIR / sizeof MD_HAIR[0];
    for (i = 0; i < n; i++) if (!strcmp(MD_HAIR[i][0], stem)) return MD_HAIR[i][1];
    for (i = 0; i < n; i++) if (strlen(MD_HAIR[i][0]) == 3 && !strncmp(MD_HAIR[i][0], stem, 3)) return MD_HAIR[i][1];
    return "";
}
/* whether the game gives the fighter's costumes a separate head, and more than one to choose from */
static int MmHeadCount(int chr)
{
    char k[6];
    const char *p = MD_PARTS;
    int n = 0;
    if (chr < 0) return 0;
    _snprintf(k, sizeof k, " %s", MD_PREFIX[chr]);
    while ((p = strstr(p, k)) != NULL) p++, n++;
    return n;
}
/* whose head a file is, by a name such as kasea or flower_kasea_2; -1: it does not say */
static int MmHeadChar(const char *stem)
{
    DWORD n = (DWORD)strlen(stem), k = n;
    while (k && stem[k - 1] >= '0' && stem[k - 1] <= '9') k--;
    if (k && k < n && stem[k - 1] == '_') n = k - 1;
    if (n < 5 || (n > 5 && stem[n - 6] != '_')) return -1;
    return MmChar(stem + n - 5);
}
/* the body slots the .cat gives to its objects, as bits: 1 the body, 2 the head. A costume with 2 has its
 * own head and needs no extra part; a file with 2 and without 1 is a head model */
static DWORD MmSlots(Pf *p, const PackFile *f)
{
    DWORD at, end = f->at + f->size, cmd, q, guard = 0, bits = 0;
    BYTE w[8];
    PfGet(p, f->at, w, 8);
    if (memcmp(w, "CAT", 4)) return 0;
    at = NGetB(w + 4) + f->at;
    for (; at + 8 <= end && at >= f->at && ++guard < 4096; at += 4 * ((w[0] & 3) + 1)) {
        PfGet(p, at, w, 8);
        if ((cmd = NGetB(w)) == 0) break;
        if ((cmd & 0xFFFF) != 0x200) continue;
        for (q = NGetB(w + 4) + f->at; q + 2 <= end && q >= f->at; ) {
            BYTE c = PfAt(p, q);
            if (!c) break;
            if (c == 0x90 && PfAt(p, q + 1) < 2) bits |= 1 << PfAt(p, q + 1);
            q += (c >> 6) + 1;
        }
    }
    return bits;
}

#define MM_ASK 6
static char s_mmAsk[MM_ASK][48];   /* costumes just installed without a head of their own: the page asks which they wear */
static DWORD s_mmAskN;

typedef struct {
    Pf *out;
    char pre[24];                /* the mod's short name and _ */
    char files[PACK_FILES][44];  /* written, taken back when something fails */
    DWORD n;
    char *rec;                   /* their names for the record */
    BYTE head[PACK_FILES];       /* the .tpr of a head model */
    BYTE used[PACK_FILES];       /* a file that has its place */
    signed char chr[PACK_FILES]; /* the .tpr of a costume: its fighter, else -1 */
    const char *title;
} Inst;

/* file f into the mods folder as pre + stem + ext, under a free name; an equal file there is
 * used again. The name taken goes to name[44] */
static BOOL MmCopyIn(Inst *s, const PackFile *f, const char *stem, const char *ext, char *name)
{
    char base[64];
    DWORD k, n = 0, i, at;
    const char *p;
    OsFile o;
    BYTE *b;
    BOOL ok = TRUE;
    _snprintf(base, sizeof base, "%s%s", s->pre, stem);
    base[sizeof base - 1] = 0;
    for (p = base; *p && n < 35; p++) {  /* the disk's names hold 42 characters */
        char c = *p;
        base[n++] = (char)((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ? c : '_');
    }
    base[n] = 0;
    if ((b = (BYTE *)CoreAlloc(PF_PAGE)) == NULL) return MmNoMem();
    for (k = 1;; k++) {
        if (k == 1) _snprintf(name, 44, "%s%s", base, ext);
        else _snprintf(name, 44, "%s_%u%s", base, k, ext);
        name[43] = 0;
        if (!OsExists(name)) break;
        if (OsOpen(name, FALSE, &o)) {
            BOOL same = o.size == f->size;
            for (at = 0; same && at < f->size; at += n) {
                n = f->size - at < PF_PAGE ? f->size - at : PF_PAGE;
                if (!OsRead(&o, at, b, n)) same = FALSE;
                for (i = 0; same && i < n; i++) if (b[i] != PfAt(s->out, f->at + at + i)) same = FALSE;
            }
            OsClose(&o);
            if (same) {
                CoreFree(b);
                return TRUE;
            }
        }
        if (k > 98) {
            CoreFree(b);
            return MmFail("too many files with that name");
        }
    }
    if (!OsOpen(name, TRUE, &o)) ok = FALSE;
    else {
        if (s->n < PACK_FILES) strcpy(s->files[s->n++], name);
        for (at = 0; ok && at < f->size; at += n) {
            n = f->size - at < PF_PAGE ? f->size - at : PF_PAGE;
            PfGet(s->out, f->at + at, b, n);
            ok = !s->out->bad && OsWrite(&o, at, b, n);
        }
        OsClose(&o);
    }
    CoreFree(b);
    if (!ok) MmFail("the drive is full or cannot be written to");
    return ok;
}

/* text goes after buf's end; FALSE when it does not fit */
static BOOL Cat(char *buf, DWORD cap, const char *fmt, ...)
{
    DWORD n = (DWORD)strlen(buf);
    int k;
    va_list ap;
    va_start(ap, fmt);
    k = _vsnprintf(buf + n, cap - n, fmt, ap);
    va_end(ap);
    if (k < 0 || (DWORD)k >= cap - n) {
        buf[n] = 0;
        return FALSE;
    }
    return TRUE;
}

/* a new section name that is free in the file */
static void MmFreeName(const char *t, const char *want, char *out)
{
    MmSec s;
    DWORD k;
    _snprintf(out, 48, "%.40s", want);
    for (k = 2; MmFind(t, out, &s) && k < 1000; k++) _snprintf(out, 48, "%.40s_%u", want, k);
    out[47] = 0;
}

#if defined _XBOX && !defined DOA4_TITLE   /* (reading models: small rather than fast in the DashLaunch build) */
#pragma optimize("s", on)
#endif
/* ---- which files a line of doa4lr.ini means */
/* the setting key of section s in the text, "" when it is not there */
static void MmSetting(const char *t, const MmSec *s, const char *key, char *out, DWORD size)
{
    const char *p = t + s->first, *end = t + s->end;
    DWORD k = (DWORD)strlen(key);
    out[0] = 0;
    while (p < end) {
        const char *e = p + strcspn(p, "\r\n"), *q = p;
        while (q < e && (*q == ' ' || *q == '\t')) q++;
        if (e - q > 4 && !strncmp(q, MM_OFF, 5)) for (q += 5; q < e && (*q == ' ' || *q == '\t');) q++;
        if ((DWORD)(e - q) > k && !_strnicmp(q, key, k) && strchr(" \t=", q[k])) {
            const char *v = q + k;
            DWORD n = 0;
            while (v < e && (*v == ' ' || *v == '\t')) v++;
            if (v < e && *v == '=') {
                for (v++; v < e && (*v == ' ' || *v == '\t');) v++;
                while (v < e && *v != ';' && n < size - 1) out[n++] = *v++;
                while (n && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
                out[n] = 0;
                return;
            }
        }
        p = e;
        while (p < end && (*p == '\r' || *p == '\n')) p++;
    }
}

/* text as words: " flower yukata for kasumi ", after what out has */
static void MmWords(char *out, DWORD cap, const char *a)
{
    DWORD n = (DWORD)strlen(out);
    if (!n) out[n++] = ' ';
    for (; n < cap - 2; a++) {
        char c = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = c;
        else if (out[n - 1] != ' ') out[n++] = ' ';
        if (!c) break;
    }
    if (out[n - 1] != ' ') out[n++] = ' ';
    out[n] = 0;
}
/* whose costume a file is: kas06 anywhere in its name, else the only fighter that the file, its folder or the
 * mod is called after, else a name that starts like the game's own; -1. mods.py costume_char does the same */
static int MmWhose(const char *path, const char *stem, const char *title)
{
    char text[256], w[32];
    const char *p;
    int c, k, named = -1, n = 0;
    for (p = stem; strlen(p) >= 5; p++)
        if ((p == stem || p[-1] < 'a' || p[-1] > 'z') && p[3] >= '0' && p[3] <= '9' && p[4] >= '0' && p[4] <= '9' &&
            !(p[5] >= '0' && p[5] <= '9') && (c = MmChar(p)) >= 0) return c;
    text[0] = 0;
    MmWords(text, sizeof text, title), MmWords(text, sizeof text, path);
    for (c = 0; c < MD_CHARS; c++) {
        BOOL hit;
        if (!MD_NAME[c][0]) continue;
        w[0] = 0;
        MmWords(w, sizeof w, MD_NAME[c]);
        hit = strstr(text, w) != NULL;
        for (k = 1, p = w + 1; *p; p++) if (*p != ' ') w[k++] = *p;     /* also written together */
        w[k++] = ' ', w[k] = 0;
        if (hit || strstr(text, w)) named = c, n++;
    }
    return n == 1 ? named : MmChar(stem);
}
/* how many folders two paths have in common */
static DWORD MmShared(const char *a, const char *b)
{
    DWORD n = 0;
    for (; *a && (*a | 32) == (*b | 32); a++, b++) if (*a == '/' || *a == '\\') n++;
    return n;
}
/* whether head j goes on costume i. A head can have any name: the fighter in it only counts when a costume of
 * that fighter is there; of the costumes left, those in the nearest folder, when they are one fighter's */
static BOOL MmOwns(const Inst *s, const PackFile *l, DWORD n, DWORD i, DWORD j)
{
    char stem[48];
    DWORD k, d, best = 0;
    int c, who = -1;
    BOOL known = FALSE;
    MmStem(l[j].name, stem, sizeof stem);
    c = MmHeadChar(stem);
    for (k = 0; k < n; k++) if (c >= 0 && s->chr[k] == c) known = TRUE;
    if (!known) c = -1;
    for (k = 0; k < n; k++) {
        if (s->chr[k] < 0 || (c >= 0 && s->chr[k] != c)) continue;
        d = MmShared(l[k].name, l[j].name) + 1;
        if (d > best) best = d, who = s->chr[k];
        else if (d == best && s->chr[k] != who) who = -1;
    }
    return who >= 0 && s->chr[i] == who && MmShared(l[i].name, l[j].name) + 1 == best;
}
static int MmByName(const PackFile *l, DWORD n, const char *file)
{
    DWORD k;
    for (k = 0; file[0] && k < n; k++) if (!_stricmp(MmBase(l[k].name), MmBase(file))) return (int)k;
    return -1;
}

/* the stages an archive's .ini files set up (the Blender plugin's .doa4lr.ini, a doa4lr.ini): new ones, changed
 * ones, and the game's with only a name and picture of their own (card =). Their lines come along with the files' new names */
#define MM_STAGES 24
static const char MM_STAGE_KEYS[] = " stage picture tag variant story hel_event dat tpr collision collision2 count grid fence water debris move "
    "name card light lamp fog wind below fall break pieces snow steps ice ground select ring blast flip ";
static BOOL MmStages(Inst *s, const PackFile *l, DWORD n, char *t, DWORD cap, char *secs, DWORD secsCap, DWORD *added, char *note, DWORD noteCap)
{
    typedef struct { char old[48], now[48]; DWORD f; } Name;
    const char *eol = strstr(t, "\r\n") ? "\r\n" : "\n";
    DWORD f, i, k, at, names = 0, round;
    Name *m = (Name *)CoreAlloc(MM_STAGES * sizeof *m);
    BOOL ok = m != NULL;
    if (!ok) return MmNoMem();
    for (round = 0; round < 3 && ok; round++) for (f = 0; f < n && ok; f++) {     /* the names; the stages; those only reached from another */
        char *b, *block, chr[44], code[44], x[44], v[64];
        MmSec q, was;
        if (_stricmp(l[f].name + strlen(l[f].name) - 4, ".ini") || l[f].size > 0x40000) continue;
        if ((b = (char *)CoreAlloc(l[f].size + 1)) == NULL) {
            ok = MmNoMem();
            break;
        }
        PfGet(s->out, l[f].at, b, l[f].size);
        b[l[f].size] = 0;
        {
            for (at = 0; ok && MmNextSec(b, &at, &q, chr, code, x); ) {
                int ft, fd, fc, fw;
                const char *p, *e, *end = b + q.end;
                char *c;
                BOOL files;
                if (!code[0] || q.off) continue;
                MmSetting(b, &q, "tpr", v, sizeof v), ft = MmByName(l, n, v), files = v[0] != 0;
                MmSetting(b, &q, "dat", v, sizeof v), fd = MmByName(l, n, v), files |= v[0] != 0;
                MmSetting(b, &q, "card", v, sizeof v), fc = MmByName(l, n, v);
                _snprintf(v, sizeof v, " %s ", code);
                for (c = v; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
                p = strstr(MD_STAGES, v);
                if ((!p && strcmp(v, " NEW ")) || (!files && (fc < 0 || !p || p >= strstr(MD_STAGES, " MDL ")))) continue;
                if (files && (ft < 0 || fd < 0)) {
                    if (!round) _snprintf(note, noteCap, "%s was left out, its %s file is missing", q.name, ft < 0 ? ".tpr" : ".bin");
                    continue;
                }
                for (i = 0; i < names && (m[i].f != f || _stricmp(m[i].old, q.name)); i++) {}
                if (!round) {
                    char want[72];
                    if (names >= MM_STAGES || i < names) continue;
                    strcpy(m[names].old, q.name), m[names].f = f;
                    _snprintf(want, sizeof want, "%s%s", s->pre, q.name);
                    for (c = want; *c; c++) if (!((*c | 32) >= 'a' && (*c | 32) <= 'z') && !(*c >= '0' && *c <= '9') && *c != '-') *c = '_';
                    for (k = 1; k < 1000; k++) {
                        if (k == 1) _snprintf(m[names].now, 48, "%.40s", want);
                        else _snprintf(m[names].now, 48, "%.40s_%u", want, k);
                        for (i = 0; i < names && _stricmp(m[i].now, m[names].now); i++) {}
                        if (i == names && !MmFind(t, m[names].now, &was)) break;
                    }
                    names++;
                    continue;
                }
                MmSetting(b, &q, "select", v, sizeof v);
                if (i == names || (v[0] == '0') != (round == 2)) continue;
                k = q.end - q.first + 2048;
                if ((block = (char *)CoreAlloc(k)) == NULL) {
                    ok = MmNoMem();
                    break;
                }
                block[0] = 0;
                ok = Cat(block, k, "%s[%s]%s", eol, m[i].now, eol);
                for (p = b + q.first; p < end && ok; p = e + strspn(e, "\r\n")) {
                    char key[20], stem[48], name[48];
                    const char *w;
                    DWORD kl, vl, j;
                    int fx;
                    e = p + strcspn(p, "\r\n");
                    p += strspn(p, " \t");
                    kl = (DWORD)strcspn(p, " \t=;\r\n");
                    if (*p == '[' || *p == ';' || !kl || kl > 15 || (w = (const char *)memchr(p, '=', e - p)) == NULL) continue;
                    key[0] = ' ';
                    for (j = 0; j < kl; j++) key[j + 1] = p[j] >= 'A' && p[j] <= 'Z' ? p[j] + 32 : p[j];
                    key[kl + 1] = ' ', key[kl + 2] = 0;
                    if (!strstr(MM_STAGE_KEYS, key)) continue;
                    key[kl + 1] = 0;
                    w++, w += strspn(w, " \t");
                    vl = w < e ? (DWORD)strcspn(w, ";\r\n") : 0;
                    while (vl && (w[vl - 1] == ' ' || w[vl - 1] == '\t')) vl--;
                    fx = !strcmp(key, " tpr") ? ft : !strcmp(key, " dat") ? fd : !strcmp(key, " card") ? fc : -2;
                    if (fx == -1) continue;          /* no such file: the game's own picture stays */
                    if (fx >= 0) {
                        MmStem(l[fx].name, stem, sizeof stem);
                        ok = MmCopyIn(s, &l[fx], stem, l[fx].name + strlen(l[fx].name) - 4, name) && Cat(block, k, "%s = %s%s", key + 1, name, eol);
                        s->used[fx] = 1;
                    } else if (!strcmp(key, " below")) {
                        _snprintf(v, sizeof v, "%.*s", (int)(vl < 47 ? vl : 47), w);
                        for (j = 0; j < names && (m[j].f != f || _stricmp(m[j].old, v)); j++) {}
                        if (j == names) for (j = 0; j < names && _stricmp(m[j].old, v); j++) {}     /* set up in another .ini */
                        if (j < names) ok = Cat(block, k, "below = %s%s", m[j].now, eol);
                    } else if (!strcmp(key, " water")) {   /* object file numbers */
                        DWORD a = (DWORD)strcspn(w, " \t"), g = a + (DWORD)strspn(w + a, " \t"), h = g + (DWORD)strcspn(w + g, " \t;\r\n");
                        if (h > vl) continue;
                        _snprintf(v, sizeof v, "%.*s", (int)(h - g < 60 ? h - g : 60), w + g);
                        if ((fw = MmByName(l, n, v)) < 0) continue;
                        MmStem(l[fw].name, stem, sizeof stem);
                        ok = MmCopyIn(s, &l[fw], stem, ".bin", name) && Cat(block, k, "water = %.*s %s%.*s%s", (int)a, w, name, (int)(vl - h), w + h, eol);
                        s->used[fw] = 1;
                    } else ok = Cat(block, k, "%s = %.*s%s", key + 1, (int)vl, w, eol);
                }
                if (ok && !(ok = IniPlace(t, cap, block, eol) && Cat(secs, secsCap, "%s   \"%s\"", *added ? ",\n" : "", m[i].now))) MmFail("doa4lr.ini is too long");
                CoreFree(block);
                if (ok) ++*added;
            }
        }
        CoreFree(b);
    }
    CoreFree(m);
    return ok;
}

/* what is in the unpacked archive into the mods folder, the ini text t (cap bytes) and the
 * record's section list */
static BOOL MmInstallFiles(Inst *s, const PackFile *l, DWORD n, char *t, DWORD cap, char *secs, DWORD secsCap, DWORD *added)
{
    DWORD i, k;
    const char *eol = strstr(t, "\r\n") ? "\r\n" : "\n";
    char stem[48], want[72], name[48], a[44], b[44], note[96], *block;
    BOOL ok = TRUE;
    note[0] = 0;
    *added = 0;
    for (i = 0; i < n; i++) {
        int cat;
        if (_stricmp(l[i].name + strlen(l[i].name) - 4, ".tpr")) continue;
        MmStem(l[i].name, stem, sizeof stem);
        s->head[i] = (BYTE)(MmIsPart(stem) || ((cat = MmMate(l, n, i, ".cat")) >= 0 && MmSlots(s->out, &l[cat]) == 2));
    }
    if (!MmStages(s, l, n, t, cap, secs, secsCap, added, note, sizeof note)) return FALSE;
    for (i = 0; i < n; i++) {
        s->chr[i] = -1;
        if (s->head[i] || s->used[i] || _stricmp(l[i].name + strlen(l[i].name) - 4, ".tpr") || MmMate(l, n, i, ".cat") < 0) continue;
        MmStem(l[i].name, stem, sizeof stem);
        s->chr[i] = (signed char)MmWhose(l[i].name, stem, s->title);
    }
    if ((block = (char *)CoreAlloc(4096)) == NULL) return MmNoMem();
    for (i = 0; i < n && ok; i++) {
        const char *nm = l[i].name;
        BOOL any = FALSE;
        int cat, chr;
        BYTE h[4];
        const char *st;
        if (_stricmp(nm + strlen(nm) - 4, ".tpr") || s->used[i]) continue;
        MmStem(nm, stem, sizeof stem);
        cat = MmMate(l, n, i, ".cat"), chr = s->chr[i];
        _snprintf(want, sizeof want, "%s%s", s->pre, stem);
        want[sizeof want - 1] = 0;
        MmFreeName(t, want, name);
        block[0] = 0;
        for (st = stem; (st = strstr(st, "stage_")) != NULL && st > stem && st[-1] != '_'; st++) {}
        if (st && cat < 0) {
            char code[8], dat[24];
            int d = -1, c2 = MmMate(l, n, i, ".dsc");
            st += 6;
            for (k = 0; k < 7 && st[k]; k++) code[k] = (char)(st[k] >= 'a' && st[k] <= 'z' ? st[k] - 32 : st[k]);
            code[k] = 0;
            _snprintf(dat, sizeof dat, " %s ", code);
            if (st[k] || !strstr(MD_STAGES, dat)) {
                _snprintf(note, sizeof note, "%s needs its settings file (.doa4lr.ini)", stem);
                continue;
            }
            _snprintf(dat, sizeof dat, "s%s_dat.bin", code);
            for (k = 0; k < n; k++) {
                const char *db = MmBase(l[k].name);
                DWORD a1 = (DWORD)strlen(db), a2 = (DWORD)strlen(dat);
                if (a1 >= a2 && !_stricmp(db + a1 - a2, dat) && (a1 == a2 || db[a1 - a2 - 1] == '_')) d = (int)k;
            }
            if (d < 0) {
                _snprintf(note, sizeof note, "%s needs the file %s", stem, dat);
                continue;
            }
            dat[strlen(dat) - 4] = 0;
            ok = MmCopyIn(s, &l[i], stem, ".tpr", a) && MmCopyIn(s, &l[d], dat, ".bin", b) &&
                 Cat(block, 4096, "%s[%s]%sstage = %s%stpr = %s%sdat = %s%s", eol, name, eol, code, eol, a, eol, b, eol) &&
                 (c2 < 0 || (MmCopyIn(s, &l[c2], stem, ".dsc", a) && Cat(block, 4096, "card = %s%s", a, eol)));
        } else {
            if (s->head[i]) {                  /* goes in with its costume */
                if (!note[0]) _snprintf(note, sizeof note, "it only has a head, not a costume");
                continue;
            }
            if (!strcmp(note, "it only has a head, not a costume")) note[0] = 0;
            PfGet(s->out, l[i].at, h, 4);
            if (cat < 0 || memcmp(h, "XPR2", 4) || chr < 0) {
                _snprintf(note, sizeof note, cat < 0 ? "%s is missing its .cat file" : chr < 0 ? "cannot tell which fighter %s is for" : "%s is not a DOA4 model", stem);
                continue;
            }
            ok = MmCopyIn(s, &l[i], stem, ".tpr", a) && MmCopyIn(s, &l[cat], stem, ".cat", b) &&
                 Cat(block, 4096, "%s[%s]%schar = %u%stpr = %s%scat = %s%s", eol, name, eol, chr, eol, a, eol, b, eol);
            /* the heads that come with it */
            if (MmHeadCount(chr)) {
                DWORD j;
                for (j = 0; j < n && ok; j++) {
                    char ps[48];
                    int pc;
                    if (!s->head[j] || (pc = MmMate(l, n, j, ".cat")) < 0 || !MmOwns(s, l, n, i, j)) continue;
                    MmStem(l[j].name, ps, sizeof ps);
                    s->used[j] = 1;
                    ok = MmCopyIn(s, &l[j], ps, ".tpr", a) && MmCopyIn(s, &l[pc], ps, ".cat", b) &&
                         Cat(block, 4096, "%s%s/%s", any ? ", " : "hair = ", a, b);
                    any = TRUE;
                }
            }
            if (any) ok = ok && Cat(block, 4096, "%s", eol);
            else if (ok && !(MmSlots(s->out, &l[cat]) & 2)) {
                const char *hair = MmHairOf(stem);
                if (MmHeadCount(chr) > 1 && s_mmAskN < MM_ASK) strcpy(s_mmAsk[s_mmAskN++], name);
                if (hair[0]) ok = Cat(block, 4096, "%s = %s%s", strpbrk(hair, ",/") ? "hair" : "extra", hair, eol);
            }
        }
        if (!ok || !block[0]) continue;
        ok = IniPlace(t, cap, block, eol) && Cat(secs, secsCap, "%s   \"%s\"", *added ? ",\n" : "", name);
        if (!ok) MmFail("doa4lr.ini is too long");
        ++*added;
    }
    for (i = 0; i < n && ok && *added; i++) {     /* heads of which it is not sure: in the folder, the costume window offers them */
        int cat;
        if (!s->head[i] || s->used[i] || (cat = MmMate(l, n, i, ".cat")) < 0) continue;
        MmStem(l[i].name, stem, sizeof stem);
        ok = MmCopyIn(s, &l[i], stem, ".tpr", a) && MmCopyIn(s, &l[cat], stem, ".cat", b);
    }
    CoreFree(block);
    if (*added && !strcmp(note, "it only has a head, not a costume")) note[0] = 0;
    if (ok && !*added) ok = MmFail(note[0] ? note : "no DOA4 costume or stage was found in it");
    else if (ok) _snprintf(s_mmNote, sizeof s_mmNote, "%u installed%s%s", *added, note[0] ? ". " : "", note);
    s_mmNote[sizeof s_mmNote - 1] = 0;
    return ok;
}

/* takes key out of the record text */
static void RecordCut(char *r, const char *id)
{
    const char *v = JsKey(r, id), *e, *b;
    if (!v) return;
    e = JsSkip(v);
    for (b = v; b > r && strncmp(b, id, strlen(id)); b--) {}
    while (b > r && b[-1] != ',' && b[-1] != '{') b--;
    if (b > r && b[-1] == ',') b--;                             /* , "id": {...} */
    else {
        const char *q = JsWs(e);
        if (*q == '"') e = q;                                   /* "id": {...}, then the next one */
    }
    memmove((char *)b, e, strlen(e) + 1);
}

/* the mods folder's files text t names (off lines too): "tpr = a.tpr", "hair = a.tpr/a.cat, kasEA", "model = kas07"
 * (a bare name is its .tpr and .cat), "water = 1 w.bin". With file: 1 when t names it. Without: those that rest
 * does not name are deleted, and counted */
static BOOL MmOurs(const char *n) { return PackWant(n) && _stricmp(n + strlen(n) - 4, ".ini"); }   /* may be deleted */
static DWORD MmNames(const char *t, const char *file, const char *rest)
{
    DWORD n = 0, k, len;
    while (*t) {
        const char *e = t + strcspn(t, "\r\n"), *q = t, *sep;
        BOOL part, water;
        while (*q == ' ' || *q == '\t') q++;
        if (!strncmp(q, ";off", 4)) for (q += 4; *q == ' ' || *q == '\t';) q++;
        t = *e ? e + 1 : e;
        part = !_strnicmp(q, "model", 5) || !_strnicmp(q, "hair", 4) || !_strnicmp(q, "extra", 5);
        water = !_strnicmp(q, "water", 5);
        sep = water ? ",/; \t\r\n" : ",/;\r\n";
        if (*q == ';' || *q == '[' || (q = (const char *)memchr(q, '=', e - q)) == NULL) continue;
        for (q++; q < e && *q != ';';) {
            char name[64];
            while (q < e && (*q == ' ' || *q == '\t')) q++;
            len = (DWORD)strcspn(q, sep);
            for (k = len; k && (q[k - 1] == ' ' || q[k - 1] == '\t'); k--) {}
            if (k && k + 5 < sizeof name) {
                BOOL bare;
                memcpy(name, q, k), name[k] = 0;
                bare = !strchr(name, '.');
                for (; !bare || part;) {
                    if (bare) strcpy(name + k, name[k] ? ".cat" : ".tpr");
                    if (file) {
                        if (!_stricmp(name, file)) return 1;
                    } else if (!strpbrk(name, "\\:") && MmOurs(name) && !MmNames(rest, name, NULL) && OsExists(name)) OsRemove(name), n++;
                    if (!bare || name[k + 1] == 'c') break;
                }
            }
            q += len;
            if (q < e && *q != ';') q++;
        }
    }
    return n;
}

/* a section goes: its lines and the files they name (.tpr / .cat / .bin of the mods folder) that no
 * other section names; a GameBanana mod without sections left leaves the record too */
static BOOL MmCut(const char *name)
{
    DWORD cap, left = 0, gone;
    char *t = MmText(s_mmIni, 0, &cap), *was = NULL, *r, file[64];
    const char *p;
    MmSec s;
    if (!t) return MmFail("doa4lr.ini could not be read");
    if (!MmFind(t, name, &s)) MmFail("it is no longer in doa4lr.ini");
    else if ((was = (char *)CoreAlloc(s.end - s.first + 1)) == NULL) MmNoMem();
    if (!was) {
        CoreFree(t);
        return FALSE;
    }
    memcpy(was, t + s.first, s.end - s.first);
    was[s.end - s.first] = 0;
    CoreFree(t);
    if (!MmEdit(2, name, NULL) || (t = MmText(s_mmIni, 0, &cap)) == NULL) {
        CoreFree(was);
        return FALSE;
    }
    gone = MmNames(was, NULL, t);
    CoreFree(was);
    if ((r = MmText(MM_RECORD, 0, &cap)) != NULL && JsOk(r)) {
        for (p = JsWs(JsWs(r) + 1); *p == '"';) {           /* each "id": {...} */
            char id[16];
            const char *m, *x;
            BOOL here = FALSE;
            JsStr(p, id, sizeof id);
            m = JsKey(r, id);
            for (left = 0, x = JsFirst(JsKey(m, "sections")); x; x = JsNext(x)) {
                JsStr(x, file, sizeof file);
                if (!_stricmp(file, name)) here = TRUE;
                else if (MmFind(t, file, &s)) left++;
            }
            if (here && !left) {
                RecordCut(r, id);
                MmPut(MM_RECORD, r, (DWORD)strlen(r));
                MmMarks();
                break;
            }
            p = JsWs(JsSkip(JsWs(JsSkip(p))));
        }
    }
    CoreFree(r), CoreFree(t);
    _snprintf(s_mmNote, sizeof s_mmNote, "%u file%s", gone, gone == 1 ? "" : "s");
    return TRUE;
}

/* a mod's sections and files go, files another section still names stay */
static BOOL MmRemoveMod(DWORD id)
{
    DWORD cap, rcap;
    char *t = MmText(s_mmIni, 0, &cap), *old = NULL, *r = MmText(MM_RECORD, 0, &rcap), key[16], name[48];
    const char *m, *p;
    BOOL ok = FALSE;
    _snprintf(key, sizeof key, "%u", id);
    m = r && JsOk(r) ? JsKey(r, key) : NULL;
    if (!t || !m || (old = (char *)CoreAlloc((DWORD)strlen(t) + 1)) == NULL) MmFail("this mod is not in the installed list");
    else {
        strcpy(old, t);
        for (p = JsFirst(JsKey(m, "sections")); p; p = JsNext(p)) {
            MmSec s;
            JsStr(p, name, sizeof name);
            if (!MmFind(t, name, &s)) continue;
            while (t[s.end] == '\r') s.end++;
            if (t[s.end] == '\n') s.end++;
            memmove(t + s.first, t + s.end, strlen(t + s.end) + 1);
        }
        if (MmSaveIni(t, old)) {
            ok = TRUE;
            for (p = JsFirst(JsKey(m, "files")); p; p = JsNext(p)) {
                JsStr(p, name, sizeof name);
                if (!strpbrk(name, "/\\:") && MmOurs(name) && !MmNames(t, name, NULL)) OsRemove(name);
            }
            RecordCut(r, key);
            MmPut(MM_RECORD, r, (DWORD)strlen(r));
        }
    }
    CoreFree(t), CoreFree(old), CoreFree(r);
    MmMarks();
    return ok;
}

/* the archive in MM_TMP_PACK into the mods folder, as mod m */
static BOOL MmInstallPack(const GbMod *m, const GbFile *g, DWORD pages)
{
    Pf *in = (Pf *)CoreAlloc(2 * sizeof(Pf)), *out = in + 1;
    PackFile *l = (PackFile *)CoreAlloc(PACK_FILES * sizeof *l);
    Inst *s = (Inst *)CoreAlloc(sizeof *s);
    char *t = NULL, *old = NULL, *secs = (char *)CoreAlloc(8192), *r = NULL, *e;
    DWORD n = 0, i, k, cap, rcap, added;
    BOOL ok = FALSE;
    if (!in || !l || !s || !secs) {
        CoreFree(in), CoreFree(l), CoreFree(s), CoreFree(secs);
        return MmNoMem();
    }
    memset(in, 0, 2 * sizeof *in), memset(s, 0, sizeof *s);
    secs[0] = 0;
    s->out = out;
    s->title = m->name;
    for (i = 0, k = 0; m->name[i] && k < 18; i++) {  /* Flower Yukata for Kasumi: flower_yukata_for_ */
        char c = m->name[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) s->pre[k++] = c;
        else if (k && s->pre[k - 1] != '_') s->pre[k++] = '_';
    }
    while (k && s->pre[k - 1] == '_') k--;
    if (!k) strcpy(s->pre, "mod"), k = 3;
    s->pre[k] = '_', s->pre[k + 1] = 0;
    s_packErr = "";
    if (!PfOpen(in, MM_TMP_PACK, FALSE, 2) || !PfOpen(out, MM_TMP_OUT, TRUE, pages) || !PackRead(in, out, l, &n)) MmFail(s_packErr);
    else if (!n) MmFail("no DOA4 costume or stage was found in it");
    else if (m->installed && !MmRemoveMod(m->id)) {}   /* the version there goes first */
    else if ((t = MmText(s_mmIni, 0x4000, &cap)) == NULL || (old = (char *)CoreAlloc((DWORD)strlen(t) + 1)) == NULL)
        MmFail("doa4lr.ini could not be read");
    else {
        strcpy(old, t);
        ok = MmInstallFiles(s, l, n, t, cap, secs, 8192, &added) && MmSaveIni(t, old);
        if (!ok) for (i = 0, s_mmAskN = 0; i < s->n; i++) OsDelete(s->files[i]);
    }
    if (ok) {   /* the record, as the PC tool writes it */
        char id[16];
        _snprintf(id, sizeof id, "%u", m->id);
        r = MmText(MM_RECORD, 0x6000, &rcap);
        if (r && !JsOk(r)) CoreFree(r), r = NULL;
        if (!r && (r = (char *)CoreAlloc(rcap = 0x6000)) != NULL) strcpy(r, "{\n}");
        if (r) {
            RecordCut(r, id);
            e = r + strlen(r);
            while (e > r && *e != '}') e--;
            while (e > r && strchr(" \r\n\t", e[-1])) e--;
            *e = 0;
            Cat(r, rcap, "%s\n \"%s\": {\n  \"id\": %s,\n  \"file\": %u,\n  \"file_added\": %u,\n  \"name\": \"", e[-1] == '{' ? "" : ",", id, id, g->id, g->added);
            for (i = 0; m->name[i]; i++) Cat(r, rcap, m->name[i] == '"' || m->name[i] == '\\' ? "\\%c" : "%c", m->name[i]);
            Cat(r, rcap, "\",\n  \"url\": \"https://gamebanana.com/mods/%s\",\n  \"sections\": [\n%s\n  ],\n  \"files\": [\n", id, secs);
            for (i = 0; i < s->n; i++) Cat(r, rcap, "   \"%s\"%s\n", s->files[i], i + 1 < s->n ? "," : "");
            Cat(r, rcap, "  ]\n }\n}");
            MmPut(MM_RECORD, r, (DWORD)strlen(r));
        }
    }
    PfClose(in), PfClose(out);
    CoreFree(in), CoreFree(l), CoreFree(s), CoreFree(t), CoreFree(old), CoreFree(secs), CoreFree(r);
    return ok;
}

/* downloads file g of mod m and installs it (an older version of the mod goes first) */
static BOOL MmInstall(const GbMod *m0, const GbFile *g0, DWORD pages)
{
    GbMod m = *m0;
    GbFile g = *g0;
    BOOL ok;
    s_packDone = s_packTotal = 0;
    s_mmNote[0] = 0;
    s_mmAskN = 0;
    if (g.bad) return MmFail("GameBanana says this file may not be safe");
    ok = GbDownload(&g);
    if (ok) ok = MmInstallPack(&m, &g, pages);
    OsDelete(MM_TMP_PACK), OsDelete(MM_TMP_OUT);
    MmMarks();
    return ok;
}
