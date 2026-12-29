/* Classicus engine: translates PowerPC code to x86-64, one run of instructions at a time.
   Ten PowerPC registers live in processor registers all the time, the rest in the ppc structure (rbp), so at any
   instruction the state is complete: a memory fault only has to look up which instruction it was. */
#include "ppc.h"
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#define CODE_SIZE 0x10000000u
#define SLOT_SIZE 0x20000000u
#define FIX_MAX   0x2000000u
enum { AX, CX, DX, BX, SP, BP, SI_, DI, R8, R9, R10, R11, R12, R13, R14, R15 };
static const signed char H[32] = { R8, R9, -1, BX, SI_, DI, R14, -1, R12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, R11, -1, -1, R10, -1, R13, -1, -1 };
static u8 *code, *cp, *slots, *slotp, *missp; static u8 **ptab;         /* ptab[page] -> 1024 addresses of translated code */
static struct fix { u32 off, pc; } *fix; static volatile u32 nfix;
static u8 *s_enter, *s_leave, *s_miss, *s_poll, *s_call; static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER; static volatile int inside;
static const s64 crtab[8] = { (s64)0x8000000000000001ull, 0, 1, 1ll << 32, (s64)0xc000000000000001ull, (s64)0xc000000000000000ull, 1ll << 62 | 1, 1ll << 62 };
#define O(m) ((int)offsetof(ppc, m) - 0x80)
#define OR(n) ((n) * 4 - 0x80)
#define OF(n) (O(f) + 8 * (n))

/* ---- condition register ---- */
static u32 nib(ppc *c, int f) { s64 v = c->crv[f]; return (v >> 62 & 1) << 3 | (u32)(v > 0) << 2 | (u32)!(u32)v << 1 | c->crs[f]; }
static void setnib(ppc *c, int f, u32 n) { c->crv[f] = crtab[n >> 1]; c->crs[f] = n & 1; }
static void pack(ppc *c) { u32 v = 0; int f; for (f = 0; f < 8; f++) v = v << 4 | nib(c, f); c->cr = v; c->crmode = 0; }
static void unpack(ppc *c) { int f; for (f = 0; f < 8; f++) setnib(c, f, c->cr >> (28 - 4 * f) & 15); c->crmode = 1; }
void jit_sync(ppc *c) { __sync_fetch_and_sub(&inside, 1); if (c->crmode) pack(c); }

/* ---- the assembler ---- */
#define E8(v) (*cp++ = (u8)(v))
static void E32(u32 v) { memcpy(cp, &v, 4); cp += 4; }
static void E64(u64 v) { memcpy(cp, &v, 8); cp += 8; }
/* op: prefix << 16 | 0x0f << 8 | opcode */
static void pre(int w, u32 op, int reg, int idx, int base) { int x = w << 3 | (reg >> 3) << 2 | (idx >> 3) << 1 | base >> 3; if (op >> 16) E8(op >> 16); if (x) E8(0x40 | x); if (op >> 8 & 255) E8(op >> 8); E8(op); }
static void RR(int w, u32 op, int reg, int rm) { pre(w, op, reg, 0, rm); E8(0xc0 | (reg & 7) << 3 | (rm & 7)); }
static void RC(int w, u32 op, int reg, int off) { pre(w, op, reg, 0, BP); if (off >= -128 && off < 128) { E8(0x45 | (reg & 7) << 3); E8(off); } else { E8(0x85 | (reg & 7) << 3); E32(off); } }
static void RX(int w, u32 op, int reg, int idx) { pre(w, op, reg, idx, R15); E8(0x04 | (reg & 7) << 3); E8((idx & 7) << 3 | 7); }
static void RXD(int w, u32 op, int reg, int idx, int d) { pre(w, op, reg, idx, R15); E8(0x44 | (reg & 7) << 3); E8((idx & 7) << 3 | 7); E8(d); }
static void RB_(int w, u32 op, int reg, int base, s32 d) { int s = d >= -128 && d < 128; pre(w, op, reg, 0, base); E8((s ? 0x40 : 0x80) | (reg & 7) << 3 | (base & 7)); if ((base & 7) == 4) E8(0x24); if (s) E8(d); else E32(d); }
#define MOV(d, s) do { if ((d) != (s)) RR(0, 0x8b, d, s); } while (0)
static void MOVI(int d, u32 v) { if (!v) RR(0, 0x33, d, d); else { if (d > 7) E8(0x41); E8(0xb8 | (d & 7)); E32(v); } }
static void ALUI(int w, int op, int r, u32 v) { s32 s = v; if (s >= -128 && s < 128) { RR(w, 0x83, op, r); E8(s); } else { RR(w, 0x81, op, r); E32(v); } }     /* 0 add 1 or 4 and 5 sub 6 xor 7 cmp */
static void ALUCI(int w, int op, int off, u32 v) { s32 s = v; if (s >= -128 && s < 128) { RC(w, 0x83, op, off); E8(s); } else { RC(w, 0x81, op, off); E32(v); } }
static void MOVCI(int off, u32 v) { RC(0, 0xc7, 0, off); E32(v); }
static void MOVCB(int off, int v) { RC(0, 0xc6, 0, off); E8(v); }
static void SH(int w, int op, int r, int n) { if (n) { RR(w, 0xc1, op, r); E8(n); } }     /* 0 rol 4 shl 5 shr 7 sar */
static void BSW(int w, int r) { pre(w, 0x0f00 | 0xc8 | (r & 7), 0, 0, r); }
static void SETC(int cc, int off) { RC(0, 0x0f90 | cc, 0, off); }
static u8 *JCC(int cc) { E8(0x0f); E8(0x80 | cc); E32(0); return cp; }
static u8 *JMP(void) { E8(0xe9); E32(0); return cp; }
static void fixj(u8 *at, u8 *to) { s32 d = to - at; memcpy(at - 4, &d, 4); }
static void jto(u8 *to) { fixj(JMP(), to); }
static void callto(u8 *to) { E8(0xe8); E32(0); fixj(cp, to); }
enum { cO, cNO, cB, cAE, cE, cNE, cBE, cA, cS, cNS, cP, cNP, cL, cGE, cLE, cG };

