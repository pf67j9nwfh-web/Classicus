/* Classicus engine: interpreter. Slow and exact; the translator is tested against it. */
#include "ppc.h"
#include <math.h>
#include <string.h>
#include <xmmintrin.h>
u64 (*ppc_timebase)(void); int (*ppc_is_host)(ppc *, u32);
#define RD (i >> 21 & 31)
#define RA (i >> 16 & 31)
#define RB (i >> 11 & 31)
#define RC (i >> 6 & 31)
#define SI ((s32)(s16)i)
#define UI (i & 0xffff)
#define R(n) c->r[n]
#define RA0 (RA ? R(RA) : 0)
#define FD c->f[RD]
#define FA c->f[RA].d
#define FB c->f[RB].d
#define FC c->f[RC].d
#define M(a) (c->mem + (u32)(a))
#define L8(a) (*(volatile u8 *)M(a))
#define L16(a) bs16(*(volatile u16 *)M(a))
#define L32(a) __builtin_bswap32(*(volatile u32 *)M(a))
#define L64(a) __builtin_bswap64(*(volatile u64 *)M(a))
#define S8(a, v) (*(volatile u8 *)M(a) = (v))
#define S16(a, v) (*(volatile u16 *)M(a) = bs16(v))
#define S32(a, v) (*(volatile u32 *)M(a) = __builtin_bswap32(v))
#define S64(a, v) (*(volatile u64 *)M(a) = __builtin_bswap64(v))
static inline void crset(ppc *c, int f, u32 v) { int s = 28 - 4 * f; c->cr = (c->cr & ~(15u << s)) | v << s; }
static inline void cr0(ppc *c, u32 v) { crset(c, 0, ((s32)v < 0 ? 8 : v ? 4 : 2) | c->so); }
static inline u32 mask(int mb, int me) { u32 a = 0xffffffffu >> mb, b = 0xffffffffu << (31 - me); return mb <= me ? a & b : a | b; }
static inline u32 rol(u32 v, int n) { return n ? v << n | v >> (32 - n) : v; }
static inline void setov(ppc *c, int o) { c->ov = o; c->so |= o; }
void ppc_set_rounding(ppc *c) { static const u32 m[4] = { 0, 3, 2, 1 }; c->mxcsr_ppc = 0x1f80 | m[c->fpscr & 3] << 13; _mm_setcsr(c->mxcsr_ppc); }
static u32 fclass(double d)
{
    u64 u; memcpy(&u, &d, 8); int s = u >> 63; int e = u >> 52 & 0x7ff; u64 m = u << 12;
    if (e == 0x7ff) return m ? 0x11 : s ? 9 : 5;
    if (!e) return m ? (s ? 0x18 : 0x14) : s ? 0x12 : 2;
    return s ? 8 : 4;
}
static inline void fprf(ppc *c, double d) { c->fpscr = (c->fpscr & ~0x1f000u) | fclass(d) << 12; }
static inline void cr1(ppc *c) { crset(c, 1, c->fpscr >> 28); }
static inline float d2f_store(double d)   /* stfs: conversion without rounding surprises */
{
    u64 u; u32 r; float f; memcpy(&u, &d, 8); int e = u >> 52 & 0x7ff;
    if (e > 896 || !(u << 1)) r = (u >> 32 & 0xc0000000) | (u >> 29 & 0x3fffffff);
    else if (e >= 874) r = (u >> 32 & 0x80000000) | (u32)(((u & 0xfffffffffffffull) | 0x10000000000000ull) >> (926 - e));
    else r = u >> 32 & 0x80000000;
    memcpy(&f, &r, 4); return f;
}
static inline double f2d_load(u32 r)
{
    u64 u, s = (u64)(r >> 31) << 63; int e = r >> 23 & 255; u32 m = r & 0x7fffff; double d;
    if (e == 255) u = s | 0x7ffull << 52 | (u64)m << 29;
    else if (e) u = s | (u64)(e + 896) << 52 | (u64)m << 29;
    else if (!m) u = s;
    else { e = 897; while (!(m & 0x800000)) { m <<= 1; e--; } u = s | (u64)e << 52 | (u64)(m & 0x7fffff) << 29; }
    memcpy(&d, &u, 8); return d;
}
u32 ppc_d2f(u64 u) { double d; float f; u32 r; memcpy(&d, &u, 8); f = d2f_store(d); memcpy(&r, &f, 4); return r; }
u64 ppc_f2d(u32 r) { double d = f2d_load(r); u64 u; memcpy(&u, &d, 8); return u; }
static int isnan64(double d) { u64 u; memcpy(&u, &d, 8); return (u << 1) > 0xffe0000000000000ull; }
static double qnan(double d) { u64 u; memcpy(&u, &d, 8); u |= 1ull << 51; memcpy(&d, &u, 8); return d; }
static const u64 dnan = 0x7ff8000000000000ull;
/* PowerPC picks frA, frB, frC in that order for NaNs, and makes a positive default NaN */
static double nanfix(double r, double a, double b, double cc)
{
    if (!isnan64(r)) return r;
    if (isnan64(a)) return qnan(a);
    if (isnan64(b)) return qnan(b);
    if (isnan64(cc)) return qnan(cc);
    { double d; memcpy(&d, &dnan, 8); return d; }
}
static double madd(double a, double cc, double b) { return fma(a, cc, b); }
static u32 fctiw(ppc *c, double d, int z)
{
    if (isnan64(d)) return 0x80000000;
    if (d >= 2147483648.0) return 0x7fffffff; if (d < -2147483649.0) return 0x80000000;
#ifdef __i386__
    { __m128d v = _mm_set_sd(d); u32 r = z ? _mm_cvttsd_si32(v) : _mm_cvtsd_si32(v); return r == 0x80000000 && d > 0 ? 0x7fffffff : r; }
#else
    { __m128d v = _mm_set_sd(d); s64 r = z ? _mm_cvttsd_si64(v) : _mm_cvtsd_si64(v); return r > 0x7fffffff ? 0x7fffffff : r < -2147483648ll ? 0x80000000 : (u32)r; }
#endif
}
u32 ppc_fctiw(ppc *c, u64 u, int z) { double d; memcpy(&d, &u, 8); return fctiw(c, d, z); }
static void fcmp(ppc *c, u32 i) { double a = FA, b = FB; u32 v = isnan64(a) || isnan64(b) ? 1 : a < b ? 8 : a > b ? 4 : 2; crset(c, i >> 23 & 7, v); c->fpscr = (c->fpscr & ~0xf000u) | v << 12; }
static int cond(ppc *c, u32 i)
{
    int bo = RD, bi = RA, ok = 1;
    if (!(bo & 4)) { c->ctr--; ok = (c->ctr != 0) ^ (bo >> 1 & 1); }
    if (!(bo & 16)) ok &= (c->cr >> (31 - bi) & 1) == (u32)(bo >> 3 & 1);
    return ok;
}
#define EXIT(e) do { c->ex = (e); return; } while (0)
#define FIN(d_, a_, b_, c_, sgl) do { double r_ = (d_); r_ = nanfix(r_, a_, b_, c_); if (sgl) r_ = isnan64(r_) ? f2d_load(ppc_d2f(((fpr_t){r_}).u)) : (double)(float)r_; FD.d = r_; fprf(c, r_); if (i & 1) cr1(c); } while (0)

