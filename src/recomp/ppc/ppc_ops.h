/* PowerPC instruction semantics shared by the interpreter (ppc_interp.c) and the
 * recompiled functions (ppc_recomp_*.c, tools/ppc_recomp.py): op_xxx(c, w) runs instruction
 * word w. A C port of tools/ppc_emu.py + tools/ppc_vmx.py. Branches are handled by the
 * callers (the interpreter's run loop, the generated control flow). */
#pragma once
#include "ppc/ppc.h"

#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef void (*Op)(PpcCpu *c, u32 w);

/* the recompiled code inlines every handler (its word is a constant: the decoding folds
 * away); the interpreter takes their addresses */
#define PPC_INLINE  /* __forceinline under PPC_RECOMP makes the recompiled file very slow to build */

extern u8 *g_ppc_base;
#define g_base g_ppc_base

static inline u8 rd8(u32 a) { return g_base[a]; }
static inline u16 rd16(u32 a) { const u8 *p = g_base + a; return (u16)(p[0] << 8 | p[1]); }
static inline u32 rd32(u32 a) { u32 v; memcpy(&v, g_base + a, 4); return _byteswap_ulong(v); }
static inline u64 rd64(u32 a) { u64 v; memcpy(&v, g_base + a, 8); return _byteswap_uint64(v); }
static inline void wr8(u32 a, u64 v) { if (a >= 0x10000) g_base[a] = (u8)v; }
static inline void wr16(u32 a, u64 v) { if (a >= 0x10000) { g_base[a] = (u8)(v >> 8); g_base[a + 1] = (u8)v; } }
static inline void wr32(u32 a, u64 v) { if (a >= 0x10000) { u32 x = _byteswap_ulong((u32)v); memcpy(g_base + a, &x, 4); } }
static inline void wr64(u32 a, u64 v) { if (a >= 0x10000) { u64 x = _byteswap_uint64(v); memcpy(g_base + a, &x, 8); } }
static inline float rdf32(u32 a) { u32 v = rd32(a); float f; memcpy(&f, &v, 4); return f; }
static inline double rdf64(u32 a) { u64 v = rd64(a); double d; memcpy(&d, &v, 8); return d; }
static inline void wrf32(u32 a, double x) { float f = (float)x; u32 v; memcpy(&v, &f, 4); wr32(a, v); }
static inline void wrf64(u32 a, double x) { u64 v; memcpy(&v, &x, 8); wr64(a, v); }
static void rdn(u32 a, u8 *dst, u32 n) { memcpy(dst, g_base + a, n); }
static void wrn(u32 a, const u8 *src, u32 n) { if (a >= 0x10000) memcpy(g_base + a, src, n); }


/* -------------------------------------------------------------- helpers --- */

static inline s32 s32v(u64 v) { return (s32)(u32)v; }
static inline s64 s64v(u64 v) { return (s64)v; }
static inline s64 sx16(u32 v) { return (s16)(u16)v; }
static inline u32 rotl32(u64 v, u32 n) { u32 x = (u32)v; n &= 31; return n ? (x << n) | (x >> (32 - n)) : x; }
static inline u64 rotl64(u64 v, u32 n) { n &= 63; return n ? (v << n) | (v >> (64 - n)) : v; }

static PPC_INLINE u32 mask32(u32 mb, u32 me)
{
    u64 a = (1ull << (32 - mb)) - 1, b = (1ull << (31 - me)) - 1;
    return (u32)(mb <= me ? (a & ~b) : (a | ~b));
}

static PPC_INLINE u64 mask64(u32 mb, u32 me)
{
    u64 a = mb ? (((u64)1 << (64 - mb)) - 1) : ~0ull, b = me == 63 ? 0 : (((u64)1 << (63 - me)) - 1);
    return mb <= me ? (a & ~b) : (a | ~b);
}

static inline double rf(double x) { return (double)(float)x; }

static PPC_INLINE void set_cr_field(PpcCpu *c, u32 n, int lt, int gt, int eq)
{
    u32 bits = (lt ? 8 : 0) | (gt ? 4 : 0) | (eq ? 2 : 0), sh = 28 - 4 * n;
    c->cr = (c->cr & ~(0xFu << sh)) | (bits << sh);
}

static inline void rec(PpcCpu *c, u64 v)
{
    s32 x = s32v(v);
    set_cr_field(c, 0, x < 0, x > 0, x == 0);
}

static inline u32 crbit(PpcCpu *c, u32 i) { return (c->cr >> (31 - i)) & 1; }
static inline void set_crbit(PpcCpu *c, u32 i, u32 b) { if (b) c->cr |= 1u << (31 - i); else c->cr &= ~(1u << (31 - i)); }

static inline u32 ea(PpcCpu *c, u32 ra, s64 d) { return (u32)((ra ? c->r[ra] : 0) + (u64)d); }
static inline u32 eax(PpcCpu *c, u32 ra, u32 rb) { return (u32)((ra ? c->r[ra] : 0) + c->r[rb]); }

#define RD ((w >> 21) & 31)
#define RA ((w >> 16) & 31)
#define RB ((w >> 11) & 31)
#define RC (w & 1)
#define IMM (w & 0xFFFF)
#define SIMM (sx16(w & 0xFFFF))

/* ------------------------------------------------------- vector helpers --- */

typedef PpcV128 V;

static inline u32 vu(const V *v, int i) { return v->u[i]; }
static inline void vsetu(V *v, int i, u32 x) { v->u[i] = x; }
/* byte views (big-endian order, as in memory) for the byte-level operations */
static inline void vbytes(const V *v, u8 *b) { for (int i = 0; i < 4; i++) { u32 x = _byteswap_ulong(v->u[i]); memcpy(b + 4 * i, &x, 4); } }
static inline void vfrom(V *v, const u8 *b) { for (int i = 0; i < 4; i++) { u32 x; memcpy(&x, b + 4 * i, 4); v->u[i] = _byteswap_ulong(x); } }
static inline double vf(const V *v, int i) { float f; memcpy(&f, &v->u[i], 4); return f; }
static inline void vsetf(V *v, int i, double x)
{
    float f = (float)x;
    memcpy(&v->u[i], &f, 4);
}

/* The common operations in SSE, with the same results as the double-precision forms of
 * the Python model: float(double(x) op double(y)) is float(x op y) for + - * (a double
 * holds the exact product, and rounding twice through 53 bits is harmless for one
 * operation), and the multiply-adds keep their double sum (cvtps_pd / cvtpd_ps). */
#define VFI static __forceinline
#define V2(name, body) VFI V name(V a, V b) { V r; r.m = body; return r; }
V2(v_add, _mm_add_ps(a.m, b.m))
V2(v_sub, _mm_sub_ps(a.m, b.m))
V2(v_mul, _mm_mul_ps(a.m, b.m))
V2(v_max, _mm_max_ps(b.m, a.m))   /* y > x ? y : x, as Python max(x, y) */
V2(v_min, _mm_min_ps(b.m, a.m))   /* y < x ? y : x, as Python min(x, y) */
V2(v_and, _mm_and_ps(a.m, b.m))
V2(v_or, _mm_or_ps(a.m, b.m))
V2(v_xor, _mm_xor_ps(a.m, b.m))
V2(v_andc, _mm_andnot_ps(b.m, a.m))
V2(v_nor, _mm_xor_ps(_mm_or_ps(a.m, b.m), _mm_castsi128_ps(_mm_set1_epi32(-1))))
V2(v_adduwm, _mm_castsi128_ps(_mm_add_epi32(_mm_castps_si128(a.m), _mm_castps_si128(b.m))))
V2(v_subuwm, _mm_castsi128_ps(_mm_sub_epi32(_mm_castps_si128(a.m), _mm_castps_si128(b.m))))

