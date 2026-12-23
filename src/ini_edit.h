/* doa4lr.ini editing for the color editor (menu.c). Plain C on a text buffer, no console
 * calls, so tools/test_ini_edit.c runs the same code on the PC. INI_ALLOC / INI_FREE: the
 * includer's allocator (malloc / free when not defined). */
#ifndef INI_ALLOC
#include <stdlib.h>
#define INI_ALLOC(n) malloc(n)
#define INI_FREE(p)  free(p)
#endif
#include "mod_data.h"

/* replaces buf[at .. at+remove) with ins; FALSE when it does not fit */
static BOOL IniSplice(char *buf, DWORD cap, DWORD at, DWORD remove, const char *ins)
{
    DWORD len = (DWORD)strlen(buf), n = (DWORD)strlen(ins);
    if (len - remove + n + 1 > cap) return FALSE;
    memmove(buf + at + n, buf + at + remove, len - at - remove + 1);
    memcpy(buf + at, ins, n);
    return TRUE;
}

/* the start of the line "[name]", NULL if there is none */
static char *IniFindSection(char *buf, const char *name)
{
    char *p = buf;
    size_t nl = strlen(name);
    while (*p) {
        char *q = p, *end = p + strcspn(p, "\r\n");
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        if (q < end && *q == '[' && !_strnicmp(q + 1, name, nl) && q[1 + nl] == ']') return p;
        p = end;
        if (*p == '\r') p++;
        if (*p == '\n') p++;
    }
    return NULL;
}

/* sets key (or its older name alt) in [section]: the value is replaced in place (a comment
 * after it stays), a missing key goes after the section's last setting, a missing section
 * at the end */
static BOOL IniSet(char *buf, DWORD cap, const char *section, const char *key, const char *alt, const char *value,
                   const char *eol)
{
    char *p = buf, *ins = NULL;
    BOOL in = FALSE;
    size_t sl = strlen(section);
    char line[160];
    while (*p) {
        char *end = p + strcspn(p, "\r\n"), *q = p;
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        p = end;  /* past this line's own line ending only: blank lines are lines too */
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        if (q < end && *q == '[') {
            if (in) break;
            in = !_strnicmp(q + 1, section, sl) && q[1 + sl] == ']';
            if (in) ins = p;
            continue;
        }
        if (!in || q == end || *q == ';') continue;
        ins = p;
        {
            size_t kl = strcspn(q, " \t=");
            BOOL match = (kl == strlen(key) && !_strnicmp(q, key, kl)) || (alt && kl == strlen(alt) && !_strnicmp(q, alt, kl));
            char *eq = strchr(q, '='), *vs, *ve, *semi;
            if (!match || !eq || eq > end) continue;
            vs = eq + 1;
            while (vs < end && (*vs == ' ' || *vs == '\t')) vs++;
            semi = vs;
            while (semi < end && *semi != ';') semi++;
            ve = semi;
            while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t')) ve--;
            _snprintf(line, sizeof line, "%s%s", value, semi < end ? "  " : "");
            line[sizeof line - 1] = 0;
            if (semi < end) ve = semi;
            return IniSplice(buf, cap, (DWORD)(vs - buf), (DWORD)(ve - vs), line);
        }
    }
    if (ins) {
        _snprintf(line, sizeof line, "%s = %s%s", key, value, eol);
        line[sizeof line - 1] = 0;
        return IniSplice(buf, cap, (DWORD)(ins - buf), 0, line);
    }
    {
        DWORD len = (DWORD)strlen(buf);
        BOOL nl = len == 0 || buf[len - 1] == '\n';
        _snprintf(line, sizeof line, "%s%s[%s]%s%s = %s%s", nl ? "" : eol, eol, section, eol, key, value, eol);
        line[sizeof line - 1] = 0;
        return IniSplice(buf, cap, len, 0, line);
    }
}

/* every "key = ..." line of [section] goes, then lines (whole lines with their line endings,
 * "" for none) go after the section's last setting; FALSE when there is no such section or
 * it does not fit */