/* ---- guest registers ---- */
static int get(int g, int t) { if (H[g] >= 0) return H[g]; RC(0, 0x8b, t, OR(g)); return t; }                 /* where it is, or loaded into t */
static void load(int g, int t) { if (H[g] >= 0) MOV(t, H[g]); else RC(0, 0x8b, t, OR(g)); }
static void loadsx(int g, int t) { if (H[g] >= 0) RR(1, 0x63, t, H[g]); else RC(1, 0x63, t, OR(g)); }
static void put(int g, int t) { if (H[g] >= 0) MOV(H[g], t); else RC(0, 0x89, t, OR(g)); }
static void alu(u32 op, int t, int g) { if (H[g] >= 0) RR(0, op, t, H[g]); else RC(0, op, t, OR(g)); }
static int raxcr;                                   /* the CR field that rax still holds, or -1 */
static void so2(int f) { RC(0, 0x0fb6, CX, O(so)); RC(0, 0x88, CX, O(crs) + f); }
static void stcr(int f) { RC(1, 0x89, AX, O(crv) + 8 * f); so2(f); raxcr = f; }
static void rc0(int t) { RR(1, 0x63, AX, t); stcr(0); }
static int dstof(int g) { return H[g] >= 0 ? H[g] : AX; }

/* ---- translation ---- */
#define RD (i >> 21 & 31)
#define RA (i >> 16 & 31)
#define RB (i >> 11 & 31)
#define RC_ (i >> 6 & 31)
#define SI ((s32)(s16)i)
#define UI (i & 0xffff)
static u32 mask(int mb, int me) { u32 a = 0xffffffffu >> mb, b = 0xffffffffu << (31 - me); return mb <= me ? a & b : a | b; }
static u8 *slotpage(u32 pg)
{
    if (ptab[pg] == missp) { int k; if (slotp + 12288 > slots + SLOT_SIZE) return 0; for (k = 0; k < 1024; k++) ((u8 **)slotp)[k] = s_miss; ptab[pg] = slotp; memset(slotp + 8192, 0, 4096); slotp += 12288; }
    return ptab[pg];
}
enum { ST_GO, ST_IND, ST_SLOW };
static struct stub { int kind; u8 *from, *back; u32 pc, to; } st[400]; static int nst;
static u8 *here[1024]; static u32 startpc;          /* translated in this run already */
static void addst(int kind, u8 *from, u8 *back, u32 pc, u32 to) { struct stub s; s.kind = kind; s.from = from; s.back = back; s.pc = pc; s.to = to; st[nst++] = s; }
static void poll(void) { RC(1, 0x8b, CX, O(pollp)); RB_(0, 0x83, 7, CX, 0); E8(0); fixj(JCC(cNE), s_poll); }
static void go(u32 pc, u32 to)
{
    u8 *s; MOVI(AX, to); if (to <= pc) poll();
    if ((to ^ startpc) < 4096 && here[to >> 2 & 1023]) { jto(here[to >> 2 & 1023]); return; }
    s = slotpage(to >> 12); if (!s) { jto(s_miss); return; }
    s += (to & 0xffc) * 2; E8(0xff); E8(0x25); E32((u32)(s - (cp + 4)));
}
static void goind(void)      /* to the address in eax */
{
    poll(); MOV(CX, AX); SH(0, 5, CX, 12); RC(1, 0x8b, DX, O(ptab)); pre(1, 0x8b, DX, CX, DX); E8(0x14); E8(0xc0 | CX << 3 | DX);
    MOV(CX, AX); ALUI(0, 4, CX, 0xffc); E8(0xff); E8(0x24); E8(0x40 | CX << 3 | DX);
}
static void callc(void *fn, u32 i) { MOVI(DX, i); E8(0x48); E8(0xb8); E64((u64)fn); callto(s_call); }
/* these run with all registers in the structure; nonzero: leave */
static u32 h_step(ppc *c, u32 i) { pack(c); ppc_step1(c); unpack(c); return c->ex; }
static u32 h_stepn(ppc *c, u32 i) { ppc_step1(c); return c->ex; }
static u32 h_vec(ppc *c, u32 i) { if (ppc_vec(c, i)) return 0; c->ex = EX_ILLEGAL; return 1; }
static void v_cr6(ppc *c, u32 n) { setnib(c, 6, n); }
static u32 h_mfcr(ppc *c, u32 i) { u32 v = 0; int f; for (f = 0; f < 8; f++) v = v << 4 | nib(c, f); c->r[RD] = v; return 0; }
static u32 h_crop(ppc *c, u32 i)
{
    u32 a = nib(c, RA >> 2) >> (3 - (RA & 3)) & 1, b = nib(c, RB >> 2) >> (3 - (RB & 3)) & 1, t, n = nib(c, RD >> 2), s = 3 - (RD & 3);
    switch (i >> 1 & 0x3ff) { case 33: t = !(a | b); break; case 129: t = a & !b; break; case 193: t = a ^ b; break; case 225: t = !(a & b); break;
        case 257: t = a & b; break; case 289: t = a == b; break; case 417: t = a | !b; break; default: t = a | b; }
    setnib(c, RD >> 2, (n & ~(1u << s)) | t << s); return 0;
}
static void step(u32 pc, u32 i, int cr) { MOVCI(O(pc), pc); callc(cr ? h_step : h_stepn, i); }
static void mark(u32 pc) { if (nfix < FIX_MAX) { fix[nfix].off = cp - code; fix[nfix].pc = pc; __sync_synchronize(); nfix++; } }
static void slow(u8 *from, u32 pc) { addst(ST_SLOW, from, 0, pc, 0); }