/* a * b + d (sub: -(a * b - d)) in double, rounded once to float */
VFI V v_madd(V a, V b, V d)
{
    __m128d lo = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(a.m), _mm_cvtps_pd(b.m)), _mm_cvtps_pd(d.m));
    __m128d hi = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(a.m, a.m)), _mm_cvtps_pd(_mm_movehl_ps(b.m, b.m))),
                            _mm_cvtps_pd(_mm_movehl_ps(d.m, d.m)));
    V r;
    r.m = _mm_movelh_ps(_mm_cvtpd_ps(lo), _mm_cvtpd_ps(hi));
    return r;
}
VFI V v_nmsub(V a, V b, V d)
{
    const __m128d neg = _mm_set1_pd(-0.0);
    __m128d lo = _mm_sub_pd(_mm_mul_pd(_mm_cvtps_pd(a.m), _mm_cvtps_pd(b.m)), _mm_cvtps_pd(d.m));
    __m128d hi = _mm_sub_pd(_mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(a.m, a.m)), _mm_cvtps_pd(_mm_movehl_ps(b.m, b.m))),
                            _mm_cvtps_pd(_mm_movehl_ps(d.m, d.m)));
    V r;
    r.m = _mm_movelh_ps(_mm_cvtpd_ps(_mm_xor_pd(lo, neg)), _mm_cvtpd_ps(_mm_xor_pd(hi, neg)));
    return r;
}

VFI V v_sel(V a, V b, V m) { V r; r.m = _mm_or_ps(_mm_andnot_ps(m.m, a.m), _mm_and_ps(b.m, m.m)); return r; }
static PPC_INLINE V v_perm(V a, V b, V c) { u8 src[32], cb[16], rb[16]; vbytes(&a, src); vbytes(&b, src + 16); vbytes(&c, cb); for (int i = 0; i < 16; i++) rb[i] = src[cb[i] & 31]; V r; vfrom(&r, rb); return r; }
static PPC_INLINE V v_sldoi(V a, V b, u32 sh) { u8 src[32]; vbytes(&a, src); vbytes(&b, src + 16); V r; vfrom(&r, src + sh); return r; }
/* dot products: the double sum ((x0 y0 + x1 y1) + x2 y2) + x3 y3, splatted */
VFI V v_msum(V a, V b, int n)
{
    __m128d p01 = _mm_mul_pd(_mm_cvtps_pd(a.m), _mm_cvtps_pd(b.m));
    __m128d p23 = _mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(a.m, a.m)), _mm_cvtps_pd(_mm_movehl_ps(b.m, b.m)));
    __m128d s = _mm_add_sd(p01, _mm_unpackhi_pd(p01, p01));
    s = _mm_add_sd(s, p23);
    if (n == 4) s = _mm_add_sd(s, _mm_unpackhi_pd(p23, p23));
    V r;
    r.m = _mm_shuffle_ps(_mm_cvtsd_ss(_mm_setzero_ps(), s), _mm_cvtsd_ss(_mm_setzero_ps(), s), 0);
    return r;
}
VFI V v_msum3(V a, V b) { return v_msum(a, b, 3); }
VFI V v_msum4(V a, V b) { return v_msum(a, b, 4); }

static PPC_INLINE V v_rsqrte(V b) { V r; for (int i = 0; i < 4; i++) { double x = vf(&b, i); vsetf(&r, i, x > 0 ? 1.0 / sqrt(x) : x == 0 ? INFINITY : NAN); } return r; }
static PPC_INLINE V v_re(V b) { V r; for (int i = 0; i < 4; i++) { double x = vf(&b, i); vsetf(&r, i, x != 0 ? 1.0 / x : copysign(INFINITY, x)); } return r; }
static PPC_INLINE V v_expte(V b) { V r; for (int i = 0; i < 4; i++) { double x = vf(&b, i); vsetf(&r, i, x < 128 ? pow(2.0, x) : INFINITY); } return r; }
static PPC_INLINE V v_logef(V b) { V r; for (int i = 0; i < 4; i++) { double x = vf(&b, i); vsetf(&r, i, x > 0 ? log2(x) : -INFINITY); } return r; }

V2(v_cmpeq, _mm_cmpeq_ps(a.m, b.m))
V2(v_cmpge, _mm_cmpge_ps(a.m, b.m))
V2(v_cmpgt, _mm_cmpgt_ps(a.m, b.m))
static PPC_INLINE V v_cmpb(V a, V b) { V r; for (int i = 0; i < 4; i++) { double x = vf(&a, i), y = vf(&b, i); u32 v = 0; if (!(x <= y)) v |= 0x80000000u; if (!(x >= -y)) v |= 0x40000000u; vsetu(&r, i, v); } return r; }
static PPC_INLINE V v_cmpequw(V a, V b) { V r; for (int i = 0; i < 4; i++) vsetu(&r, i, vu(&a, i) == vu(&b, i) ? 0xFFFFFFFFu : 0); return r; }
V2(v_mrgh, _mm_unpacklo_ps(a.m, b.m))
V2(v_mrgl, _mm_unpackhi_ps(a.m, b.m))
VFI V v_splt(V b, u32 i)
{
    V r;
    switch (i & 3) {
    case 0: r.m = _mm_shuffle_ps(b.m, b.m, 0x00); break;
    case 1: r.m = _mm_shuffle_ps(b.m, b.m, 0x55); break;
    case 2: r.m = _mm_shuffle_ps(b.m, b.m, 0xAA); break;
    default: r.m = _mm_shuffle_ps(b.m, b.m, 0xFF); break;
    }
    return r;
}
VFI V v_splti(s32 simm) { V r; r.m = _mm_castsi128_ps(_mm_set1_epi32(simm)); return r; }
static PPC_INLINE V v_cfsx(V b, u32 sh) { V r; for (int i = 0; i < 4; i++) vsetf(&r, i, (double)(s32)vu(&b, i) / (double)(1u << sh)); return r; }
static PPC_INLINE V v_cfux(V b, u32 sh) { V r; for (int i = 0; i < 4; i++) vsetf(&r, i, (double)vu(&b, i) / (double)(1u << sh)); return r; }

static PPC_INLINE V v_ctsxs(V b, u32 sh)
{
    V r;
    for (int i = 0; i < 4; i++) {
        double x = vf(&b, i);
        s64 v;
        if (x != x) v = 0;
        else if (!isfinite(x)) v = x > 0 ? 0x7FFFFFFF : -0x80000000ll;
        else {
            double t = trunc(x * (double)(1u << sh));
            v = t > 2147483647.0 ? 0x7FFFFFFF : t < -2147483648.0 ? -0x80000000ll : (s64)t;
        }
        vsetu(&r, i, (u32)v);
    }
    return r;
}

static PPC_INLINE V v_ctuxs(V b, u32 sh)
{
    V r;
    for (int i = 0; i < 4; i++) {
        double x = vf(&b, i);
        u64 v;
        if (x != x || x <= 0) v = 0;
        else if (!isfinite(x)) v = 0xFFFFFFFFu;
        else {
            double t = trunc(x * (double)(1u << sh));
            v = t > 4294967295.0 ? 0xFFFFFFFFu : (u64)t;
        }
        vsetu(&r, i, (u32)v);
    }
    return r;
}