static BOOL IniSetLines(char *buf, DWORD cap, const char *section, const char *key, const char *lines)
{
    char *p = buf, *ins = NULL;
    BOOL in = FALSE, found = FALSE;
    size_t sl = strlen(section), kl0 = strlen(key);
    while (*p) {
        char *line = p, *end = p + strcspn(p, "\r\n"), *q = p;
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        p = end;
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        if (q < end && *q == '[') {
            if (in) break;
            in = !_strnicmp(q + 1, section, sl) && q[1 + sl] == ']';
            if (in) ins = p, found = TRUE;
            continue;
        }
        if (!in || q == end || *q == ';') continue;
        {
            size_t kl = strcspn(q, " \t=");
            if (kl == kl0 && !_strnicmp(q, key, kl)) {
                DWORD at = (DWORD)(line - buf), n = (DWORD)(p - line);
                IniSplice(buf, cap, at, n, "");
                p = line;
                continue;
            }
        }
        ins = p;
    }
    if (!found) return FALSE;
    return IniSplice(buf, cap, (DWORD)(ins - buf), 0, lines);
}

/* appends a new costume section:
 *   src   the costume's own section (copied without the keys the new look replaces), or ""
 *         for a game costume: char / model, and its extra part as extra = X or hair = TPR/CAT
 *   base  the wanted name; used as it is when free, else base_2, base_3 ...
 *   lines the new look's lines (with line endings)
 *   mat   TRUE: a material recolor (material lines replaced, alpha keys kept), FALSE: an
 *         Alpha-look recolor (alpha keys replaced, material lines kept)
 * The name taken goes to out. */
static BOOL IniNewBlock(char *buf, char *block, DWORD size, const char *src, const char *out, DWORD chr,
                        const char *model, const char *extra, const char *lines, BOOL mat, const char *eol);
static BOOL IniPlace(char *buf, DWORD cap, char *block, const char *eol);

static BOOL IniNewCostumeEx(char *buf, DWORD cap, const char *src, const char *base, DWORD chr, const char *model,
                            const char *extra, const char *lines, BOOL mat, const char *eol, char *out, DWORD outsize)
{
    char *block;
    DWORD k, size;
    BOOL ok;
    /* the name: base when free, else base_2 ... */
    _snprintf(out, outsize, "%s", base);
    out[outsize - 1] = 0;
    for (k = 2; IniFindSection(buf, out); k++) {
        if (k == 100) return FALSE;
        _snprintf(out, outsize, "%s_%u", base, k);
        out[outsize - 1] = 0;
    }
    /* the new section is at most the source section, the lines and a few short lines */
    size = (DWORD)(strlen(buf) + strlen(lines) + 1024);
    if ((block = (char *)INI_ALLOC(size)) == NULL) return FALSE;
    ok = IniNewBlock(buf, block, size, src, out, chr, model, extra, lines, mat, eol);
    if (ok) ok = IniPlace(buf, cap, block, eol);
    INI_FREE(block);
    return ok;
}

