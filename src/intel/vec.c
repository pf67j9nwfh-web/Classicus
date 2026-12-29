/* Classicus engine: AltiVec, the G4's vector unit.
   A vector register is kept with its bytes in reverse order, so that its elements (8, 16, 32 bits) are ordinary little-endian
   numbers and SSE instructions work on them; element k as the PowerPC counts is then at N-1-k. Needs SSSE3 (every Core 2). */
#include "ppc.h"
#include <math.h>
#include <string.h>
#ifdef __SSSE3__
#include <tmmintrin.h>
#else       /* the 32-bit engine: a Core Duo has SSE3 */
#include <emmintrin.h>
#endif
typedef union { __m128i m; __m128 p; u8 b[16]; u16 h[8]; u32 w[4]; signed char sb[16]; s16 sh[8]; s32 sw[4]; float f[4]; u64 d[2]; } vec;
#define B(v, k) (v).b[15 - (k)]
#define H(v, k) (v).h[7 - (k)]
#define W(v, k) (v).w[3 - (k)]
#define SB(v, k) (v).sb[15 - (k)]
#define SHW(v, k) (v).sh[7 - (k)]
#define SW(v, k) (v).sw[3 - (k)]
#define LD(n) _mm_loadu_si128((__m128i *)&c->v[n])
#define FORB for (k = 0; k < 16; k++)
#define FORH for (k = 0; k < 8; k++)
#define FORW for (k = 0; k < 4; k++)
static inline s32 sat(ppc *c, s64 v, s64 lo, s64 hi) { if (v < lo) { c->vscr |= 1; return (s32)lo; } if (v > hi) { c->vscr |= 1; return (s32)hi; } return (s32)v; }
#define SAT(v, lo, hi) sat(c, v, lo, hi)
static inline u32 qn(u32 a, u32 r) { return a | 0x400000; }
static inline int nan_(u32 u) { return (u & 0x7fffffff) > 0x7f800000; }
static inline u32 dz(u32 u) { return u & 0x7f800000 ? u : u & 0x80000000; }        /* small numbers count as zero, in and out (VSCR NJ, as Mac OS sets it) */
static __m128 dzv(__m128 x) { __m128i e = _mm_and_si128((__m128i)x, _mm_set1_epi32(0x7f800000)); __m128i z = _mm_cmpeq_epi32(e, _mm_setzero_si128()); return (__m128)_mm_andnot_si128(_mm_and_si128(z, _mm_set1_epi32(0x7fffffff)), (__m128i)x); }
#define NJ (c->vscr & 0x10000)
#define IN(x) (NJ ? dzv(x) : (x))
/* the result, with the PowerPC's idea of which NaN it is when it is one */
static __m128 nanfix(__m128 r, __m128 a, __m128 b, __m128 z)
{
    vec R, A, B_, Z; int k; if (!_mm_movemask_ps(_mm_cmpunord_ps(r, r))) return r;
    R.p = r; A.p = a; B_.p = b; Z.p = z;
    FORW if (nan_(R.w[k])) R.w[k] = nan_(A.w[k]) ? A.w[k] | 0x400000 : nan_(B_.w[k]) ? B_.w[k] | 0x400000 : nan_(Z.w[k]) ? Z.w[k] | 0x400000 : 0x7fc00000;
    return R.p;
}
static __m128 madd(__m128 a, __m128 z, __m128 b)    /* a*z+b with one rounding (nearly always: via double) */
{
    __m128d l = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(a), _mm_cvtps_pd(z)), _mm_cvtps_pd(b)); __m128 a2 = _mm_movehl_ps(a, a), z2 = _mm_movehl_ps(z, z), b2 = _mm_movehl_ps(b, b);
    __m128d h = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(a2), _mm_cvtps_pd(z2)), _mm_cvtps_pd(b2)); return _mm_movelh_ps(_mm_cvtpd_ps(l), _mm_cvtpd_ps(h));
}
#ifndef __SSSE3__
static __m128i perm(__m128i a, __m128i b, __m128i s) { __m128i t[2], r; int k; const u8 *p = (u8 *)t, *q = (u8 *)&s; t[0] = b; t[1] = a; FORB ((u8 *)&r)[k] = p[~q[k] & 31]; return r; }
static __m128i rev(__m128i x) { x = _mm_shuffle_epi32(_mm_shufflehi_epi16(_mm_shufflelo_epi16(x, 0x1b), 0x1b), 0x4e); return _mm_or_si128(_mm_slli_epi16(x, 8), _mm_srli_epi16(x, 8)); }
#define _mm_shuffle_epi8(x, s) rev(x)       /* only used for that */
#else
static __m128i perm(__m128i a, __m128i b, __m128i s)
{
    __m128i v = _mm_andnot_si128(s, _mm_set1_epi8(31)), k = _mm_set1_epi8(0x70);
    return _mm_or_si128(_mm_shuffle_epi8(b, _mm_add_epi8(v, k)), _mm_shuffle_epi8(a, _mm_add_epi8(_mm_xor_si128(v, _mm_set1_epi8(16)), k)));
}
#endif
const u8 ppc_vrev[16] = { 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0 };
void (*ppc_cr6)(ppc *, u32);
static void cr6(ppc *c, __m128i r) { int m = _mm_movemask_epi8(r); u32 n = m == 0xffff ? 8 : !m ? 2 : 0; if (c->crmode) ppc_cr6(c, n); else c->cr = (c->cr & ~0xf0u) | n << 4; }
static u32 rfi(double x, int mode) { double r = mode == 0 ? nearbyint(x) : mode == 1 ? trunc(x) : mode == 2 ? ceil(x) : floor(x); float f = (float)r; u32 u; if (r == 0) f = copysignf(0, (float)x); memcpy(&u, &f, 4); return u; }