static PPC_INLINE V v_rfi(V b, char mode)
{
    V r;
    for (int i = 0; i < 4; i++) {
        double x = vf(&b, i);
        if (isfinite(x)) x = mode == 'z' ? trunc(x) : mode == 'm' ? floor(x) : mode == 'p' ? ceil(x) : nearbyint(x);
        vsetf(&r, i, x);
    }
    return r;
}

static PPC_INLINE V v_shift(V a, V b, int kind)
{
    V r;
    for (int i = 0; i < 4; i++) {
        u32 v = vu(&a, i), n = vu(&b, i) & 31, o;
        if (kind == 0) o = v << n;
        else if (kind == 1) o = v >> n;
        else if (kind == 2) o = (u32)((s32)v >> n);
        else o = n ? (v << n) | (v >> (32 - n)) : v;
        vsetu(&r, i, o);
    }
    return r;
}

VFI V v_permwi(V b, u32 perm) { V r; for (int i = 0; i < 4; i++) r.u[i] = b.u[(perm >> (6 - 2 * i)) & 3]; return r; }

static PPC_INLINE V v_rlimi(V d, V b, u32 mask, u32 rot)
{
    u32 x[4];
    for (int i = 0; i < 4; i++) x[i] = vu(&b, (i + rot) & 3);
    for (int i = 0; i < 4; i++)
        if (mask & (8 >> i)) vsetu(&d, i, x[i]);
    return d;
}

static PPC_INLINE double half(u32 h)
{
    double s = h & 0x8000 ? -1.0 : 1.0;
    u32 e = (h >> 10) & 31, m = h & 0x3FF;
    if (e == 0) return s * m * ldexp(1.0, -24);
    if (e == 31) return s * 65504.0;
    return s * (1 + m / 1024.0) * ldexp(1.0, (int)e - 15);
}

static PPC_INLINE V v_upkd3d(V b, u32 typ)
{
    V r;
    u32 x2 = vu(&b, 2), x3 = vu(&b, 3);
    if (typ == 0) {
        u32 ch[4] = {(x3 >> 16) & 0xFF, (x3 >> 8) & 0xFF, x3 & 0xFF, x3 >> 24};
        for (int i = 0; i < 4; i++) vsetf(&r, i, 1.0 + ch[i] * ldexp(1.0, -22));
    } else if (typ == 1) {
        vsetf(&r, 0, 3.0 + (s16)(x3 >> 16) * ldexp(1.0, -22));
        vsetf(&r, 1, 3.0 + (s16)(x3 & 0xFFFF) * ldexp(1.0, -22));
        vsetf(&r, 2, 0.0);
        vsetf(&r, 3, 1.0);
    } else if (typ == 3) {
        vsetf(&r, 0, half(x3 >> 16));
        vsetf(&r, 1, half(x3 & 0xFFFF));
        vsetf(&r, 2, 0.0);
        vsetf(&r, 3, 1.0);
    } else if (typ == 5) {
        vsetf(&r, 0, half(x2 >> 16));
        vsetf(&r, 1, half(x2 & 0xFFFF));
        vsetf(&r, 2, half(x3 >> 16));
        vsetf(&r, 3, half(x3 & 0xFFFF));
    } else {
        vsetf(&r, 0, 0);
        vsetf(&r, 1, 0);
        vsetf(&r, 2, 0);
        vsetf(&r, 3, 1);
    }
    return r;
}

static PPC_INLINE V v_lvsl(u32 sh) { u8 b[16]; for (int i = 0; i < 16; i++) b[i] = (u8)((sh + i) & 31); V r; vfrom(&r, b); return r; }
static PPC_INLINE V v_lvsr(u32 sh) { u8 b[16]; for (int i = 0; i < 16; i++) b[i] = (u8)((16 - sh + i) & 31); V r; vfrom(&r, b); return r; }

static PPC_INLINE void set_cr6(PpcCpu *c, V v)
{
    int all = 1, none = 1;
    for (int i = 0; i < 4; i++) {
        u32 x = vu(&v, i);
        if (x != 0xFFFFFFFFu) all = 0;
        if (x != 0) none = 0;
    }
    c->cr = (c->cr & ~(0xFu << 4)) | (((all ? 8u : 0u) | (none ? 2u : 0u)) << 4);
}

/* ------------------------------------------------------------ operations --- */

static PPC_INLINE void op_nop(PpcCpu *c, u32 w) { (void)c, (void)w; }
static u32 g_unknown_count;
static PPC_INLINE void op_unknown(PpcCpu *c, u32 w)
{
    (void)c;
    if (g_unknown_count++ < 16) fprintf(stderr, "[ppc] unknown instruction %08X at %08X\n", w, c->pc - 4);
}

static PPC_INLINE void op_addi(PpcCpu *c, u32 w) { c->r[RD] = (RA ? c->r[RA] : 0) + (u64)SIMM; }
static PPC_INLINE void op_addis(PpcCpu *c, u32 w) { c->r[RD] = (RA ? c->r[RA] : 0) + (u64)(SIMM << 16); }
static PPC_INLINE void op_mulli(PpcCpu *c, u32 w) { c->r[RD] = (u64)(s64v(c->r[RA]) * SIMM); }
static PPC_INLINE void op_subfic(PpcCpu *c, u32 w)
{
    u64 a = c->r[RA];
    c->r[RD] = (u64)SIMM - a;
    c->ca = (u64)SIMM >= a;
}
static PPC_INLINE void op_cmpi(PpcCpu *c, u32 w)
{
    u32 bf = RD >> 2;
    s64 a = (RD & 1) ? s64v(c->r[RA]) : s32v(c->r[RA]), b = SIMM;
    set_cr_field(c, bf, a < b, a > b, a == b);
}
static PPC_INLINE void op_cmpli(PpcCpu *c, u32 w)
{
    u32 bf = RD >> 2;
    u64 a = c->r[RA] & ((RD & 1) ? ~0ull : 0xFFFFFFFFull), b = IMM;
    set_cr_field(c, bf, a < b, a > b, a == b);
}
static PPC_INLINE void op_addic(PpcCpu *c, u32 w)
{
    u64 a = c->r[RA];
    c->ca = (u64)(u32)a + (u32)SIMM > 0xFFFFFFFFull;
    c->r[RD] = a + (u64)SIMM;
    if ((w >> 26) == 13) rec(c, c->r[RD]);
}

static PPC_INLINE void branch_to(PpcCpu *c, u32 target, int lk)
{
    if (lk) c->lr = c->pc;
    c->pc = target;
}

static PPC_INLINE int bc_ok(PpcCpu *c, u32 bo, u32 bi)
{
    int ctr_ok = 1;
    if (!(bo & 4)) {
        c->ctr--;
        ctr_ok = ((c->ctr & 0xFFFFFFFF) != 0) != ((bo & 2) != 0);
    }
    int cond_ok = (bo & 16) ? 1 : (crbit(c, bi) == ((bo >> 3) & 1));
    return ctr_ok && cond_ok;
}

static PPC_INLINE void op_bc(PpcCpu *c, u32 w)
{
    s64 bd = sx16(w & 0xFFFC);
    u32 target = (u32)(((w >> 1) & 1) ? bd : (c->pc - 4) + bd);
    if (bc_ok(c, RD, RA)) branch_to(c, target, w & 1);
    else if (w & 1) c->lr = c->pc;
}

