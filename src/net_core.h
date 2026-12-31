/* HTTPS for the download page: SHA-256, MD5, ChaCha20-Poly1305, X25519, a TLS 1.2 client with
 * the one suite gamebanana.com and files.gamebanana.com both take (ECDHE + ChaCha20-Poly1305)
 * and an HTTP GET. Plain C on bytes, no console calls: tools/test_modcore.c runs the same code
 * on the PC. The includer gives
 *   BOOL NetConnect(const char *host); int NetSend(const void *p, int n); int NetRecv(void *p, int n);
 *   void NetClose(void); void NetSeed(BYTE out[32]); void *CoreAlloc(DWORD n); void CoreFree(void *p);
 * The server's certificate is NOT checked (no room for a certificate store): the connection is
 * encrypted, but a machine between the console and the internet could pose as the site. */
typedef unsigned __int64 NU64;
typedef __int64 NI64;

static const char *s_netErr = "";
static volatile BOOL s_netStop;         /* the page wants the transfer to end */

static DWORD NGetB(const BYTE *p) { return (DWORD)p[0] << 24 | (DWORD)p[1] << 16 | (DWORD)p[2] << 8 | p[3]; }
static DWORD NGetL(const BYTE *p) { return (DWORD)p[3] << 24 | (DWORD)p[2] << 16 | (DWORD)p[1] << 8 | p[0]; }
static void NPutB(BYTE *p, DWORD v) { p[0] = (BYTE)(v >> 24), p[1] = (BYTE)(v >> 16), p[2] = (BYTE)(v >> 8), p[3] = (BYTE)v; }
static void NPutL(BYTE *p, DWORD v) { p[3] = (BYTE)(v >> 24), p[2] = (BYTE)(v >> 16), p[1] = (BYTE)(v >> 8), p[0] = (BYTE)v; }

/* ---- SHA-256 and MD5 (the same 64-byte blocks; they differ in the round function and byte order) */
typedef struct { DWORD s[8]; BYTE b[64]; DWORD n, total; BOOL md5; } Hash;
static const DWORD SHA_K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
static const DWORD MD5_K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void HashInit(Hash *h, BOOL md5)
{
    static const DWORD iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memset(h, 0, sizeof *h);
    h->md5 = md5;
    memcpy(h->s, iv, sizeof iv);
    if (md5) h->s[0] = 0x67452301, h->s[1] = 0xefcdab89, h->s[2] = 0x98badcfe, h->s[3] = 0x10325476;
}

static void HashBlock(Hash *h, const BYTE *p)
{
    DWORD w[64], a = h->s[0], b = h->s[1], c = h->s[2], d = h->s[3], e, f, g, k, i, t, u;
    if (h->md5) {
        static const BYTE rot[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
        for (i = 0; i < 16; i++) w[i] = NGetL(p + i * 4);
        for (i = 0; i < 64; i++) {
            if (i < 16) f = (b & c) | (~b & d), g = i;
            else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) & 15;
            else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) & 15;
            else f = c ^ (b | ~d), g = (7 * i) & 15;
            f += a + MD5_K[i] + w[g];
            a = d, d = c, c = b;
            t = rot[(i >> 4) * 4 + (i & 3)];
            b += (f << t) | (f >> (32 - t));
        }
        h->s[0] += a, h->s[1] += b, h->s[2] += c, h->s[3] += d;
        return;
    }
    e = h->s[4], f = h->s[5], g = h->s[6], k = h->s[7];
    for (i = 0; i < 16; i++) w[i] = NGetB(p + i * 4);
    for (; i < 64; i++)
        w[i] = w[i - 16] + w[i - 7] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) +
               (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10));
    for (i = 0; i < 64; i++) {
        t = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + SHA_K[i] + w[i];
        u = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g, g = f, f = e, e = d + t, d = c, c = b, b = a, a = t + u;
    }
    h->s[0] += a, h->s[1] += b, h->s[2] += c, h->s[3] += d;
    h->s[4] += e, h->s[5] += f, h->s[6] += g, h->s[7] += k;
}

static void HashAdd(Hash *h, const void *data, DWORD n)
{
    const BYTE *p = (const BYTE *)data;
    h->total += n;
    while (n) {
        DWORD k = 64 - h->n;
        if (k > n) k = n;
        memcpy(h->b + h->n, p, k);
        h->n += k, p += k, n -= k;
        if (h->n == 64) HashBlock(h, h->b), h->n = 0;
    }
}