/* IniNewCostumeEx's section text, into block (size bytes) */
static BOOL IniNewBlock(char *buf, char *block, DWORD size, const char *src, const char *out, DWORD chr,
                        const char *model, const char *extra, const char *lines, BOOL mat, const char *eol)
{
    char *p, *q;
    DWORD n;
    char extra_tpr[24], extra_cat[24];
    /* a blank line and the header */
    n = _snprintf(block, size, "%s[%s]%s", eol, out, eol);
    p = src[0] ? IniFindSection(buf, src) : NULL;
    if (p) {
        p += strcspn(p, "\r\n");  /* past the old header */
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        while (*p) {
            char *end = p + strcspn(p, "\r\n"), *line = p;
            size_t len = end - line, kl;
            BOOL alpha_key, mat_key;
            q = line;
            while (q < end && (*q == ' ' || *q == '\t')) q++;
            if (q < end && *q == '[') break;
            p = end;
            if (*p == '\r') p++;
            if (*p == '\n') p++;
            if (q == end || *q == ';') continue;
            kl = strcspn(q, " \t=");
            alpha_key = (kl == 10 && !_strnicmp(q, "alpha_tint", 10)) || (kl == 10 && !_strnicmp(q, "alpha_aura", 10)) ||
                        (kl == 13 && !_strnicmp(q, "alpha_refract", 13)) || (kl == 10 && !_strnicmp(q, "alpha_look", 10));
            mat_key = kl == 8 && !_strnicmp(q, "material", 8);
            if (mat ? mat_key : alpha_key) continue;
            if (n + len + 4 >= size) return FALSE;
            memcpy(block + n, line, len);
            n += (DWORD)len;
            n += _snprintf(block + n, size - n, "%s", eol);
        }
    } else {
        if (!model[0]) return FALSE;
        n += _snprintf(block + n, size - n, "char  = %u%smodel = %s%s", chr, eol, model, eol);
        /* extra: "tpr|cat" bases; the same name: extra = X, else the pair as hair = TPR/CAT */
        extra_tpr[0] = extra_cat[0] = 0;
        if (extra[0]) {
            const char *bar = strchr(extra, '|');
            size_t tl = bar ? (size_t)(bar - extra) : strlen(extra);
            if (tl >= sizeof extra_tpr) tl = sizeof extra_tpr - 1;
            memcpy(extra_tpr, extra, tl);
            extra_tpr[tl] = 0;
            _snprintf(extra_cat, sizeof extra_cat, "%s", bar ? bar + 1 : extra_tpr);
            extra_cat[sizeof extra_cat - 1] = 0;
        }
        if (extra_tpr[0] && !_stricmp(extra_tpr, extra_cat))
            n += _snprintf(block + n, size - n, "extra = %s%s", extra_tpr, eol);
        else if (extra_tpr[0])
            n += _snprintf(block + n, size - n, "hair  = %s/%s%s", extra_tpr, extra_cat, eol);
    }
    if (n + strlen(lines) + 1 >= size) return FALSE;
    n += _snprintf(block + n, size - n, "%s", lines);
    block[n] = 0;
    return TRUE;
}

/* ---- the order of the file: a part for each character (the game's order), in it the new costumes, the
 * recolors / upscales of the game's own, the Alpha looks; then stages and music:
 *   ; ===== Kasumi =====
 *   ; Kasumi - New Costumes
 *   [kas12] ...
 * tools/modmanager/ini.py does the same (tools/test_ini_order.py compares them). The order inside a
 * group stays. */
static const char *const INI_KIND[4] = {"", "New Costumes", "Recolors / Upscales", "Alpha Looks"};
static const char *const INI_PART[3] = {"Other", "Stages", "Music"};
#define INI_OTHER 25   /* parts after the 25 characters: INI_PART */
#define INI_FIRST 255  /* [options] */
#define INI_RANKS ((INI_OTHER + 3) * 4)

static const char *IniPart(DWORD part) { return part < INI_OTHER ? MD_NAME[part] : INI_PART[part - INI_OTHER]; }
static BOOL IniIs(const char *p, size_t n, const char *s) { return strlen(s) == n && !_strnicmp(p, s, n); }
static char *IniNext(char *p)
{
    p += strcspn(p, "\r\n");
    if (*p == '\r') p++;
    if (*p == '\n') p++;
    return p;
}

/* the text of a comment line that is a heading: part * 4 + kind; -2 an older heading ("; Kasumi",
 * "; New Costumes" ...); -1 none */