static PPC_INLINE void op_b(PpcCpu *c, u32 w)
{
    s32 li = (s32)(w & 0x03FFFFFC);
    if (li & 0x02000000) li -= 0x04000000;
    u32 target = ((w >> 1) & 1) ? (u32)li : (c->pc - 4) + (u32)li;
    branch_to(c, target, w & 1);
}

static PPC_INLINE void op_bclr(PpcCpu *c, u32 w)
{
    u32 t = c->lr & ~3u;
    if (bc_ok(c, RD, RA)) branch_to(c, t, w & 1);
    else if (w & 1) c->lr = c->pc;
}

static PPC_INLINE void op_bcctr(PpcCpu *c, u32 w)
{
    u32 t = (u32)c->ctr & ~3u;
    if (bc_ok(c, RD, RA)) branch_to(c, t, w & 1);
    else if (w & 1) c->lr = c->pc;
}

static PPC_INLINE void op_mcrf(PpcCpu *c, u32 w)
{
    u32 bf = RD >> 2, bfa = RA >> 2, v = (c->cr >> (28 - 4 * bfa)) & 0xF, sh = 28 - 4 * bf;
    c->cr = (c->cr & ~(0xFu << sh)) | (v << sh);
}

static PPC_INLINE void op_crop(PpcCpu *c, u32 w)
{
    u32 a = crbit(c, RA), b = crbit(c, RB), r;
    switch ((w >> 1) & 0x3FF) {
    case 257: r = a & b; break;
    case 449: r = a | b; break;
    case 193: r = a ^ b; break;
    case 225: r = 1 - (a & b); break;
    case 33: r = 1 - (a | b); break;
    case 289: r = 1 - (a ^ b); break;
    case 129: r = a & (1 - b); break;
    default: r = a | (1 - b); break;
    }
    set_crbit(c, RD, r);
}

static PPC_INLINE void op_rlwimi(PpcCpu *c, u32 w)
{
    u32 m = mask32((w >> 6) & 31, (w >> 1) & 31);
    u64 v = (rotl32(c->r[RD], RB) & m) | (c->r[RA] & ~(u64)m & 0xFFFFFFFFull);
    c->r[RA] = v;
    if (RC) rec(c, v);
}
static PPC_INLINE void op_rlwinm(PpcCpu *c, u32 w)
{
    u32 m = mask32((w >> 6) & 31, (w >> 1) & 31);
    u64 v = rotl32(c->r[RD], RB) & m;
    c->r[RA] = v;
    if (RC) rec(c, v);
}
static PPC_INLINE void op_rlwnm(PpcCpu *c, u32 w)
{
    u32 m = mask32((w >> 6) & 31, (w >> 1) & 31);
    u64 v = rotl32(c->r[RD], (u32)c->r[RB] & 31) & m;
    c->r[RA] = v;
    if (RC) rec(c, v);
}
static PPC_INLINE void op_ori(PpcCpu *c, u32 w) { c->r[RA] = c->r[RD] | IMM; }
static PPC_INLINE void op_oris(PpcCpu *c, u32 w) { c->r[RA] = c->r[RD] | ((u64)IMM << 16); }
static PPC_INLINE void op_xori(PpcCpu *c, u32 w) { c->r[RA] = c->r[RD] ^ IMM; }
static PPC_INLINE void op_xoris(PpcCpu *c, u32 w) { c->r[RA] = c->r[RD] ^ ((u64)IMM << 16); }
static PPC_INLINE void op_andi(PpcCpu *c, u32 w) { c->r[RA] = c->r[RD] & IMM; rec(c, c->r[RA]); }
static PPC_INLINE void op_andis(PpcCpu *c, u32 w) { c->r[RA] = c->r[RD] & ((u64)IMM << 16); rec(c, c->r[RA]); }

static PPC_INLINE void op_rld(PpcCpu *c, u32 w)
{
    u32 rs = RD, ra = RA, rb = RB, sh = rb | (((w >> 1) & 1) << 5), mbe = ((w >> 6) & 31) | (((w >> 5) & 1) << 5);
    u32 xo = (w >> 2) & 7;
    u64 v;
    if (xo == 0) v = rotl64(c->r[rs], sh) & mask64(mbe, 63);
    else if (xo == 1) v = rotl64(c->r[rs], sh) & mask64(0, mbe);
    else if (xo == 2) v = rotl64(c->r[rs], sh) & mask64(mbe, 63 - sh);
    else if (xo == 3) {
        u64 m = mask64(mbe, 63 - sh);
        v = (rotl64(c->r[rs], sh) & m) | (c->r[ra] & ~m);
    } else {
        u32 xo4 = (w >> 1) & 15;
        u64 m = xo4 == 8 ? mask64(mbe, 63) : mask64(0, mbe);
        v = rotl64(c->r[rs], (u32)c->r[rb] & 63) & m;
    }
    c->r[ra] = v;
    if (RC) rec(c, v);
}

static PPC_INLINE void op_lwz(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); c->r[RD] = rd32(a); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_lbz(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); c->r[RD] = rd8(a); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_lhz(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); c->r[RD] = rd16(a); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_lha(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); c->r[RD] = (u64)sx16(rd16(a)); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_stw(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); wr32(a, c->r[RD]); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_stb(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); wr8(a, c->r[RD]); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_sth(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); wr16(a, c->r[RD]); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_lmw(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); for (u32 i = RD; i < 32; i++, a += 4) c->r[i] = rd32(a); }
static PPC_INLINE void op_stmw(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); for (u32 i = RD; i < 32; i++, a += 4) wr32(a, c->r[i]); }
static PPC_INLINE void op_lfs(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); c->f[RD] = rdf32(a); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_lfd(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); c->f[RD] = rdf64(a); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_stfs(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); wrf32(a, c->f[RD]); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_stfd(PpcCpu *c, u32 w) { u32 a = ea(c, RA, SIMM); wrf64(a, c->f[RD]); if ((w >> 26) & 1) c->r[RA] = a; }
static PPC_INLINE void op_ld(PpcCpu *c, u32 w)
{
    u32 a = ea(c, RA, sx16(w & 0xFFFC)), k = w & 3;
    if (k == 2) c->r[RD] = (u64)(s64)(s32)rd32(a);
    else {
        c->r[RD] = rd64(a);
        if (k == 1) c->r[RA] = a;
    }
}
static PPC_INLINE void op_std(PpcCpu *c, u32 w)
{
    u32 a = ea(c, RA, sx16(w & 0xFFFC));
    wr64(a, c->r[RD]);
    if ((w & 3) == 1) c->r[RA] = a;
}

/* --- opcode 31 --- */
static PPC_INLINE void op_x31(PpcCpu *c, u32 w);