/* out: 32 bytes (SHA-256) or 16 (MD5) */
static void HashEnd(Hash *h, BYTE *out)
{
    DWORD total = h->total, i;
    BYTE z[72];
    memset(z, 0, sizeof z);
    z[0] = 0x80;
    i = (h->n < 56 ? 56 : 120) - h->n;
    if (h->md5) NPutL(z + i, total << 3), NPutL(z + i + 4, total >> 29);
    else NPutB(z + i, total >> 29), NPutB(z + i + 4, total << 3);
    HashAdd(h, z, i + 8);
    for (i = 0; i < (h->md5 ? 4u : 8u); i++) {
        if (h->md5) NPutL(out + i * 4, h->s[i]);
        else NPutB(out + i * 4, h->s[i]);
    }
}

static void Hmac(const BYTE *key, DWORD kn, const BYTE *a, DWORD an, const BYTE *b, DWORD bn, BYTE out[32])
{
    Hash h;
    BYTE pad[64], in[32];
    DWORD i;
    memset(pad, 0x36, 64);
    for (i = 0; i < kn; i++) pad[i] ^= key[i];  /* keys here are 32 or 48 bytes */
    HashInit(&h, FALSE), HashAdd(&h, pad, 64), HashAdd(&h, a, an), HashAdd(&h, b, bn), HashEnd(&h, in);
    for (i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5C;
    HashInit(&h, FALSE), HashAdd(&h, pad, 64), HashAdd(&h, in, 32), HashEnd(&h, out);
}

/* the TLS 1.2 PRF */
static void Prf(const BYTE *key, DWORD kn, const char *label, const BYTE *seed, DWORD sn, BYTE *out, DWORD n)
{
    BYTE ls[128], a[32], t[32];
    DWORD ln = (DWORD)strlen(label);
    memcpy(ls, label, ln);
    memcpy(ls + ln, seed, sn);
    sn += ln;
    Hmac(key, kn, ls, sn, NULL, 0, a);
    while (n) {
        DWORD k = n < 32 ? n : 32;
        Hmac(key, kn, a, 32, ls, sn, t);
        memcpy(out, t, k);
        out += k, n -= k;
        Hmac(key, kn, a, 32, NULL, 0, t);
        memcpy(a, t, 32);
    }
}

/* ---- ChaCha20-Poly1305 */
#define CQ(a, b, c, d) a += b, d = ROR(d ^ a, 16), c += d, b = ROR(b ^ c, 20), a += b, d = ROR(d ^ a, 24), c += d, b = ROR(b ^ c, 25)
static void ChaBlock(const BYTE key[32], DWORD ctr, const BYTE nonce[12], BYTE out[64])
{
    DWORD s[16], x[16], i;
    s[0] = 0x61707865, s[1] = 0x3320646e, s[2] = 0x79622d32, s[3] = 0x6b206574;
    for (i = 0; i < 8; i++) s[4 + i] = NGetL(key + i * 4);
    s[12] = ctr;
    for (i = 0; i < 3; i++) s[13 + i] = NGetL(nonce + i * 4);
    memcpy(x, s, sizeof x);
    for (i = 0; i < 10; i++) {
        CQ(x[0], x[4], x[8], x[12]); CQ(x[1], x[5], x[9], x[13]);
        CQ(x[2], x[6], x[10], x[14]); CQ(x[3], x[7], x[11], x[15]);
        CQ(x[0], x[5], x[10], x[15]); CQ(x[1], x[6], x[11], x[12]);
        CQ(x[2], x[7], x[8], x[13]); CQ(x[3], x[4], x[9], x[14]);
    }
    for (i = 0; i < 16; i++) NPutL(out + i * 4, x[i] + s[i]);
}

static void ChaXor(const BYTE key[32], const BYTE nonce[12], BYTE *p, DWORD n)
{
    BYTE b[64];
    DWORD ctr = 1, i, k;
    for (; n; p += k, n -= k) {
        ChaBlock(key, ctr++, nonce, b);
        k = n < 64 ? n : 64;
        for (i = 0; i < k; i++) p[i] ^= b[i];
    }
}

typedef struct { DWORD r[5], h[5]; BYTE pad[16]; } Poly;
static void PolyBlock(Poly *p, const BYTE *m, DWORD hi)
{
    DWORD r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    DWORD s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5, c;
    DWORD h0 = p->h[0] + (NGetL(m) & 0x3ffffff), h1 = p->h[1] + ((NGetL(m + 3) >> 2) & 0x3ffffff);
    DWORD h2 = p->h[2] + ((NGetL(m + 6) >> 4) & 0x3ffffff), h3 = p->h[3] + (NGetL(m + 9) >> 6);
    DWORD h4 = p->h[4] + ((NGetL(m + 12) >> 8) | hi);
    NU64 d0 = (NU64)h0 * r0 + (NU64)h1 * s4 + (NU64)h2 * s3 + (NU64)h3 * s2 + (NU64)h4 * s1;
    NU64 d1 = (NU64)h0 * r1 + (NU64)h1 * r0 + (NU64)h2 * s4 + (NU64)h3 * s3 + (NU64)h4 * s2;
    NU64 d2 = (NU64)h0 * r2 + (NU64)h1 * r1 + (NU64)h2 * r0 + (NU64)h3 * s4 + (NU64)h4 * s3;
    NU64 d3 = (NU64)h0 * r3 + (NU64)h1 * r2 + (NU64)h2 * r1 + (NU64)h3 * r0 + (NU64)h4 * s4;
    NU64 d4 = (NU64)h0 * r4 + (NU64)h1 * r3 + (NU64)h2 * r2 + (NU64)h3 * r1 + (NU64)h4 * r0;
    c = (DWORD)(d0 >> 26), h0 = (DWORD)d0 & 0x3ffffff, d1 += c;
    c = (DWORD)(d1 >> 26), h1 = (DWORD)d1 & 0x3ffffff, d2 += c;
    c = (DWORD)(d2 >> 26), h2 = (DWORD)d2 & 0x3ffffff, d3 += c;
    c = (DWORD)(d3 >> 26), h3 = (DWORD)d3 & 0x3ffffff, d4 += c;
    c = (DWORD)(d4 >> 26), h4 = (DWORD)d4 & 0x3ffffff, h0 += c * 5;
    c = h0 >> 26, h0 &= 0x3ffffff, h1 += c;
    p->h[0] = h0, p->h[1] = h1, p->h[2] = h2, p->h[3] = h3, p->h[4] = h4;
}

/* data padded with zeros to 16 bytes */
static void PolyAdd(Poly *p, const BYTE *m, DWORD n)
{
    BYTE b[16];
    for (; n >= 16; m += 16, n -= 16) PolyBlock(p, m, 1u << 24);
    if (n) {
        memset(b, 0, 16);
        memcpy(b, m, n);
        PolyBlock(p, b, 1u << 24);
    }
}

/* the tag of a record: aad 13 bytes, the encrypted text */
static void AeadTag(const BYTE key[32], const BYTE nonce[12], const BYTE aad[13], const BYTE *c, DWORD n, BYTE tag[16])
{
    Poly p;
    BYTE k[64], len[16];
    DWORD g[5], t, i, mask;
    NU64 f;
    ChaBlock(key, 0, nonce, k);
    memset(&p, 0, sizeof p);
    p.r[0] = NGetL(k) & 0x3ffffff, p.r[1] = (NGetL(k + 3) >> 2) & 0x3ffff03, p.r[2] = (NGetL(k + 6) >> 4) & 0x3ffc0ff;
    p.r[3] = (NGetL(k + 9) >> 6) & 0x3f03fff, p.r[4] = (NGetL(k + 12) >> 8) & 0x00fffff;
    PolyAdd(&p, aad, 13);
    PolyAdd(&p, c, n);
    memset(len, 0, 16);
    NPutL(len, 13), NPutL(len + 8, n);
    PolyAdd(&p, len, 16);
    for (i = 1, t = 0; i < 6; i++) {  /* carry through, twice around the top */
        DWORD j = i % 5;
        t = p.h[(i + 4) % 5] >> 26, p.h[(i + 4) % 5] &= 0x3ffffff;
        p.h[j] += j ? t : t * 5;
    }
    t = p.h[0] >> 26, p.h[0] &= 0x3ffffff, p.h[1] += t;
    for (i = 0, t = 5; i < 5; i++) {
        g[i] = p.h[i] + t;
        t = g[i] >> 26;
        if (i < 4) g[i] &= 0x3ffffff;
    }
    g[4] -= 1u << 26;
    mask = (g[4] >> 31) - 1;  /* h >= the prime: the subtracted value */
    for (i = 0; i < 5; i++) p.h[i] = (p.h[i] & ~mask) | (g[i] & mask);
    f = (NU64)(DWORD)(p.h[0] | p.h[1] << 26) + NGetL(k + 16), NPutL(tag, (DWORD)f);
    f = (NU64)(DWORD)(p.h[1] >> 6 | p.h[2] << 20) + NGetL(k + 20) + (f >> 32), NPutL(tag + 4, (DWORD)f);
    f = (NU64)(DWORD)(p.h[2] >> 12 | p.h[3] << 14) + NGetL(k + 24) + (f >> 32), NPutL(tag + 8, (DWORD)f);
    f = (NU64)(DWORD)(p.h[3] >> 18 | p.h[4] << 8) + NGetL(k + 28) + (f >> 32), NPutL(tag + 12, (DWORD)f);
}

/* ---- X25519, 16 limbs of 16 bits */
typedef NI64 Gf[16];
static void GfCarry(NI64 *o)
{
    int i;
    for (i = 0; i < 16; i++) {
        NI64 c;
        o[i] += (NI64)1 << 16;
        c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}
static void GfSel(NI64 *p, NI64 *q, int b)
{
    NI64 c = ~(NI64)(b - 1), t;
    int i;
    for (i = 0; i < 16; i++) t = c & (p[i] ^ q[i]), p[i] ^= t, q[i] ^= t;
}
static void GfAdd(NI64 *o, const NI64 *a, const NI64 *b) { int i; for (i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void GfSub(NI64 *o, const NI64 *a, const NI64 *b) { int i; for (i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void GfMul(NI64 *o, const NI64 *a, const NI64 *b)
{
    NI64 t[31];
    int i, j;
    memset(t, 0, sizeof t);
    for (i = 0; i < 16; i++)
        for (j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (i = 0; i < 16; i++) o[i] = t[i];
    GfCarry(o);
    GfCarry(o);
}

static void X25519(BYTE q[32], const BYTE n[32], const BYTE pt[32])
{
    BYTE z[32];
    Gf x, a, b, c, d, e, f, k;
    int i, j, r;
    memcpy(z, n, 32);
    z[31] = (BYTE)((n[31] & 127) | 64), z[0] &= 248;
    memset(k, 0, sizeof k);
    k[0] = 0xDB41, k[1] = 1;
    for (i = 0; i < 16; i++) {
        x[i] = pt[2 * i] + ((NI64)pt[2 * i + 1] << 8);
        b[i] = 0, a[i] = c[i] = d[i] = 0;
    }
    x[15] &= 0x7fff;
    for (i = 0; i < 16; i++) b[i] = x[i];
    a[0] = d[0] = 1;
    for (i = 254; i >= 0; i--) {
        r = (z[i >> 3] >> (i & 7)) & 1;
        GfSel(a, b, r), GfSel(c, d, r);
        GfAdd(e, a, c), GfSub(a, a, c), GfAdd(c, b, d), GfSub(b, b, d);
        GfMul(d, e, e), GfMul(f, a, a), GfMul(a, c, a), GfMul(c, b, e);
        GfAdd(e, a, c), GfSub(a, a, c), GfMul(b, a, a), GfSub(c, d, f);
        GfMul(a, c, k), GfAdd(a, a, d), GfMul(c, c, a), GfMul(a, d, f), GfMul(d, b, x), GfMul(b, e, e);
        GfSel(a, b, r), GfSel(c, d, r);
    }
    memcpy(d, c, sizeof d);  /* a / c: c ^ (p - 2) */
    for (i = 253; i >= 0; i--) {
        GfMul(d, d, d);
        if (i != 2 && i != 4) GfMul(d, d, c);
    }
    GfMul(a, a, d);
    GfCarry(a), GfCarry(a), GfCarry(a);
    for (j = 0; j < 2; j++) {
        b[0] = a[0] - 0xffed;
        for (i = 1; i < 15; i++) b[i] = a[i] - 0xffff - ((b[i - 1] >> 16) & 1), b[i - 1] &= 0xffff;
        b[15] = a[15] - 0x7fff - ((b[14] >> 16) & 1);
        r = (int)((b[15] >> 16) & 1);
        b[14] &= 0xffff;
        GfSel(a, b, 1 - r);
    }
    for (i = 0; i < 16; i++) q[2 * i] = (BYTE)a[i], q[2 * i + 1] = (BYTE)(a[i] >> 8);
}

/* ---- TLS 1.2 client */
#define TLS_REC (16384 + 512)
typedef struct Tls {
    BOOL on[2];                  /* sending / receiving encrypted */
    BYTE key[2][32], iv[2][12];
    DWORD seq[2];
    Hash hs;                     /* the handshake so far */
    BYTE rec[TLS_REC + 8];       /* the last record's text */
    DWORD recN, recAt, recType;
    BYTE msg[24576];             /* handshake bytes not yet used (the certificates are the big ones) */
    DWORD msgN, msgAt;
    BYTE out[1500];
} Tls;

static void TlsNonce(Tls *t, int d, BYTE nonce[12], BYTE aad[13], DWORD type, DWORD n)
{
    DWORD i;
    BYTE s[8];
    memset(s, 0, 4);
    NPutB(s + 4, t->seq[d]++);
    memcpy(nonce, t->iv[d], 12);
    for (i = 0; i < 8; i++) nonce[4 + i] ^= s[i];
    memcpy(aad, s, 8);
    aad[8] = (BYTE)type, aad[9] = 3, aad[10] = 3, aad[11] = (BYTE)(n >> 8), aad[12] = (BYTE)n;
}

static BOOL TlsSend(Tls *t, DWORD type, const BYTE *p, DWORD n)
{
    BYTE *o = t->out, nonce[12], aad[13];
    DWORD w = n;
    if (n + 21 > sizeof t->out) return FALSE;
    memmove(o + 5, p, n);
    if (t->on[0]) {
        TlsNonce(t, 0, nonce, aad, type, n);
        ChaXor(t->key[0], nonce, o + 5, n);
        AeadTag(t->key[0], nonce, aad, o + 5, n, o + 5 + n);
        w += 16;
    }
    o[0] = (BYTE)type, o[1] = 3, o[2] = 3, o[3] = (BYTE)(w >> 8), o[4] = (BYTE)w;
    if (NetSend(o, (int)w + 5) != (int)w + 5) {
        s_netErr = "the connection was lost";
        return FALSE;
    }
    return TRUE;
}

static BOOL NetRecvAll(BYTE *p, DWORD n)
{
    while (n) {
        int k = s_netStop ? 0 : NetRecv(p, (int)n);
        if (k <= 0) return FALSE;
        p += k, n -= (DWORD)k;
    }
    return TRUE;
}

/* the next record; FALSE at the end of the connection or on an error (s_netErr) */
static BOOL TlsRecord(Tls *t)
{
    BYTE h[5], nonce[12], aad[13], tag[16];
    DWORD n, i, bad = 0;
    if (!NetRecvAll(h, 5)) {
        s_netErr = "the connection was lost";
        return FALSE;
    }
    n = (DWORD)h[3] << 8 | h[4];
    t->recType = h[0], t->recAt = 0;
    if (h[1] != 3 || n > TLS_REC || !NetRecvAll(t->rec, n)) {
        s_netErr = "the connection was lost";
        return FALSE;
    }
    if (t->on[1]) {
        if (n < 16) bad = 1;
        else {
            n -= 16;
            TlsNonce(t, 1, nonce, aad, h[0], n);
            AeadTag(t->key[1], nonce, aad, t->rec, n, tag);
            for (i = 0; i < 16; i++) bad |= tag[i] ^ t->rec[n + i];
            if (!bad) ChaXor(t->key[1], nonce, t->rec, n);
        }
    }
    if (bad) {
        s_netErr = "the server sent damaged data";
        return FALSE;
    }
    t->recN = n;
    if (h[0] == 21) {  /* alert; close notify (0) is a clean end */
        s_netErr = n == 2 && t->rec[1] == 0 ? "" : "the server refused the connection";
        return FALSE;
    }
    return TRUE;
}

/* the next handshake message: its type, body and size; hashed */
static BYTE *TlsMessage(Tls *t, DWORD want, DWORD *size)
{
    for (;;) {
        BYTE *m = t->msg + t->msgAt;
        DWORD have = t->msgN - t->msgAt, n;
        if (have >= 4) {
            n = ((DWORD)m[1] << 16 | (DWORD)m[2] << 8 | m[3]) + 4;
            if (have >= n) {
                if (m[0] != want) break;
                if (want != 20) HashAdd(&t->hs, m, n);
                t->msgAt += n;
                *size = n - 4;
                return m + 4;
            }
        }
        memmove(t->msg, m, have);
        t->msgAt = 0, t->msgN = have;
        if (!TlsRecord(t)) return NULL;
        if (t->recType != 22 || have + t->recN > sizeof t->msg) break;
        memcpy(t->msg + have, t->rec, t->recN);
        t->msgN += t->recN, t->recN = 0;
    }
    s_netErr = "the server sent something unexpected";
    return NULL;
}

static BOOL TlsOpen(Tls *t, const char *host)
{
    BYTE rnd[64], priv[32], pub[32], pre[32], master[48], keys[88], tmp[64], h[32], *m, *p;
    static const BYTE nine[32] = {9};
    static const BYTE ext[] = {0, 10, 0, 4, 0, 2, 0, 29,  0, 11, 0, 2, 1, 0,
                               0, 13, 0, 14, 0, 12, 4, 3, 5, 3, 4, 1, 5, 1, 8, 4, 8, 5};
    DWORD n, hn = (DWORD)strlen(host);
    Hash mid;
    memset(t, 0, sizeof *t);
    HashInit(&t->hs, FALSE);
    NetSeed(priv);
    HashInit(&mid, FALSE), HashAdd(&mid, priv, 32), HashAdd(&mid, "client random", 13), HashEnd(&mid, rnd);
    /* ClientHello */
    p = t->msg;
    *p++ = 1, *p++ = 0, p += 2, *p++ = 3, *p++ = 3;
    memcpy(p, rnd, 32), p += 32;
    *p++ = 0;                                                   /* no session */
    *p++ = 0, *p++ = 6, *p++ = 0xCC, *p++ = 0xA9, *p++ = 0xCC, *p++ = 0xA8, *p++ = 0, *p++ = 0xFF;
    *p++ = 1, *p++ = 0;                                         /* no compression */
    n = 9 + hn + (DWORD)sizeof ext;
    *p++ = (BYTE)(n >> 8), *p++ = (BYTE)n;
    *p++ = 0, *p++ = 0, *p++ = 0, *p++ = (BYTE)(hn + 5), *p++ = 0, *p++ = (BYTE)(hn + 3), *p++ = 0, *p++ = 0, *p++ = (BYTE)hn;
    memcpy(p, host, hn), p += hn;
    memcpy(p, ext, sizeof ext), p += sizeof ext;
    n = (DWORD)(p - t->msg);
    t->msg[2] = (BYTE)((n - 4) >> 8), t->msg[3] = (BYTE)(n - 4);
    HashAdd(&t->hs, t->msg, n);
    if (!TlsSend(t, 22, t->msg, n)) return FALSE;
    /* ServerHello, Certificate (not checked), ServerKeyExchange, ServerHelloDone */
    if ((m = TlsMessage(t, 2, &n)) == NULL) return FALSE;
    if (n < 38 || m[0] != 3 || m[1] != 3 || n < 37u + m[34] || m[35 + m[34]] != 0xCC ||
        (m[36 + m[34]] != 0xA8 && m[36 + m[34]] != 0xA9)) {
        s_netErr = "this server's security is not supported";
        return FALSE;
    }
    memcpy(rnd + 32, m + 2, 32);
    if (!TlsMessage(t, 11, &n)) return FALSE;
    if ((m = TlsMessage(t, 12, &n)) == NULL) return FALSE;
    if (n < 36 || m[0] != 3 || m[1] != 0 || m[2] != 29 || m[3] != 32) {
        s_netErr = "this server's security is not supported";
        return FALSE;
    }
    X25519(pre, priv, m + 4);
    X25519(pub, priv, nine);
    if (!TlsMessage(t, 14, &n)) return FALSE;
    /* the keys */
    Prf(pre, 32, "master secret", rnd, 64, master, 48);
    memcpy(tmp, rnd + 32, 32), memcpy(tmp + 32, rnd, 32);
    Prf(master, 48, "key expansion", tmp, 64, keys, 88);
    memcpy(t->key[0], keys, 32), memcpy(t->key[1], keys + 32, 32);
    memcpy(t->iv[0], keys + 64, 12), memcpy(t->iv[1], keys + 76, 12);
    /* ClientKeyExchange, ChangeCipherSpec, Finished */
    tmp[0] = 16, tmp[1] = tmp[2] = 0, tmp[3] = 33, tmp[4] = 32;
    memcpy(tmp + 5, pub, 32);
    HashAdd(&t->hs, tmp, 37);
    if (!TlsSend(t, 22, tmp, 37)) return FALSE;
    tmp[0] = 1;
    if (!TlsSend(t, 20, tmp, 1)) return FALSE;
    t->on[0] = TRUE;
    mid = t->hs, HashEnd(&mid, h);
    tmp[0] = 20, tmp[1] = tmp[2] = 0, tmp[3] = 12;
    Prf(master, 48, "client finished", h, 32, tmp + 4, 12);
    HashAdd(&t->hs, tmp, 16);
    if (!TlsSend(t, 22, tmp, 16)) return FALSE;
    /* the server's ChangeCipherSpec and Finished */
    if (!TlsRecord(t)) return FALSE;
    if (t->recType != 20 || t->msgAt != t->msgN) {
        s_netErr = "the server sent something unexpected";
        return FALSE;
    }
    t->on[1] = TRUE, t->recN = 0;
    if ((m = TlsMessage(t, 20, &n)) == NULL) return FALSE;
    mid = t->hs, HashEnd(&mid, h);
    Prf(master, 48, "server finished", h, 32, tmp, 12);
    if (n != 12 || memcmp(tmp, m, 12)) {
        s_netErr = "could not make a secure connection";
        return FALSE;
    }
    t->recN = t->recAt = 0;
    return TRUE;
}

/* up to n bytes; 0 at the end */
static DWORD TlsRead(Tls *t, BYTE *p, DWORD n)
{
    DWORD k;
    while (t->recAt >= t->recN) {
        t->recN = t->recAt = 0;
        if (!TlsRecord(t)) return 0;
        if (t->recType != 23) t->recN = 0;
    }
    k = t->recN - t->recAt;
    if (k > n) k = n;
    memcpy(p, t->rec + t->recAt, k);
    t->recAt += k;
    return k;
}

/* ---- HTTP: GET url, the body to sink; addresses of gamebanana.com only, or GitHub's files for the updater */
static BOOL s_netHub;     /* the address asked for is on GitHub */
#define NET_HUB "raw.githubusercontent.com"
#define NET_POST ".workers.dev"          /* where the gallery sends a picture */
static const BYTE *s_netBody;            /* not NULL: this is sent (POST) instead of asking for a page */
static DWORD s_netBodyN;
typedef BOOL (*HttpSink)(void *ctx, const BYTE *p, DWORD n, DWORD total);

static BOOL HttpHost(const char *url, char *host, DWORD size, const char **path)
{
    const char *p = url + 8, *e = p + strcspn(p, "/?#");
    DWORD n = (DWORD)(e - p);
    static const char site[] = "gamebanana.com";
    if (_strnicmp(url, "https://", 8) || n >= size || *e != '/') return FALSE;
    memcpy(host, p, n);
    host[n] = 0;
    *path = e;
    if (strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != n) return FALSE;
    if (s_netBody) return n > sizeof NET_POST && !_stricmp(host + n - (sizeof NET_POST - 1), NET_POST);
    if (s_netHub) return !_stricmp(host, NET_HUB);
    return n >= 14 && !_stricmp(host + n - 14, site) && (n == 14 || host[n - 15] == '.');
}

/* a header's value (lines end with \r\n), NULL when missing */
static char *HttpHeader(char *head, const char *name)
{
    char *p = head;
    DWORD n = (DWORD)strlen(name);
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (!_strnicmp(p, name, n) && p[n] == ':') {
            p += n + 1;
            while (*p == ' ') p++;
            return p;
        }
    }
    return NULL;
}

/* one line of a chunked body's size lines */
static BOOL TlsLine(Tls *t, char *line, DWORD size)
{
    DWORD n = 0;
    BYTE c;
    for (;;) {
        if (!TlsRead(t, &c, 1)) return FALSE;
        if (c == '\n') break;
        if (c != '\r' && n + 1 < size) line[n++] = (char)c;
    }
    line[n] = 0;
    return TRUE;
}

/* asks for path and reads the answer's head (up to 4095 bytes, with a 0) */
static BOOL TlsAsk(Tls *t, BYTE *buf, char *head, const char *host, const char *path)
{
    DWORD n, k;
    char size[40];
    size[0] = 0;
    if (s_netBody) _snprintf(size, sizeof size, "Content-Length: %u\r\n", s_netBodyN);
    n = _snprintf((char *)buf, 1400, "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0\r\nAccept: */*\r\n%s"
                  "Accept-Encoding: identity\r\nConnection: close\r\n\r\n", s_netBody ? "POST" : "GET", path, host, size);
    if (n >= 1400 || !TlsSend(t, 23, buf, n)) return FALSE;
    for (n = 0; s_netBody && n < s_netBodyN; n += k) {
        k = s_netBodyN - n < sizeof t->out - 24 ? s_netBodyN - n : sizeof t->out - 24;
        if (s_netStop || !TlsSend(t, 23, s_netBody + n, k)) return FALSE;
    }
    for (n = 0; n < 4095; n++) {
        if (!TlsRead(t, (BYTE *)head + n, 1)) break;
        if (head[n] == '\n' && n >= 3 && head[n - 2] == '\n') break;
    }
    if (n < 4095 && head[n] == '\n' && n >= 3) {
        head[n + 1] = 0;
        return TRUE;
    }
    if (!s_netErr[0]) s_netErr = "the connection was lost";
    return FALSE;
}

/* NET_WEB: the includer has a way of its own to ask for an https page (Xenia Edge):
 *   int WebOpen(const char *host, const char *path, char *head, DWORD size);  1 answered, 0 failed, -1 there is none
 *   DWORD WebRead(BYTE *p, DWORD n);   0 at the end (s_netErr when it broke), never chunked
 *   void WebClose(void); */
#ifdef NET_WEB
#define NET_PART 0x10000     /* each read waits a little */
#else
#define NET_PART 4096
#define WebOpen(host, path, head, size) (-1)
#define WebRead(p, n) 0
#define WebClose() ((void)0)
#endif

static BOOL HttpGet(const char *url0, HttpSink sink, void *ctx)
{
    char *url, host[64], *head, *v;
    const char *path;
    Tls *t = (Tls *)CoreAlloc(sizeof(Tls));
    BYTE *buf = (BYTE *)CoreAlloc(NET_PART + 4096 + 1024);
    DWORD hop, n, code, left, total;
    BOOL ok = FALSE, chunked, again;
    int web;
    s_netErr = "";
    if (!t || !buf) {
        s_netErr = "the console is out of memory";
        CoreFree(t), CoreFree(buf);
        return FALSE;
    }
    head = (char *)buf + NET_PART, url = head + 4096;
    _snprintf(url, 1023, "%s", url0);
    url[1023] = 0;
    s_netHub = s_netBody || !strncmp(url, "https://" NET_HUB "/", sizeof "https://" NET_HUB);
    for (hop = 0, again = TRUE; again && hop < 5; hop++) {
        again = FALSE;
        if (!HttpHost(url, host, sizeof host, &path)) {
            s_netErr = s_netHub ? "the link does not go to GitHub" : "the link does not go to GameBanana";
            break;
        }
        web = WebOpen(host, path, head, 4096);
        if (!web || (web < 0 && !NetConnect(host))) break;
        if (web > 0 || (TlsOpen(t, host) && TlsAsk(t, buf, head, host, path))) {
            code = !_strnicmp(head, "HTTP/1.", 7) ? (DWORD)atoi(head + 9) : 0;
            v = HttpHeader(head, "Location");
            if (code >= 301 && code <= 308 && v) {
                v[strcspn(v, "\r\n")] = 0;
                if (v[0] == '/') _snprintf(url, 1023, "https://%s%s", host, v);
                else _snprintf(url, 1023, "%s", v);
                again = TRUE;
            } else if (code != 200) {
                s_netErr = code == 403 ? "the site refused the download (403)" : code == 404 ? "the file is no longer on the site (404)" :
                           code == 429 ? "the site is busy. Try again later (429)" : "the site has a problem. Try again later";
            } else {
                v = HttpHeader(head, "Transfer-Encoding");
                chunked = web < 0 && v && !_strnicmp(v, "chunked", 7);
                v = HttpHeader(head, "Content-Length");
                total = v ? (DWORD)atoi(v) : 0;
                left = chunked ? 0 : v ? total : 0xFFFFFFFFu;
                ok = TRUE;
                for (;;) {
                    if (chunked && !left) {
                        char line[32];
                        if (!TlsLine(t, line, sizeof line)) ok = FALSE;
                        else left = strtoul(line, NULL, 16);
                        if (!ok || !left) break;
                    }
                    if (!left) break;
                    n = left < NET_PART ? left : NET_PART;
                    n = web > 0 ? WebRead(buf, n) : TlsRead(t, buf, n);
                    if (!n) {
                        ok = left == 0xFFFFFFFFu && !s_netErr[0];
                        break;
                    }
                    if (left != 0xFFFFFFFFu) left -= n;
                    if (s_netStop || !sink(ctx, buf, n, total)) {
                        ok = FALSE;
                        if (!s_netErr[0]) s_netErr = "stopped";
                        break;
                    }
                    if (chunked && !left) {
                        char line[8];
                        if (!TlsLine(t, line, sizeof line)) { ok = FALSE; break; }
                    }
                }
                if (!ok && !s_netErr[0]) s_netErr = "the connection was lost";
            }
        }
        if (web > 0) WebClose();
        else NetClose();
    }
    if (!ok && !s_netErr[0]) s_netErr = "the link does not work";
    if (s_netStop) s_netErr = "stopped";
    CoreFree(t);
    CoreFree(buf);
    return ok;
}
