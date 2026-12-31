/* 1.9: the updater without its window. The repo on GitHub has update/update.txt: the newest version, the size
 * and SHA-256 of each build, and a signature. The connection does not check who the server is (net_core.h), so
 * the signature decides: nothing is installed that was not signed with the key update_key.h belongs to
 * (tools/sign_update.py). tools/test_update.c runs this on the PC. Besides what mod_core.h needs, the includer gives
 *   BOOL OsOpenPath(const char *path, DWORD mode, OsFile *f);   mode 0 read, 1 write as it is, 2 write anew
 *   DWORD UpdPaths(char path[][UPD_PATH], DWORD most);          where the running plugin's file may be
 *   BOOL UpdMe(DWORD id[2]);                                    the running plugin's load address and link time
 *   float UPD_WIDTH(const char *s), UPD_KIND, PLUGIN_VERSION */
#include "update_key.h"
#ifndef UPD_SITE
#define UPD_SITE "https://raw.githubusercontent.com/sheikproject/DOA4Mods/main/"
#endif
#define UPD_PATH 160
#define UPD_TMP "_update.tmp"
#define UPD_STATE "doa4mods_update.txt"
#define UPD_TEXT 0x4000
#define UPD_LINES 500
/* in the .pe of a build (its .xex is encrypted): tools/sign_update.py looks for it */
static const char UPD_ME[] = "doa4mods-build " UPD_KIND " " PLUGIN_VERSION ";";

typedef struct { WORD at; BYTE n, kind; } UpdLine;   /* kind: 0 text, 1 a version, 2 a point, 3 its next lines */
static char *s_updText;              /* UPD_TEXT */
static UpdLine *s_updLine;           /* UPD_LINES */
static volatile DWORD s_updLines;
static char s_updVer[16], s_updErr[128];
static DWORD s_updSize;
static BYTE s_updHash[32];
static char s_updSeen[16], s_updSkip[16];
static BOOL s_updOff;

static BOOL UpdFail(const char *why)
{
    _snprintf(s_updErr, sizeof s_updErr, "%s", why);
    s_updErr[sizeof s_updErr - 1] = 0;
    if (s_updErr[0] >= 'a' && s_updErr[0] <= 'z') s_updErr[0] -= 32;   /* the network's are parts of a sentence */
    return FALSE;
}

/* "1.8.6" as a number, 0: not a version */
static DWORD UpdNumber(const char *s)
{
    DWORD v = 0, i;
    for (i = 0; i < 3; i++) {
        DWORD n = 0, d = 0;
        while (*s >= '0' && *s <= '9' && d < 3) n = n * 10 + (*s++ - '0'), d++;
        if (!d || n > 255) return 0;
        v |= n << (16 - 8 * i);
        if (*s != '.') break;
        s++;
    }
    return *s ? 0 : v;
}