/* --- floating point --- */
static PPC_INLINE void op_fp(PpcCpu *c, u32 w)
{
    u32 rd = RD, ra = RA, rb = RB, rcc = (w >> 6) & 31, xo5 = (w >> 1) & 31, xo = (w >> 1) & 0x3FF;
    int single = (w >> 26) == 59;
    double *f = c->f, v;
    switch (xo5) {
    case 21: v = f[ra] + f[rb]; goto set;
    case 20: v = f[ra] - f[rb]; goto set;
    case 25: v = f[ra] * f[rcc]; goto set;
    case 18: v = f[rb] != 0 ? f[ra] / f[rb] : f[ra] != 0 ? copysign(INFINITY, f[ra]) : NAN; goto set;
    case 29: v = f[ra] * f[rcc] + f[rb]; goto set;
    case 28: v = f[ra] * f[rcc] - f[rb]; goto set;
    case 31: v = -(f[ra] * f[rcc] + f[rb]); goto set;
    case 30: v = -(f[ra] * f[rcc] - f[rb]); goto set;
    case 22: v = f[rb] >= 0 ? sqrt(f[rb]) : NAN; goto set;
    case 24: v = f[rb] != 0 ? 1.0 / f[rb] : INFINITY; goto set;
    case 26: v = f[rb] > 0 ? 1.0 / sqrt(f[rb]) : INFINITY; goto set;
    case 23: v = f[ra] >= 0 ? f[rcc] : f[rb]; goto set;
    }
    if (single) return;
    if (xo == 0 || xo == 32) {
        u32 bf = rd >> 2;
        double a = f[ra], b = f[rb];
        if (a != a || b != b) {
            u32 sh = 28 - 4 * bf;
            c->cr = (c->cr & ~(0xFu << sh)) | (1u << sh);
        } else {
            set_cr_field(c, bf, a < b, a > b, a == b);
        }
        return;
    }
    switch (xo) {
    case 72: f[rd] = f[rb]; return;
    case 40: f[rd] = -f[rb]; return;
    case 264: f[rd] = fabs(f[rb]); return;
    case 136: f[rd] = -fabs(f[rb]); return;
    case 12: f[rd] = rf(f[rb]); return;
    case 14: case 15: case 814: case 815: {
        double x = f[rb];
        s64 i;
        int w32 = xo < 100;
        if (x != x) i = w32 ? -0x80000000ll : (s64)0x8000000000000000ull;
        else {
            double t = (xo == 15 || xo == 815) ? trunc(x) : nearbyint(x);
            double lim = w32 ? 2147483647.0 : 9223372036854775807.0;
            if (t > lim) i = w32 ? 0x7FFFFFFF : 0x7FFFFFFFFFFFFFFFll;
            else if (t < -lim - 1) i = w32 ? -0x80000000ll : (s64)0x8000000000000000ull;
            else i = (s64)t;
        }
        memcpy(&f[rd], &i, 8);
        return;
    }
    case 846: {
        s64 i;
        memcpy(&i, &f[rb], 8);
        f[rd] = (double)i;
        return;
    }
    }
    return;
set:
    f[rd] = single ? rf(v) : v;
}

/* --- vector loads / stores (opcode 31 forms and VMX128 opcode 4) --- */
static PPC_INLINE void vx_memv(V *v, u32 kind, u32 a)
{
    u32 n;
    u8 b[16];
    switch (kind) {
    case 0: a &= ~15u; for (int i = 0; i < 4; i++) v->u[i] = rd32(a + 4 * i); return;            /* lvx */
    case 1: a &= ~15u; for (int i = 0; i < 4; i++) wr32(a + 4 * i, v->u[i]); return;             /* stvx */
    case 2: n = 16 - (a & 15); memset(b, 0, 16); rdn(a, b, n); vfrom(v, b); return;             /* lvlx */
    case 3: n = a & 15; memset(b, 0, 16); if (n) rdn(a - n, b + 16 - n, n); vfrom(v, b); return; /* lvrx */
    case 4: n = 16 - (a & 15); vbytes(v, b); wrn(a, b, n); return;                             /* stvlx */
    case 5: n = a & 15; vbytes(v, b); if (n) wrn(a - n, b + 16 - n, n); return;                /* stvrx */
    case 6: wr32(a & ~3u, v->u[(a & 12) >> 2]); return;                                         /* stvewx */
    case 7: memset(v->u, 0, 16); v->u[(a & 12) >> 2] = rd32(a & ~3u); return;                   /* lvewx */
    case 8: *v = v_lvsl(a & 15); return;
    case 9: *v = v_lvsr(a & 15); return;
    }
}

static PPC_INLINE void vx_mem(PpcCpu *c, u32 kind, u32 vd, u32 a) { vx_memv(&c->v[vd], kind, a); }

/* the recompiled code's forms (registers in locals) */
#include <tmmintrin.h>
/* lvx / stvx: 16 aligned bytes, each 32-bit word byte-swapped (SSSE3 pshufb) */
VFI __m128i bswap32x4(__m128i x) { return _mm_shuffle_epi8(x, _mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3)); }
VFI V vm_lvx(u32 a) { V v; v.m = _mm_castsi128_ps(bswap32x4(_mm_load_si128((const __m128i *)(g_base + (a & ~15u))))); return v; }
VFI void vm_stvx(u32 a, V v)
{
    a &= ~15u;
    if (a >= 0x10000) _mm_store_si128((__m128i *)(g_base + a), bswap32x4(_mm_castps_si128(v.m)));
}
static inline V vm_load(u32 kind, u32 a, V v) { vx_memv(&v, kind, a); return v; }
static inline void vm_store(u32 kind, u32 a, V v) { vx_memv(&v, kind, a); }
static inline u32 cr6_bits(V v)  /* vector compare record: all true 8, all false 2 */
{
    int all = 1, none = 1;
    for (int i = 0; i < 4; i++) {
        if (v.u[i] != 0xFFFFFFFFu) all = 0;
        if (v.u[i] != 0) none = 0;
    }
    return (all ? 8u : 0u) | (none ? 2u : 0u);
}
/* the CR is eight locals crf0-7 (4 bits each: lt 8, gt 4, eq 2, so 1); n is a literal */
#define CRF(n, lt, gt, eq) (crf##n = ((lt) ? 8u : 0u) | ((gt) ? 4u : 0u) | ((eq) ? 2u : 0u))
#define CRSET(n, v) (crf##n = (v))
#define REC(v) do { s32 x_ = (s32)(u32)(v); CRF(0, x_ < 0, x_ > 0, x_ == 0); } while (0)
#define SETCR6(v) (crf6 = cr6_bits(v))

static PPC_INLINE void op_vx31(PpcCpu *c, u32 w)
{
    u32 xo = (w >> 1) & 0x3FF, a = eax(c, RA, RB), k;
    switch (xo) {
    case 103: case 359: k = 0; break;
    case 231: case 487: k = 1; break;
    case 519: k = 2; break;
    case 551: k = 3; break;
    case 647: k = 4; break;
    case 679: k = 5; break;
    case 199: k = 6; break;
    case 71: k = 7; break;
    case 6: k = 8; break;
    case 38: k = 9; break;
    default: return;  /* 7, 39, 135, 167 (lvebx ...): not modelled (as in the Python) */
    }
    vx_mem(c, k, RD, a);
}

static PPC_INLINE void op_vmx_mem(PpcCpu *c, u32 w)
{
    u32 vd = ((w >> 21) & 31) | (((w >> 2) & 3) << 5), sub = (w >> 4) & 0x7F, a = eax(c, RA, RB), k;
    switch (sub) {
    case 0x0C: case 0x2C: k = 0; break;
    case 0x1C: case 0x3C: k = 1; break;
    case 0x00: k = 8; break;
    case 0x04: k = 9; break;
    case 0x40: case 0x60: k = 2; break;
    case 0x44: case 0x64: k = 3; break;
    case 0x50: case 0x70: k = 4; break;
    case 0x54: case 0x74: k = 5; break;
    case 0x18: k = 6; break;
    case 0x08: k = 7; break;
    default: return;
    }
    vx_mem(c, k, vd, a);
}

