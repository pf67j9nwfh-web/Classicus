/* Classicus engine: a PowerPC (G3) processor for Mac OS 9 on Intel Macs */
#ifndef PPC_H
#define PPC_H
#include <stdint.h>
#include <stddef.h>
static inline uint16_t bs16(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32; typedef int64_t s64; typedef int16_t s16;
typedef union { double d; u64 u; } fpr_t;
enum { EX_NONE, EX_SC, EX_TRAP, EX_ILLEGAL, EX_PRIV, EX_HOST, EX_POLL, EX_ICBI, EX_ALIGN, EX_STOP };
typedef struct ppc {
    u32 r[32];              /* 0x000 */
#ifdef __i386__
    u8 crb[32], pad1[32];   /* 0x080 the 32-bit translator's condition register: a byte for each bit, 0 or 1 */
#else
    s64 crv[8];             /* 0x080 the translator's condition register: EQ low half 0, GT > 0, LT bit 62; SO in crs */
#endif
    u32 pc, lr, ctr, cr;    /* 0x0c0 */
    u8 so, ov, ca, pad0;    /* 0x0d0 each 0 or 1 */
    u32 xer;                /* 0x0d4 the bits other than SO, OV and CA */
    u8 crs[8];              /* 0x0d8 */
    volatile u32 *pollp;    /* 0x0e0 nonzero there: leave translated code at the next chance */
    u8 *mem;                /* 0x0e8 guest address 0 */
    u32 ex, exinfo;         /* 0x0f0 why run() returned; address for EX_ICBI */
    void *ptab;             /* 0x0f8 */
    fpr_t f[32];            /* 0x100 */
    s64 crtab[8];
    u32 fpscr, msr, vrsave;
    u32 res_addr, res_val, res_on;
    u64 icount;
    void *user;
    u32 mxcsr_ppc;          /* host rounding for the guest */
    u32 crmode;             /* 1: crv and crs hold the condition register, 0: cr */
    u32 vscr;
    u64 v[32][2] __attribute__((aligned(16)));           /* AltiVec: see vec.c */
    u8 vrev[16] __attribute__((aligned(16)));
} ppc;
extern u64 (*ppc_timebase)(void);
extern int (*ppc_is_host)(ppc *, u32 pc);   /* a branch to this address leaves the engine */
void ppc_run(ppc *c, u64 max);              /* interprets until something needs attention; c->ex says what */
void ppc_step1(ppc *c);                     /* one instruction at c->pc */
static inline u32 ld32(ppc *c, u32 a) { return __builtin_bswap32(*(volatile u32 *)(c->mem + a)); }
static inline void st32(ppc *c, u32 a, u32 v) { *(volatile u32 *)(c->mem + a) = __builtin_bswap32(v); }
static inline u32 get_xer(ppc *c) { return c->xer | (u32)c->so << 31 | (u32)c->ov << 30 | (u32)c->ca << 29; }
static inline void set_xer(ppc *c, u32 v) { c->xer = v & 0xff7f; c->so = v >> 31; c->ov = v >> 30 & 1; c->ca = v >> 29 & 1; }
void ppc_set_rounding(ppc *c);
void ppc_run_fast(ppc *c, u64 max);
void jit_sync(ppc *c);                       /* after leaving translated code in the middle: cr */
int jit_fault(ppc *c, u64 rip, const u64 *regs);  /* a memory fault in translated code: puts the registers back */
int jit_fault32(ppc *c, u32 ip, const u32 *regs);
void jit_invalidate(u32 a, u32 n);
void jit_flush_all(void);
int ppc_vec(ppc *c, u32 i); int ppc_vecmem(ppc *c, u32 i); extern const u8 ppc_vrev[16]; extern void (*ppc_cr6)(ppc *, u32);
#endif
