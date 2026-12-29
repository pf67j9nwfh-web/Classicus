/* Classicus engine for 32-bit Intel processors (Core Solo, Core Duo): translates PowerPC code to 32-bit x86, one run of
   instructions at a time. The 64-bit engine has its own translator, jit.c.
   With so few registers, three of them (ebx, esi, edi) hold the PowerPC registers a piece of code uses at the moment; which,
   and whether they were changed, is known at each instruction (cur). ebp: the ppc structure. eax, ecx, edx: free.
   Code is always entered, and always leaves, with everything in the structure.
   The PowerPC's memory is at a fixed distance (MEMD) in this process, so it is part of each instruction that uses memory. */
#ifdef __i386__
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
#ifndef CODE_SIZE
#define CODE_SIZE 0x3000000u
#define SLOT_SIZE 0x3000000u
#define FIX_MAX   0x280000u
#endif
enum { AX, CX, DX, BX, SP, BP, SI_, DI };
#define NC 3
static const u8 HR[NC] = { BX, SI_, DI };
static u8 *code, *cp, *slots, *slotp, *missp; static u8 **ptab;         /* ptab[page] -> 1024 addresses of translated code */
static struct fix { u32 off, pc, map; } *fix; static volatile u32 nfix;
static u8 *s_enter, *s_leave, *s_miss, *s_poll, *s_call; static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER; static volatile int inside;
static u32 *k_nib, *k_sgn, *k_abs; static u32 MEMD;
#define O(m) ((int)offsetof(ppc, m) - 0x80)
#define OR(n) ((n) * 4 - 0x80)
#define OF(n) (O(f) + 8 * (n))
#define OC(bi) (O(crb) + (bi))

/* ---- condition register: 32 bytes ---- */
static u32 nib(ppc *c, int f) { u8 *b = c->crb + 4 * f; return b[0] << 3 | b[1] << 2 | b[2] << 1 | b[3]; }
static void setnib(ppc *c, int f, u32 n) { u8 *b = c->crb + 4 * f; b[0] = n >> 3 & 1; b[1] = n >> 2 & 1; b[2] = n >> 1 & 1; b[3] = n & 1; }
static void pack(ppc *c) { u32 v = 0; int f; for (f = 0; f < 8; f++) v = v << 4 | nib(c, f); c->cr = v; c->crmode = 0; }
static void unpack(ppc *c) { int f; for (f = 0; f < 8; f++) setnib(c, f, c->cr >> (28 - 4 * f) & 15); c->crmode = 1; }
void jit_sync(ppc *c) { __sync_fetch_and_sub(&inside, 1); if (c->crmode) pack(c); }

/* ---- the assembler ---- op: prefix << 16 | 0x0f << 8 | opcode */
#define E8(v) (*cp++ = (u8)(v))
static void E32(u32 v) { memcpy(cp, &v, 4); cp += 4; }
static void OP(u32 op) { if (op >> 16) E8(op >> 16); if (op >> 8 & 255) E8(op >> 8); E8(op); }
static void RR(u32 op, int reg, int rm) { OP(op); E8(0xc0 | reg << 3 | rm); }
static void RC(u32 op, int reg, int off) { OP(op); if (off >= -128 && off < 128) { E8(0x45 | reg << 3); E8(off); } else { E8(0x85 | reg << 3); E32(off); } }     /* the structure */
static void RA_(u32 op, int reg, u32 abs) { OP(op); E8(0x05 | reg << 3); E32(abs); }
static void RB_(u32 op, int reg, int base, s32 d) { int s = d >= -128 && d < 128; OP(op); E8((s ? 0x40 : 0x80) | reg << 3 | base); if (base == SP) E8(0x24); if (s) E8(d); else E32(d); }
#define MOV(d, s) do { if ((d) != (s)) RR(0x8b, d, s); } while (0)
static void MOVI(int d, u32 v) { E8(0xb8 | d); E32(v); }          /* leaves the flags alone */
static void ALUI(int op, int r, u32 v) { s32 s = v; if (s >= -128 && s < 128) { RR(0x83, op, r); E8(s); } else { RR(0x81, op, r); E32(v); } }     /* 0 add 1 or 4 and 5 sub 6 xor 7 cmp */
static void ALUCI(int op, int off, u32 v) { s32 s = v; if (s >= -128 && s < 128) { RC(0x83, op, off); E8(s); } else { RC(0x81, op, off); E32(v); } }
static void MOVCI(int off, u32 v) { RC(0xc7, 0, off); E32(v); }
static void MOVCB(int off, int v) { RC(0xc6, 0, off); E8(v); }
static void SH(int op, int r, int n) { if (n) { RR(0xc1, op, r); E8(n); } }     /* 0 rol 4 shl 5 shr 7 sar */
static void BSW(int r) { E8(0x0f); E8(0xc8 | r); }
static void SETC(int cc, int off) { RC(0x0f90 | cc, 0, off); }
static u8 *JCC(int cc) { E8(0x0f); E8(0x80 | cc); E32(0); return cp; }
static u8 *JMP(void) { E8(0xe9); E32(0); return cp; }
static void fixj(u8 *at, u8 *to) { s32 d = to - at; memcpy(at - 4, &d, 4); }
static void jto(u8 *to) { fixj(JMP(), to); }
static void callto(u8 *to) { E8(0xe8); E32(0); fixj(cp, to); }
enum { cO, cNO, cB, cAE, cE, cNE, cBE, cA, cS, cNS, cP, cNP, cL, cGE, cLE, cG };

