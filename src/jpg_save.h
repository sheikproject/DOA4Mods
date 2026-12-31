/* Writes a baseline JPEG (4:4:4): JpgMake asks for the picture's lines, top to bottom, and returns the bytes made (0: no room).
 * Plain C, also built on the PC by tools/test_jpg_save.py. */
typedef void (*JpgLine)(int y, DWORD *argb);
typedef struct { BYTE *p, *end; DWORD bits; int n; BOOL full; } JpgOut;
typedef struct { WORD code[256]; BYTE len[256]; } JsHuff;
static const BYTE JS_ZZ[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static const BYTE JS_Q[2][64] = {
    {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
     18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99},
    {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
     99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99}};
/* the standard's own tables: how many codes of each length, then the values. DC, AC of the light; DC, AC of the colours */
static const BYTE JS_N[4][16] = {
    {0, 1, 5, 1, 1, 1, 1, 1, 1}, {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7D},
    {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1}, {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77}};
static const BYTE JS_DC[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const BYTE JS_AC[2][162] = {
    {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08,
     0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28,
     0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
     0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
     0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6,
     0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2,
     0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA},
    {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
     0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15, 0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26,
     0x27, 0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
     0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
     0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4,
     0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA,
     0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA}};

static void JsByte(JpgOut *o, DWORD b) { if (o->p < o->end) *o->p++ = (BYTE)b; else o->full = TRUE; }
static void JsWord(JpgOut *o, DWORD w) { JsByte(o, w >> 8), JsByte(o, w); }
static void JsBits(JpgOut *o, DWORD v, int n)
{
    o->bits = o->bits << n | (v & ((1u << n) - 1)), o->n += n;
    while (o->n >= 8) {
        BYTE b = (BYTE)(o->bits >> (o->n - 8));
        JsByte(o, b);
        if (b == 0xFF) JsByte(o, 0);
        o->n -= 8;
    }
}

/* the fast DCT of Arai, Agui and Nakajima, one line of 8; its scale is in the divisors */
static void JsDct(float *d, int s)
{
    float a0 = d[0] + d[7 * s], a7 = d[0] - d[7 * s], a1 = d[s] + d[6 * s], a6 = d[s] - d[6 * s];
    float a2 = d[2 * s] + d[5 * s], a5 = d[2 * s] - d[5 * s], a3 = d[3 * s] + d[4 * s], a4 = d[3 * s] - d[4 * s];
    float b0 = a0 + a3, b3 = a0 - a3, b1 = a1 + a2, b2 = a1 - a2, z1 = (b2 + b3) * 0.707106781f, z2, z3, z4, z5;
    d[0] = b0 + b1, d[4 * s] = b0 - b1, d[2 * s] = b3 + z1, d[6 * s] = b3 - z1;
    b0 = a4 + a5, b1 = a5 + a6, b2 = a6 + a7;
    z5 = (b0 - b2) * 0.382683433f, z2 = b0 * 0.541196100f + z5, z4 = b2 * 1.306562965f + z5, z3 = b1 * 0.707106781f;
    a0 = a7 + z3, a1 = a7 - z3;
    d[5 * s] = a1 + z2, d[3 * s] = a1 - z2, d[s] = a0 + z4, d[7 * s] = a0 - z4;
}

static int JsBlock(JpgOut *o, float *d, const float *div, int dc, const JsHuff *hd, const JsHuff *ha)
{
    int q[64], i, last, run, v, m, n;
    for (i = 0; i < 64; i += 8) JsDct(d + i, 1);
    for (i = 0; i < 8; i++) JsDct(d + i, 8);
    for (i = 0; i < 64; i++) {
        float f = d[JS_ZZ[i]] * div[JS_ZZ[i]];
        q[i] = (int)(f < 0 ? f - 0.5f : f + 0.5f);
    }
    v = q[0] - dc;
    for (last = 63; last && !q[last]; last--) {}
    for (i = 0, run = 0; i <= last; i++) {
        const JsHuff *h = i ? ha : hd;
        if (i) v = q[i];
        if (i && !v) { run++; continue; }
        for (; run > 15; run -= 16) JsBits(o, ha->code[0xF0], ha->len[0xF0]);
        for (m = v < 0 ? -v : v, n = 0; m; m >>= 1) n++;
        JsBits(o, h->code[run << 4 | n], h->len[run << 4 | n]);
        if (n) JsBits(o, (DWORD)(v < 0 ? v - 1 : v), n);
        run = 0;
    }
    if (last < 63) JsBits(o, ha->code[0], ha->len[0]);
    return q[0];
}

typedef struct { JsHuff h[4]; float div[2][64], b[3][64]; } JpgWork;
/* work: sizeof(JpgWork) bytes, lines: w * 8 of them */
static DWORD JpgMake(BYTE *out, DWORD cap, int w, int h, int quality, JpgLine line, JpgWork *k, DWORD *lines)
{
    static const float scale[8] = {1.0f, 1.387039845f, 1.306562965f, 1.175875602f, 1.0f, 0.785694958f, 0.541196100f, 0.275899379f};
    JpgOut o;
    BYTE q[64];
    int i, j, n, x, y, dc[3] = {0, 0, 0}, per = quality < 50 ? 5000 / quality : 200 - quality * 2;
    memset(&o, 0, sizeof o);
    o.p = out, o.end = out + cap;
    JsWord(&o, 0xFFD8);
    JsWord(&o, 0xFFE0), JsWord(&o, 16), JsWord(&o, 0x4A46), JsWord(&o, 0x4946), JsByte(&o, 0), JsWord(&o, 0x0101), JsByte(&o, 0), JsWord(&o, 1), JsWord(&o, 1), JsWord(&o, 0);
    for (i = 0; i < 2; i++) {
        JsWord(&o, 0xFFDB), JsWord(&o, 67), JsByte(&o, i);
        for (j = 0; j < 64; j++) {
            n = (JS_Q[i][j] * per + 50) / 100, q[j] = (BYTE)(n < 1 ? 1 : n > 255 ? 255 : n);
            k->div[i][j] = 1.0f / (q[j] * scale[j >> 3] * scale[j & 7] * 8.0f);
        }
        for (j = 0; j < 64; j++) JsByte(&o, q[JS_ZZ[j]]);
    }
    JsWord(&o, 0xFFC0), JsWord(&o, 17), JsByte(&o, 8), JsWord(&o, h), JsWord(&o, w), JsByte(&o, 3);
    for (i = 0; i < 3; i++) JsByte(&o, i + 1), JsByte(&o, 0x11), JsByte(&o, i > 0);
    memset(k->h, 0, sizeof k->h);
    for (i = 0; i < 4; i++) {
        const BYTE *v = i & 1 ? JS_AC[i >> 1] : JS_DC;
        DWORD code = 0, at = 0;
        n = i & 1 ? 162 : 12;
        JsWord(&o, 0xFFC4), JsWord(&o, 19 + n), JsByte(&o, (i & 1) << 4 | i >> 1);
        for (j = 0; j < 16; j++) {
            JsByte(&o, JS_N[i][j]);
            for (x = 0; x < JS_N[i][j]; x++, at++, code++) k->h[i].code[v[at]] = (WORD)code, k->h[i].len[v[at]] = (BYTE)(j + 1);
            code <<= 1;
        }
        for (j = 0; j < n; j++) JsByte(&o, v[j]);
    }
    JsWord(&o, 0xFFDA), JsWord(&o, 12), JsByte(&o, 3);
    for (i = 0; i < 3; i++) JsByte(&o, i + 1), JsByte(&o, i ? 0x11 : 0);
    JsByte(&o, 0), JsByte(&o, 63), JsByte(&o, 0);
    for (y = 0; y < h && !o.full; y += 8) {
        for (i = 0; i < 8; i++) line(y + i < h ? y + i : h - 1, lines + i * w);
        for (x = 0; x < w; x += 8) {
            for (i = 0; i < 64; i++) {
                DWORD c = lines[(i >> 3) * w + (x + (i & 7) < w ? x + (i & 7) : w - 1)];
                float r = (float)(int)(c >> 16 & 255), g = (float)(int)(c >> 8 & 255), b = (float)(int)(c & 255);
                k->b[0][i] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
                k->b[1][i] = -0.168736f * r - 0.331264f * g + 0.5f * b;
                k->b[2][i] = 0.5f * r - 0.418688f * g - 0.081312f * b;
            }
            for (i = 0; i < 3; i++) dc[i] = JsBlock(&o, k->b[i], k->div[i > 0], dc[i], &k->h[i ? 2 : 0], &k->h[i ? 3 : 1]);
        }
    }
    JsBits(&o, 0x7F, 7);
    o.n = 0;
    JsWord(&o, 0xFFD9);
    return o.full ? 0 : (DWORD)(o.p - out);
}