/* VMX128 arithmetic (ppc_vmx.decode128) */
#define VD128 (((w >> 21) & 31) | (((w >> 2) & 3) << 5))
#define VA128 (((w >> 16) & 31) | (((w >> 10) & 1) << 5) | (((w >> 5) & 1) << 6))
#define VB128 (((w >> 11) & 31) | ((w & 3) << 5))

static PPC_INLINE void op_vsldoi128(PpcCpu *c, u32 w) { c->v[VD128] = v_sldoi(c->v[VA128], c->v[VB128], (w >> 6) & 15); }

static PPC_INLINE void op_v5(PpcCpu *c, u32 w)
{
    u32 vd = VD128, va = VA128, vb = VB128;
    V *v = c->v;
    if ((w & 0x210) == 0) {
        v[vd] = v_perm(v[va], v[vb], v[(w >> 6) & 7]);
        return;
    }
    switch (w & 0x3D0) {
    case 16: v[vd] = v_add(v[va], v[vb]); break;
    case 80: v[vd] = v_sub(v[va], v[vb]); break;
    case 144: v[vd] = v_mul(v[va], v[vb]); break;
    case 400: v[vd] = v_msum3(v[va], v[vb]); break;
    case 464: v[vd] = v_msum4(v[va], v[vb]); break;
    case 528: v[vd] = v_and(v[va], v[vb]); break;
    case 592: v[vd] = v_andc(v[va], v[vb]); break;
    case 656: v[vd] = v_nor(v[va], v[vb]); break;
    case 720: v[vd] = v_or(v[va], v[vb]); break;
    case 784: v[vd] = v_xor(v[va], v[vb]); break;
    case 208: v[vd] = v_madd(v[va], v[vb], v[vd]); break;
    case 272: v[vd] = v_madd(v[va], v[vd], v[vb]); break;
    case 336: v[vd] = v_nmsub(v[va], v[vb], v[vd]); break;
    case 848: v[vd] = v_sel(v[va], v[vb], v[vd]); break;
    default: op_unknown(c, w); break;
    }
}

static PPC_INLINE void op_v6(PpcCpu *c, u32 w)
{
    u32 vd = VD128, va = VA128, vb = VB128, imm = (w >> 16) & 31;
    V *v = c->v;
    if ((w & 0x630) == 528) {
        v[vd] = v_permwi(v[vb], ((w >> 16) & 31) | (((w >> 6) & 7) << 5));
        return;
    }
    if ((w & 0x730) == 1808) {
        v[vd] = v_rlimi(v[vd], v[vb], imm, (w >> 6) & 3);
        return;
    }
    if ((w & 0x730) == 1552) return;  /* vpkd3d128: not modelled */
    switch (w & 0x7F0) {
    case 1584: v[vd] = v_re(v[vb]); return;
    case 1648: v[vd] = v_rsqrte(v[vb]); return;
    case 1712: v[vd] = v_expte(v[vb]); return;
    case 1776: v[vd] = v_logef(v[vb]); return;
    case 560: v[vd] = v_ctsxs(v[vb], imm); return;
    case 624: v[vd] = v_ctuxs(v[vb], imm); return;
    case 688: v[vd] = v_cfsx(v[vb], imm); return;
    case 752: v[vd] = v_cfux(v[vb], imm); return;
    case 800: v[vd] = v_rfi(v[vb], 'm'); return;
    case 880: v[vd] = v_rfi(v[vb], 'n'); return;
    case 944: v[vd] = v_rfi(v[vb], 'p'); return;
    case 1008: v[vd] = v_rfi(v[vb], 'z'); return;
    case 1840: v[vd] = v_splt(v[vb], imm); return;
    case 1904: v[vd] = v_splti(imm & 16 ? (s32)imm - 32 : (s32)imm); return;
    case 2032: v[vd] = v_upkd3d(v[vb], imm >> 2); return;
    }
    V r;
    int cmp = 1;
    switch (w & 0x390) {
    case 0: r = v_cmpeq(v[va], v[vb]); break;
    case 128: r = v_cmpge(v[va], v[vb]); break;
    case 256: r = v_cmpgt(v[va], v[vb]); break;
    case 384: r = v_cmpb(v[va], v[vb]); break;
    case 512: r = v_cmpequw(v[va], v[vb]); break;
    default: cmp = 0; break;
    }
    if (cmp) {
        v[vd] = r;
        if ((w >> 6) & 1) set_cr6(c, r);
        return;
    }
    switch (w & 0x3D0) {
    case 80: v[vd] = v_shift(v[va], v[vb], 3); return;
    case 208: v[vd] = v_shift(v[va], v[vb], 0); return;
    case 336: v[vd] = v_shift(v[va], v[vb], 2); return;
    case 464: v[vd] = v_shift(v[va], v[vb], 1); return;
    case 640: v[vd] = v_max(v[va], v[vb]); return;
    case 704: v[vd] = v_min(v[va], v[vb]); return;
    case 768: v[vd] = v_mrgh(v[va], v[vb]); return;
    case 832: v[vd] = v_mrgl(v[va], v[vb]); return;
    }
    op_unknown(c, w);
}

/* standard Altivec in opcode 4 (ppc_vmx.decode_altivec) */
static PPC_INLINE void op_altivec(PpcCpu *c, u32 w)
{
    u32 vd = RD, va = RA, vb = RB, vc = (w >> 6) & 31;
    V *v = c->v;
    switch (w & 0x3F) {
    case 46: v[vd] = v_madd(v[va], v[vc], v[vb]); return;
    case 47: v[vd] = v_nmsub(v[va], v[vc], v[vb]); return;
    case 43: v[vd] = v_perm(v[va], v[vb], v[vc]); return;
    case 42: v[vd] = v_sel(v[va], v[vb], v[vc]); return;
    case 44: v[vd] = v_sldoi(v[va], v[vb], (w >> 6) & 15); return;
    }
    switch (w & 0x7FF) {
    case 10: v[vd] = v_add(v[va], v[vb]); return;
    case 74: v[vd] = v_sub(v[va], v[vb]); return;
    case 1028: v[vd] = v_and(v[va], v[vb]); return;
    case 1156: v[vd] = v_or(v[va], v[vb]); return;
    case 1220: v[vd] = v_xor(v[va], v[vb]); return;
    case 1092: v[vd] = v_andc(v[va], v[vb]); return;
    case 1284: v[vd] = v_nor(v[va], v[vb]); return;
    case 140: v[vd] = v_mrgh(v[va], v[vb]); return;
    case 396: v[vd] = v_mrgl(v[va], v[vb]); return;
    case 1034: v[vd] = v_max(v[va], v[vb]); return;
    case 1098: v[vd] = v_min(v[va], v[vb]); return;
    case 388: v[vd] = v_shift(v[va], v[vb], 0); return;
    case 644: v[vd] = v_shift(v[va], v[vb], 1); return;
    case 900: v[vd] = v_shift(v[va], v[vb], 2); return;
    case 132: v[vd] = v_shift(v[va], v[vb], 3); return;
    case 128: v[vd] = v_adduwm(v[va], v[vb]); return;
    case 1152: v[vd] = v_subuwm(v[va], v[vb]); return;
    case 266: v[vd] = v_re(v[vb]); return;
    case 330: v[vd] = v_rsqrte(v[vb]); return;
    case 394: v[vd] = v_expte(v[vb]); return;
    case 458: v[vd] = v_logef(v[vb]); return;
    case 842: v[vd] = v_cfsx(v[vb], va); return;
    case 778: v[vd] = v_cfux(v[vb], va); return;
    case 970: v[vd] = v_ctsxs(v[vb], va); return;
    case 906: v[vd] = v_ctuxs(v[vb], va); return;
    case 522: v[vd] = v_rfi(v[vb], 'n'); return;
    case 586: v[vd] = v_rfi(v[vb], 'z'); return;
    case 650: v[vd] = v_rfi(v[vb], 'p'); return;
    case 714: v[vd] = v_rfi(v[vb], 'm'); return;
    case 652: v[vd] = v_splt(v[vb], va); return;
    case 908: v[vd] = v_splti(va & 16 ? (s32)va - 32 : (s32)va); return;
    case 844: {
        u16 s = (u16)(va & 16 ? (s32)va - 32 : (s32)va);
        for (int i = 0; i < 4; i++) v[vd].u[i] = (u32)s << 16 | s;
        return;
    }
    case 780: { u8 b = (u8)(va & 16 ? (s32)va - 32 : (s32)va); for (int i = 0; i < 4; i++) v[vd].u[i] = b * 0x01010101u; return; }
    case 1540: case 1604: return;
    case 260: {  /* vslb: each byte shifted left by its byte of vb (low 3 bits) */
        u8 x[16], y[16];
        vbytes(&v[va], x);
        vbytes(&v[vb], y);
        for (int i = 0; i < 16; i++) x[i] = (u8)(x[i] << (y[i] & 7));
        vfrom(&v[vd], x);
        return;
    }
    case 524: {  /* vspltb: byte va (big-endian order) of vb everywhere */
        u8 x[16];
        vbytes(&v[vb], x);
        u8 b = x[va & 15];
        for (int i = 0; i < 4; i++) v[vd].u[i] = b * 0x01010101u;
        return;
    }
    }
    V r;
    switch (w & 0x3FF) {
    case 198: r = v_cmpeq(v[va], v[vb]); break;
    case 454: r = v_cmpge(v[va], v[vb]); break;
    case 710: r = v_cmpgt(v[va], v[vb]); break;
    case 966: r = v_cmpb(v[va], v[vb]); break;
    case 134: r = v_cmpequw(v[va], v[vb]); break;
    default: op_unknown(c, w); return;
    }
    v[vd] = r;
    if ((w >> 10) & 1) set_cr6(c, r);
}