/* ---- guest registers ---- a byte for each of the three: 0x20 used, 0x40 changed, and which */
#define USED 0x20
#define DIRTY 0x40
static union regmap { u8 b[4]; u32 w; } cur; static u32 age[NC], tick; static int pins;
static int find(int g) { int k; for (k = 0; k < NC; k++) if ((cur.b[k] & ~DIRTY) == (USED | g)) return k; return -1; }
static void pin(int k) { pins |= 1 << k; age[k] = ++tick; }
static int slot_for(int g)          /* a register for g, without its value */
{
    int k, b = -1; for (k = 0; k < NC; k++) if (!cur.b[k]) { b = k; break; }
    if (b < 0) for (k = 0; k < NC; k++) if (!(pins >> k & 1) && (b < 0 || age[k] < age[b])) b = k;
    if (b < 0) { fprintf(stderr, "[engine] translator: no register\n"); abort(); }
    if (cur.b[b] & DIRTY) RC(0x89, HR[b], OR(cur.b[b] & 31));
    cur.b[b] = USED | g; pin(b); return b;
}
static int rd(int g) { int k = find(g); if (k < 0) { k = slot_for(g); RC(0x8b, HR[k], OR(g)); } pin(k); return HR[k]; }          /* the register that has g */
static int wr(int g) { int k = find(g); if (k < 0) k = slot_for(g); pin(k); return HR[k]; }     /* the register that will have it; then setd */
static void setd(int g) { cur.b[find(g)] |= DIRTY; }
static void load(int g, int t) { int k = find(g); if (k >= 0) { pin(k); MOV(t, HR[k]); } else RC(0x8b, t, OR(g)); }
static void put(int g, int t) { int h = wr(g); MOV(h, t); setd(g); }
static void alu(u32 op, int t, int g) { int k = find(g); if (k >= 0) { pin(k); RR(op, t, HR[k]); } else RC(op, t, OR(g)); }
static void flush(int forget) { int k; for (k = 0; k < NC; k++) { if (cur.b[k] & DIRTY) RC(0x89, HR[k], OR(cur.b[k] & 31)); if (forget) cur.b[k] = 0; else cur.b[k] &= ~DIRTY; } }
static void conform(u32 to)         /* goes from one arrangement to another; leaves the flags alone */
{
    union regmap t; int k; t.w = to;
    for (k = 0; k < NC; k++) if (cur.b[k] & DIRTY && t.b[k] != cur.b[k]) { RC(0x89, HR[k], OR(cur.b[k] & 31)); cur.b[k] &= ~DIRTY; }
    for (k = 0; k < NC; k++) if (t.b[k] && (t.b[k] & 63) != (cur.b[k] & 63)) RC(0x8b, HR[k], OR(t.b[k] & 31));
    cur = t;
}
/* rd = the value of s, in the register of d (which may be s) */
static int src2dst(int s, int d) { int k, h; if (s == d) return rd(s); k = find(s); if (k >= 0) pin(k); h = wr(d); if (k >= 0) MOV(h, HR[k]); else RC(0x8b, h, OR(s)); return h; }

/* the last comparison: its flags are still there for the next instruction. kind 0: signed, 1: unsigned, 2: numbers with a point (not ordered was handled before) */
static int live, livekind;
static void cmpset(int f, int kind)
{
    SETC(kind ? cB : cL, OC(4 * f)); SETC(kind ? cA : cG, OC(4 * f + 1)); SETC(cE, OC(4 * f + 2));
    if (kind == 2) MOVCB(OC(4 * f + 3), 0); else { RC(0x0fb6, CX, O(so)); RC(0x88, CX, OC(4 * f + 3)); }
    live = f; livekind = kind;
}
static void rc0(int t) { RR(0x85, t, t); cmpset(0, 0); }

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
    if (ptab[pg] == missp) { int k; if (slotp + 8192 > slots + SLOT_SIZE) return 0; for (k = 0; k < 1024; k++) ((u8 **)slotp)[k] = s_miss; ptab[pg] = slotp; memset(slotp + 4096, 0, 4096); slotp += 8192; }
    return ptab[pg];
}
enum { ST_GO, ST_IND, ST_SLOW, ST_POLL };
#define NST 1200
static struct stub { int kind; u8 *from; u32 pc, to, map; } st[NST]; static int nst;
static u8 *here[1024]; static u32 heremap[1024], startpc;          /* translated in this run already, and the registers there */
static void addst(int kind, u8 *from, u32 pc, u32 to) { struct stub s; s.kind = kind; s.from = from; s.pc = pc; s.to = to; s.map = cur.w; st[nst++] = s; }
static void go(u32 pc, u32 to)
{
    u8 *s; u32 k = to >> 2 & 1023; int in = (to ^ startpc) < 4096 && here[k];
    if (!in) flush(1);
    if (to <= pc) { RC(0x8b, CX, O(pollp)); RB_(0x83, 7, CX, 0); E8(0); s = JCC(cNE); addst(ST_POLL, s, pc, to); }
    if (in) { conform(heremap[k]); jto(here[k]); return; }
    MOVI(AX, to); s = slotpage(to >> 12); if (!s) { jto(s_miss); return; }
    RA_(0xff, 4, (u32)(s + (to & 0xffc)));
}
static void goind(void)      /* to the address in eax; everything is in the structure */
{
    RC(0x8b, CX, O(pollp)); RB_(0x83, 7, CX, 0); E8(0); fixj(JCC(cNE), s_poll);
    MOV(CX, AX); SH(5, CX, 12); E8(0x8b); E8(0x14); E8(0x8d); E32((u32)ptab);        /* mov edx, [ptab + ecx * 4] */
    MOV(CX, AX); ALUI(4, CX, 0xffc); E8(0xff); E8(0x24); E8(CX << 3 | DX);           /* jmp [edx + ecx] */
}
static void callc(void *fn, u32 i, int forget) { flush(forget); MOVI(DX, i); MOVI(AX, (u32)fn); callto(s_call); }
/* these run with all registers in the structure; nonzero: leave */
static u32 h_step(ppc *c, u32 i) { pack(c); ppc_step1(c); unpack(c); return c->ex; }
static u32 h_stepn(ppc *c, u32 i) { ppc_step1(c); return c->ex; }
static u32 h_vec(ppc *c, u32 i) { if (ppc_vec(c, i)) return 0; c->ex = EX_ILLEGAL; return 1; }
static void v_cr6(ppc *c, u32 n) { setnib(c, 6, n); }
static u32 h_mfcr(ppc *c, u32 i) { u32 v = 0; int f; for (f = 0; f < 8; f++) { u32 w; memcpy(&w, c->crb + 4 * f, 4); v = v << 4 | (w * 0x08040201u >> 24 & 15); } c->r[RD] = v; return 0; }
static void step(u32 pc, u32 i, int cr) { MOVCI(O(pc), pc); callc(cr ? h_step : h_stepn, i, 1); }
static void mark(u32 pc) { if (nfix < FIX_MAX) { fix[nfix].off = cp - code; fix[nfix].pc = pc; fix[nfix].map = cur.w; __sync_synchronize(); nfix++; } }
static void slow(u8 *from, u32 pc) { addst(ST_SLOW, from, pc, 0); }