/* ---- the signature: RSA 2048, exponent 65537, PKCS #1 v1.5 with SHA-256 */
static void BnLess(DWORD *r, DWORD carry)   /* r - key when it is not below it */
{
    int i;
    unsigned __int64 b = 0;
    if (!carry) {
        for (i = 63; i >= 0 && r[i] == UPD_KEY[i]; i--) {}
        if (i >= 0 && r[i] < UPD_KEY[i]) return;
    }
    for (i = 0; i < 64; i++) {
        unsigned __int64 d = (unsigned __int64)r[i] - UPD_KEY[i] - b;
        r[i] = (DWORD)d;
        b = (d >> 32) & 1;
    }
}
static void BnAdd(DWORD *r, const DWORD *a)
{
    unsigned __int64 c = 0;
    int i;
    for (i = 0; i < 64; i++) c += (unsigned __int64)r[i] + a[i], r[i] = (DWORD)c, c >>= 32;
    BnLess(r, (DWORD)c);
}
static void BnMul(DWORD *out, const DWORD *a, const DWORD *b)
{
    DWORD r[64], t[64];
    int i;
    memset(r, 0, sizeof r);
    for (i = 2047; i >= 0; i--) {
        memcpy(t, r, sizeof t);
        BnAdd(r, t);
        if (b[i >> 5] >> (i & 31) & 1) BnAdd(r, a);
    }
    memcpy(out, r, sizeof r);
}
static int HexOf(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static BOOL UpdHex(const char *s, BYTE *out, DWORD n)
{
    for (; n--; s += 2) {
        int a = HexOf(s[0]), b = a < 0 ? -1 : HexOf(s[1]);
        if (b < 0) return FALSE;
        *out++ = (BYTE)(a << 4 | b);
    }
    return TRUE;
}
static BOOL UpdSigned(const char *text, DWORD n, const char *hex)
{
    static const BYTE der[19] = {0x30, 0x31, 0x30, 0x0D, 6, 9, 0x60, 0x86, 0x48, 1, 0x65, 3, 4, 2, 1, 5, 0, 4, 0x20};
    BYTE sig[256], want[256];
    DWORD s[64], r[64], i;
    Hash h;
    if (!UpdHex(hex, sig, 256)) return FALSE;
    for (i = 0; i < 64; i++) {
        const BYTE *p = sig + 252 - i * 4;
        s[i] = (DWORD)p[0] << 24 | (DWORD)p[1] << 16 | (DWORD)p[2] << 8 | p[3];
    }
    for (i = 64; i-- && s[i] == UPD_KEY[i];) {}
    if (i == (DWORD)-1 || s[i] > UPD_KEY[i]) return FALSE;
    memcpy(r, s, sizeof r);
    for (i = 0; i < 16; i++) BnMul(r, r, r);
    BnMul(r, r, s);
    memset(want, 0xFF, sizeof want);
    want[0] = 0, want[1] = 1, want[204] = 0;
    memcpy(want + 205, der, 19);
    HashInit(&h, FALSE), HashAdd(&h, text, n), HashEnd(&h, want + 224);
    for (i = 0; i < 64; i++) {
        const BYTE *p = want + 252 - i * 4;
        if (r[i] != ((DWORD)p[0] << 24 | (DWORD)p[1] << 16 | (DWORD)p[2] << 8 | p[3])) return FALSE;
    }
    return TRUE;
}

/* ---- update.txt and CHANGELOG.md */
typedef struct { char *b; DWORD n, most; } UpdMem;
static BOOL UpdSinkMem(void *ctx, const BYTE *p, DWORD n, DWORD total)
{
    UpdMem *m = (UpdMem *)ctx;
    (void)total;
    if (n > m->most - m->n) n = m->most - m->n;   /* the change list may be longer than the window shows */
    memcpy(m->b + m->n, p, n);
    m->n += n;
    return TRUE;
}

/* b ends with 0; fills s_updVer, s_updSize, s_updHash */
static BOOL UpdParse(char *b)
{
    char *sig = strstr(b, "\nsig "), *p, ver[16];
    static const char head[] = "doa4mods update 1\nversion ";
    DWORD n;
    if (strncmp(b, head, sizeof head - 1) || !sig || strlen(sig + 5) < 512 || !UpdSigned(b, (DWORD)(sig + 1 - b), sig + 5))
        return UpdFail("The update information is damaged or not genuine");
    sig[1] = 0;
    p = b + sizeof head - 1, n = (DWORD)strcspn(p, "\n");
    if (n >= sizeof ver) return UpdFail("The update information is damaged or not genuine");
    memcpy(ver, p, n), ver[n] = 0;
#ifdef DOA4_RECOMP       /* the Mod Manager puts it into the Recomp, there is no file for it here */
    return UpdNumber(ver) ? (strcpy(s_updVer, ver), TRUE) : UpdFail("There is no update for this kind of install");
#endif
    p = strstr(b, "\n" UPD_KIND " ");
    if (!UpdNumber(ver) || !p) return UpdFail("There is no update for this kind of install");
    s_updSize = strtoul(p + sizeof UPD_KIND + 1, &p, 10);
    if (*p != ' ' || s_updSize < 0x10000 || s_updSize > 0x400000 || !UpdHex(p + 1, s_updHash, 32))
        return UpdFail("There is no update for this kind of install");
    strcpy(s_updVer, ver);
    return TRUE;
}

/* the lines the window shows, of CHANGELOG.md in s_updText (changed in place: marks and links go) */
static void UpdLayout(float w)
{
    char *r = s_updText, *o = s_updText;
    DWORD n = 0;
    s_updLines = 0;
    while (*r && n < UPD_LINES) {
        char *e = r + strcspn(r, "\r\n"), *start = o, *q, end = *e;
        BYTE kind = 0;
        *e = 0;
        while (*r == ' ') r++;
        if (*r == '#') {
            kind = r[1] == '#' ? 1 : 9;    /* 9: the file's title, the window has its own */
            while (*r == '#' || *r == ' ') r++;
        } else if ((*r == '-' || *r == '*') && r[1] == ' ') kind = 2, r += 2;
        for (q = r; *q && kind != 9; q++) {
            BYTE c = (BYTE)*q;
            if (c == '`' || (c == '*' && q[1] == '*') || (c == '*' && q > r && q[-1] == '*')) continue;
            if (c == '[' && strstr(q, "](") && strchr(strstr(q, "]("), ')')) continue;
            if (c == ']' && q[1] == '(' && strchr(q, ')')) {
                q = strchr(q, ')');
                continue;
            }
            if (c == 0xE2 && (BYTE)q[1] == 0x80 && q[2]) {
                BYTE k = (BYTE)q[2];
                c = k == 0x98 || k == 0x99 ? '\'' : k == 0x9C || k == 0x9D ? '"' : k == 0x93 || k == 0x94 ? '-' : 0;
                q += 2;
            }
            if (c >= 32 && c < 127) *o++ = (char)c;
        }
        *o++ = 0;
        for (q = start; *q && n < UPD_LINES;) {   /* in lines of width w */
            char line[120];
            DWORD i = 0, cut = 0;
            float have = w - (kind >= 2 ? 24 : 0);
            while (q[i] && i < sizeof line - 1) {
                line[i] = q[i], line[i + 1] = 0;
                if (UPD_WIDTH(line) > have) break;
                i++;
                if (q[i] == ' ' || !q[i]) cut = i;
            }
            if (!cut) cut = i ? i : 1;
            s_updLine[n].at = (WORD)(q - s_updText), s_updLine[n].n = (BYTE)cut, s_updLine[n].kind = kind;
            n++;
            if (kind == 2) kind = 3;
            q += cut;
            while (*q == ' ') q++;
        }
        r = e + (end != 0);
    }
    __lwsync();
    s_updLines = n;
}

/* asks GitHub: TRUE when s_updVer, s_updText and s_updLine are there */
static BOOL UpdCheck(float w)
{
    UpdMem m;
    if (!s_updText) s_updText = (char *)CoreAlloc(UPD_TEXT);
    if (!s_updLine) s_updLine = (UpdLine *)CoreAlloc(UPD_LINES * sizeof *s_updLine);
    if (!s_updText || !s_updLine) return UpdFail("There is not enough free memory");
    s_updLines = 0;
    m.b = s_updText, m.n = 0, m.most = UPD_TEXT - 1;
    if (!HttpGet(UPD_SITE "update/update.txt", UpdSinkMem, &m)) return UpdFail(s_netErr);
    m.b[m.n] = 0;
    if (!UpdParse(m.b)) return FALSE;
    m.n = 0;
    if (!HttpGet(UPD_SITE "CHANGELOG.md", UpdSinkMem, &m)) {
        if (s_netStop) return UpdFail(s_netErr);
        strcpy(m.b, "The list of changes could not be loaded."), m.n = (DWORD)strlen(m.b);
    }
    m.b[m.n] = 0;
    UpdLayout(w);
    return TRUE;
}

/* ---- what was shown: "seen 1.9", "skip 1.9.1", "check 0" */
static void UpdWord(const char *b, const char *key, char *out, DWORD size)
{
    const char *p = strstr(b, key);
    DWORD n;
    out[0] = 0;
    if (!p || (p != b && p[-1] != '\n')) return;
    p += strlen(key), n = (DWORD)strcspn(p, " \r\n");
    if (n < size) memcpy(out, p, n), out[n] = 0;
}
static void UpdStateRead(void)
{
    OsFile f;
    char b[128], v[4];
    s_updSeen[0] = s_updSkip[0] = 0, s_updOff = FALSE;
    if (!OsOpen(UPD_STATE, FALSE, &f)) return;
    if (f.size < sizeof b && OsRead(&f, 0, b, f.size)) {
        b[f.size] = 0;
        UpdWord(b, "seen ", s_updSeen, sizeof s_updSeen);
        UpdWord(b, "skip ", s_updSkip, sizeof s_updSkip);
        UpdWord(b, "check ", v, sizeof v);
        s_updOff = v[0] == '0';
    }
    OsClose(&f);
}
static void UpdStateWrite(void)
{
    OsFile f;
    char b[128];
    int n = _snprintf(b, sizeof b, "seen %s\r\nskip %s\r\ncheck %d\r\n", s_updSeen, s_updSkip[0] ? s_updSkip : "0", !s_updOff);
    if (n > 0 && OsOpen(UPD_STATE, TRUE, &f)) OsWrite(&f, 0, b, (DWORD)n), OsClose(&f);
}

/* ---- the new file */
typedef struct { OsFile f; DWORD n; } UpdFile;
static BOOL UpdSinkFile(void *ctx, const BYTE *p, DWORD n, DWORD total)
{
    UpdFile *u = (UpdFile *)ctx;
    (void)total;
    if (n > s_updSize - u->n) {
        s_netErr = "GitHub sent too much data";
        return FALSE;
    }
    if (!OsWrite(&u->f, u->n, p, n)) {
        s_netErr = "the drive is full or cannot be written";
        return FALSE;
    }
    u->n += n;
    s_netDone = u->n;
    return TRUE;
}

#define UPD_STEP 0x4000
/* the file's SHA-256 */
static BOOL UpdSum(OsFile *f, BYTE *b, BYTE *sum)
{
    DWORD at, k;
    Hash h;
    HashInit(&h, FALSE);
    for (at = 0; at < f->size; at += k) {
        k = f->size - at < UPD_STEP ? f->size - at : UPD_STEP;
        if (!OsRead(f, at, b, k)) return FALSE;
        HashAdd(&h, b, k);
    }
    HashEnd(&h, sum);
    return TRUE;
}
/* a .xex file's load address and link time (header 18002: the checksum and time of its .pe) */
static DWORD UpdBe(const BYTE *p) { return (DWORD)p[0] << 24 | (DWORD)p[1] << 16 | (DWORD)p[2] << 8 | p[3]; }
static BOOL UpdId(OsFile *f, BYTE *b, DWORD *id)
{
    DWORD n = f->size < UPD_STEP ? f->size : UPD_STEP, i, at;
    if (n < 0x200 || !OsRead(f, 0, b, n) || memcmp(b, "XEX2", 4) || (at = UpdBe(b + 0x10)) > n - 0x114) return FALSE;
    id[0] = UpdBe(b + at + 0x110);
    for (i = 0; i < UpdBe(b + 0x14) && 0x20 + i * 8 <= n; i++)
        if (UpdBe(b + 0x18 + i * 8) == 0x18002 && (at = UpdBe(b + 0x1C + i * 8)) <= n - 8) {
            id[1] = UpdBe(b + at + 4);
            return TRUE;
        }
    return FALSE;
}
static BOOL UpdCopy(OsFile *from, const char *to, DWORD mode, BYTE *b)
{
    OsFile f;
    DWORD at, k;
    BOOL ok = TRUE;
    if (!OsOpenPath(to, mode, &f)) return FALSE;
    for (at = 0; ok && at < from->size; at += k) {
        k = from->size - at < UPD_STEP ? from->size - at : UPD_STEP;
        ok = OsRead(from, at, b, k) && OsWrite(&f, at, b, k);
    }
    OsClose(&f);
    return ok;
}
static BOOL UpdSame(const char *path, BYTE *b, const BYTE *sum)
{
    OsFile f;
    BYTE got[32];
    BOOL ok;
    if (!OsOpenPath(path, 0, &f)) return FALSE;
    ok = UpdSum(&f, b, got) && !memcmp(got, sum, 32);
    OsClose(&f);
    return ok;
}
static BOOL UpdMine(const char *path, BYTE *b)
{
    OsFile f;
    DWORD me[2], id[2];
    BOOL ok;
    if (!UpdMe(me) || !OsOpenPath(path, 0, &f)) return FALSE;
    ok = UpdId(&f, b, id) && !((id[0] ^ me[0]) & 0xEFFFFFFF) && id[1] == me[1];   /* 88000000 is 98000000 with small pages */
    OsClose(&f);
    return ok;
}

/* the downloaded file over this one. The old one stays next to it as .bak, and comes back if anything goes wrong */
static BOOL UpdPut(OsFile *neu, const char *path, BYTE *b)
{
    char bak[UPD_PATH + 8];
    BYTE sum[32];
    OsFile f;
    BOOL ok;
    _snprintf(bak, sizeof bak, "%s.bak", path);
    if (!OsOpenPath(path, 1, &f)) return UpdFail("The plugin file is write-protected or in use");
    OsClose(&f);
    if (!OsOpenPath(path, 0, &f)) return UpdFail("The plugin file cannot be read");
    ok = UpdSum(&f, b, sum) && UpdCopy(&f, bak, 2, b);
    OsClose(&f);
    if (!ok || !UpdSame(bak, b, sum)) return UpdFail("There is not enough free space for a backup. Nothing was changed");
    if (UpdCopy(neu, path, 2, b) && UpdSame(path, b, s_updHash)) return TRUE;
    if (OsOpenPath(bak, 0, &f)) {
        ok = UpdCopy(&f, path, 2, b);
        OsClose(&f);
        if (ok && UpdSame(path, b, sum)) return UpdFail("The new file could not be written. The old version is still installed");
    }
    return UpdFail("Writing failed. Before you restart, rename doa4mods.xex.bak to doa4mods.xex");
}

static BOOL UpdInstall(void)
{
    static char path[4][UPD_PATH];
    UpdFile u;
    BYTE sum[32], *b;
    DWORD n, i, put = 0;
    BOOL ok;
    if (UpdNumber(s_updVer) <= UpdNumber(PLUGIN_VERSION)) return UpdFail("You already have the newest version");
    if ((b = (BYTE *)CoreAlloc(UPD_STEP + 64)) == NULL) return UpdFail("There is not enough free memory");
    u.n = 0, s_netDone = 0, s_netTotal = s_updSize;
    ok = OsOpen(UPD_TMP, TRUE, &u.f) || UpdFail("The DOA4Mods folder cannot be written");
    if (ok) {
        ok = HttpGet(UPD_SITE "update/doa4mods_" UPD_KIND ".xex", UpdSinkFile, &u) || UpdFail(s_netErr);
        OsClose(&u.f);
    }
    if (ok) {
        ok = OsOpen(UPD_TMP, FALSE, &u.f) || UpdFail("The download cannot be read");
        if (ok) {
            /* the copies on GitHub's servers change a few minutes apart */
            ok = (u.f.size == s_updSize && UpdSum(&u.f, b, sum) && !memcmp(sum, s_updHash, 32)) ||
                 UpdFail("The download is not complete. Try again in a few minutes");
            n = ok ? UpdPaths(path, 4) : 0;
            for (i = 0; ok && i < n; i++)
                if (UpdMine(path[i], b)) {
                    ok = UpdPut(&u.f, path[i], b);
                    put += ok;
                }
            if (ok && !put) ok = UpdFail("The plugin's own file was not found. Please update it by hand");
            OsClose(&u.f);
        }
    }
    CoreFree(b);
    OsDelete(UPD_TMP);
    return ok;
}