/* returns with c->pc at the next instruction, or c->ex set and c->pc at this one */
void ppc_step1(ppc *c)
{
    u32 pc = c->pc, i = L32(pc), npc = pc + 4, a, b, t, ea; u64 q; c->ex = EX_NONE;
    switch (i >> 26) {
    case 3: a = R(RA); b = SI; goto trap;
    case 7: R(RD) = R(RA) * SI; break;
    case 8: q = (u64)(u32)~R(RA) + (u32)SI + 1; R(RD) = q; c->ca = q >> 32; break;
    case 10: a = R(RA); crset(c, i >> 23 & 7, (a < UI ? 8 : a > UI ? 4 : 2) | c->so); break;
    case 11: a = R(RA); crset(c, i >> 23 & 7, ((s32)a < SI ? 8 : (s32)a > SI ? 4 : 2) | c->so); break;
    case 12: case 13: q = (u64)R(RA) + (u32)SI; R(RD) = q; c->ca = q >> 32; if (i >> 26 & 1) cr0(c, q); break;
    case 14: R(RD) = RA0 + SI; break;
    case 15: R(RD) = RA0 + (i << 16); break;
    case 16: a = (i & 2 ? 0 : pc) + (s32)(s16)(i & 0xfffc); t = cond(c, i); if (i & 1) c->lr = pc + 4; if (t) npc = a; break;
    case 17: EXIT(EX_SC);
    case 18: a = (i & 2 ? 0 : pc) + ((s32)(i << 6) >> 6 & ~3); if (i & 1) c->lr = pc + 4; npc = a; break;
    case 19:
        switch (i >> 1 & 0x3ff) {
        case 0: crset(c, i >> 23 & 7, c->cr >> (28 - 4 * (i >> 18 & 7)) & 15); break;
        case 16: a = c->lr & ~3; t = cond(c, i); if (i & 1) c->lr = pc + 4; if (t) npc = a; break;
        case 528: a = c->ctr & ~3; t = cond(c, i); if (i & 1) c->lr = pc + 4; if (t) npc = a; break;
        case 150: break;    /* isync */
        case 50: EXIT(EX_PRIV);
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449:
            a = c->cr >> (31 - RA) & 1; b = c->cr >> (31 - RB) & 1;
            switch (i >> 1 & 0x3ff) { case 33: t = !(a | b); break; case 129: t = a & !b; break; case 193: t = a ^ b; break; case 225: t = !(a & b); break;
                case 257: t = a & b; break; case 289: t = a == b; break; case 417: t = a | !b; break; default: t = a | b; }
            c->cr = (c->cr & ~(0x80000000u >> RD)) | (t & 1) << (31 - RD); break;
        default: EXIT(EX_ILLEGAL);
        } break;
    case 20: t = mask(RC, i >> 1 & 31); a = R(RA) = (rol(R(RD), RB) & t) | (R(RA) & ~t); if (i & 1) cr0(c, a); break;
    case 21: a = R(RA) = rol(R(RD), RB) & mask(RC, i >> 1 & 31); if (i & 1) cr0(c, a); break;
    case 23: a = R(RA) = rol(R(RD), R(RB) & 31) & mask(RC, i >> 1 & 31); if (i & 1) cr0(c, a); break;
    case 24: R(RA) = R(RD) | UI; break;
    case 25: R(RA) = R(RD) | UI << 16; break;
    case 26: R(RA) = R(RD) ^ UI; break;
    case 27: R(RA) = R(RD) ^ UI << 16; break;
    case 28: a = R(RA) = R(RD) & UI; cr0(c, a); break;
    case 29: a = R(RA) = R(RD) & UI << 16; cr0(c, a); break;
    case 4: if (!ppc_vec(c, i)) EXIT(EX_ILLEGAL); break;
    case 31: {
        int xo = i >> 1 & 0x3ff, oe = i >> 10 & 1;
        switch (xo & 0x1ff) {     /* XO form with OE */
        case 266: a = R(RA); b = R(RB); t = a + b; if (oe) setov(c, ((a ^ t) & (b ^ t)) >> 31); goto wd;
        case 10: a = R(RA); b = R(RB); q = (u64)a + b; goto addc;
        case 138: a = R(RA); b = R(RB); q = (u64)a + b + c->ca; goto addc;
        case 202: a = R(RA); b = 0; q = (u64)a + c->ca; goto addc;
        case 234: a = R(RA); b = 0xffffffff; q = (u64)a + b + c->ca; goto addc;
        case 40: a = ~R(RA); b = R(RB); t = a + b + 1; if (oe) setov(c, ((a ^ t) & (b ^ t)) >> 31); goto wd;
        case 8: a = ~R(RA); b = R(RB); q = (u64)a + b + 1; goto addc;
        case 136: a = ~R(RA); b = R(RB); q = (u64)a + b + c->ca; goto addc;
        case 200: a = ~R(RA); b = 0; q = (u64)a + c->ca; goto addc;
        case 232: a = ~R(RA); b = 0xffffffff; q = (u64)a + b + c->ca; goto addc;
        addc: t = q; c->ca = q >> 32; if (oe) setov(c, ((a ^ t) & (b ^ t)) >> 31); goto wd;
        case 104: a = R(RA); t = -a; if (oe) setov(c, a == 0x80000000); goto wd;
        case 235: { s64 p = (s64)(s32)R(RA) * (s32)R(RB); t = p; if (oe) setov(c, p != (s32)p); goto wd; }
        case 75: if (oe) break; t = ((s64)(s32)R(RA) * (s32)R(RB)) >> 32; goto wd;
        case 11: if (oe) break; t = ((u64)R(RA) * R(RB)) >> 32; goto wd;
        case 491: a = R(RA); b = R(RB); if (!b || (a == 0x80000000 && b == 0xffffffff)) { t = (s32)a < 0 ? 0xffffffff : 0; if (oe) setov(c, 1); } else { t = (s32)a / (s32)b; if (oe) setov(c, 0); } goto wd;
        case 459: a = R(RA); b = R(RB); if (!b) { t = 0; if (oe) setov(c, 1); } else { t = a / b; if (oe) setov(c, 0); } goto wd;
        wd: R(RD) = t; if (i & 1) cr0(c, t); goto next;
        }
        switch (xo) {
        case 0: a = R(RA); b = R(RB); crset(c, i >> 23 & 7, ((s32)a < (s32)b ? 8 : (s32)a > (s32)b ? 4 : 2) | c->so); break;
        case 32: a = R(RA); b = R(RB); crset(c, i >> 23 & 7, (a < b ? 8 : a > b ? 4 : 2) | c->so); break;
        case 4: a = R(RA); b = R(RB);
        trap: t = RD; if ((t & 16 && (s32)a < (s32)b) || (t & 8 && (s32)a > (s32)b) || (t & 4 && a == b) || (t & 2 && a < b) || (t & 1 && a > b)) EXIT(EX_TRAP); break;
        case 28: a = R(RD) & R(RB); goto wa;
        case 60: a = R(RD) & ~R(RB); goto wa;
        case 124: a = ~(R(RD) | R(RB)); goto wa;
        case 284: a = ~(R(RD) ^ R(RB)); goto wa;
        case 316: a = R(RD) ^ R(RB); goto wa;
        case 412: a = R(RD) | ~R(RB); goto wa;
        case 444: a = R(RD) | R(RB); goto wa;
        case 476: a = ~(R(RD) & R(RB)); goto wa;
        case 26: a = R(RD) ? __builtin_clz(R(RD)) : 32; goto wa;
        case 922: a = (s32)(s16)R(RD); goto wa;
        case 954: a = (s32)(signed char)R(RD); goto wa;
        case 24: b = R(RB) & 63; a = b > 31 ? 0 : R(RD) << b; goto wa;
        case 536: b = R(RB) & 63; a = b > 31 ? 0 : R(RD) >> b; goto wa;
        case 792: b = R(RB) & 63; goto sra;
        case 824: b = RB;
        sra: t = R(RD); if (b > 31) { a = (s32)t >> 31; c->ca = (s32)t < 0; } else { a = (s32)t >> b; c->ca = (s32)t < 0 && (t & ((1ull << b) - 1)); } goto wa;
        wa: R(RA) = a; if (i & 1) cr0(c, a); break;
        case 19: R(RD) = c->cr; break;
        case 144: { u32 m = 0, k; for (k = 0; k < 8; k++) if (i >> (12 + k) & 1) m |= 15u << (4 * k); c->cr = (c->cr & ~m) | (R(RD) & m); break; }
        case 512: crset(c, i >> 23 & 7, c->so << 3 | c->ov << 2 | c->ca << 1); c->so = c->ov = c->ca = 0; break;
        case 339: switch (RA | RB << 5) { case 1: R(RD) = get_xer(c); break; case 8: R(RD) = c->lr; break; case 9: R(RD) = c->ctr; break; case 256: R(RD) = c->vrsave; break;
                case 268: R(RD) = ppc_timebase(); break; case 269: R(RD) = ppc_timebase() >> 32; break; default: EXIT(EX_PRIV); } break;
        case 371: switch (RA | RB << 5) { case 268: R(RD) = ppc_timebase(); break; case 269: R(RD) = ppc_timebase() >> 32; break; default: EXIT(EX_ILLEGAL); } break;
        case 467: switch (RA | RB << 5) { case 1: set_xer(c, R(RD)); break; case 8: c->lr = R(RD); break; case 9: c->ctr = R(RD); break; case 256: c->vrsave = R(RD); break; default: EXIT(EX_PRIV); } break;
        case 83: case 146: case 210: case 242: case 306: case 566: case 595: case 659: case 370: EXIT(EX_PRIV);
        case 54: case 86: case 246: case 278: case 470: case 598: case 854: case 758: break;    /* cache hints, sync, eieio */
        case 982: c->exinfo = RA0 + R(RB); c->pc = npc; EXIT(EX_ICBI);
        case 1014: ea = (RA0 + R(RB)) & ~31; memset(M(ea), 0, 32); break;
        case 20: ea = RA0 + R(RB); c->res_addr = ea; c->res_val = *(volatile u32 *)M(ea); c->res_on = 1; R(RD) = __builtin_bswap32(c->res_val); break;
        case 150: ea = RA0 + R(RB); t = 0; if (c->res_on && c->res_addr == ea) t = __sync_bool_compare_and_swap((u32 *)M(ea), c->res_val, __builtin_bswap32(R(RD))); c->res_on = 0; crset(c, 0, t << 1 | c->so); break;
        case 23: R(RD) = L32(RA0 + R(RB)); break;
        case 55: ea = R(RA) + R(RB); t = L32(ea); R(RA) = ea; R(RD) = t; break;
        case 87: R(RD) = L8(RA0 + R(RB)); break;
        case 119: ea = R(RA) + R(RB); t = L8(ea); R(RA) = ea; R(RD) = t; break;
        case 279: R(RD) = L16(RA0 + R(RB)); break;
        case 311: ea = R(RA) + R(RB); t = L16(ea); R(RA) = ea; R(RD) = t; break;
        case 343: R(RD) = (s32)(s16)L16(RA0 + R(RB)); break;
        case 375: ea = R(RA) + R(RB); t = (s32)(s16)L16(ea); R(RA) = ea; R(RD) = t; break;
        case 534: R(RD) = *(volatile u32 *)M(RA0 + R(RB)); break;
        case 790: R(RD) = *(volatile u16 *)M(RA0 + R(RB)); break;
        case 151: S32(RA0 + R(RB), R(RD)); break;
        case 183: ea = R(RA) + R(RB); S32(ea, R(RD)); R(RA) = ea; break;
        case 215: S8(RA0 + R(RB), R(RD)); break;
        case 247: ea = R(RA) + R(RB); S8(ea, R(RD)); R(RA) = ea; break;
        case 407: S16(RA0 + R(RB), R(RD)); break;
        case 439: ea = R(RA) + R(RB); S16(ea, R(RD)); R(RA) = ea; break;
        case 662: *(volatile u32 *)M(RA0 + R(RB)) = R(RD); break;
        case 918: *(volatile u16 *)M(RA0 + R(RB)) = R(RD); break;
        case 533: ea = RA0 + R(RB); t = c->xer & 127; goto lsw;
        case 597: ea = RA0; t = RB ? RB : 32;
        lsw: { int r = RD, k = 0; while (t) { if (!k) R(r) = 0; R(r) |= (u32)L8(ea) << (24 - 8 * k); ea++; t--; if (++k == 4) { k = 0; r = (r + 1) & 31; } } } break;
        case 661: ea = RA0 + R(RB); t = c->xer & 127; goto stsw;
        case 725: ea = RA0; t = RB ? RB : 32;
        stsw: { int r = RD, k = 0; while (t) { S8(ea, R(r) >> (24 - 8 * k)); ea++; t--; if (++k == 4) { k = 0; r = (r + 1) & 31; } } } break;
        case 535: FD.d = f2d_load(L32(RA0 + R(RB))); break;
        case 567: ea = R(RA) + R(RB); FD.d = f2d_load(L32(ea)); R(RA) = ea; break;
        case 599: FD.u = L64(RA0 + R(RB)); break;
        case 631: ea = R(RA) + R(RB); FD.u = L64(ea); R(RA) = ea; break;
        case 663: S32(RA0 + R(RB), ppc_d2f(FD.u)); break;
        case 695: ea = R(RA) + R(RB); S32(ea, ppc_d2f(FD.u)); R(RA) = ea; break;
        case 727: S64(RA0 + R(RB), FD.u); break;
        case 759: ea = R(RA) + R(RB); S64(ea, FD.u); R(RA) = ea; break;
        case 983: S32(RA0 + R(RB), (u32)FD.u); break;
        default: if (ppc_vecmem(c, i)) break; EXIT(EX_ILLEGAL);
        }
        break; }
    case 32: R(RD) = L32(RA0 + SI); break;
    case 33: ea = R(RA) + SI; t = L32(ea); R(RA) = ea; R(RD) = t; break;
    case 34: R(RD) = L8(RA0 + SI); break;
    case 35: ea = R(RA) + SI; t = L8(ea); R(RA) = ea; R(RD) = t; break;
    case 36: S32(RA0 + SI, R(RD)); break;
    case 37: ea = R(RA) + SI; S32(ea, R(RD)); R(RA) = ea; break;
    case 38: S8(RA0 + SI, R(RD)); break;
    case 39: ea = R(RA) + SI; S8(ea, R(RD)); R(RA) = ea; break;
    case 40: R(RD) = L16(RA0 + SI); break;
    case 41: ea = R(RA) + SI; t = L16(ea); R(RA) = ea; R(RD) = t; break;
    case 42: R(RD) = (s32)(s16)L16(RA0 + SI); break;
    case 43: ea = R(RA) + SI; t = (s32)(s16)L16(ea); R(RA) = ea; R(RD) = t; break;
    case 44: S16(RA0 + SI, R(RD)); break;
    case 45: ea = R(RA) + SI; S16(ea, R(RD)); R(RA) = ea; break;
    case 46: { u32 k; ea = RA0 + SI; for (k = RD; k < 32; k++, ea += 4) { t = L32(ea); if (k != RA || k == 31) R(k) = t; } break; }
    case 47: { u32 k; ea = RA0 + SI; for (k = RD; k < 32; k++, ea += 4) S32(ea, R(k)); break; }
    case 48: FD.d = f2d_load(L32(RA0 + SI)); break;
    case 49: ea = R(RA) + SI; FD.d = f2d_load(L32(ea)); R(RA) = ea; break;
    case 50: FD.u = L64(RA0 + SI); break;
    case 51: ea = R(RA) + SI; FD.u = L64(ea); R(RA) = ea; break;
    case 52: S32(RA0 + SI, ppc_d2f(FD.u)); break;
    case 53: ea = R(RA) + SI; S32(ea, ppc_d2f(FD.u)); R(RA) = ea; break;
    case 54: S64(RA0 + SI, FD.u); break;
    case 55: ea = R(RA) + SI; S64(ea, FD.u); R(RA) = ea; break;
    case 59: case 63: {
        int s = i >> 26 == 59; double x, y, z;
        switch (i >> 1 & 31) {
        case 18: x = FA; y = FB; FIN(x / y, x, y, 0., s); goto next;
        case 20: x = FA; y = FB; FIN(x - y, x, y, 0., s); goto next;
        case 21: x = FA; y = FB; FIN(x + y, x, y, 0., s); goto next;
        case 25: x = FA; y = FC; FIN(x * y, x, 0., y, s); goto next;
        case 28: x = FA; y = FB; z = FC; FIN(madd(x, z, -y), x, y, z, s); goto next;
        case 29: x = FA; y = FB; z = FC; FIN(madd(x, z, y), x, y, z, s); goto next;
        case 30: case 31: x = FA; y = FB; z = FC; { double r = madd(x, z, i >> 1 & 1 ? y : -y); r = nanfix(r, x, y, z); if (s) r = (float)r; if (!isnan64(r)) r = -r; FD.d = r; fprf(c, r); if (i & 1) cr1(c); } goto next;
        case 24: if (!s) break; x = FB; FIN(1.0 / x, x, x, x, 1); goto next;
        case 23: if (s) break; x = FA; FD.u = x >= 0. ? c->f[RC].u : c->f[RB].u; if (i & 1) cr1(c); goto next;
        case 26: if (s) break; x = FB; FIN(1.0 / sqrt(x), x, x, x, 0); goto next;
        case 22: EXIT(EX_ILLEGAL);
        }
        if (s) EXIT(EX_ILLEGAL);
        switch (i >> 1 & 0x3ff) {
        case 0: case 32: fcmp(c, i); break;
        case 12: { double b_ = FB; double r = isnan64(b_) ? f2d_load(ppc_d2f(((fpr_t){qnan(b_)}).u)) : (double)(float)b_; FD.d = r; fprf(c, r); if (i & 1) cr1(c); break; }
        case 14: case 15: q = 0xfff8000000000000ull | fctiw(c, FB, i >> 1 & 1); FD.u = q; if (i & 1) cr1(c); break;
        case 40: FD.u = c->f[RB].u ^ 1ull << 63; if (i & 1) cr1(c); break;
        case 72: FD.u = c->f[RB].u; if (i & 1) cr1(c); break;
        case 136: FD.u = c->f[RB].u | 1ull << 63; if (i & 1) cr1(c); break;
        case 264: FD.u = c->f[RB].u & ~(1ull << 63); if (i & 1) cr1(c); break;
        case 583: FD.u = 0xfff8000000000000ull | c->fpscr; if (i & 1) cr1(c); break;
        case 711: { u32 m = 0, k; for (k = 0; k < 8; k++) if (i >> (17 + k) & 1) m |= 15u << (4 * k); c->fpscr = (c->fpscr & ~m) | ((u32)c->f[RB].u & m); ppc_set_rounding(c); if (i & 1) cr1(c); break; }
        case 134: { int f = i >> 23 & 7; c->fpscr = (c->fpscr & ~(15u << (28 - 4 * f))) | (i >> 12 & 15) << (28 - 4 * f); ppc_set_rounding(c); if (i & 1) cr1(c); break; }
        case 38: c->fpscr |= 0x80000000u >> RD; ppc_set_rounding(c); if (i & 1) cr1(c); break;
        case 70: c->fpscr &= ~(0x80000000u >> RD); ppc_set_rounding(c); if (i & 1) cr1(c); break;
        case 64: { int f = i >> 18 & 7; u32 v = c->fpscr >> (28 - 4 * f) & 15; crset(c, i >> 23 & 7, v); c->fpscr &= ~((15u << (28 - 4 * f)) & 0x9ff80700u); break; }
        default: EXIT(EX_ILLEGAL);
        }
        break; }
    default: EXIT(EX_ILLEGAL);
    }
next:
    c->pc = npc;
}
#ifdef PROFILE
u64 prof_op[2048 + 64], prof_reg[32], prof_blk, prof_ind; static void prof(ppc *c, u32 i) { u32 o = i >> 26; prof_op[o == 31 ? 64 + (i >> 1 & 1023) : o == 19 || o == 63 ? (o == 19 ? 64 + 1024 : 64 + 1024 + 512) + (i >> 1 & 511) : o]++;
    if (o >= 48 || o == 16 || o == 18 || o == 19) { if (o >= 48 && o < 56) prof_reg[RA]++; return; } prof_reg[RD]++; prof_reg[RA]++; if (o == 31 || o == 23) prof_reg[RB]++; }