/* an address in the PowerPC's memory */
struct ea { int base, idx; s32 d; };
static void MEM(u32 op, int reg, struct ea e, int more)
{
    u32 d = (u32)e.d + more + MEMD; OP(op);
    if (e.base < 0) { E8(0x05 | reg << 3); E32(d); } else if (e.idx < 0) { E8(0x80 | reg << 3 | e.base); E32(d); } else { E8(0x84 | reg << 3); E8(e.idx << 3 | e.base); E32(d); }
}
static struct ea ea_d(u32 i, int upd) { struct ea e; e.idx = -1; e.d = SI; e.base = !RA && !upd ? -1 : rd(RA); return e; }
static struct ea ea_x(u32 i, int upd) { struct ea e; e.idx = -1; e.d = 0; if (!RA && !upd) e.base = rd(RB); else { e.base = rd(RA); e.idx = rd(RB); } return e; }
static struct ea ea_ax(struct ea e, u32 m) { if (e.base < 0) MOVI(AX, e.d & m); else { if (e.idx < 0) { if (e.d) RB_(0x8d, AX, e.base, e.d); else MOV(AX, e.base); } else { E8(0x8d); E8(0x04); E8(e.idx << 3 | e.base); } if (m != 0xffffffffu) ALUI(4, AX, m); } e.base = AX; e.idx = -1; e.d = 0; return e; }     /* puts it into eax. base is never ebp */
enum { L_B, L_H, L_HA, L_W, L_D, L_S, L_HB, L_WB, L_I };
static void upd_(u32 i, struct ea e, int x) { int h; if (e.base == AX) { put(RA, AX); return; } h = rd(RA); if (x) RR(0x03, h, e.idx); else if (SI) ALUI(0, h, SI); setd(RA); }
static void loadmem(u32 pc, u32 i, int kind, struct ea e, int upd)
{
    int d = 0; if (upd && e.idx >= 0) e = ea_ax(e, 0xffffffffu);
    if (kind != L_D && kind != L_S) { if (upd && e.base == AX) pins = 0; d = wr(RD); }
    mark(pc);
    switch (kind) {
    case L_B: MEM(0x0fb6, d, e, 0); break;
    case L_H: MEM(0x0fb7, d, e, 0); BSW(d); SH(5, d, 16); break;
    case L_HA: MEM(0x0fb7, d, e, 0); BSW(d); SH(7, d, 16); break;
    case L_W: MEM(0x8b, d, e, 0); BSW(d); break;
    case L_WB: MEM(0x8b, d, e, 0); break;
    case L_HB: MEM(0x0fb7, d, e, 0); break;
    case L_D: MEM(0x8b, CX, e, 0); MEM(0x8b, DX, e, 4); BSW(CX); BSW(DX); RR(0x660f6e, 0, DX); RR(0x660f6e, 1, CX); RR(0x660f62, 0, 1); RC(0x660fd6, 0, OF(RD)); break;
    case L_S: MEM(0x8b, CX, e, 0); BSW(CX); MOV(DX, CX); ALUI(4, DX, 0x7f800000); ALUI(7, DX, 0x7f800000); slow(JCC(cE), pc);
        RR(0x660f6e, 0, CX); RR(0xf30f5a, 0, 0); RC(0xf20f11, 0, OF(RD)); break;
    }
    if (kind != L_D && kind != L_S) setd(RD);
    if (upd) upd_(i, e, 0);
}
static void bytes8(void) { RR(0xf20f70, 0, 0); E8(0x1b); }
static void storemem(u32 pc, u32 i, int kind, struct ea e, int upd)
{
    if (upd && e.idx >= 0) e = ea_ax(e, 0xffffffffu);
    switch (kind) {
    case L_B: load(RD, CX); mark(pc); MEM(0x88, CX, e, 0); break;
    case L_H: load(RD, CX); BSW(CX); SH(5, CX, 16); mark(pc); MEM(0x660000 | 0x89, CX, e, 0); break;
    case L_HB: load(RD, CX); mark(pc); MEM(0x660000 | 0x89, CX, e, 0); break;
    case L_W: load(RD, CX); BSW(CX); mark(pc); MEM(0x89, CX, e, 0); break;
    case L_WB: load(RD, CX); mark(pc); MEM(0x89, CX, e, 0); break;
    case L_D: RC(0xf30f7e, 0, OF(RD)); RR(0x660f7e, 0, CX); RR(0x660f73, 2, 0); E8(32); RR(0x660f7e, 0, DX); BSW(CX); BSW(DX); mark(pc); MEM(0x89, DX, e, 0); MEM(0x89, CX, e, 4); break;
    case L_I: RC(0x8b, CX, OF(RD)); BSW(CX); mark(pc); MEM(0x89, CX, e, 0); break;
    case L_S: RC(0x8b, CX, OF(RD) + 4); MOV(DX, CX); SH(5, DX, 20); ALUI(4, DX, 0x7ff); ALUI(5, DX, 1); ALUI(7, DX, 896); slow(JCC(cB), pc);
        MOV(DX, CX); ALUI(4, CX, 0xc0000000); /* edx << 3 | low >> 29 */
        RC(0x660f6e, 0, OF(RD)); SH(4, DX, 3); RR(0x660f72, 2, 0); E8(29); ALUI(4, DX, 0x3fffffff); RR(0x0b, CX, DX); RR(0x660f7e, 0, DX); RR(0x0b, CX, DX); BSW(CX); mark(pc); MEM(0x89, CX, e, 0); break;
    }
    if (upd) upd_(i, e, 0);
}
/* leaves the flags so that the bit is set for the returned condition code */
static int crtest(int bi)
{
    if (live == bi >> 2 && (bi & 3) < 3) switch (bi & 3) { case 0: return livekind ? cB : cL; case 1: return livekind ? cA : cG; default: return cE; }
    RC(0x80, 7, OC(bi)); E8(0); live = -1; return cNE;
}
/* a conditional branch: returns the jump that is taken when the branch is (0: always) */
static u8 *branch(u32 i)
{
    int bo = RD, cc; u8 *skip = 0, *j;
    if ((bo & 20) == 20) return 0;
    if (!(bo & 4)) { live = -1; RC(0xff, 1, O(ctr)); cc = bo & 2 ? cE : cNE; if (bo & 16) return JCC(cc); skip = JCC(cc ^ 1); }
    cc = crtest(RA); if (!(bo & 8)) cc ^= 1; j = JCC(cc); if (skip) fixj(skip, cp); return j;
}
static void ovso(void) { RR(0x0f90, 0, CX); RC(0x88, CX, O(ov)); RC(0x08, CX, O(so)); }
/* rd = (value in t), and CR0 */
static void fin(int g, int t, u32 i) { put(g, t); if (i & 1) rc0(wr(g)); }
/* d = a op b; com: b op a is the same */
static int bin(u32 op, int d, int a, int b, int com)
{
    int h; if (d == b && d != a) { if (com) { b = a; a = d; } else { load(a, AX); alu(op, AX, b); h = wr(d); MOV(h, AX); setd(d); return h; } }
    h = src2dst(a, d); alu(op, h, b); setd(d); return h;
}
static void logic(u32 op, u32 i, int nota, int inv)      /* ra = rs op rb */
{
    int s = RD, b = RB, h;
    if (nota) { load(b, CX); RR(0xf7, 2, CX); h = src2dst(s, RA); RR(op, h, CX); setd(RA); }
    else if (s == b && op != 0x33) { h = src2dst(s, RA); setd(RA); } else h = bin(op, RA, s, b, 1);
    if (inv) RR(0xf7, 2, h);
    if (i & 1) rc0(h);
}
static int fp(u32 pc, u32 i)       /* 59 and 63; 0: not here */
{
    int s = i >> 26 == 59, x = i >> 1 & 31; u32 op = 0;
    if (i & 1) return 0;
    switch (x) {
    case 18: op = 0x5e; break; case 20: op = 0x5c; break; case 21: op = 0x58; break; case 25: op = 0x59; break;
    case 28: case 29: case 30: case 31: if (!s) return 0;
        RC(0xf20f10, 0, OF(RA)); RC(0xf20f59, 0, OF(RC_)); RC(x & 1 ? 0xf20f58 : 0xf20f5c, 0, OF(RB)); goto res;
    }
    if (op) {
        RC(0xf20f10, 0, OF(RA)); RC(0xf20f00 | op, 0, x == 25 ? OF(RC_) : OF(RB));
    res: RR(0x660f2e, 0, 0); slow(JCC(cP), pc);
        if (s) { RR(0xf20f5a, 0, 0); RR(0xf30f5a, 0, 0); }
        if (x >= 30) RA_(0x660f57, 0, (u32)k_sgn);
        RC(0xf20f11, 0, OF(RD)); return 1;
    }
    if (s) return 0;
    switch (i >> 1 & 0x3ff) {
    case 0: case 32: RC(0xf20f10, 0, OF(RA)); RC(0x660f2e, 0, OF(RB)); slow(JCC(cP), pc); cmpset(i >> 23 & 7, 2); return 1;
    case 12: RC(0xf20f10, 0, OF(RB)); RR(0x660f2e, 0, 0); slow(JCC(cP), pc); RR(0xf20f5a, 0, 0); RR(0xf30f5a, 0, 0); RC(0xf20f11, 0, OF(RD)); return 1;
    case 15: RC(0xf20f2c, AX, OF(RB)); ALUI(7, AX, 0x80000000); slow(JCC(cE), pc); RC(0x89, AX, OF(RD)); MOVCI(OF(RD) + 4, 0xfff80000); return 1;
    case 72: RC(0xf30f7e, 0, OF(RB)); RC(0x660fd6, 0, OF(RD)); return 1;
    case 40: RC(0xf30f7e, 0, OF(RB)); RA_(0x660f57, 0, (u32)k_sgn); RC(0x660fd6, 0, OF(RD)); return 1;
    case 136: RC(0xf30f7e, 0, OF(RB)); RA_(0x660f56, 0, (u32)k_sgn); RC(0x660fd6, 0, OF(RD)); return 1;
    case 264: RC(0xf30f7e, 0, OF(RB)); RA_(0x660f54, 0, (u32)k_abs); RC(0x660fd6, 0, OF(RD)); return 1;
    }
    return 0;
}
/* ---- AltiVec ---- Those that SSE has, on registers with reversed bytes (vec.c); the others are calls. */
#define OV(n) (O(v) + 16 * (n))
static const struct { u16 xo; u8 op, swap; } vsse[] = { { 0, 0xfc }, { 64, 0xfd }, { 128, 0xfe }, { 1024, 0xf8 }, { 1088, 0xf9 }, { 1152, 0xfa }, { 2, 0xde }, { 322, 0xee }, { 514, 0xda }, { 834, 0xea },
    { 1026, 0xe0 }, { 1090, 0xe3 }, { 1028, 0xdb }, { 1092, 0xdf, 1 }, { 1156, 0xeb }, { 1220, 0xef }, { 12, 0x68, 1 }, { 76, 0x69, 1 }, { 140, 0x6a, 1 }, { 268, 0x60, 1 }, { 332, 0x61, 1 }, { 396, 0x62, 1 },
    { 6, 0x74 }, { 70, 0x75 }, { 134, 0x76 }, { 774, 0x64 }, { 838, 0x65 }, { 902, 0x66 } };