static int IniHead(const char *p)
{
    static const char *const old[] = {"New Costumes", "Normal Fighters with Alpha Shader", "Material Editor Recolors",
        "GameBanana Mods", "New Stages", "Retextures Costumes", "NPCs", "Ryu"};
    const char *e = p + strcspn(p, "\r\n");
    BOOL bar;
    DWORD i, k;
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    if (p == e || *p != ';') return -1;
    bar = !strncmp(p, "; =====", 7);
    while (p < e && strchr("; \t=-", *p)) p++;
    while (e > p && strchr(" \t=-", e[-1])) e--;
    if (p == e) return bar ? -2 : -1;
    for (i = 0; i < INI_OTHER + 3; i++) {
        const char *nm = IniPart(i);
        size_t n = strlen(nm);
        if (!n || (size_t)(e - p) < n || _strnicmp(p, nm, n)) continue;
        if ((size_t)(e - p) == n) return bar ? (int)i * 4 : i < INI_OTHER ? -2 : -1;
        if (strncmp(p + n, " - ", 3)) continue;
        for (k = 1; k < 4; k++) if (IniIs(p + n + 3, e - p - n - 3, INI_KIND[k])) return (int)(i * 4 + k);
    }
    for (i = 0; i < sizeof old / sizeof old[0]; i++) if (IniIs(p, e - p, old[i])) return -2;
    return -1;
}

/* where the section buf[s .. e) belongs */
static DWORD IniRank(char *buf, DWORD s, DWORD e)
{
    char *p = buf + s, *end = buf + e, model[12];
    int chr = -1;
    BOOL alpha = FALSE, named = FALSE;
    model[0] = 0;
    for (; p < end && *p; p = IniNext(p)) {
        char *q = p, *le, *v;
        size_t k, n;
        while (*q == ' ' || *q == '\t') q++;
        if (!strncmp(q, ";off ", 5)) for (q += 5; *q == ' ' || *q == '\t'; q++) {}
        if (*q == '[') {
            n = strcspn(++q, "]\r\n");
            if (IniIs(q, n, "options")) return INI_FIRST;
            if (IniIs(q, n, "bgm") || IniIs(q, n, "song_names")) return (INI_OTHER + 2) * 4;
            continue;
        }
        k = strcspn(q, " \t=;\r\n");
        le = q + strcspn(q, ";\r\n");
        v = strchr(q, '=');
        if (!v || v >= le) continue;
        for (v++; v < le && (*v == ' ' || *v == '\t'); v++) {}
        while (le > v && (le[-1] == ' ' || le[-1] == '\t')) le--;
        n = le - v;
        if (IniIs(q, k, "stage")) return (INI_OTHER + 1) * 4;
        if (IniIs(q, k, "char") && n && *v >= '0' && *v <= '9') chr = atoi(v);
        else if ((IniIs(q, k, "tpr") && !named && n > 4 && (n -= 4) < 10) || (IniIs(q, k, "model") && n < 10 && (named = TRUE))) {   /* cri01.tpr is an upscale too */
            model[0] = ' ', memcpy(model + 1, v, n), model[n + 1] = ' ', model[n + 2] = 0;
            for (k = 0; model[k]; k++) if (model[k] >= 'A' && model[k] <= 'Z') model[k] += 32;
        } else if (IniIs(q, k, "alpha_tint") || IniIs(q, k, "alpha_aura") || IniIs(q, k, "alpha_refract")) alpha = TRUE;
        else if (IniIs(q, k, "alpha_look") && n == 1 && *v == '1') alpha = TRUE;
    }
    if (chr < 0 || chr >= INI_OTHER || !MD_NAME[chr][0]) return INI_OTHER * 4;
    return chr * 4 + (alpha ? 3 : model[0] && strstr(MD_DISC, model) ? 2 : 1);
}

