/* PowerPC (Xenon) interpreter: runs functions of default.xex that are not ported yet.
 *
 * Interim stand-in, not decompiled code: the character cloth (MULTI_CLOTH, ~150
 * functions of VMX128 code) runs this way until its functions are ported; the ported ones
 * can be checked against it. Same semantics as tools/ppc_emu.py + tools/ppc_vmx.py (the
 * analysis interpreter, which reproduces the game's results), in C.
 *
 * Guest memory is a 4 GB reservation: guest address a is at Ppc_Mem(a). The xex image is
 * copied to 0x82000000; pages are committed on first touch. Calls into the import thunks
 * (0x82B5DFDC-0x82B5EDFC) return 0 unless hooked. */
#pragma once
#include "doa4_types.h"

#include <emmintrin.h>

typedef union PpcV128 {
    u32 u[4];           /* the vector's 32-bit words, element 0 first (as loaded big-endian) */
    __m128 m;           /* the same as SSE lanes (lane i = element i) */
} PpcV128;

typedef struct PpcCpu {
    u64 r[32];
    double f[32];
    PpcV128 v[128];
    u32 cr, lr, ctr, ca, pc;
    u64 steps;
} PpcCpu;

typedef void (*PpcHook)(PpcCpu *c);   /* runs instead of the function at its address; set r3 / f1 */
typedef void (*PpcNative)(PpcCpu *c); /* a recompiled function (tools/ppc_recomp.py) */

/* Maps the image (base 0x82000000). Returns 0 if the reservation fails. */
int Ppc_Init(const u8 *image, u32 size, u32 base);
u8 *Ppc_Mem(u32 guest);
u32 Ppc_Alloc(u32 size, u32 align);              /* guest heap (never freed) */
void Ppc_Hook(u32 addr, PpcHook fn);
void Ppc_AddNative(u32 addr, PpcNative fn);
/* used by recompiled code: calls target with lr = ret (natively when it is recompiled) */
void Ppc_CallFrom(PpcCpu *c, u32 target, u32 ret);
/* Runs the function at `addr` with up to 8 integer arguments; returns r3. */
u32 Ppc_Call(u32 addr, int n, const u32 *args);
PpcCpu *Ppc_Cpu(void);

/* More CPUs, for game code that runs on several hardware threads (the cloth workers):
 * each has its own registers and a 1 MB guest stack; memory is shared, as on the Xbox. */
#define PPC_MAX_PARALLEL 8
PpcCpu *Ppc_NewCpu(void);
u32 Ppc_CallOn(PpcCpu *c, u32 addr, int n, const u32 *args);
/* runs addr(args[i]) on n CPUs at once (host threads) and waits for all of them */
void Ppc_RunParallel(u32 addr, u32 n, const u32 *args);

/* big-endian guest memory access */
u32 Ppc_R32(u32 a);
u16 Ppc_R16(u32 a);
u8 Ppc_R8(u32 a);
float Ppc_RF(u32 a);
void Ppc_W32(u32 a, u32 v);
void Ppc_W8(u32 a, u8 v);
void Ppc_WF(u32 a, float v);
void Ppc_Write(u32 a, const void *src, u32 n);
void Ppc_Fill(u32 a, u8 v, u32 n);