/* --- opcode 31 --- */
static PPC_INLINE void op_x31(PpcCpu *c, u32 w)
{
    u32 rd = RD, ra = RA, rb = RB, xo = (w >> 1) & 0x3FF, xo9 = (w >> 1) & 0x1FF;
    u64 *r = c->r, v;
    switch (xo9) {
    case 266: v = r[ra] + r[rb]; goto arith;
    case 40: v = r[rb] - r[ra]; goto arith;
    case 104: v = (u64)(-(s64)r[ra]); goto arith;
    case 235: v = (u64)((s64)s32v(r[ra]) * s32v(r[rb])); goto arith;
    case 233: v = (u64)(s64v(r[ra]) * s64v(r[rb])); goto arith;
    case 75: v = (u64)(((s64)s32v(r[ra]) * s32v(r[rb])) >> 32); goto arith;
    case 11: v = ((r[ra] & 0xFFFFFFFF) * (r[rb] & 0xFFFFFFFF)) >> 32; goto arith;
    case 73: v = (u64)__mulh(s64v(r[ra]), s64v(r[rb])); goto arith;
    case 9: v = __umulh(r[ra], r[rb]); goto arith;
    case 491: { s32 a = s32v(r[ra]), b = s32v(r[rb]); v = b && !(a == INT32_MIN && b == -1) ? (u64)(u32)(a / b) : 0; goto arith; }
    case 459: { u32 a = (u32)r[ra], b = (u32)r[rb]; v = b ? a / b : 0; goto arith; }
    case 489: { s64 a = s64v(r[ra]), b = s64v(r[rb]); v = b && !(a == INT64_MIN && b == -1) ? (u64)(a / b) : 0; goto arith; }
    case 457: v = r[rb] ? r[ra] / r[rb] : 0; goto arith;
    case 10: case 8: case 138: case 136: case 202: case 200: case 234: case 232: {
        u64 a = r[ra], b = r[rb], x, y;
        u32 cin;
        switch (xo9) {
        case 10: x = a, y = b, cin = 0; break;
        case 8: x = ~a, y = b, cin = 1; break;
        case 138: x = a, y = b, cin = c->ca; break;
        case 136: x = ~a, y = b, cin = c->ca; break;
        case 202: x = a, y = 0, cin = c->ca; break;
        case 200: x = ~a, y = 0, cin = c->ca; break;
        case 234: x = a, y = ~0ull, cin = c->ca; break;
        default: x = ~a, y = ~0ull, cin = c->ca; break;
        }
        c->ca = (u64)(u32)x + (u32)y + cin > 0xFFFFFFFFull;
        r[rd] = x + y + cin;
        if (RC) rec(c, r[rd]);
        return;
    }
    }
    switch (xo) {
    case 0: case 32: {
        u32 bf = rd >> 2, L = rd & 1;
        if (xo == 0) {
            s64 a = L ? s64v(r[ra]) : s32v(r[ra]), b = L ? s64v(r[rb]) : s32v(r[rb]);
            set_cr_field(c, bf, a < b, a > b, a == b);
        } else {
            u64 mk = L ? ~0ull : 0xFFFFFFFFull, a = r[ra] & mk, b = r[rb] & mk;
            set_cr_field(c, bf, a < b, a > b, a == b);
        }
        return;
    }
    case 28: v = r[rd] & r[rb]; goto logic;
    case 444: v = r[rd] | r[rb]; goto logic;
    case 316: v = r[rd] ^ r[rb]; goto logic;
    case 124: v = ~(r[rd] | r[rb]); goto logic;
    case 60: v = r[rd] & ~r[rb]; goto logic;
    case 284: v = ~(r[rd] ^ r[rb]); goto logic;
    case 476: v = ~(r[rd] & r[rb]); goto logic;
    case 412: v = r[rd] | ~r[rb]; goto logic;
    case 24: { u32 n = (u32)r[rb] & 63; v = n > 31 ? 0 : (u64)((u32)r[rd] << n); goto shift; }
    case 536: { u32 n = (u32)r[rb] & 63; v = n > 31 ? 0 : (u64)((u32)r[rd] >> n); goto shift; }
    case 792: case 824: {
        u32 n = xo == 824 ? rb : ((u32)r[rb] & 63);
        s64 x = s32v(r[rd]);
        if (n > 31) n = 31;
        v = (u64)(x >> n);
        c->ca = x < 0 && (x & ((1ll << n) - 1));
        goto shift;
    }
    case 27: { u32 n = (u32)r[rb] & 127; v = n > 63 ? 0 : r[rd] << n; goto shift; }
    case 539: { u32 n = (u32)r[rb] & 127; v = n > 63 ? 0 : r[rd] >> n; goto shift; }
    case 794: {
        u32 n = (u32)r[rb] & 127;
        s64 x = s64v(r[rd]);
        if (n > 63) n = 63;
        v = (u64)(x >> n);
        c->ca = x < 0 && (x & ((1ll << n) - 1));
        goto shift;
    }
    case 954: v = (u64)(s64)(s8)(u8)r[rd]; goto shift;
    case 922: v = (u64)sx16((u32)r[rd]); goto shift;
    case 986: v = (u64)(s64)s32v(r[rd]); goto shift;
    case 26: { u32 x = (u32)r[rd]; unsigned long i; v = _BitScanReverse(&i, x) ? 31 - i : 32; goto shift; }
    case 58: { u64 x = r[rd]; unsigned long i; v = _BitScanReverse64(&i, x) ? 63 - i : 64; goto shift; }
    }
    if (((w >> 2) & 0x1FF) == 413) {  /* sradi */
        u32 n = rb | (((w >> 1) & 1) << 5);
        s64 x = s64v(r[rd]);
        r[ra] = (u64)(x >> n);
        c->ca = x < 0 && (x & ((1ll << n) - 1));
        if (RC) rec(c, r[ra]);
        return;
    }
    {
        u32 a = eax(c, ra, rb);
        switch (xo) {
        case 23: case 20: r[rd] = rd32(a); return;
        case 55: r[rd] = rd32(a); r[ra] = a; return;
        case 87: r[rd] = rd8(a); return;
        case 119: r[rd] = rd8(a); r[ra] = a; return;
        case 279: r[rd] = rd16(a); return;
        case 311: r[rd] = rd16(a); r[ra] = a; return;
        case 343: r[rd] = (u64)sx16(rd16(a)); return;
        case 375: r[rd] = (u64)sx16(rd16(a)); r[ra] = a; return;
        case 21: case 84: r[rd] = rd64(a); return;
        case 53: r[rd] = rd64(a); r[ra] = a; return;
        case 341: r[rd] = (u64)(s64)(s32)rd32(a); return;
        case 373: r[rd] = (u64)(s64)(s32)rd32(a); r[ra] = a; return;
        case 534: r[rd] = _byteswap_ulong(rd32(a)); return;
        case 790: r[rd] = _byteswap_ushort(rd16(a)); return;
        case 151: wr32(a, r[rd]); return;
        case 183: wr32(a, r[rd]); r[ra] = a; return;
        case 215: wr8(a, r[rd]); return;
        case 247: wr8(a, r[rd]); r[ra] = a; return;
        case 407: wr16(a, r[rd]); return;
        case 439: wr16(a, r[rd]); r[ra] = a; return;
        case 149: wr64(a, r[rd]); return;
        case 181: wr64(a, r[rd]); r[ra] = a; return;
        case 662: wr32(a, _byteswap_ulong((u32)r[rd])); return;
        case 918: wr16(a, _byteswap_ushort((u16)r[rd])); return;
        case 150: wr32(a, r[rd]); set_cr_field(c, 0, 0, 0, 1); return;
        case 214: wr64(a, r[rd]); set_cr_field(c, 0, 0, 0, 1); return;
        case 535: c->f[rd] = rdf32(a); return;
        case 567: c->f[rd] = rdf32(a); r[ra] = a; return;
        case 599: c->f[rd] = rdf64(a); return;
        case 631: c->f[rd] = rdf64(a); r[ra] = a; return;
        case 663: wrf32(a, c->f[rd]); return;
        case 695: wrf32(a, c->f[rd]); r[ra] = a; return;
        case 727: wrf64(a, c->f[rd]); return;
        case 759: wrf64(a, c->f[rd]); r[ra] = a; return;
        case 983: { u64 bits; memcpy(&bits, &c->f[rd], 8); wr32(a, bits); return; }
        case 1014: { u32 n = rd == 1 ? 128 : 32; Ppc_Fill(a & ~(n - 1), 0, n); return; }
        case 6: case 38: case 103: case 359: case 231: case 487: case 519: case 551: case 647: case 679:
        case 7: case 39: case 71: case 135: case 167: case 199:
            op_vx31(c, w);
            return;
        }
    }
    switch (xo) {
    case 339: {
        u32 spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5);
        r[rd] = spr == 8 ? c->lr : spr == 9 ? c->ctr : spr == 1 ? (u64)c->ca << 29 : 0;
        return;
    }
    case 467: {
        u32 spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5);
        if (spr == 8) c->lr = (u32)r[rd];
        else if (spr == 9) c->ctr = (u32)r[rd];
        else if (spr == 1) c->ca = (r[rd] >> 29) & 1;
        return;
    }
    case 371: r[rd] = c->steps; return;
    case 19: r[rd] = c->cr; return;
    case 144: {
        u32 fxm = (w >> 12) & 0xFF, m = 0;
        for (int i = 0; i < 8; i++)
            if (fxm & (0x80 >> i)) m |= 0xFu << (28 - 4 * i);
        c->cr = ((u32)r[rd] & m) | (c->cr & ~m);
        return;
    }
    case 83: r[rd] = 0x8000; return;
    }
    return;  /* sync, eieio, dcb*, icbi, tw, mtmsrd ... */