#endif
u32 dbg_pc[8]; void (*dbg_brk)(ppc *);
u32 dbg_addr, dbg_val, dbg_ring[256]; int dbg_pos; void (*dbg_hit)(ppc *, u32 pc);     /* debugging: stop when a halfword gets a value */
void ppc_run(ppc *c, u64 max)
{
    static u32 old; _mm_setcsr(c->mxcsr_ppc);
    while (max--) {
        u32 pc = c->pc;
        if (dbg_pc[0]) { int i; for (i = 0; dbg_pc[i]; i++) if (pc == dbg_pc[i]) dbg_brk(c); }
#ifdef PROFILE
        prof(c, L32(pc)); if (pc >= 0x68000000 && pc < 0x68100000) prof_ind++;
#endif
        ppc_step1(c); c->icount++;
#ifdef PROFILE
        if (c->pc != pc + 4) prof_blk++;
#endif
        if (dbg_addr) { u32 v = L16(dbg_addr); if (v != old) { old = v; if (v == dbg_val) dbg_hit(c, pc); } }
        if (c->ex) return;
        if (c->pc != pc + 4) {
            if (dbg_addr) dbg_ring[dbg_pos++ & 255] = c->pc;
            if (*c->pollp) { c->ex = EX_POLL; return; }
            if (c->pc >= 0x40000000 && ppc_is_host(c, c->pc)) { c->ex = EX_HOST; return; }
        }
    }
    c->ex = EX_STOP;
}
#ifndef HAVE_JIT
void ppc_run_fast(ppc *c, u64 max) { ppc_run(c, max); }
void jit_sync(ppc *c) { }
int jit_fault(ppc *c, u64 rip, const u64 *regs) { return 0; }
void jit_invalidate(u32 a, u32 n) { }
void jit_flush_all(void) { }
#endif
