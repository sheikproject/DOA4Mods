/* 1.0: single pictures of a sprite package of the game (Zack's Shop's art, its menu icon), read from its
 * .afs archive into memory of the plugin's own: the packages themselves (3 - 4 MB) are not loaded.
 * Needs view_core.h (Src), and ART_ALLOC(n) (4 KB aligned, for the GPU) and ART_PHYS(p). */
typedef struct { DWORD tex[10], pal[10]; } ArtRec;   /* texture records as the sprite handles point to; pal[0] 0: none */

/* picture want[i] of the package -> rec[i]. The memory for them all, NULL: not read */
static void *ArtLoad(const char *file, const BYTE *want, DWORD n, ArtRec *rec)
{
    Src s;
    BYTE top[16], *h = NULL, *mem = NULL, *tmp = NULL;
    DWORD head, res, i, k, total = 0, most = 0, pass;
    BOOL ok = FALSE;
    if (!SrcGame(file, &s)) return NULL;
    if (!SrcRead(&s, 0, top, 16) || memcmp(top, "XPR2", 4)) goto end;
    head = 0xC + NGetB(top + 4), res = NGetB(top + 12);
    if (head > 0x20000 || !res || 0x10 + res * 16 > head || (h = (BYTE *)CoreAlloc(head)) == NULL || !SrcRead(&s, 0, h, head)) goto end;
    memset(rec, 0, n * sizeof *rec);
    for (pass = 0; pass < 2; pass++) {
        DWORD pic = 0, at = 0;
        for (i = 0; i < res; pic++) {
            const BYTE *r[2];
            DWORD parts = 1, w;
            for (k = 0; k < 2 && i + k < res; k++) {
                DWORD o = 0xC + NGetB(h + 0x10 + (i + k) * 16 + 4);
                if (NGetB(h + 0x10 + (i + k) * 16) != 0x54583244 || o + 40 > head) goto end;
                r[k] = h + o;
            }
            /* an 8-bit picture is followed by its 256 x 1 palette */
            if (k == 2 && (NGetB(r[0] + 20) & 63) == 2 && (NGetB(r[1] + 20) & 63) == 6 && NGetB(r[1] + 24) == 255) parts = 2;
            for (w = 0; w < n && want[w] != pic; w++) {}
            for (k = 0; k < parts && w < n; k++) {
                DWORD *out = k ? rec[w].pal : rec[w].tex, j, a = NGetB(r[k] + 16), b = NGetB(r[k] + 20), c = NGetB(r[k] + 24);
                DWORD size = ((a >> 22) & 0x1FF) * 32 * ((((c >> 13) & 0x1FFF) + 32) & ~31u) * ((b & 63) == 6 ? 4 : 1);
                if (size > 0x100000) goto end;
                if (head + (b & 0xFFFFF000) + size > s.size) size = s.size - head - (b & 0xFFFFF000);   /* the last one */
                if (pass) {
                    if (!SrcRead(&s, head + (b & 0xFFFFF000), tmp, size)) goto end;
                    memcpy(mem + at, tmp, size);
                    for (j = 0; j < 10; j++) out[j] = NGetB(r[k] + j * 4);
                    out[5] = (ART_PHYS(mem + at) & 0xFFFFF000) | (b & 0xFFF);
                }
                at += (size + 4095) & ~4095u;
                if (size > most) most = size;
            }
            i += parts;
        }
        if (pass) break;
        if (!at || (tmp = (BYTE *)CoreAlloc(most)) == NULL || (mem = (BYTE *)ART_ALLOC(at)) == NULL) goto end;
        total = at;
    }
    ok = total != 0;
end:
    SrcClose(&s);
    CoreFree(h), CoreFree(tmp);
    if (!ok && mem) ART_FREE(mem), mem = NULL;
    return mem;
}