arith:
    r[rd] = v;
    if (RC) rec(c, v);
    return;
logic:
    r[ra] = v;
    if (RC) rec(c, v);
    return;
shift:
    r[ra] = v;
    if (RC) rec(c, v);
}

/* ---------------------------------------------------------------- decode --- */

static Op decode(u32 w)
{
    u32 op = w >> 26;
    switch (op) {
    case 14: return op_addi;
    case 15: return op_addis;
    case 7: return op_mulli;
    case 8: return op_subfic;
    case 10: return op_cmpli;
    case 11: return op_cmpi;
    case 12: case 13: return op_addic;
    case 16: return op_bc;
    case 18: return op_b;
    case 19: {
        u32 xo = (w >> 1) & 0x3FF;
        if (xo == 16) return op_bclr;
        if (xo == 528) return op_bcctr;
        if (xo == 0) return op_mcrf;
        if (xo == 257 || xo == 449 || xo == 193 || xo == 225 || xo == 33 || xo == 289 || xo == 129 || xo == 417) return op_crop;
        return op_nop;
    }
    case 17: case 2: case 3: return op_nop;
    case 20: return op_rlwimi;
    case 21: return op_rlwinm;
    case 23: return op_rlwnm;
    case 24: return op_ori;
    case 25: return op_oris;
    case 26: return op_xori;
    case 27: return op_xoris;
    case 28: return op_andi;
    case 29: return op_andis;
    case 30: return op_rld;
    case 31: return op_x31;
    case 32: case 33: return op_lwz;
    case 34: case 35: return op_lbz;
    case 40: case 41: return op_lhz;
    case 42: case 43: return op_lha;
    case 36: case 37: return op_stw;
    case 38: case 39: return op_stb;
    case 44: case 45: return op_sth;
    case 46: return op_lmw;
    case 47: return op_stmw;
    case 48: case 49: case 50: case 51: return op < 50 ? op_lfs : op_lfd;
    case 52: case 53: case 54: case 55: return op < 54 ? op_stfs : op_stfd;
    case 58: return op_ld;
    case 62: return op_std;
    case 59: case 63: return op_fp;
    case 4: case 5: case 6: {
        static const u8 loads[] = {0x00, 0x04, 0x08, 0x0C, 0x18, 0x1C, 0x2C, 0x3C, 0x40, 0x44, 0x50, 0x54, 0x60, 0x64, 0x70, 0x74};
        if (op == 4 && (w & 3) == 3)
            for (int i = 0; i < (int)sizeof loads; i++)
                if (((w >> 4) & 0x7F) == loads[i]) return op_vmx_mem;
        if (op == 4) return (w & 0x10) ? op_vsldoi128 : op_altivec;
        return op == 5 ? op_v5 : op_v6;
    }
    }
    return op_unknown;
}