typedef struct { DWORD c, s, e, rank; } IniSec;   /* its comments, its text, their end */
typedef struct { char *b; DWORD n; const char *eol; } IniOut;
static void IniPut(IniOut *o, const char *p, DWORD n) { memcpy(o->b + o->n, p, n), o->n += n; }
static void IniPutS(IniOut *o, const char *s) { IniPut(o, s, (DWORD)strlen(s)); }
static void IniPutBlank(IniOut *o) { if (o->n) IniPutS(o, o->eol); }
static void IniPutHead(IniOut *o, DWORD part, DWORD kind)
{
    IniPutBlank(o);
    IniPutS(o, kind ? "; " : "; ===== "), IniPutS(o, IniPart(part));
    IniPutS(o, kind ? " - " : " ====="), IniPutS(o, INI_KIND[kind]), IniPutS(o, o->eol);
}
/* the comment lines of buf[a .. b) that are no headings; blank: a blank line before the first */
static void IniPutNotes(IniOut *o, char *buf, DWORD a, DWORD b, BOOL blank)
{
    char *p = buf + a, *q;
    for (; p < buf + b; p = q) {
        size_t n = strcspn(p, "\r\n");
        q = IniNext(p);
        if (strspn(p, " \t") >= n || IniHead(p) != -1) continue;
        if (blank) IniPutBlank(o), blank = FALSE;
        IniPut(o, p, (DWORD)n), IniPutS(o, o->eol);
    }
}

/* the whole file in that order (a new text, INI_FREE it); NULL: no memory */
static char *IniOrder(char *buf, const char *eol)
{
    DWORD n = 0, k = 0, r, len = (DWORD)strlen(buf), prev = 0, tail = 0, note = 0, i, last = 0xFFFF;
    char *p, *q;
    IniSec *l;
    IniOut o;
    BOOL off = FALSE, noted = FALSE;
    for (p = buf; *p; p++) if (*p == '[') n++;
    l = (IniSec *)INI_ALLOC((n + 1) * sizeof *l);
    o.b = (char *)INI_ALLOC(len * 2 + n * 8 + 8192), o.n = 0, o.eol = eol;
    if (!l || !o.b) {
        INI_FREE(l), INI_FREE(o.b);
        return NULL;
    }
    /* a section: its line to its last setting, and comment lines right under it that no section follows */
    for (p = buf; *p; p = q) {
        DWORD at = (DWORD)(p - buf);
        char *t = p;
        BOOL o1;
        q = IniNext(p);
        while (*t == ' ' || *t == '\t') t++;
        o1 = !strncmp(t, ";off ", 5);
        if (o1) for (t += 5; *t == ' ' || *t == '\t'; t++) {}
        if (*t == '[') {
            l[k].c = k ? l[k - 1].e : 0, l[k].s = at, l[k].e = (DWORD)(q - buf), k++;
            off = o1, noted = FALSE;
        } else if (!k) continue;
        else if (!*t || *t == '\r' || *t == '\n') {
            if (noted) l[k - 1].e = note;
            noted = FALSE, prev = 1;
            continue;
        } else if (*t != ';' && (!o1 || off)) l[k - 1].e = (DWORD)(q - buf), noted = FALSE;
        else if (!prev && IniHead(p) == -1) note = (DWORD)(q - buf), noted = TRUE;
        else {
            if (noted) l[k - 1].e = note;
            noted = FALSE, prev = 1;
            continue;
        }
        prev = 0;
    }
    if (noted) l[k - 1].e = note;
    tail = k ? l[k - 1].e : len;
    for (i = 0; i < k; i++) l[i].rank = IniRank(buf, l[i].s, l[i].e);
    /* the top of the file, as it is */
    n = k ? l[0].s : len;
    for (p = buf; p < buf + n; p = q) {
        q = IniNext(p);
        if (IniHead(p) == -1) IniPut(&o, p, (DWORD)(q - p));
    }
    while (o.n && strchr(" \t\r\n", o.b[o.n - 1])) o.n--;
    if (o.n) IniPutS(&o, eol);
    for (r = INI_FIRST; r != INI_RANKS; r = r == INI_FIRST ? 0 : r + 1)
        for (i = 0; i < k; i++) {
            if (l[i].rank != r) continue;
            if (r != INI_FIRST && r != last) {
                if (last == 0xFFFF || last >> 2 != r >> 2) IniPutHead(&o, r >> 2, 0);
                if (r & 3) IniPutHead(&o, r >> 2, r & 3);
                last = r;
            }
            IniPutBlank(&o);
            n = o.n;
            if (i) IniPutNotes(&o, buf, l[i].c, l[i].s, FALSE);
            if (r == INI_FIRST && o.n != n) IniPutS(&o, eol);   /* (the next time they are the top of the file) */
            for (p = buf + l[i].s; p < buf + l[i].e; p = q) {
                q = IniNext(p);
                if (IniHead(p) < 0) IniPut(&o, p, (DWORD)(q - p));
            }
            if (o.b[o.n - 1] != '\n') IniPutS(&o, eol);
        }
    if (k) IniPutNotes(&o, buf, tail, len, TRUE);
    o.b[o.n] = 0;
    INI_FREE(l);
    return o.b;
}