static void vrev(void)      /* the bytes of xmm0 the other way round; uses xmm1 */
{
    bytes8(); RR(0xf30f70, 0, 0); E8(0x1b); RR(0x660f70, 0, 0); E8(0x4e); RR(0x660f6f, 1, 0); RR(0x660f71, 2, 1); E8(8); RR(0x660f71, 6, 0); E8(8); RR(0x660feb, 0, 1);
}
static void vop(u32 pc, u32 i)
{
    unsigned k; int a = RA, b = RB;
    if ((i & 0x7ff) == 1220 && a == b) { RR(0x660fef, 0, 0); RC(0xf30f7f, 0, OV(RD)); return; }
    if ((i & 0x7ff) == 1156 && a == b) { RC(0xf30f6f, 0, OV(a)); RC(0xf30f7f, 0, OV(RD)); return; }
    if ((i & 0x3f) == 42) { RC(0xf30f6f, 0, OV(RC_)); RC(0xf30f6f, 1, OV(b)); RC(0xf30f6f, 2, OV(a)); RR(0x660fdb, 1, 0); RR(0x660fdf, 0, 2); RR(0x660feb, 0, 1); RC(0xf30f7f, 0, OV(RD)); return; }     /* vsel */
    if ((i & 0x3f) == 44) { int n = RC_ & 15; RC(0xf30f6f, 0, OV(a)); if (n) { RC(0xf30f6f, 1, OV(b)); RR(0x660f73, 7, 0); E8(n); RR(0x660f73, 3, 1); E8(16 - n); RR(0x660feb, 0, 1); } RC(0xf30f7f, 0, OV(RD)); return; }     /* vsldoi */
    if ((i & 0x7ff) == 652) { RC(0xf30f6f, 0, OV(b)); RR(0x660f70, 0, 0); E8((3 - (a & 3)) * 0x55); RC(0xf30f7f, 0, OV(RD)); return; }     /* vspltw */
    for (k = 0; k < sizeof vsse / sizeof *vsse; k++) if (vsse[k].xo == (i & 0x7ff)) {
        if (vsse[k].swap) { a = RB; b = RA; }
        RC(0xf30f6f, 0, OV(a)); RC(0xf30f6f, 1, OV(b)); RR(0x660f00 | vsse[k].op, 0, 1); RC(0xf30f7f, 0, OV(RD)); return;
    }
    MOVCI(O(pc), pc); callc(h_vec, i, 0);
}
/* 0: nothing special, 1: the run ends here */
static int one(u32 pc, u32 i)
{
    int d, e, x; u8 *j; u32 m; struct ea a;
    switch (i >> 26) {
    case 4: vop(pc, i); return 0;
    case 7: { int k = find(RA); if (k >= 0) pin(k); d = wr(RD); if (k >= 0) RR(0x69, d, HR[k]); else RC(0x69, d, OR(RA)); E32(SI); setd(RD); return 0; }
    case 8: MOVI(AX, SI); alu(0x2b, AX, RA); SETC(cAE, O(ca)); put(RD, AX); return 0;
    case 10: case 11: m = i >> 26 == 10 ? UI : (u32)SI; if ((e = find(RA)) >= 0) { pin(e); if (m) ALUI(7, HR[e], m); else RR(0x85, HR[e], HR[e]); } else ALUCI(7, OR(RA), m); cmpset(i >> 23 & 7, i >> 26 == 10); return 0;
    case 12: case 13: d = src2dst(RA, RD); ALUI(0, d, SI); setd(RD); SETC(cB, O(ca)); if (i >> 26 & 1) rc0(d); return 0;
    case 14: case 15: m = i >> 26 & 1 ? i << 16 : (u32)SI;
        if (!RA) { d = wr(RD); if (m) MOVI(d, m); else RR(0x33, d, d); setd(RD); return 0; }
        if (RA != RD && (e = find(RA)) >= 0) { pin(e); d = wr(RD); RB_(0x8d, d, HR[e], m); setd(RD); return 0; }
        d = src2dst(RA, RD); if (m) ALUI(0, d, m); setd(RD); return 0;
    case 16: m = (i & 2 ? 0 : pc) + (s32)(s16)(i & 0xfffc); if (i & 1) MOVCI(O(lr), pc + 4); if (!(j = branch(i))) { go(pc, m); return 1; } addst(ST_GO, j, pc, m); return 0;
    case 17: flush(1); MOVCI(O(pc), pc); MOVCI(O(ex), EX_SC); jto(s_leave); return 1;
    case 18: m = (i & 2 ? 0 : pc) + ((s32)(i << 6) >> 6 & ~3); if (i & 1) MOVCI(O(lr), pc + 4); go(pc, m); return 1;
    case 19: switch (i >> 1 & 0x3ff) {
        case 0: RC(0x8b, AX, OC(i >> 16 & 28)); RC(0x89, AX, OC(i >> 21 & 28)); return 0;
        case 16: case 528: x = (i >> 1 & 0x3ff) == 16 ? O(lr) : O(ctr);
            if ((RD & 20) != 20 && (i & 1)) { step(pc, i, 1); RC(0x8b, AX, O(pc)); goind(); return 1; }
            if (!(j = branch(i))) { flush(1); RC(0x8b, AX, x); ALUI(4, AX, ~3u); if (i & 1) MOVCI(O(lr), pc + 4); goind(); return 1; }
            addst(ST_IND, j, pc, x); return 0;
        case 150: go(pc, pc + 4); return 1;
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: x = i >> 1 & 0x3ff;
            RC(0x8a, CX, OC(RB)); if (x == 129 || x == 417) { E8(0x80); E8(0xf1); E8(1); }
            RC(x == 33 || x >= 417 ? 0x0a : x == 193 || x == 289 ? 0x32 : 0x22, CX, OC(RA)); if (x == 33 || x == 225 || x == 289) { E8(0x80); E8(0xf1); E8(1); }
            RC(0x88, CX, OC(RD)); return 0;
        } step(pc, i, 1); return 0;
    case 20: m = mask(RC_, i >> 1 & 31); load(RD, AX); SH(0, AX, RB); ALUI(4, AX, m); d = rd(RA); ALUI(4, d, ~m); RR(0x0b, d, AX); setd(RA); if (i & 1) rc0(d); return 0;
    case 21: m = mask(RC_, i >> 1 & 31); d = src2dst(RD, RA); setd(RA);
        if (RB && m == 0xffffffffu << RB) SH(4, d, RB); else if (RB && m == 0xffffffffu >> (32 - RB)) SH(5, d, 32 - RB); else { SH(0, d, RB); if (m != 0xffffffffu) ALUI(4, d, m); } if (i & 1) rc0(d); return 0;
    case 23: m = mask(RC_, i >> 1 & 31); load(RB, CX); load(RD, AX); RR(0xd3, 0, AX); if (m != 0xffffffffu) ALUI(4, AX, m); fin(RA, AX, i); return 0;
    case 24: case 25: case 26: case 27: case 28: case 29: x = i >> 26; m = x & 1 ? UI << 16 : UI; e = x < 26 ? 1 : x < 28 ? 6 : 4; if (!m && RA == RD && e != 4) return 0; d = src2dst(RD, RA); setd(RA); if (m || e == 4) ALUI(e, d, m); if (e == 4) rc0(d); return 0;
    case 31: {
        int oe = i >> 10 & 1; x = i >> 1 & 0x3ff;
        switch (x & 0x1ff) {
        case 266: if (oe) break; { int p = find(RA), q = find(RB); if (RD != RA && RD != RB && p >= 0 && q >= 0) { pin(p); pin(q); d = wr(RD); E8(0x8d); E8(0x04 | d << 3); E8(HR[q] << 3 | HR[p]); setd(RD); } else d = bin(0x03, RD, RA, RB, 1); if (i & 1) rc0(d); return 0; }
        case 40: d = bin(0x2b, RD, RB, RA, 0); if (oe) ovso(); if (i & 1) rc0(d); return 0;
        case 10: d = bin(0x03, RD, RA, RB, 1); SETC(cB, O(ca)); if (oe) ovso(); if (i & 1) rc0(d); return 0;
        case 8: d = bin(0x2b, RD, RB, RA, 0); SETC(cAE, O(ca)); if (oe) ovso(); if (i & 1) rc0(d); return 0;
        case 138: case 202: case 234: load(RA, AX); RC(0x80, 0, O(ca)); E8(0xff); if ((x & 0x1ff) == 138) alu(0x13, AX, RB); else { RR(0x83, 2, AX); E8((x & 0x1ff) == 202 ? 0 : 0xff); } SETC(cB, O(ca)); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 136: case 200: case 232: if ((x & 0x1ff) == 136) load(RB, AX); else MOVI(AX, (x & 0x1ff) == 200 ? 0 : 0xffffffff); RC(0x80, 7, O(ca)); E8(1); alu(0x1b, AX, RA); SETC(cAE, O(ca)); if (oe) ovso(); fin(RD, AX, i); return 0;
        case 104: if (oe) break; d = src2dst(RA, RD); setd(RD); RR(0xf7, 3, d); if (i & 1) rc0(d); return 0;
        case 235: if (oe) break; d = bin(0x0faf, RD, RA, RB, 1); if (i & 1) rc0(d); return 0;
        case 75: case 11: if (oe) break; load(RA, AX); alu(0xf7, (x & 0x1ff) == 75 ? 5 : 4, RB); fin(RD, DX, i); return 0;
        case 459: if (oe) break; load(RB, CX); RR(0x85, CX, CX); slow(JCC(cE), pc); load(RA, AX); RR(0x33, DX, DX); RR(0xf7, 6, CX); fin(RD, AX, i); return 0;
        case 491: if (oe) break; load(RB, CX); RB_(0x8d, DX, CX, 1); ALUI(7, DX, 1); slow(JCC(cBE), pc); load(RA, AX); E8(0x99); RR(0xf7, 7, CX); fin(RD, AX, i); return 0;     /* not by 0 and -1 */
        }
        switch (x) {
        case 0: case 32: e = find(RA); if (e >= 0) { pin(e); alu(0x3b, HR[e], RB); } else if ((e = find(RB)) >= 0) { pin(e); RC(0x39, HR[e], OR(RA)); } else { load(RA, AX); alu(0x3b, AX, RB); } cmpset(i >> 23 & 7, x == 32); return 0;
        case 28: logic(0x23, i, 0, 0); return 0;
        case 60: logic(0x23, i, 1, 0); return 0;
        case 124: logic(0x0b, i, 0, 1); return 0;
        case 284: logic(0x33, i, 0, 1); return 0;
        case 316: logic(0x33, i, 0, 0); return 0;
        case 412: logic(0x0b, i, 1, 0); return 0;
        case 444: logic(0x0b, i, 0, 0); return 0;
        case 476: logic(0x23, i, 0, 1); return 0;
        case 26: load(RD, AX); RR(0x0fbd, AX, AX); MOVI(CX, 63); RR(0x0f44, AX, CX); ALUI(6, AX, 31); fin(RA, AX, i); return 0;
        case 922: { int k = find(RD); if (k >= 0) pin(k); d = wr(RA); if (k >= 0) RR(0x0fbf, d, HR[k]); else RC(0x0fbf, d, OR(RD)); setd(RA); if (i & 1) rc0(d); return 0; }
        case 954: load(RD, AX); d = wr(RA); RR(0x0fbe, d, AX); setd(RA); if (i & 1) rc0(d); return 0;
        case 24: case 536: load(RB, CX); load(RD, AX); RR(0xd3, x == 24 ? 4 : 5, AX); SH(4, CX, 26); SH(7, CX, 31); RR(0xf7, 2, CX); RR(0x23, AX, CX); fin(RA, AX, i); return 0;      /* shifts by 32 to 63: 0 */
        case 824: load(RD, AX); if (RB) { MOV(CX, AX); SH(7, CX, 31); ALUI(4, CX, (1u << RB) - 1); RR(0x85, CX, AX); SETC(cNE, O(ca)); SH(7, AX, RB); } else MOVCB(O(ca), 0); fin(RA, AX, i); return 0;
        case 19: callc(h_mfcr, i, 1); return 0;
        case 144: load(RD, DX); for (d = 0; d < 8; d++) if (i >> (19 - d) & 1) { MOV(AX, DX); SH(5, AX, 28 - 4 * d); ALUI(4, AX, 15); E8(0x8b); E8(0x04); E8(0x85); E32((u32)k_nib); RC(0x89, AX, OC(4 * d)); } return 0;
        case 512: d = i >> 21 & 28; RC(0x8a, CX, O(so)); RC(0x88, CX, OC(d)); RC(0x8a, CX, O(ov)); RC(0x88, CX, OC(d + 1)); RC(0x8a, CX, O(ca)); RC(0x88, CX, OC(d + 2)); MOVCB(OC(d + 3), 0); MOVCB(O(so), 0); MOVCB(O(ov), 0); MOVCB(O(ca), 0); return 0;
        case 339: switch (RA | RB << 5) { case 8: e = O(lr); break; case 9: e = O(ctr); break; case 256: e = O(vrsave); break;
            case 1: RC(0x0fb6, AX, O(so)); RR(0x03, AX, AX); RC(0x0fb6, CX, O(ov)); RR(0x03, AX, CX); RR(0x03, AX, AX); RC(0x0fb6, CX, O(ca)); RR(0x03, AX, CX); SH(4, AX, 29); RC(0x0b, AX, O(xer)); put(RD, AX); return 0;
            default: step(pc, i, 0); return 0; } d = wr(RD); RC(0x8b, d, e); setd(RD); return 0;
        case 467: switch (RA | RB << 5) { case 8: e = O(lr); break; case 9: e = O(ctr); break; case 256: e = O(vrsave); break;
            case 1: load(RD, AX); MOV(CX, AX); ALUI(4, CX, 0xff7f); RC(0x89, CX, O(xer)); SH(5, AX, 29); MOV(CX, AX); ALUI(4, CX, 1); RC(0x88, CX, O(ca)); SH(5, AX, 1); MOV(CX, AX); ALUI(4, CX, 1); RC(0x88, CX, O(ov)); SH(5, AX, 1); RC(0x88, AX, O(so)); return 0;
            default: step(pc, i, 0); return 0; } d = rd(RD); RC(0x89, d, e); return 0;
        case 54: case 86: case 246: case 278: case 470: case 598: case 854: case 758: return 0;
        case 982: { extern u32 h_icbi(ppc *, u32); callc(h_icbi, i, 0); return 0; }
        case 1014: a = ea_ax(ea_x(i, 0), ~31u); RR(0x0f57, 0, 0); mark(pc); MEM(0x0f11, 0, a, 0); MEM(0x0f11, 0, a, 16); return 0;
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
        case 103: case 359: a = ea_ax(ea_x(i, 0), ~15u); mark(pc); MEM(0xf30f6f, 0, a, 0); vrev(); RC(0xf30f7f, 0, OV(RD)); return 0;      /* lvx stvx */
        case 231: case 487: a = ea_ax(ea_x(i, 0), ~15u); RC(0xf30f6f, 0, OV(RD)); vrev(); mark(pc); MEM(0xf30f7f, 0, a, 0); return 0;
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
    case 46: if (RA >= RD) { step(pc, i, 0); return 0; } a = ea_ax(ea_d(i, 0), 0xffffffffu); flush(0); for (d = 0; d < NC; d++) if (cur.b[d] && (cur.b[d] & 31) >= RD) cur.b[d] = 0; mark(pc);
        for (d = RD; d < 32; d++) { MEM(0x8b, CX, a, 4 * (d - RD)); BSW(CX); RC(0x89, CX, OR(d)); } return 0;
    case 47: a = ea_ax(ea_d(i, 0), 0xffffffffu); mark(pc);
        for (d = RD; d < 32; d++) { load(d, CX); BSW(CX); MEM(0x89, CX, a, 4 * (d - RD)); } return 0;
    case 59: case 63: if (!fp(pc, i)) step(pc, i, 1); return 0;
    }
    step(pc, i, 1); return 0;
}
/* behind the addresses of a page's translated code: the instructions it was made from (0 where nothing was). Programs often flush the
   instruction cache for code that hasn't changed, and translating it again would take much longer than looking. */
#define SHADOW(pg) ((u32 *)(ptab[pg] + 4096))
static u32 n_same, n_drop;
static u8 *translate(ppc *c, u32 pc)
{
    u8 *start = cp; u32 p = pc, *sh = SHADOW(pc >> 12); int k, n = 0, end = 0; nst = 0; startpc = pc; memset(here, 0, sizeof here); cur.w = 0;
    while (!end) {
        if (n >= 6 && ((u8 **)ptab[p >> 12])[p >> 2 & 1023] != s_miss) { go(p - 4, p); break; }       /* from here on there is code already */
        u32 i = ld32(c, p); int prev = live; k = p >> 2 & 1023; if (sh[k] && sh[k] != i) sh[k] = 0xffffffffu; else if (i) sh[k] = i; here[k] = cp; heremap[k] = cur.w; pins = 0;
        live = -1; if (n && !(i & 1) && (i >> 26 == 16 || (i >> 26 == 19 && ((i >> 1 & 0x3ff) == 16 || (i >> 1 & 0x3ff) == 528)))) { live = prev; if (prev >= 0) here[k] = 0; }
        end = one(p, i); p += 4; n++;
        if (!end && (!(p & 4095) || n >= 128 || nst > NST / 2 - 10)) { go(p - 4, p); end = 1; }
    }
    for (k = 0; k < nst; k++) {
        struct stub s = st[k]; fixj(s.from, cp); cur.w = s.map; pins = 0;
        switch (s.kind) {
        case ST_GO: go(s.pc, s.to); break;
        case ST_IND: flush(1); RC(0x8b, AX, s.to); ALUI(4, AX, ~3u); goind(); break;
        case ST_POLL: flush(1); MOVI(AX, s.to); jto(s_poll); break;
        case ST_SLOW: { u32 q = s.pc + 4, h = q >> 2 & 1023; step(s.pc, ld32(c, s.pc), 1); if ((s.pc ^ q) < 4096 && here[h]) { conform(heremap[h]); jto(here[h]); } else go(s.pc, q); break; }
        }
    }
    return start;
}
static u32 code_max = 40u << 20, resets;     /* this much translated code is kept; then all of it is made anew as needed */
static u8 *code0;
static void reset(void) { resets++; u32 k; for (k = 0; k < 1u << 20; k++) ptab[k] = missp; cp = code0; slotp = missp + 8192; nfix = 0; }
static u8 *h_miss(ppc *c)
{
    u32 pc; u8 *r;
again:
    pc = c->pc; if (pc >= 0x40000000u && ppc_is_host(c, pc)) { c->ex = EX_HOST; return 0; }
    if (pc >= 0x5e002000u && pc < 0x5e07c25cu && !(pc >= 0x5e008e00u && pc < 0x5e00b200u)) { if (h_step(c, 0)) return 0; goto again; }      /* whether that is ours depends on the caller */
    (void)ld32(c, pc);          /* a fault is better here than with the lock */
    pthread_mutex_lock(&lk); r = ((u8 **)ptab[pc >> 12])[pc >> 2 & 1023];
    if (r == s_miss) {
        if (cp > code + code_max - 0x20000 || slotp > slots + SLOT_SIZE - 0x100000 || nfix > FIX_MAX - 1000) {
            if (inside > 1) { pthread_mutex_unlock(&lk); if (h_step(c, 0)) return 0; goto again; }
            fprintf(stderr, "[engine] translated code thrown away (%u): %u KB, %u pages, %u places; %u changed, %u flushed without a change\n", resets, (u32)(cp - code) >> 10, (u32)(slotp - slots) >> 13, nfix, n_drop, n_same); reset();
        }
        if (!slotpage(pc >> 12)) { pthread_mutex_unlock(&lk); if (h_step(c, 0)) return 0; goto again; }
        r = translate(c, pc); ((u8 **)ptab[pc >> 12])[pc >> 2 & 1023] = r;
    }
    pthread_mutex_unlock(&lk); return r;
}
static void drop(u32 pg) { if (ptab[pg] != missp) { int k; u8 **s = (u8 **)ptab[pg]; for (k = 0; k < 1024; k++) s[k] = s_miss; memset(s + 1024, 0, 4096); n_drop++; } }
void jit_invalidate(u32 a, u32 n) { u32 p, e; if (!code || !n) return; e = (a + n - 1) >> 12; pthread_mutex_lock(&lk); for (p = a >> 12; p <= e; p++) drop(p); pthread_mutex_unlock(&lk); }
u32 h_icbi(ppc *c, u32 i)
{
    u32 a = ((RA ? c->r[RA] : 0) + c->r[RB]) & ~31, *sh; int k; if (ptab[a >> 12] == missp) return 0;
    sh = SHADOW(a >> 12) + (a >> 2 & 1023); for (k = 0; k < 8; k++) if (sh[k] && sh[k] != ld32(c, a + 4 * k)) {
        /* a run of instructions has at most 128 of them, so only code that starts in the 127 before can have these */
        u8 **sl = (u8 **)ptab[a >> 12]; int e = a >> 2 & 1023, b = e < 127 ? 0 : e - 127; pthread_mutex_lock(&lk); if (ptab[a >> 12] != missp) { for (; b < e + 8; b++) sl[b] = s_miss; memset(sh, 0, 32); } pthread_mutex_unlock(&lk); n_drop++; return 0; }
    n_same++; return 0;
}
static void init(ppc *c)
{
    static const u8 push[] = { 0x55, 0x53, 0x56, 0x57 }, pop[] = { 0x5f, 0x5e, 0x5b, 0x5d, 0xc3 }; u8 *l2, *j; void *p1, *p2, *p3;
    pthread_mutex_lock(&lk); if (code) { pthread_mutex_unlock(&lk); return; }
    { const char *v = getenv("CLASSICUS_CODE_MB"); u32 m = v ? atoi(v) : 0; if (m >= 1 && m <= CODE_SIZE >> 20) code_max = m << 20; if (code_max > CODE_SIZE) code_max = CODE_SIZE; }
    MEMD = (u32)c->mem;
    p1 = mmap(0, 4u << 20, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); p2 = mmap(0, FIX_MAX * sizeof *fix, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    p3 = mmap(0, CODE_SIZE + SLOT_SIZE, 7, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (p1 == MAP_FAILED || p2 == MAP_FAILED || p3 == MAP_FAILED) { fprintf(stderr, "[engine] no memory for the translator\n"); exit(1); }
    ptab = p1; fix = p2; cp = p3;
    { u8 *base = cp; int k; slots = base + CODE_SIZE; missp = slots;
    k_sgn = (u32 *)cp; k_sgn[1] = k_sgn[3] = 0x80000000u; k_abs = k_sgn + 4; k_abs[0] = k_abs[2] = 0xffffffffu; k_abs[1] = k_abs[3] = 0x7fffffffu; k_nib = k_sgn + 8;
    for (k = 0; k < 16; k++) k_nib[k] = (k >> 3 & 1) | (k >> 2 & 1) << 8 | (k >> 1 & 1) << 16 | (u32)(k & 1) << 24;
    cp += 128; s_enter = cp; memcpy(cp, push, sizeof push); cp += sizeof push; RB_(0x8b, BP, SP, 20); ALUI(5, BP, (u32)-0x80); RB_(0x8b, AX, SP, 24); E8(0xff); E8(0xe0);
    s_leave = cp; l2 = cp; memcpy(cp, pop, sizeof pop); cp += sizeof pop;
    s_poll = cp; RC(0x89, AX, O(pc)); MOVCI(O(ex), EX_POLL); jto(s_leave);
    s_miss = cp; RC(0x89, AX, O(pc)); ALUI(5, SP, 12); RB_(0x8d, CX, BP, -0x80); RB_(0x89, CX, SP, 0); MOVI(AX, (u32)h_miss); E8(0xff); E8(0xd0); ALUI(0, SP, 12); RR(0x85, AX, AX); fixj(JCC(cE), l2); E8(0xff); E8(0xe0);
    s_call = cp; ALUI(5, SP, 8); RB_(0x8d, CX, BP, -0x80); RB_(0x89, CX, SP, 0); RB_(0x89, DX, SP, 4); E8(0xff); E8(0xd0); ALUI(0, SP, 8); RR(0x85, AX, AX); j = JCC(cNE); E8(0xc3); fixj(j, cp); ALUI(0, SP, 4); jto(l2);
    for (k = 0; k < 1024; k++) ((u8 **)missp)[k] = s_miss;
    code0 = (u8 *)(((u32)cp + 63) & ~63u); code = base; reset(); }
    pthread_mutex_unlock(&lk);
}
void jit_flush_all(void) { if (code) { pthread_mutex_lock(&lk); reset(); pthread_mutex_unlock(&lk); } }
#include <xmmintrin.h>
extern u32 dbg_addr, dbg_pc[];
void ppc_run_fast(ppc *c, u64 max)
{
    u8 *t; if (dbg_addr || dbg_pc[0]) { ppc_run(c, max); return; }
    if (!code) init(c); if (!c->ptab) { c->ptab = ptab; ppc_cr6 = v_cr6; }
    _mm_setcsr(c->mxcsr_ppc); unpack(c); c->ex = EX_NONE; __sync_fetch_and_add(&inside, 1);
    if ((t = h_miss(c))) ((void (*)(ppc *, u8 *))s_enter)(c, t);
    __sync_fetch_and_sub(&inside, 1); if (c->crmode) pack(c);
}
void ppc_warm(ppc *c) { init(c); }
/* a fault in translated code: c is complete afterwards, with pc at the instruction. regs: ebx, esi, edi */
int jit_fault32(ppc *c, u32 ip, const u32 *regs)
{
    u32 off, lo = 0, hi = nfix; int k; if (!code || ip < (u32)code || ip >= (u32)code + CODE_SIZE) return 0;
    off = ip - (u32)code; while (hi - lo > 1) { u32 m = (lo + hi) / 2; if (fix[m].off <= off) lo = m; else hi = m; }
    c->pc = fix[lo].pc; for (k = 0; k < NC; k++) { u32 b = fix[lo].map >> (8 * k) & 255; if (b & DIRTY) c->r[b & 31] = regs[k]; } return 1;
}
#endif