/* the effective address: returns the register that has it (eax unless it is there already) */
static int ea_d(u32 i, int upd) { if (!RA && !upd) { MOVI(AX, SI); return AX; } if (H[RA] >= 0) { if (!SI) return H[RA]; RB_(0, 0x8d, AX, H[RA], SI); return AX; } RC(0, 0x8b, AX, OR(RA)); if (SI) ALUI(0, 0, AX, SI); return AX; }
static int ea_x(u32 i, int upd)
{
    if (!RA && !upd) return get(RB, AX);
    if (H[RA] >= 0 && H[RB] >= 0) { int a = H[RA], b = H[RB]; if ((b & 7) == 4) { int t = a; a = b; b = t; } if ((b & 7) != 4) { pre(0, 0x8d, AX, b, a); E8(0x44); E8((b & 7) << 3 | (a & 7)); E8(0); return AX; } }
    load(RA, AX); alu(0x03, AX, RB); return AX;
}
enum { L_B, L_H, L_HA, L_W, L_D, L_S, L_HB, L_WB, L_I };
static void loadmem(u32 pc, u32 i, int kind, int e, int upd)
{
    int d = kind == L_D || kind == L_S ? CX : upd || H[RD] < 0 ? CX : H[RD]; if (upd && e != AX) { MOV(AX, e); e = AX; }
    mark(pc);
    switch (kind) {
    case L_B: RX(0, 0x0fb6, d, e); break;
    case L_H: RX(0, 0x0fb7, d, e); BSW(0, d); SH(0, 5, d, 16); break;
    case L_HA: RX(0, 0x0fb7, d, e); BSW(0, d); SH(0, 7, d, 16); break;
    case L_W: RX(0, 0x8b, d, e); BSW(0, d); break;
    case L_WB: RX(0, 0x8b, d, e); break;
    case L_HB: RX(0, 0x0fb7, d, e); break;
    case L_D: RX(1, 0x8b, CX, e); BSW(1, CX); RC(1, 0x89, CX, OF(RD)); break;
    case L_S: RX(0, 0x8b, CX, e); BSW(0, CX); MOV(DX, CX); ALUI(0, 4, DX, 0x7f800000); ALUI(0, 7, DX, 0x7f800000); slow(JCC(cE), pc);
        RR(0, 0x660f6e, 0, CX); RR(0, 0xf30f5a, 0, 0); RC(0, 0xf20f11, 0, OF(RD)); break;
    }
    if (upd) put(RA, AX);
    if (kind != L_D && kind != L_S && (d == CX)) put(RD, CX);
}
static void storemem(u32 pc, u32 i, int kind, int e, int upd)
{
    if (upd && e != AX) { MOV(AX, e); e = AX; }
    switch (kind) {
    case L_B: load(RD, CX); mark(pc); RX(0, 0x88, CX, e); break;
    case L_H: load(RD, CX); BSW(0, CX); SH(0, 5, CX, 16); mark(pc); RX(0, 0x660000 | 0x89, CX, e); break;
    case L_HB: load(RD, CX); mark(pc); RX(0, 0x660000 | 0x89, CX, e); break;
    case L_W: load(RD, CX); BSW(0, CX); mark(pc); RX(0, 0x89, CX, e); break;
    case L_WB: load(RD, CX); mark(pc); RX(0, 0x89, CX, e); break;
    case L_D: RC(1, 0x8b, CX, OF(RD)); BSW(1, CX); mark(pc); RX(1, 0x89, CX, e); break;
    case L_I: RC(0, 0x8b, CX, OF(RD)); BSW(0, CX); mark(pc); RX(0, 0x89, CX, e); break;
    case L_S: RC(1, 0x8b, CX, OF(RD)); RR(1, 0x8b, DX, CX); SH(1, 5, DX, 52); ALUI(0, 4, DX, 0x7ff); ALUI(0, 5, DX, 1); ALUI(0, 7, DX, 896); slow(JCC(cB), pc);
        RR(1, 0x8b, DX, CX); SH(1, 5, CX, 32); ALUI(0, 4, CX, 0xc0000000); SH(1, 5, DX, 29); ALUI(0, 4, DX, 0x3fffffff); RR(0, 0x0b, CX, DX); BSW(0, CX); mark(pc); RX(0, 0x89, CX, e); break;
    }
    if (upd) put(RA, AX);
}
/* leaves the flags so that the result is true for the returned condition code */
static int crtest(int bi)
{
    int f = bi >> 2, live = raxcr == f;
    switch (bi & 3) {
    case 0: if (live) { E8(0x48); E8(0x0f); E8(0xba); E8(0xe0); E8(62); return cB; } RC(0, 0xf6, 0, O(crv) + 8 * f + 7); E8(0x40); return cNE;
    case 1: if (live) RR(1, 0x85, AX, AX); else ALUCI(1, 7, O(crv) + 8 * f, 0); return cG;
    case 2: if (live) RR(0, 0x85, AX, AX); else ALUCI(0, 7, O(crv) + 8 * f, 0); return cE;
    default: RC(0, 0x80, 7, O(crs) + f); E8(0); return cNE;
    }
}
/* a conditional branch: returns the jump that is taken when the branch is (0: always) */
static u8 *branch(u32 i)
{
    int bo = RD, cc; u8 *skip = 0, *j;
    if ((bo & 20) == 20) return 0;
    if (!(bo & 4)) { RC(0, 0xff, 1, O(ctr)); cc = bo & 2 ? cE : cNE; if (bo & 16) return JCC(cc); skip = JCC(cc ^ 1); }
    cc = crtest(RA); if (!(bo & 8)) cc ^= 1; j = JCC(cc); if (skip) fixj(skip, cp); return j;
}
static void ovso(void) { RR(0, 0x0f90, 0, CX); RC(0, 0x88, CX, O(ov)); RC(0, 0x08, CX, O(so)); }
/* rd = (value in t), and CR0 */
static void fin(int g, int t, u32 i) { put(g, t); if (i & 1) rc0(H[g] >= 0 ? H[g] : t); }
static void logic(u32 op, u32 i, int nota, int inv)      /* ra = rs op rb */
{
    int s = RD, b = RB, d = dstof(RA); if (H[RA] >= 0 && RA == b) { if (nota) d = AX; else { b = s; s = RA; } }
    if (nota) { load(b, CX); RR(0, 0xf7, 2, CX); load(s, d); RR(0, op, d, CX); }
    else { load(s, d); if (!(s == b && op != 0x33)) alu(op, d, b); }
    if (inv) RR(0, 0xf7, 2, d); fin(RA, d, i);
}
static int fp(u32 pc, u32 i)       /* 59 and 63; 0: not here */
{
    int s = i >> 26 == 59, x = i >> 1 & 31; u32 op = 0;
    if (i & 1) return 0;
    switch (x) {
    case 18: op = 0x5e; break; case 20: op = 0x5c; break; case 21: op = 0x58; break; case 25: op = 0x59; break;
    case 28: case 29: case 30: case 31: if (!s) return 0;
        RC(0, 0xf20f10, 0, OF(RA)); RC(0, 0xf20f59, 0, OF(RC_)); RC(0, x & 1 ? 0xf20f58 : 0xf20f5c, 0, OF(RB)); goto res;
    }
    if (op) {
        RC(0, 0xf20f10, 0, OF(RA)); RC(0, 0xf20f00 | op, 0, x == 25 ? OF(RC_) : OF(RB));
    res: RR(0, 0x660f2e, 0, 0); slow(JCC(cP), pc);
        if (s) { RR(0, 0xf20f5a, 0, 0); RR(0, 0xf30f5a, 0, 0); }
        if (x >= 30) { RR(1, 0x660f7e, 0, CX); RR(1, 0x0fba, 7, CX); E8(63); RC(1, 0x89, CX, OF(RD)); } else RC(0, 0xf20f11, 0, OF(RD));
        return 1;
    }
    if (s) return 0;
    switch (i >> 1 & 0x3ff) {
    case 0: case 32: { int f = i >> 23 & 7; RC(0, 0xf20f10, 0, OF(RA)); RC(0, 0x660f2e, 0, OF(RB)); slow(JCC(cP), pc); RR(0, 0x0f97, 0, AX); RR(0, 0x0f92, 0, CX); RR(0, 0x0fb6, AX, AX); RR(0, 0x0fb6, CX, CX);
        RR(0, 0x2b, AX, CX); RR(1, 0x63, AX, AX); RC(1, 0x89, AX, O(crv) + 8 * f); MOVCB(O(crs) + f, 0); raxcr = f; return 1; }
    case 12: RC(0, 0xf20f10, 0, OF(RB)); RR(0, 0x660f2e, 0, 0); slow(JCC(cP), pc); RR(0, 0xf20f5a, 0, 0); RR(0, 0xf30f5a, 0, 0); RC(0, 0xf20f11, 0, OF(RD)); return 1;
    case 15: RC(0, 0xf20f10, 0, OF(RB)); RR(1, 0xf20f2c, AX, 0); RR(1, 0x63, CX, AX); RR(1, 0x3b, CX, AX); slow(JCC(cNE), pc); RC(0, 0x89, AX, OF(RD)); MOVCI(OF(RD) + 4, 0xfff80000); return 1;
    case 72: RC(1, 0x8b, AX, OF(RB)); RC(1, 0x89, AX, OF(RD)); return 1;
    case 40: case 136: case 264: RC(1, 0x8b, AX, OF(RB)); RR(1, 0x0fba, (i >> 1 & 0x3ff) == 40 ? 7 : (i >> 1 & 0x3ff) == 136 ? 5 : 6, AX); E8(63); RC(1, 0x89, AX, OF(RD)); return 1;
    }
    return 0;
}
/* ---- AltiVec ---- Those that SSE has, on registers with reversed bytes (vec.c); the others are calls. */
#define OV(n) (O(v) + 16 * (n))
static const struct { u16 xo; u8 op, swap; } vsse[] = { { 0, 0xfc }, { 64, 0xfd }, { 128, 0xfe }, { 1024, 0xf8 }, { 1088, 0xf9 }, { 1152, 0xfa }, { 2, 0xde }, { 322, 0xee }, { 514, 0xda }, { 834, 0xea },
    { 1026, 0xe0 }, { 1090, 0xe3 }, { 1028, 0xdb }, { 1092, 0xdf, 1 }, { 1156, 0xeb }, { 1220, 0xef }, { 12, 0x68, 1 }, { 76, 0x69, 1 }, { 140, 0x6a, 1 }, { 268, 0x60, 1 }, { 332, 0x61, 1 }, { 396, 0x62, 1 },
    { 6, 0x74 }, { 70, 0x75 }, { 134, 0x76 }, { 774, 0x64 }, { 838, 0x65 }, { 902, 0x66 } };