/* a new section (a blank line, then its text) to its place; a file without the parts gets them */
static BOOL IniPlace(char *buf, DWORD cap, char *block, const char *eol)
{
    char *p, *at = NULL, *t;
    DWORD r = IniRank(block, 0, (DWORD)strlen(block)), len = (DWORD)strlen(buf);
    BOOL any = FALSE, part = FALSE, head = !(r & 3), ok;
    IniOut o;
    if (len && buf[len - 1] != '\n') {
        if (!IniSplice(buf, cap, len, 0, eol)) return FALSE;
    }
    for (p = buf; *p; p = IniNext(p)) {
        int h = IniHead(p);
        if (h < 0) continue;
        any = TRUE;
        if (h == (int)(r & ~3u)) part = TRUE;
        if (h == (int)r) head = TRUE;
        if (h > (int)r && !at) at = p;
    }
    if (!any || r == INI_FIRST) {
        if (!IniSplice(buf, cap, (DWORD)strlen(buf), 0, block)) return FALSE;
        if ((t = IniOrder(buf, eol)) != NULL) {
            if (strlen(t) < cap) strcpy(buf, t);
            INI_FREE(t);
        }
        return TRUE;
    }
    if (!at) at = buf + strlen(buf);
    while (at > buf && strchr(" \t\r\n", at[-1])) at--;   /* before the blank lines */
    if (at > buf) at = IniNext(at);
    if ((o.b = (char *)INI_ALLOC((DWORD)strlen(block) + 200)) == NULL) return FALSE;
    t = o.b;
    o.n = 0, o.eol = eol;
    if (!part) IniPutS(&o, eol), IniPutHead(&o, r >> 2, 0);
    if (!head) {
        if (part) IniPutS(&o, eol);
        IniPutHead(&o, r >> 2, r & 3);
    }
    IniPutS(&o, block);
    if (!part || !head) t += strlen(eol);   /* (IniPutHead puts its own blank line once something is there) */
    if (at == buf) t += strlen(eol), IniPutS(&o, eol);   /* first in the file: the blank line goes under it */
    o.b[o.n] = 0;
    ok = IniSplice(buf, cap, (DWORD)(at - buf), 0, t);
    INI_FREE(o.b);
    return ok;
}

/* a new costume section with the Alpha-152 look */
static BOOL IniNewCostume(char *buf, DWORD cap, const char *src, const char *base, DWORD chr, const char *model,
                          const char *extra, const char *tint, const char *aura, const char *eol, char *out, DWORD outsize)
{
    char lines[256];
    _snprintf(lines, sizeof lines, "alpha_tint = %s%salpha_aura = %s%s", tint, eol, aura, eol);
    lines[sizeof lines - 1] = 0;
    return IniNewCostumeEx(buf, cap, src, base, chr, model, extra, lines, FALSE, eol, out, outsize);
}

/* the file a mods folder without one gets */
static const char INI_NEW[] =
    "; doa4mods manifest\r\n[options]\r\nhidden_costumes = 1\r\ntag_all_stages  = 1\r\nkeep_debris     = 0\r\n"
    "alpha_select    = 1\r\ntrace           = 0\r\n";