/* opcode 4; 0: no such instruction */
int ppc_vec(ppc *c, u32 i)
{
    int D = i >> 21 & 31, A = i >> 16 & 31, B_ = i >> 11 & 31, C = i >> 6 & 31, k, j; vec a, b, z, r; u32 xo = i & 0x7ff;
    a.m = LD(A); b.m = LD(B_); r.m = _mm_setzero_si128();
    if ((i & 0x3f) >= 32) {
        z.m = LD(C);
        switch (i & 0x3f) {
        case 32: FORH r.sh[k] = SAT((((s32)a.sh[k] * b.sh[k]) >> 15) + z.sh[k], -32768, 32767); break;               /* vmhaddshs */
        case 33: FORH r.sh[k] = SAT((((s32)a.sh[k] * b.sh[k] + 0x4000) >> 15) + z.sh[k], -32768, 32767); break;      /* vmhraddshs */
        case 34: r.m = _mm_add_epi16(_mm_mullo_epi16(a.m, b.m), z.m); break;                                          /* vmladduhm */
        case 36: FORW { u32 s = z.w[k]; for (j = 0; j < 4; j++) s += a.b[4*k+j] * b.b[4*k+j]; r.w[k] = s; } break;    /* vmsumubm */
        case 37: FORW { u32 s = z.w[k]; for (j = 0; j < 4; j++) s += a.sb[4*k+j] * b.b[4*k+j]; r.w[k] = s; } break;   /* vmsummbm */
        case 38: FORW r.w[k] = z.w[k] + (u32)a.h[2*k] * b.h[2*k] + (u32)a.h[2*k+1] * b.h[2*k+1]; break;               /* vmsumuhm */
        case 39: FORW { u64 s = (u64)z.w[k] + (u64)((u32)a.h[2*k] * b.h[2*k]) + (u32)a.h[2*k+1] * b.h[2*k+1]; if (s > 0xffffffffull) { s = 0xffffffff; c->vscr |= 1; } r.w[k] = (u32)s; } break;
        case 40: r.m = _mm_add_epi32(_mm_madd_epi16(a.m, b.m), z.m); break;                                           /* vmsumshm */
        case 41: FORW r.sw[k] = SAT((s64)z.sw[k] + (s64)a.sh[2*k] * b.sh[2*k] + (s64)a.sh[2*k+1] * b.sh[2*k+1], -2147483648ll, 2147483647ll); break;
        case 42: r.m = _mm_or_si128(_mm_and_si128(z.m, b.m), _mm_andnot_si128(z.m, a.m)); break;                      /* vsel */
        case 43: r.m = perm(a.m, b.m, z.m); break;
        case 44: r.m = perm(a.m, b.m, _mm_add_epi8(_mm_setr_epi8(15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0), _mm_set1_epi8(C & 15))); break;      /* vsldoi */
        case 46: { __m128 x = IN(a.p), y = IN(b.p), w = IN(z.p), q; q = madd(x, w, y); r.p = nanfix(IN(q), x, y, w); } break;       /* vmaddfp: a*c+b */
        case 47: { __m128 x = IN(a.p), y = IN(b.p), w = IN(z.p), q, s = (__m128)_mm_set1_epi32(0x80000000); q = madd(x, w, _mm_xor_ps(y, s)); q = _mm_xor_ps(IN(q), s); r.p = nanfix(q, x, y, w); } break;
        default: return 0;
        }
        _mm_storeu_si128((__m128i *)&c->v[D], r.m); return 1;
    }
    if ((i & 0x3f) == 6 || (i & 0x3f) == 7) {     /* compares */
        __m128i s8 = _mm_set1_epi8(-128), s16_ = _mm_set1_epi16(-32768), s32_ = _mm_set1_epi32(0x80000000);
        switch (i & 0x3ff) {
        case 6: r.m = _mm_cmpeq_epi8(a.m, b.m); break; case 70: r.m = _mm_cmpeq_epi16(a.m, b.m); break; case 134: r.m = _mm_cmpeq_epi32(a.m, b.m); break;
        case 198: r.m = (__m128i)_mm_cmpeq_ps(IN(a.p), IN(b.p)); break; case 454: r.m = (__m128i)_mm_cmpge_ps(IN(a.p), IN(b.p)); break; case 710: r.m = (__m128i)_mm_cmpgt_ps(IN(a.p), IN(b.p)); break;
        case 518: r.m = _mm_cmpgt_epi8(_mm_xor_si128(a.m, s8), _mm_xor_si128(b.m, s8)); break; case 582: r.m = _mm_cmpgt_epi16(_mm_xor_si128(a.m, s16_), _mm_xor_si128(b.m, s16_)); break;
        case 646: r.m = _mm_cmpgt_epi32(_mm_xor_si128(a.m, s32_), _mm_xor_si128(b.m, s32_)); break;
        case 774: r.m = _mm_cmpgt_epi8(a.m, b.m); break; case 838: r.m = _mm_cmpgt_epi16(a.m, b.m); break; case 902: r.m = _mm_cmpgt_epi32(a.m, b.m); break;
        case 966: { vec x, y; int any = 0; x.p = IN(a.p); y.p = IN(b.p); FORW { u32 q = (x.f[k] <= y.f[k] ? 0 : 0x80000000) | (x.f[k] >= -y.f[k] ? 0 : 0x40000000); r.w[k] = q; any |= q != 0; }      /* vcmpbfp */
            _mm_storeu_si128((__m128i *)&c->v[D], r.m); if (i & 0x400) { u32 n = any ? 0 : 2; if (c->crmode) ppc_cr6(c, n); else c->cr = (c->cr & ~0xf0u) | n << 4; } return 1; }
        default: return 0;
        }
        _mm_storeu_si128((__m128i *)&c->v[D], r.m); if (i & 0x400) cr6(c, r.m); return 1;
    }
    switch (xo) {
    case 0: r.m = _mm_add_epi8(a.m, b.m); break; case 64: r.m = _mm_add_epi16(a.m, b.m); break; case 128: r.m = _mm_add_epi32(a.m, b.m); break;
    case 384: FORW r.w[k] = a.w[k] + b.w[k] < a.w[k]; break;                        /* vaddcuw */
    case 512: FORB r.b[k] = SAT(a.b[k] + b.b[k], 0, 255); break; case 576: FORH r.h[k] = SAT(a.h[k] + b.h[k], 0, 65535); break;
    case 640: FORW { u64 s = (u64)a.w[k] + b.w[k]; if (s >> 32) { s = 0xffffffff; c->vscr |= 1; } r.w[k] = (u32)s; } break;
    case 768: FORB r.sb[k] = SAT(a.sb[k] + b.sb[k], -128, 127); break; case 832: FORH r.sh[k] = SAT(a.sh[k] + b.sh[k], -32768, 32767); break; case 896: FORW r.sw[k] = SAT((s64)a.sw[k] + b.sw[k], -2147483648ll, 2147483647ll); break;
    case 1024: r.m = _mm_sub_epi8(a.m, b.m); break; case 1088: r.m = _mm_sub_epi16(a.m, b.m); break; case 1152: r.m = _mm_sub_epi32(a.m, b.m); break;
    case 1408: FORW r.w[k] = a.w[k] >= b.w[k]; break;                               /* vsubcuw */
    case 1536: FORB r.b[k] = SAT(a.b[k] - b.b[k], 0, 255); break; case 1600: FORH r.h[k] = SAT(a.h[k] - b.h[k], 0, 65535); break;
    case 1664: FORW { if (a.w[k] < b.w[k]) { r.w[k] = 0; c->vscr |= 1; } else r.w[k] = a.w[k] - b.w[k]; } break;
    case 1792: FORB r.sb[k] = SAT(a.sb[k] - b.sb[k], -128, 127); break; case 1856: FORH r.sh[k] = SAT(a.sh[k] - b.sh[k], -32768, 32767); break; case 1920: FORW r.sw[k] = SAT((s64)a.sw[k] - b.sw[k], -2147483648ll, 2147483647ll); break;
    case 2: r.m = _mm_max_epu8(a.m, b.m); break; case 66: FORH r.h[k] = a.h[k] > b.h[k] ? a.h[k] : b.h[k]; break; case 130: FORW r.w[k] = a.w[k] > b.w[k] ? a.w[k] : b.w[k]; break;
    case 258: FORB r.sb[k] = a.sb[k] > b.sb[k] ? a.sb[k] : b.sb[k]; break; case 322: r.m = _mm_max_epi16(a.m, b.m); break; case 386: FORW r.sw[k] = a.sw[k] > b.sw[k] ? a.sw[k] : b.sw[k]; break;
    case 514: r.m = _mm_min_epu8(a.m, b.m); break; case 578: FORH r.h[k] = a.h[k] < b.h[k] ? a.h[k] : b.h[k]; break; case 642: FORW r.w[k] = a.w[k] < b.w[k] ? a.w[k] : b.w[k]; break;
    case 770: FORB r.sb[k] = a.sb[k] < b.sb[k] ? a.sb[k] : b.sb[k]; break; case 834: r.m = _mm_min_epi16(a.m, b.m); break; case 898: FORW r.sw[k] = a.sw[k] < b.sw[k] ? a.sw[k] : b.sw[k]; break;
    case 1026: r.m = _mm_avg_epu8(a.m, b.m); break; case 1090: r.m = _mm_avg_epu16(a.m, b.m); break; case 1154: FORW r.w[k] = (u32)(((u64)a.w[k] + b.w[k] + 1) >> 1); break;
    case 1282: FORB r.sb[k] = (a.sb[k] + b.sb[k] + 1) >> 1; break; case 1346: FORH r.sh[k] = (a.sh[k] + b.sh[k] + 1) >> 1; break; case 1410: FORW r.sw[k] = (s32)(((s64)a.sw[k] + b.sw[k] + 1) >> 1); break;
    case 4: FORB r.b[k] = a.b[k] << (b.b[k] & 7) | a.b[k] >> (8 - (b.b[k] & 7)); break; case 68: FORH r.h[k] = a.h[k] << (b.h[k] & 15) | a.h[k] >> (16 - (b.h[k] & 15)); break;
    case 132: FORW { int n = b.w[k] & 31; r.w[k] = n ? a.w[k] << n | a.w[k] >> (32 - n) : a.w[k]; } break;
    case 260: FORB r.b[k] = a.b[k] << (b.b[k] & 7); break; case 324: FORH r.h[k] = a.h[k] << (b.h[k] & 15); break; case 388: FORW r.w[k] = a.w[k] << (b.w[k] & 31); break;
    case 516: FORB r.b[k] = a.b[k] >> (b.b[k] & 7); break; case 580: FORH r.h[k] = a.h[k] >> (b.h[k] & 15); break; case 644: FORW r.w[k] = a.w[k] >> (b.w[k] & 31); break;
    case 772: FORB r.sb[k] = a.sb[k] >> (b.b[k] & 7); break; case 836: FORH r.sh[k] = a.sh[k] >> (b.h[k] & 15); break; case 900: FORW r.sw[k] = a.sw[k] >> (b.w[k] & 31); break;
    case 452: { int n = b.b[0] & 7; r.d[1] = n ? a.d[1] << n | a.d[0] >> (64 - n) : a.d[1]; r.d[0] = a.d[0] << n; } break;          /* vsl */
    case 708: { int n = b.b[0] & 7; r.d[0] = n ? a.d[0] >> n | a.d[1] << (64 - n) : a.d[0]; r.d[1] = a.d[1] >> n; } break;          /* vsr */
    case 1036: { int n = b.b[0] >> 3 & 15; FORB B(r, k) = k + n < 16 ? B(a, k + n) : 0; } break;                                     /* vslo */
    case 1100: { int n = b.b[0] >> 3 & 15; FORB B(r, k) = k - n >= 0 ? B(a, k - n) : 0; } break;                                     /* vsro */
    case 520: FORH H(r, k) = B(a, 2*k) * B(b, 2*k); break; case 584: FORW W(r, k) = (u32)H(a, 2*k) * H(b, 2*k); break;                   /* vmule */
    case 776: FORH SHW(r, k) = SB(a, 2*k) * SB(b, 2*k); break; case 840: FORW SW(r, k) = SHW(a, 2*k) * SHW(b, 2*k); break;
    case 8: FORH H(r, k) = B(a, 2*k+1) * B(b, 2*k+1); break; case 72: FORW W(r, k) = (u32)H(a, 2*k+1) * H(b, 2*k+1); break;             /* vmulo */
    case 264: FORH SHW(r, k) = SB(a, 2*k+1) * SB(b, 2*k+1); break; case 328: FORW SW(r, k) = SHW(a, 2*k+1) * SHW(b, 2*k+1); break;
    default: goto more;
    }
    goto done;
more:
    switch (xo) {
    case 10: { __m128 x = IN(a.p), y = IN(b.p); r.p = nanfix(IN(_mm_add_ps(x, y)), x, y, x); } break; case 74: { __m128 x = IN(a.p), y = IN(b.p); r.p = nanfix(IN(_mm_sub_ps(x, y)), x, y, x); } break;
    case 1034: case 1098: { vec x, y; x.p = IN(a.p); y.p = IN(b.p); FORW { u32 p = x.w[k], q = y.w[k]; if (nan_(p)) r.w[k] = p | 0x400000; else if (nan_(q)) r.w[k] = q | 0x400000;      /* vmaxfp vminfp */
        else if (x.f[k] == y.f[k]) r.w[k] = xo == 1034 ? p & q : p | q; else r.w[k] = (x.f[k] > y.f[k]) == (xo == 1034) ? p : q; } } break;
    case 266: { __m128 y = IN(b.p); r.p = nanfix(IN(_mm_div_ps(_mm_set1_ps(1), y)), y, y, y); } break;                                /* vrefp */
    case 330: { __m128 y = IN(b.p); r.p = nanfix(_mm_div_ps(_mm_set1_ps(1), _mm_sqrt_ps(y)), y, y, y); } break;                       /* vrsqrtefp */
    case 394: { vec y; y.p = IN(b.p); FORW { if (nan_(y.w[k])) r.w[k] = y.w[k] | 0x400000; else { r.f[k] = (float)pow(2.0, y.f[k]); if (NJ) r.w[k] = dz(r.w[k]); } } } break;           /* vexptefp */
    case 458: { vec y; y.p = IN(b.p); FORW { if (nan_(y.w[k])) r.w[k] = y.w[k] | 0x400000; else if (y.f[k] == 0) r.w[k] = 0xff800000; else if (y.f[k] < 0) r.w[k] = 0x7fc00000; else r.f[k] = (float)log2(y.f[k]); } } break;
    case 522: case 586: case 650: case 714: { vec y; y.p = IN(b.p); FORW { if (nan_(y.w[k])) r.w[k] = y.w[k] | 0x400000; else if ((y.w[k] & 0x7fffffff) >= 0x4b000000) r.w[k] = y.w[k]; else r.w[k] = rfi(y.f[k], (xo - 522) >> 6); } } break;     /* vrfin iz ip im */
    case 778: FORW r.f[k] = (float)((double)b.w[k] * (1.0 / (1u << A))); break; case 842: FORW r.f[k] = (float)((double)b.sw[k] * (1.0 / (1u << A))); break;                                /* vcfux vcfsx */
    case 906: case 970: FORW { double q; if (nan_(b.w[k])) { r.w[k] = 0; continue; } q = trunc((double)b.f[k] * (1u << A));                                                  /* vctuxs vctsxs */
        if (xo == 906) { if (q < 0) { q = 0; c->vscr |= 1; } else if (q > 4294967295.0) { q = 4294967295.0; c->vscr |= 1; } r.w[k] = (u32)(u64)q; } else { if (q < -2147483648.0) { q = -2147483648.0; c->vscr |= 1; } else if (q > 2147483647.0) { q = 2147483647.0; c->vscr |= 1; } r.sw[k] = (s32)q; } } break;
    case 12: r.m = _mm_unpackhi_epi8(b.m, a.m); break; case 76: r.m = _mm_unpackhi_epi16(b.m, a.m); break; case 140: r.m = _mm_unpackhi_epi32(b.m, a.m); break;         /* vmrgh */
    case 268: r.m = _mm_unpacklo_epi8(b.m, a.m); break; case 332: r.m = _mm_unpacklo_epi16(b.m, a.m); break; case 396: r.m = _mm_unpacklo_epi32(b.m, a.m); break;      /* vmrgl */
    case 524: r.m = _mm_set1_epi8(B(b, A & 15)); break; case 588: r.m = _mm_set1_epi16(H(b, A & 7)); break; case 652: r.m = _mm_set1_epi32(W(b, A & 3)); break;           /* vsplt */
    case 780: r.m = _mm_set1_epi8((s32)(A << 27) >> 27); break; case 844: r.m = _mm_set1_epi16((s32)(A << 27) >> 27); break; case 908: r.m = _mm_set1_epi32((s32)(A << 27) >> 27); break;
    case 14: FORB B(r, k) = k < 8 ? H(a, k) : H(b, k - 8); break; case 78: FORH H(r, k) = k < 4 ? W(a, k) : W(b, k - 4); break;                                                /* vpkuhum vpkuwum */
    case 142: FORB B(r, k) = SAT(k < 8 ? H(a, k) : H(b, k - 8), 0, 255); break; case 206: FORH H(r, k) = SAT(k < 4 ? W(a, k) : W(b, k - 4), 0, 65535); break;                   /* vpkuhus vpkuwus */
    case 270: FORB B(r, k) = SAT(k < 8 ? SHW(a, k) : SHW(b, k - 8), 0, 255); break; case 334: FORH H(r, k) = SAT(k < 4 ? SW(a, k) : SW(b, k - 4), 0, 65535); break;             /* vpkshus vpkswus */
    case 398: FORB SB(r, k) = SAT(k < 8 ? SHW(a, k) : SHW(b, k - 8), -128, 127); break; case 462: FORH SHW(r, k) = SAT(k < 4 ? SW(a, k) : SW(b, k - 4), -32768, 32767); break;  /* vpkshss vpkswss */
    case 782: FORH { u32 q = k < 4 ? W(a, k) : W(b, k - 4); H(r, k) = (q >> 24 & 1) << 15 | (q >> 19 & 31) << 10 | (q >> 11 & 31) << 5 | (q >> 3 & 31); } break;                   /* vpkpx */
    case 526: FORH SHW(r, k) = SB(b, k); break; case 590: FORW SW(r, k) = SHW(b, k); break; case 654: FORH SHW(r, k) = SB(b, k + 8); break; case 718: FORW SW(r, k) = SHW(b, k + 4); break;     /* vupk */
    case 846: case 974: FORW { u32 q = H(b, xo == 846 ? k : k + 4); W(r, k) = (q >> 15 ? 0xff000000 : 0) | (q >> 10 & 31) << 16 | (q >> 5 & 31) << 8 | (q & 31); } break;         /* vupkhpx vupklpx */
    case 1028: r.m = _mm_and_si128(a.m, b.m); break; case 1092: r.m = _mm_andnot_si128(b.m, a.m); break; case 1156: r.m = _mm_or_si128(a.m, b.m); break; case 1220: r.m = _mm_xor_si128(a.m, b.m); break;
    case 1284: r.m = _mm_xor_si128(_mm_or_si128(a.m, b.m), _mm_set1_epi32(-1)); break;
    case 1540: W(r, 3) = c->vscr; break;                                             /* mfvscr */
    case 1604: c->vscr = W(b, 3) & 0x10001; return 1;                                /* mtvscr */
    case 1544: FORW { u64 s = W(b, k); for (j = 0; j < 4; j++) s += B(a, 4*k+j); if (s >> 32) { s = 0xffffffff; c->vscr |= 1; } W(r, k) = (u32)s; } break;                         /* vsum4ubs */
    case 1800: FORW { s64 s = SW(b, k); for (j = 0; j < 4; j++) s += SB(a, 4*k+j); SW(r, k) = SAT(s, -2147483648ll, 2147483647ll); } break;                                       /* vsum4sbs */
    case 1608: FORW SW(r, k) = SAT((s64)SW(b, k) + SHW(a, 2*k) + SHW(a, 2*k+1), -2147483648ll, 2147483647ll); break;                                                              /* vsum4shs */
    case 1672: for (k = 1; k < 4; k += 2) SW(r, k) = SAT((s64)SW(b, k) + SW(a, k-1) + SW(a, k), -2147483648ll, 2147483647ll); break;                                               /* vsum2sws */
    case 1928: SW(r, 3) = SAT((s64)SW(b, 3) + SW(a, 0) + SW(a, 1) + SW(a, 2) + SW(a, 3), -2147483648ll, 2147483647ll); break;                                                      /* vsumsws */
    default: return 0;
    }
done:
    _mm_storeu_si128((__m128i *)&c->v[D], r.m); return 1;
}
/* the memory instructions (opcode 31); 0: not one of them */
int ppc_vecmem(ppc *c, u32 i)
{
    u32 ea = ((i >> 16 & 31) ? c->r[i >> 16 & 31] : 0) + c->r[i >> 11 & 31]; int D = i >> 21 & 31, k, n = ea & 15; vec v; u8 *m = c->mem;
    v.m = LD(D);
    switch (i >> 1 & 0x3ff) {
    case 6: FORB B(v, k) = n + k; break;                                              /* lvsl */
    case 38: FORB B(v, k) = 16 - n + k; break;                                        /* lvsr */
    case 7: B(v, n) = m[ea]; break;                                                   /* lvebx */
    case 39: H(v, n >> 1) = bs16(*(u16 *)(m + (ea & ~1u))); break; case 71: W(v, n >> 2) = __builtin_bswap32(*(u32 *)(m + (ea & ~3u))); break;
    case 103: case 359: v.m = _mm_shuffle_epi8(_mm_loadu_si128((__m128i *)(m + (ea & ~15u))), _mm_loadu_si128((__m128i *)ppc_vrev)); break;       /* lvx */
    case 135: m[ea] = B(v, n); return 1; case 167: *(u16 *)(m + (ea & ~1u)) = bs16(H(v, n >> 1)); return 1; case 199: *(u32 *)(m + (ea & ~3u)) = __builtin_bswap32(W(v, n >> 2)); return 1;
    case 231: case 487: _mm_storeu_si128((__m128i *)(m + (ea & ~15u)), _mm_shuffle_epi8(v.m, _mm_loadu_si128((__m128i *)ppc_vrev))); return 1;     /* stvx */
    case 342: case 374: case 822: return 1;                                           /* dst dstst dss: hints */
    default: return 0;
    }
    _mm_storeu_si128((__m128i *)&c->v[D], v.m); return 1;
}