static void vrev(void) { E8(0x66); E8(0x0f); E8(0x38); E8(0x00); E8(0x85); E32(O(vrev)); }       /* pshufb xmm0, the reversal */
static void vop(u32 pc, u32 i)
{
    unsigned k; int a = RA, b = RB;
    if ((i & 0x7ff) == 1220 && a == b) { RR(0, 0x660fef, 0, 0); RC(0, 0xf30f7f, 0, OV(RD)); return; }
    if ((i & 0x7ff) == 1156 && a == b) { RC(0, 0xf30f6f, 0, OV(a)); RC(0, 0xf30f7f, 0, OV(RD)); return; }
    if ((i & 0x3f) == 42) { RC(0, 0xf30f6f, 0, OV(RC_)); RC(0, 0xf30f6f, 1, OV(b)); RC(0, 0xf30f6f, 2, OV(a)); RR(0, 0x660fdb, 1, 0); RR(0, 0x660fdf, 0, 2); RR(0, 0x660feb, 0, 1); RC(0, 0xf30f7f, 0, OV(RD)); return; }     /* vsel */
    if ((i & 0x3f) == 44) { RC(0, 0xf30f6f, 0, OV(a)); RC(0, 0xf30f6f, 1, OV(b)); E8(0x66); E8(0x0f); E8(0x3a); E8(0x0f); E8(0xc1); E8(16 - (RC_ & 15)); RC(0, 0xf30f7f, 0, OV(RD)); return; }     /* vsldoi: palignr */
    if ((i & 0x7ff) == 652) { RC(0, 0xf30f6f, 0, OV(b)); RR(0, 0x660f70, 0, 0); E8((3 - (a & 3)) * 0x55); RC(0, 0xf30f7f, 0, OV(RD)); return; }     /* vspltw */
    for (k = 0; k < sizeof vsse / sizeof *vsse; k++) if (vsse[k].xo == (i & 0x7ff)) {
        if (vsse[k].swap) { a = RB; b = RA; }
        RC(0, 0xf30f6f, 0, OV(a)); RC(0, 0xf30f6f, 1, OV(b)); RR(0, 0x660f00 | vsse[k].op, 0, 1); RC(0, 0xf30f7f, 0, OV(RD)); return;
    }
    MOVCI(O(pc), pc); callc(h_vec, i);
}
static void crfrom(int f) { SH(0, 5, AX, 1); ALUI(0, 4, AX, 7); pre(1, 0x8b, AX, AX, BP); E8(0x84); E8(0xc5); E32(O(crtab)); RC(1, 0x89, AX, O(crv) + 8 * f); }     /* from a nibble in eax */
/* 0: nothing special, 1: the run ends here */
static int one(u32 pc, u32 i)
{
    int d, e, x; u8 *j; u32 m;
    switch (i >> 26) {
    case 4: vop(pc, i); return 0;
    case 7: { int t = dstof(RD); if (H[RA] >= 0) RR(0, 0x69, t, H[RA]); else RC(0, 0x69, t, OR(RA)); E32(SI); put(RD, t); return 0; }
    case 8: MOVI(AX, SI); alu(0x2b, AX, RA); SETC(cAE, O(ca)); put(RD, AX); return 0;
    case 10: load(RA, AX); if (UI) ALUI(1, 5, AX, UI); stcr(i >> 23 & 7); return 0;
    case 11: loadsx(RA, AX); if (SI) ALUI(1, 5, AX, SI); stcr(i >> 23 & 7); return 0;
    case 12: case 13: d = dstof(RD); load(RA, d); ALUI(0, 0, d, SI); SETC(cB, O(ca)); put(RD, d); if (i >> 26 & 1) rc0(d); return 0;
    case 14: case 15: m = i >> 26 & 1 ? i << 16 : (u32)SI; d = dstof(RD);
        if (!RA) { if (H[RD] >= 0) MOVI(d, m); else MOVCI(OR(RD), m); return 0; }
        if (RA == RD) { if (H[RD] >= 0) ALUI(0, 0, d, m); else ALUCI(0, 0, OR(RD), m); return 0; }
        if (H[RA] >= 0) RB_(0, 0x8d, d, H[RA], m); else { RC(0, 0x8b, d, OR(RA)); ALUI(0, 0, d, m); } put(RD, d); return 0;
    case 16: m = (i & 2 ? 0 : pc) + (s32)(s16)(i & 0xfffc); if (i & 1) MOVCI(O(lr), pc + 4); if (!(j = branch(i))) { go(pc, m); return 1; } addst(ST_GO, j, 0, pc, m); return 0;
    case 17: MOVCI(O(pc), pc); MOVCI(O(ex), EX_SC); jto(s_leave); return 1;
    case 18: m = (i & 2 ? 0 : pc) + ((s32)(i << 6) >> 6 & ~3); if (i & 1) MOVCI(O(lr), pc + 4); go(pc, m); return 1;
    case 19: switch (i >> 1 & 0x3ff) {
        case 0: e = i >> 18 & 7; x = i >> 23 & 7; RC(1, 0x8b, AX, O(crv) + 8 * e); RC(0, 0x0fb6, CX, O(crs) + e); RC(1, 0x89, AX, O(crv) + 8 * x); RC(0, 0x88, CX, O(crs) + x); return 0;
        case 16: case 528: x = (i >> 1 & 0x3ff) == 16 ? O(lr) : O(ctr);
            if ((RD & 20) != 20 && (i & 1)) { step(pc, i, 1); RC(0, 0x8b, AX, O(pc)); goind(); return 1; }
            if (!(j = branch(i))) { RC(0, 0x8b, AX, x); ALUI(0, 4, AX, ~3u); if (i & 1) MOVCI(O(lr), pc + 4); goind(); return 1; }
            addst(ST_IND, j, 0, pc, x); return 0;
        case 150: go(pc, pc + 4); return 1;
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: callc(h_crop, i); return 0;
        } step(pc, i, 1); return 0;
    case 20: m = mask(RC_, i >> 1 & 31); load(RD, AX); SH(0, 0, AX, RB); ALUI(0, 4, AX, m); if (H[RA] >= 0) { ALUI(0, 4, H[RA], ~m); RR(0, 0x0b, H[RA], AX); if (i & 1) rc0(H[RA]); } else if (i & 1) { RC(0, 0x8b, CX, OR(RA)); ALUI(0, 4, CX, ~m); RR(0, 0x0b, AX, CX); fin(RA, AX, i); } else { ALUCI(0, 4, OR(RA), ~m); RC(0, 0x09, AX, OR(RA)); } return 0;
    case 21: m = mask(RC_, i >> 1 & 31); d = dstof(RA); load(RD, d);
        if (RB && m == 0xffffffffu << RB) SH(0, 4, d, RB); else if (RB && m == 0xffffffffu >> (32 - RB)) SH(0, 5, d, 32 - RB); else { SH(0, 0, d, RB); if (m != 0xffffffffu) ALUI(0, 4, d, m); } fin(RA, d, i); return 0;
    case 23: m = mask(RC_, i >> 1 & 31); load(RB, CX); load(RD, AX); RR(0, 0xd3, 0, AX); if (m != 0xffffffffu) ALUI(0, 4, AX, m); fin(RA, AX, i); return 0;
    case 24: case 25: case 26: case 27: case 28: case 29: x = i >> 26; m = x & 1 ? UI << 16 : UI; e = x < 26 ? 1 : x < 28 ? 6 : 4; if (!m && RA == RD && e != 4) return 0; d = dstof(RA); load(RD, d); if (m || e == 4) ALUI(0, e, d, m); put(RA, d); if (e == 4) rc0(d); return 0;
    case 31: {
        int oe = i >> 10 & 1; x = i >> 1 & 0x3ff;
        switch (x & 0x1ff) {
        case 266: if (oe) break; { int a = RA, b = RB; d = dstof(RD); if (H[RD] >= 0 && RD == b) { b = a; a = RD; } if (H[RD] >= 0 && a != RD && H[a] >= 0 && H[b] >= 0) { ea_x((i & ~0x1f0000u) | (u32)a << 16, 1); put(RD, AX); } else { load(a, d); alu(0x03, d, b); } fin(RD, d, i); return 0; }
        case 40: load(RB, AX); alu(0x2b, AX, RA); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 10: load(RA, AX); alu(0x03, AX, RB); SETC(cB, O(ca)); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 8: load(RB, AX); alu(0x2b, AX, RA); SETC(cAE, O(ca)); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 138: case 202: case 234: load(RA, AX); RC(0, 0x80, 0, O(ca)); E8(0xff); if ((x & 0x1ff) == 138) alu(0x13, AX, RB); else { RR(0, 0x83, 2, AX); E8((x & 0x1ff) == 202 ? 0 : 0xff); } SETC(cB, O(ca)); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 136: case 200: case 232: if ((x & 0x1ff) == 136) load(RB, AX); else MOVI(AX, (x & 0x1ff) == 200 ? 0 : 0xffffffff); RC(0, 0x80, 7, O(ca)); E8(1); alu(0x1b, AX, RA); SETC(cAE, O(ca)); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 104: if (oe) break; d = dstof(RD); load(RA, d); RR(0, 0xf7, 3, d); fin(RD, d, i); return 0;
        case 235: if (oe) break; load(RA, AX); alu(0x0faf, AX, RB); fin(RD, AX, i); return 0;
        case 75: if (oe) break; loadsx(RA, AX); loadsx(RB, CX); RR(1, 0x0faf, AX, CX); SH(1, 5, AX, 32); fin(RD, AX, i); return 0;
        case 11: if (oe) break; load(RA, AX); load(RB, CX); RR(1, 0x0faf, AX, CX); SH(1, 5, AX, 32); fin(RD, AX, i); return 0;
        case 459: if (oe) break; load(RB, CX); RR(0, 0x85, CX, CX); slow(JCC(cE), pc); load(RA, AX); RR(0, 0x33, DX, DX); RR(0, 0xf7, 6, CX); fin(RD, AX, i); return 0;
        case 491: if (oe) break; load(RB, CX); RB_(0, 0x8d, DX, CX, 1); ALUI(0, 7, DX, 1); slow(JCC(cBE), pc); load(RA, AX); E8(0x99); RR(0, 0xf7, 7, CX); fin(RD, AX, i); return 0;     /* not by 0 and -1 */
        }
        switch (x) {
        case 0: loadsx(RA, AX); loadsx(RB, CX); RR(1, 0x2b, AX, CX); stcr(i >> 23 & 7); return 0;
        case 32: load(RA, AX); e = get(RB, CX); RR(1, 0x2b, AX, e); stcr(i >> 23 & 7); return 0;
        case 28: logic(0x23, i, 0, 0); return 0;
        case 60: logic(0x23, i, 1, 0); return 0;
        case 124: logic(0x0b, i, 0, 1); return 0;
        case 284: logic(0x33, i, 0, 1); return 0;
        case 316: logic(0x33, i, 0, 0); return 0;
        case 412: logic(0x0b, i, 1, 0); return 0;
        case 444: logic(0x0b, i, 0, 0); return 0;
        case 476: logic(0x23, i, 0, 1); return 0;
        case 26: load(RD, AX); RR(0, 0x0fbd, AX, AX); MOV(CX, CX); E8(0xb9); E32(63); RR(0, 0x0f44, AX, CX); ALUI(0, 6, AX, 31); fin(RA, AX, i); return 0;
        case 922: e = get(RD, AX); RR(0, 0x0fbf, AX, e); fin(RA, AX, i); return 0;
        case 954: load(RD, AX); RR(0, 0x0fbe, AX, AX); fin(RA, AX, i); return 0;
        case 24: case 536: load(RB, CX); load(RD, AX); RR(1, 0xd3, x == 24 ? 4 : 5, AX); fin(RA, AX, i); return 0;
        case 824: load(RD, AX); if (RB) { MOV(CX, AX); SH(0, 7, CX, 31); ALUI(0, 4, CX, (1u << RB) - 1); RR(0, 0x85, CX, AX); SETC(cNE, O(ca)); SH(0, 7, AX, RB); } else MOVCB(O(ca), 0); fin(RA, AX, i); return 0;
        case 19: callc(h_mfcr, i); return 0;
        case 144: for (d = 0; d < 8; d++) if (i >> (19 - d) & 1) { load(RD, AX); SH(0, 5, AX, 28 - 4 * d); MOV(CX, AX); ALUI(0, 4, CX, 1); RC(0, 0x88, CX, O(crs) + d); crfrom(d); } return 0;
        case 512: d = i >> 23 & 7; RC(0, 0x0fb6, AX, O(so)); RC(0, 0x0fb6, CX, O(ov)); RR(0, 0x03, AX, AX); RR(0, 0x03, AX, CX); RC(0, 0x0fb6, CX, O(ca)); RR(0, 0x03, AX, AX); RR(0, 0x03, AX, CX); RR(0, 0x03, AX, AX); crfrom(d); MOVCB(O(crs) + d, 0); MOVCB(O(so), 0); MOVCB(O(ov), 0); MOVCB(O(ca), 0); return 0;
        case 339: d = dstof(RD); switch (RA | RB << 5) { case 8: e = O(lr); break; case 9: e = O(ctr); break; case 256: e = O(vrsave); break;
            case 1: RC(0, 0x0fb6, AX, O(so)); RR(0, 0x03, AX, AX); RC(0, 0x0fb6, CX, O(ov)); RR(0, 0x03, AX, CX); RR(0, 0x03, AX, AX); RC(0, 0x0fb6, CX, O(ca)); RR(0, 0x03, AX, CX); SH(0, 4, AX, 29); RC(0, 0x0b, AX, O(xer)); put(RD, AX); return 0;
            default: step(pc, i, 0); return 0; } RC(0, 0x8b, d, e); put(RD, d); return 0;
        case 467: switch (RA | RB << 5) { case 8: e = O(lr); break; case 9: e = O(ctr); break; case 256: e = O(vrsave); break;
            case 1: load(RD, AX); MOV(CX, AX); ALUI(0, 4, CX, 0xff7f); RC(0, 0x89, CX, O(xer)); SH(0, 5, AX, 29); MOV(CX, AX); ALUI(0, 4, CX, 1); RC(0, 0x88, CX, O(ca)); SH(0, 5, AX, 1); MOV(CX, AX); ALUI(0, 4, CX, 1); RC(0, 0x88, CX, O(ov)); SH(0, 5, AX, 1); RC(0, 0x88, AX, O(so)); return 0;
            default: step(pc, i, 0); return 0; } d = get(RD, AX); RC(0, 0x89, d, e); return 0;
        case 54: case 86: case 246: case 278: case 470: case 598: case 854: case 758: return 0;
        case 982: { extern u32 h_icbi(ppc *, u32); callc(h_icbi, i); return 0; }
        case 1014: e = ea_x(i, 0); MOV(AX, e); ALUI(0, 4, AX, ~31u); RR(0, 0x0f57, 0, 0); mark(pc); RX(0, 0x0f11, 0, AX); RXD(0, 0x0f11, 0, AX, 16); return 0;
        case 23: loadmem(pc, i, L_W, ea_x(i, 0), 0); return 0;   case 55: loadmem(pc, i, L_W, ea_x(i, 1), 1); return 0;
        case 87: loadmem(pc, i, L_B, ea_x(i, 0), 0); return 0;   case 119: loadmem(pc, i, L_B, ea_x(i, 1), 1); return 0;
        case 279: loadmem(pc, i, L_H, ea_x(i, 0), 0); return 0;  case 311: loadmem(pc, i, L_H, ea_x(i, 1), 1); return 0;
        case 343: loadmem(pc, i, L_HA, ea_x(i, 0), 0); return 0; case 375: loadmem(pc, i, L_HA, ea_x(i, 1), 1); return 0;
        case 534: loadmem(pc, i, L_WB, ea_x(i, 0), 0); return 0; case 790: loadmem(pc, i, L_HB, ea_x(i, 0), 0); return 0;
        case 151: storemem(pc, i, L_W, ea_x(i, 0), 0); return 0; case 183: storemem(pc, i, L_W, ea_x(i, 1), 1); return 0;
        case 215: storemem(pc, i, L_B, ea_x(i, 0), 0); return 0; case 247: storemem(pc, i, L_B, ea_x(i, 1), 1); return 0;
        case 407: storemem(pc, i, L_H, ea_x(i, 0), 0); return 0; case 439: storemem(pc, i, L_H, ea_x(i, 1), 1); return 0;
        case 662: storemem(pc, i, L_WB, ea_x(i, 0), 0); return 0; case 918: storemem(pc, i, L_HB, ea_x(i, 0), 0); return 0;
        case 535: loadmem(pc, i, L_S, ea_x(i, 0), 0); return 0;  case 567: loadmem(pc, i, L_S, ea_x(i, 1), 1); return 0;
        case 599: loadmem(pc, i, L_D, ea_x(i, 0), 0); return 0;  case 631: loadmem(pc, i, L_D, ea_x(i, 1), 1); return 0;
        case 663: storemem(pc, i, L_S, ea_x(i, 0), 0); return 0; case 695: storemem(pc, i, L_S, ea_x(i, 1), 1); return 0;
        case 727: storemem(pc, i, L_D, ea_x(i, 0), 0); return 0; case 759: storemem(pc, i, L_D, ea_x(i, 1), 1); return 0;
        case 983: storemem(pc, i, L_I, ea_x(i, 0), 0); return 0;
        case 103: case 359: e = ea_x(i, 0); MOV(AX, e); ALUI(0, 4, AX, ~15u); mark(pc); RX(0, 0xf30f6f, 0, AX); vrev(); RC(0, 0xf30f7f, 0, OV(RD)); return 0;      /* lvx stvx */
        case 231: case 487: e = ea_x(i, 0); MOV(AX, e); ALUI(0, 4, AX, ~15u); RC(0, 0xf30f6f, 0, OV(RD)); vrev(); mark(pc); RX(0, 0xf30f7f, 0, AX); return 0;
        case 342: case 374: case 822: return 0;
        case 6: case 38: case 7: case 39: case 71: case 135: case 167: case 199: step(pc, i, 0); return 0;
        case 533: case 597: case 661: case 725: case 20: case 371: step(pc, i, 0); return 0;
        }
        step(pc, i, 1); return 0; }
    case 32: loadmem(pc, i, L_W, ea_d(i, 0), 0); return 0;  case 33: loadmem(pc, i, L_W, ea_d(i, 1), 1); return 0;
    case 34: loadmem(pc, i, L_B, ea_d(i, 0), 0); return 0;  case 35: loadmem(pc, i, L_B, ea_d(i, 1), 1); return 0;
    case 40: loadmem(pc, i, L_H, ea_d(i, 0), 0); return 0;  case 41: loadmem(pc, i, L_H, ea_d(i, 1), 1); return 0;
    case 42: loadmem(pc, i, L_HA, ea_d(i, 0), 0); return 0; case 43: loadmem(pc, i, L_HA, ea_d(i, 1), 1); return 0;
    case 36: storemem(pc, i, L_W, ea_d(i, 0), 0); return 0; case 37: storemem(pc, i, L_W, ea_d(i, 1), 1); return 0;
    case 38: storemem(pc, i, L_B, ea_d(i, 0), 0); return 0; case 39: storemem(pc, i, L_B, ea_d(i, 1), 1); return 0;
    case 44: storemem(pc, i, L_H, ea_d(i, 0), 0); return 0; case 45: storemem(pc, i, L_H, ea_d(i, 1), 1); return 0;
    case 48: loadmem(pc, i, L_S, ea_d(i, 0), 0); return 0;  case 49: loadmem(pc, i, L_S, ea_d(i, 1), 1); return 0;
    case 50: loadmem(pc, i, L_D, ea_d(i, 0), 0); return 0;  case 51: loadmem(pc, i, L_D, ea_d(i, 1), 1); return 0;
    case 52: storemem(pc, i, L_S, ea_d(i, 0), 0); return 0; case 53: storemem(pc, i, L_S, ea_d(i, 1), 1); return 0;
    case 54: storemem(pc, i, L_D, ea_d(i, 0), 0); return 0; case 55: storemem(pc, i, L_D, ea_d(i, 1), 1); return 0;
    case 46: if (RA >= RD) { step(pc, i, 0); return 0; } e = ea_d(i, 0); MOV(AX, e); mark(pc);
        for (d = RD; d < 32; d++) { x = H[d] >= 0 ? H[d] : CX; RXD(0, 0x8b, x, AX, 0); BSW(0, x); if (x == CX) RC(0, 0x89, CX, OR(d)); if (d < 31) ALUI(0, 0, AX, 4); } return 0;
    case 47: e = ea_d(i, 0); MOV(AX, e); mark(pc);
        for (d = RD; d < 32; d++) { load(d, CX); BSW(0, CX); RX(0, 0x89, CX, AX); if (d < 31) ALUI(0, 0, AX, 4); } return 0;
    case 59: case 63: if (!fp(pc, i)) step(pc, i, 1); return 0;
    }
    step(pc, i, 1); return 0;
}
#define SHADOW(pg) ((u32 *)(ptab[pg] + 8192))
static u8 *translate(ppc *c, u32 pc)
{
    u8 *start = cp; u32 p = pc, *sh = SHADOW(pc >> 12); int k, n = 0, end = 0; nst = 0; startpc = pc; memset(here, 0, sizeof here);
    while (!end) {
        u32 i = ld32(c, p); int prev = raxcr; { int q = p >> 2 & 1023; if (sh[q] && sh[q] != i) sh[q] = 0xffffffffu; else if (i) sh[q] = i; } here[p >> 2 & 1023] = cp;
        raxcr = -1; if (n && i >> 26 == 16 && (i >> 23 & 1) && !(i & 1)) { raxcr = prev; if (prev >= 0) here[p >> 2 & 1023] = 0; }
        end = one(p, i); p += 4; n++;
        if (!end && (!(p & 4095) || n >= 128 || nst > 380)) { go(p - 4, p); end = 1; }
    }
    for (k = 0; k < nst; k++) {
        fixj(st[k].from, cp);
        switch (st[k].kind) {
        case ST_GO: go(st[k].pc, st[k].to); break;
        case ST_IND: RC(0, 0x8b, AX, st[k].to); ALUI(0, 4, AX, ~3u); goind(); break;
        case ST_SLOW: step(st[k].pc, ld32(c, st[k].pc), 1); if ((st[k].pc ^ (st[k].pc + 4)) < 4096 && here[(st[k].pc + 4) >> 2 & 1023]) jto(here[(st[k].pc + 4) >> 2 & 1023]); else go(st[k].pc, st[k].pc + 4); break;
        }
    }
    return start;
}
static u32 code_max = 48u << 20, resets;     /* this much translated code is kept; then all of it is made anew as needed */
static void reset(void) { resets++; u32 k; for (k = 0; k < 1u << 20; k++) ptab[k] = missp; cp = code + 4096; slotp = missp + 12288; nfix = 0; }
static u8 *h_miss(ppc *c)
{
    u32 pc; u8 *r;
again:
    pc = c->pc; if (pc >= 0x40000000u && ppc_is_host(c, pc)) { c->ex = EX_HOST; return 0; }
    if (pc >= 0x5e002000u && pc < 0x5e07c25cu && !(pc >= 0x5e008e00u && pc < 0x5e00b200u)) { if (h_step(c, 0)) return 0; goto again; }      /* whether that is ours depends on the caller */
    (void)ld32(c, pc);          /* a fault is better here than with the lock */
    pthread_mutex_lock(&lk); r = ((u8 **)ptab[pc >> 12])[pc >> 2 & 1023];
    if (r == s_miss) {
        if (cp > code + code_max - 0x20000 || slotp > slots + SLOT_SIZE - 0x200000 || nfix > FIX_MAX - 1000) {
            if (inside > 1) { pthread_mutex_unlock(&lk); if (h_step(c, 0)) return 0; goto again; }
            reset(); fprintf(stderr, "[engine] translated code thrown away (%u)\n", resets - 1);
        }
        if (!slotpage(pc >> 12)) { pthread_mutex_unlock(&lk); if (h_step(c, 0)) return 0; goto again; }
        r = translate(c, pc); ((u8 **)ptab[pc >> 12])[pc >> 2 & 1023] = r;
    }
    pthread_mutex_unlock(&lk); return r;
}
static void drop(u32 pg) { if (ptab[pg] != missp) { int k; u8 **s = (u8 **)ptab[pg]; for (k = 0; k < 1024; k++) s[k] = s_miss; memset(s + 1024, 0, 4096); } }
void jit_invalidate(u32 a, u32 n) { u32 p, e; if (!code || !n) return; e = (a + n - 1) >> 12; pthread_mutex_lock(&lk); for (p = a >> 12; p <= e; p++) drop(p); pthread_mutex_unlock(&lk); }
/* Mac OS 9 often declares code changed that hasn't: then what was translated stays. SHADOW has the instructions as they were translated. */
u32 h_icbi(ppc *c, u32 i)
{
    u32 a = ((RA ? c->r[RA] : 0) + c->r[RB]) & ~31, *sh; int k; if (ptab[a >> 12] == missp) return 0;
    sh = SHADOW(a >> 12) + (a >> 2 & 1023); for (k = 0; k < 8; k++) if (sh[k] && sh[k] != ld32(c, a + 4 * k)) {
        /* a run of instructions has at most 128 of them, so only code that starts in the 127 before can have these */
        u8 **sl = (u8 **)ptab[a >> 12]; int e = a >> 2 & 1023, b = e < 127 ? 0 : e - 127; pthread_mutex_lock(&lk); if (ptab[a >> 12] != missp) { for (; b < e + 8; b++) sl[b] = s_miss; memset(sh, 0, 32); } pthread_mutex_unlock(&lk); return 0; }
    return 0;
}
static void statics(int save) { int g; for (g = 0; g < 32; g++) if (H[g] >= 0) RC(0, save ? 0x89 : 0x8b, H[g], OR(g)); }
static void init(void)
{
    static const u8 push[] = { 0x53, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x08 }, pop[] = { 0x48, 0x83, 0xc4, 0x08, 0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5d, 0x5b, 0xc3 }; u8 *l2, *j;
    pthread_mutex_lock(&lk); if (code) { pthread_mutex_unlock(&lk); return; }
    { const char *v = getenv("CLASSICUS_CODE_MB"); u32 m = v ? atoi(v) : 0; if (m >= 1 && m <= 256) code_max = m << 20; }
    ptab = mmap(0, 8u << 20, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); fix = mmap(0, FIX_MAX * sizeof *fix, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    cp = mmap(0, (size_t)CODE_SIZE + SLOT_SIZE, 7, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (cp == MAP_FAILED || (void *)ptab == MAP_FAILED || (void *)fix == MAP_FAILED) { fprintf(stderr, "[engine] no memory for the translator\n"); exit(1); }
    { u8 *base = cp; int k; slots = base + CODE_SIZE; missp = slots;
    s_enter = cp; memcpy(cp, push, sizeof push); cp += sizeof push; RB_(1, 0x8d, BP, DI, 0x80); RC(1, 0x8b, R15, O(mem)); RR(1, 0x8b, AX, SI_); statics(0); E8(0xff); E8(0xe0);
    s_leave = cp; statics(1); l2 = cp; memcpy(cp, pop, sizeof pop); cp += sizeof pop;
    s_poll = cp; RC(0, 0x89, AX, O(pc)); MOVCI(O(ex), EX_POLL); jto(s_leave);
    s_miss = cp; RC(0, 0x89, AX, O(pc)); statics(1); RB_(1, 0x8d, DI, BP, -0x80); E8(0x48); E8(0xb8); E64((u64)h_miss); E8(0xff); E8(0xd0); RR(1, 0x85, AX, AX); fixj(JCC(cE), l2); statics(0); E8(0xff); E8(0xe0);
    s_call = cp; statics(1); RB_(1, 0x8d, DI, BP, -0x80); MOV(SI_, DX); ALUI(1, 5, SP, 8); E8(0xff); E8(0xd0); ALUI(1, 0, SP, 8); RR(0, 0x85, AX, AX); j = JCC(cNE); statics(0); E8(0xc3); fixj(j, cp); ALUI(1, 0, SP, 8); jto(l2);
    for (k = 0; k < 1024; k++) ((u8 **)missp)[k] = s_miss;
    code = base; reset(); }
    pthread_mutex_unlock(&lk);
}
void jit_flush_all(void) { if (code) { pthread_mutex_lock(&lk); reset(); pthread_mutex_unlock(&lk); } }
#include <xmmintrin.h>
extern u32 dbg_addr, dbg_pc[];
void ppc_run_fast(ppc *c, u64 max)
{
    u8 *t; if (dbg_addr || dbg_pc[0]) { ppc_run(c, max); return; }
    if (!code) init(); if (!c->ptab) { c->ptab = ptab; memcpy(c->crtab, crtab, sizeof crtab); memcpy(c->vrev, ppc_vrev, 16); ppc_cr6 = v_cr6; }
    _mm_setcsr(c->mxcsr_ppc); unpack(c); c->ex = EX_NONE; __sync_fetch_and_add(&inside, 1);
    if ((t = h_miss(c))) ((void (*)(ppc *, u8 *))s_enter)(c, t);
    __sync_fetch_and_sub(&inside, 1); if (c->crmode) pack(c);
}
/* regs: by x86 number. 1: it happened in translated code, and c is complete now, with pc at the instruction */
int jit_fault(ppc *c, u64 rip, const u64 *regs)
{
    u32 off, lo = 0, hi = nfix, g; if (!code || rip < (u64)code || rip >= (u64)code + CODE_SIZE) return 0;
    off = rip - (u64)code; while (hi - lo > 1) { u32 m = (lo + hi) / 2; if (fix[m].off <= off) lo = m; else hi = m; }
    c->pc = fix[lo].pc; for (g = 0; g < 32; g++) if (H[g] >= 0) c->r[g] = regs[H[g]]; return 1;
}
