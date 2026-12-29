/* Classicus engine, Mac OS X side: runs Mac OS 9 for a TruBlueEnvironment that itself runs under Rosetta.
   engine <TruBlueEnvironment> [args]   (CLASSICUS_LIBS: libraries to load into it) */
#include "ppc.h"
#include "ctl.h"
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/mach_time.h>
#include <servers/bootstrap.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <sys/ucontext.h>
extern void ppc_run_fast(ppc *, u64);
#ifdef __i386__         /* the engine for 32-bit processors: see room() */
#define MEM_AT 0x22000000u
#ifndef __DARWIN_UNIX03
#define __DARWIN_UNIX03 0
#endif
#if __DARWIN_UNIX03
#define STATE __ss
#define FAULT(u) ((ucontext_t *)u)->uc_mcontext->__es.__faultvaddr
#define REG(r) __##r
#else
#define STATE ss
#define FAULT(u) ((ucontext_t *)u)->uc_mcontext->es.faultvaddr
#define REG(r) r
#endif
#endif
typedef struct cx {     /* one processor and the PowerPC thread it belongs to */
    ppc c; u32 ctl; int slot; semaphore_t semE, semP; sigjmp_buf jb; volatile int in_guest; u32 fault_ea, last_ea, last_gen; int same;
    int nomachsc; u32 vTrap, vSC, vInt, vPend, bda, bttd, twi; u64 ncalls, nswitch, nexc, nnotify; pthread_t th;
    int waits; } cx;
static cx *cxs[CTL_SLOTS]; static pthread_key_t key; static task_t ptask; static u8 *mem; static int logl; static pid_t child; static pthread_mutex_t maplock = PTHREAD_MUTEX_INITIALIZER; static volatile u32 mapgen;     /* counts the changes of memory */
#define LOG(...) do { fprintf(stderr, "[engine] " __VA_ARGS__); } while (0)
#define CT(o) (*(volatile u32 *)(mem + x->ctl + (o)))
#define CTR(o) __builtin_bswap32(CT(o))
#define CTW(o, v) (CT(o) = __builtin_bswap32(v))
static u64 timebase(void) { return mach_absolute_time(); }

/* Mac OS X 10.6 can map over what is there; 10.4 and 10.5 can't (their "flags" is a yes or no, and yes means anywhere), so make room first.
   src 0: nothing there, no access. */
static int darwin(void) { static int v; if (!v) { struct utsname u; v = uname(&u) < 0 ? 0 : atoi(u.release); if (!v) v = 10; } return v; }
static kern_return_t map_over(mach_vm_address_t t, mach_vm_size_t n, mach_port_t task, mach_vm_address_t src, vm_prot_t *cur, vm_prot_t *max)
{
    mach_vm_address_t at = t; kern_return_t e; int i;
    if (darwin() >= 10) return task ? mach_vm_remap(mach_task_self(), &at, n, 0, 0x4000 /* VM_FLAGS_OVERWRITE */, task, src, FALSE, cur, max, VM_INHERIT_NONE)
        : mach_vm_map(mach_task_self(), &at, n, 0, VM_FLAGS_FIXED | 0x4000, 0, 0, FALSE, VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_NONE);
    for (i = 0; i < 100; i++) {
        mach_vm_deallocate(mach_task_self(), t, n); at = t;
        e = task ? mach_vm_remap(mach_task_self(), &at, n, 0, FALSE, task, src, FALSE, cur, max, VM_INHERIT_NONE) : mach_vm_map(mach_task_self(), &at, n, 0, VM_FLAGS_FIXED, 0, 0, FALSE, VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_NONE);
        if (e != KERN_NO_SPACE) break;
    }
    return e;
}
/* memory: pages of the other process are mapped the first time they are touched */
static int map_page(u32 ga)
{
    u32 pa = ga >= 0xffc00000u && ga < 0xfffec000u ? ga - 0xffc00000u + ROM_BASE : ga, w;
    mach_vm_address_t a = pa, t; mach_vm_size_t n; vm_region_basic_info_data_64_t in; mach_msg_type_number_t k = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t o; kern_return_t e; vm_prot_t cur, max;
    if (mach_vm_region(ptask, &a, &n, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&in, &k, &o) || a > pa || !in.protection) return 0;
    w = pa & ~0x3ffffffu; if (a < w) { n -= w - a; a = w; } if (a + n > (u64)w + 0x4000000) n = (u64)w + 0x4000000 - a;
    t = (mach_vm_address_t)(uintptr_t)(mem + (u32)(a - pa + ga));
    e = map_over(t, n, ptask, a, &cur, &max);
    if (e) { LOG("can't map %x+%x: %s\n", (u32)a, (u32)n, mach_error_string(e)); return 0; }
    if (!(cur & VM_PROT_WRITE)) mach_vm_protect(mach_task_self(), t, n, 0, VM_PROT_READ | (max & VM_PROT_WRITE));     /* Rosetta protects the pages it has translated */
    if (pa != CTL_ADDR) {
        u32 p = a >> 12, q = (u32)((a + n - 1) >> 12), r; u8 *b = mem + CTL_NOW;
        for (r = p >> 8; r <= q >> 8; r++) mem[CTL_MAPPED + r] = 1;
        if (pa == ga) while (p <= q) { if (!(p & 7) && !b[p >> 3]) { p += 8; continue; } if (b[p >> 3] >> (p & 7) & 1) mach_vm_protect(mach_task_self(), (mach_vm_address_t)(uintptr_t)mem + ((u64)p << 12), 4096, 0, VM_PROT_READ); p++; }
    }
    if (logl > 2) { mach_vm_address_t q = t; mach_vm_size_t z; vm_region_basic_info_data_64_t j; mach_msg_type_number_t kk = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t oo; kern_return_t r = mach_vm_region(mach_task_self(), &q, &z, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&j, &kk, &oo);
        char buf[8]; mach_vm_size_t got = 0; kern_return_t r2 = mach_vm_read_overwrite(mach_task_self(), t, 8, (mach_vm_address_t)(uintptr_t)buf, &got), r3 = mach_vm_read_overwrite(ptask, a, 8, (mach_vm_address_t)(uintptr_t)buf, &got);
        LOG("here: %x: %llx+%llx prot %x/%x shared %x reserved %x; want %llx; read %x, there %x (region prot %x/%x, shared %x)\n", r, q, z, j.protection, j.max_protection, j.shared, j.reserved, t, r2, r3, in.protection, in.max_protection, in.shared); }
    if (logl) LOG("mapped %08x+%x (for %08x, prot %x/%x)\n", (u32)a, (u32)n, ga, cur, max);
    return 1;
}
static void picture_diff(cx *x)
{
    static struct { u32 base; size_t n; u8 *copy; } p[4]; u32 base = CTR(C_VA), rb = CTR(C_VN), w = CTR(C_VW), h = CTR(C_VH), y, y0 = h, y1 = 0, x0 = w, x1 = 0, rx, ry, rw, rh; int i, k; size_t n = (size_t)w * h;
    for (i = 0; i < 4; i++) if (p[i].base == base || !p[i].base) break; if (i == 4) i = 0;
    if (p[i].base != base || p[i].n != n) { free(p[i].copy); p[i].copy = calloc(1, n); p[i].base = base; p[i].n = n; y0 = 0; y1 = h; x0 = 0; x1 = w; }
    rx = CTR(C_VX); ry = CTR(C_VY); rw = CTR(C_VRW); rh = CTR(C_VRH); if (rx > w) rx = w; if (rw > w - rx) rw = w - rx; if (ry > h) ry = h; if (rh > h - ry) rh = h - ry;
    if (x1 && !(rx | ry) && rw == w && rh == h) { for (y = 0; y < h; y++) memcpy(p[i].copy + (size_t)y * w, mem + base + (size_t)y * rb, w); }
    else for (y = ry, x1 = 0, x0 = w, y0 = h, y1 = 0; y < ry + rh; y++) {
        const u8 *s = mem + base + (size_t)y * rb + rx; u8 *d = p[i].copy + (size_t)y * w + rx; u32 a, b; if (!memcmp(s, d, rw)) continue;
        for (a = 0; a + 4 < rw && *(u32 *)(s + a) == *(u32 *)(d + a); a += 4); for (b = rw; b > a + 4 && *(u32 *)(s + b - 4) == *(u32 *)(d + b - 4); b -= 4);
        if (a + rx < x0) x0 = a + rx; if (b + rx > x1) x1 = b + rx; if (y < y0) y0 = y; y1 = y + 1; memcpy(d, s, rw);
    }
    k = y1 > y0 && x1 > x0; CTW(C_VR, k ? x0 : 0); CTW(C_VR + 4, k ? y0 : 0); CTW(C_VR + 8, k ? x1 : 0); CTW(C_VR + 12, k ? y1 : 0); __sync_synchronize();
}
static void *forgetter(void *v)     /* the PowerPC process has changed some of its memory */
{
    static cx y; cx *x = &y; semaphore_t sv, sw; mach_msg_type_name_t acq; x->ctl = CTL_ADDR; pthread_setspecific(key, x);
    if (mach_port_extract_right(ptask, CTR(C_SEMV), MACH_MSG_TYPE_COPY_SEND, &sv, &acq) || mach_port_extract_right(ptask, CTR(C_SEMW), MACH_MSG_TYPE_COPY_SEND, &sw, &acq)) { LOG("no memory semaphores\n"); exit(1); }
    for (;;) {
        u32 a, n; mach_vm_address_t t; kern_return_t e; if (semaphore_wait(sv)) continue; if (CTR(C_VOP) == 1) { picture_diff(x); semaphore_signal(sw); continue; }
        a = CTR(C_VA); n = CTR(C_VN); t = (mach_vm_address_t)(uintptr_t)mem + a; if (logl > 1) LOG("forget %08x+%x\n", a, n);
        pthread_mutex_lock(&maplock); mapgen++;
        if ((e = map_over(t, n, 0, 0, 0, 0))) LOG("can't forget %x+%x: %s\n", a, n, mach_error_string(e));
        pthread_mutex_unlock(&maplock); jit_invalidate(a, n); semaphore_signal(sw);
    }
    return 0;
}
static void on_fault(int s, siginfo_t *si, void *u)
{
#ifdef __i386__
    u32 a = FAULT(u) - MEM_AT; cx *x = pthread_getspecific(key); int ok;
    if (!x) { LOG("engine bug: signal %d at %08x, instruction %08x\n", s, (u32)FAULT(u), (u32)((ucontext_t *)u)->uc_mcontext->STATE.REG(eip)); _exit(9); }
#else
    u64 a = (darwin() >= 10 ? (u64)si->si_addr : ((ucontext_t *)u)->uc_mcontext->__es.__faultvaddr) - (u64)mem; cx *x = pthread_getspecific(key); int ok;
    if (a >> 32 || !x) { LOG("engine bug: signal %d at %p, guest pc %08x\n", s, si->si_addr, x ? x->c.pc : 0); _exit(9); }
#endif
    /* the same page again and again: mapping it doesn't help, the access isn't allowed. Not if memory has changed since: each new
       application may touch its memory first in the same place. */
    if ((u32)a >> 12 == x->last_ea >> 12 && x->last_gen == mapgen) x->same++; else x->same = 0; x->last_ea = a; x->last_gen = mapgen;
    if (x->same < 3) { pthread_mutex_lock(&maplock); ok = map_page(a & ~0xfffu); pthread_mutex_unlock(&maplock); if (ok) return; }
    if (!x->in_guest) { LOG("fault at %08x outside the guest\n", (u32)a); _exit(9); }
#ifdef __i386__
    { u32 g[3]; g[0] = ((ucontext_t *)u)->uc_mcontext->STATE.REG(ebx); g[1] = ((ucontext_t *)u)->uc_mcontext->STATE.REG(esi); g[2] = ((ucontext_t *)u)->uc_mcontext->STATE.REG(edi); jit_fault32(&x->c, ((ucontext_t *)u)->uc_mcontext->STATE.REG(eip), g); }
#else
    { x86_thread_state64_t *r = &((ucontext_t *)u)->uc_mcontext->__ss; u64 g[16] = { r->__rax, r->__rcx, r->__rdx, r->__rbx, r->__rsp, r->__rbp, r->__rsi, r->__rdi, r->__r8, r->__r9, r->__r10, r->__r11, r->__r12, r->__r13, r->__r14, r->__r15 }; jit_fault(&x->c, r->__rip, g); }
#endif
    x->fault_ea = a; x->same = 0; siglongjmp(x->jb, 1);
}

static void sem_post_wait(cx *x, int req)
{
#ifdef __i386__
    static int one; if (!one) { size_t n = sizeof one; if (sysctlbyname("hw.activecpu", &one, &n, 0, 0) || one < 1) one = 1; if (one > 1) one = 2; }      /* a Core Solo: the other side can't answer while this one waits */
    #define SPIN_FROM (one == 1 ? 20000 : x->waits ? 19000 : 0)
#else
#define SPIN_FROM (x->waits ? 19000 : 0)
#endif
    int i; CTW(C_REQ, req); __sync_synchronize(); CTW(C_STATE, 1); __sync_synchronize();
    if (CT(C_WAITP)) semaphore_signal(x->semP);
    for (i = SPIN_FROM; i < 20000; i++) { if (CTR(C_STATE) == 2) goto got; __asm__ volatile("pause"); }
    CTW(C_WAITE, 1); __sync_synchronize();
    while (CTR(C_STATE) != 2) { mach_timespec_t t = { 0, 100000000 }; semaphore_timedwait(x->semE, t); if (CTR(C_STATE) == 3) { LOG("processor %d ends\n", x->slot); cxs[x->slot] = 0; pthread_exit(0); } }
    CTW(C_WAITE, 0);
got: CTW(C_STATE, 0);
}
static struct { u32 fn, n; u64 t; } hstat[0x40000]; static u64 t_guest, t_host;
static void hstats(void)     /* CLASSICUS_WATCH: where the time went since the last time */
{
    static u64 lg, lh; int i, k; LOG("Mac OS 9 %llu ms, Mac OS X %llu ms\n", (t_guest - lg) / 1000000, (t_host - lh) / 1000000); lg = t_guest; lh = t_host;
    for (k = 0; k < 14; k++) { int b = 0; for (i = 1; i < 0x40000; i++) if (hstat[i].t > hstat[b].t) b = i; if (!hstat[b].t) break; LOG("  %08x: %u calls, %llu ms\n", hstat[b].fn, hstat[b].n, hstat[b].t / 1000000); hstat[b].t = hstat[b].n = 0; }
    for (i = 0; i < 0x40000; i++) hstat[i].t = hstat[i].n = 0;
}
/* the most frequent ones, answered here */
#define LL(a) ((u64)ld32(c, a) << 32 | ld32(c, (a) + 4))
#define SLL(a, v) do { u64 v_ = (v); st32(c, a, v_ >> 32); st32(c, (a) + 4, v_); } while (0)
static u64 hostclock(ppc *c) { union { u64 u; double d; } k; u32 p = ld32(c, 0x5e0887f4u); k.u = LL(p); return (u64)((double)mach_absolute_time() * k.d); }
static int host_fast(cx *x, u32 fn)
{
    ppc *c = &x->c;
    switch (fn) {
    case 0x5e07c80cu: { u64 t = mach_absolute_time(); c->r[3] = t >> 32; c->r[4] = (u32)t; break; }      /* mach_absolute_time */
    case 0x5e010d28u: if (!LL(0x5e08db40u) && LL(0x5e083798u)) SLL(0x5e08db40u, hostclock(c) - LL(0x5e083798u)); break;        /* stops the clock for calls to Mac OS X */
    case 0x5e010e0cu: if (LL(0x5e08db40u)) { SLL(0x5e0837a0u, LL(0x5e0837a0u) + hostclock(c) - LL(0x5e083798u) - LL(0x5e08db40u)); SLL(0x5e08db40u, 0); } break;      /* and lets it go on */
    default: return 0;
    }
    c->pc = c->lr & ~3; c->res_on = 0; x->ncalls++; return 1;
}
static u32 c_fn(cx *x, u32 fn, int k) { int b = fn == 0x5e03c8c0u; return k ? x->c.r[2 + k + b] : b ? x->c.r[3] & 0xffff : fn; }
static struct { u64 t; u32 fn, a, b, c, r, lr, took; } ring[8192]; static u32 nring;      /* kill -INFO writes the last calls to Mac OS X to /tmp/classicus-calls */
static void ring_dump(void)
{
    FILE *f = fopen("/tmp/classicus-calls", "w"); u32 k; u64 now = mach_absolute_time(); if (!f) return;
    for (k = nring > 8192 ? nring - 8192 : 0; k < nring; k++) { int i = k & 8191; fprintf(f, "%8.1f %s%x(%x, %x, %x) = %x from %x, %u us\n", ((double)ring[i].t - (double)now) / 1e6, ring[i].fn < 0x1000 ? "BAL" : "", ring[i].fn, ring[i].a, ring[i].b, ring[i].c, ring[i].r, ring[i].lr, ring[i].took); }
    fclose(f);
}
static void host_call(cx *x, u32 fn)
{
    u32 a0 = c_fn(x, fn, 0), a1 = c_fn(x, fn, 1), a2 = c_fn(x, fn, 2), a3 = c_fn(x, fn, 3), l0 = x->c.lr;
    u64 t0 = mach_absolute_time(), t1;
    ppc *c = &x->c; int i; static u32 seen[4096]; u32 sel = c->r[3] & 0xffff; x->ncalls++;
    if (logl > 1 || (logl && seen[fn >> 2 & 4095] != fn)) { seen[fn >> 2 & 4095] = fn; LOG("host %08x(%x, %x, %x, %x) from %08x\n", fn, c->r[3], c->r[4], c->r[5], c->r[6], c->lr); }
    CTW(C_FN, fn); for (i = 0; i < 32; i++) CTW(C_R + 4 * i, c->r[i]);
    for (i = 1; i < 14; i++) *(volatile u64 *)(mem + x->ctl + C_F + 8 * i) = __builtin_bswap64(c->f[i].u);
    x->waits = fn == 0x5e03c8c0u && sel == 0x37;      /* Mac OS 9 has nothing to do: this takes long */
    sem_post_wait(x, 1);
    c->r[3] = CTR(C_R + 12); c->r[4] = CTR(C_R + 16); c->f[1].u = __builtin_bswap64(*(volatile u64 *)(mem + x->ctl + C_F + 8));
    c->pc = c->lr & ~3; c->res_on = 0;
    if (!x->slot) { int i = nring++ & 8191; ring[i].t = t0; ring[i].fn = a0; ring[i].a = a1; ring[i].b = a2; ring[i].c = a3; ring[i].r = c->r[3]; ring[i].lr = l0; ring[i].took = (mach_absolute_time() - t0) / 1000; }
    if (!x->slot) { static u64 last; int h; if (fn == 0x5e03c8c0u) fn = 0x5d000000u + (sel << 2); h = fn >> 2 & 0x3ffff; t1 = mach_absolute_time(); hstat[h].fn = fn; hstat[h].n++; hstat[h].t += t1 - t0; t_host += t1 - t0; if (last) t_guest += t0 - last; last = t1; }
}
#define TS(k) (C_TS + 4 * (k))
static void exception(cx *x, int type, int code, u32 sub, int vec)
{
    ppc *c = &x->c; int i; c->res_on = 0;
    if (x->nexc++ < 60 || logl > 1) LOG("exception %d code %d at %08x (instr %08x) sub %08x r1 %08x lr %08x\n", type, code, c->pc, x->fault_ea == c->pc ? 0 : ld32(c, c->pc), sub, c->r[1], c->lr);
    if (x->nexc < 60 && c->pc >> 20 == 0x680) {     /* in Mac OS 9's 68k emulator: D0-D7, A0-A6, the 68k stack and program counter */
        LOG("  68k pc %08x, D", c->r[24]); for (i = 8; i < 16; i++) fprintf(stderr, " %x", c->r[i]); fprintf(stderr, ", A"); for (i = 16; i < 23; i++) fprintf(stderr, " %x", c->r[i]); fprintf(stderr, "\n"); }
    CTW(TS(0), c->pc); CTW(TS(1), c->msr | (vec == 7 ? code == 3 ? 0x40000 : code == 2 ? 0x80000 : 0x20000 : 0)); for (i = 0; i < 32; i++) CTW(TS(2 + i), c->r[i]);
    CTW(TS(34), c->cr); CTW(TS(35), get_xer(c)); CTW(TS(36), c->lr); CTW(TS(37), c->ctr); CTW(TS(38), 0); CTW(TS(39), c->vrsave);
    CTW(C_EXC, type); CTW(C_EXC + 4, code); CTW(C_EXC + 8, sub); CTW(C_EXC + 12, type == 1 ? sub : 0); CTW(C_EXC + 16, type == 1 ? code == 2 ? 0x0a000000 : 0x40000000 : 0); CTW(C_EXC + 20, vec);
    for (i = 0; i < 32; i++) *(volatile u64 *)(mem + x->ctl + C_F + 8 * i) = __builtin_bswap64(c->f[i].u); CTW(C_PC + 24, c->fpscr);
    x->waits = 0; sem_post_wait(x, 2);
    if (CTR(C_R + 12)) { LOG("not handled: Classic stops\n"); if (child) kill(child, SIGTERM); exit(3); }
    c->pc = CTR(TS(0)); c->msr = CTR(TS(1)) & 0xffff; for (i = 0; i < 32; i++) c->r[i] = CTR(TS(2 + i));
    c->cr = CTR(TS(34)); set_xer(c, CTR(TS(35))); c->lr = CTR(TS(36)); c->ctr = CTR(TS(37)); c->vrsave = CTR(TS(39));
    for (i = 0; i < 32; i++) c->f[i].u = __builtin_bswap64(*(volatile u64 *)(mem + x->ctl + C_F + 8 * i));
}

/* ---- xnu's Blue Box support (osfmk/ppc/atomic_switch.s, PseudoKernel.c) ---- */
#define BD(o) ld32(c, x->bttd + (o))
#define BDW(o, v) st32(c, x->bttd + (o), v)
enum { TRAPV = 0, SCV = 4, INTV = 8, PENDV = 12, ICW = 32, NEWST = 36, TESTM = 40, POSTM = 44 };
static void call_pk(cx *x, u32 vec)
{
    ppc *c = &x->c; u32 bda = x->bda; c->res_on = 0; x->nswitch++;     /* every trap and interrupt ends an lwarx reservation: Mac OS 9's lists depend on it */ x->nomachsc = 0;
    if (x->vInt) {
        u32 icw = BD(ICW), st = icw & 0xf0000;
        icw = (icw & ~0xf0000u) | 0x10000; if (st == 0x20000) icw = (icw & ~15u) | (c->cr >> 20 & 15);
        BDW(ICW, icw);
    }
    st32(c, bda, c->pc); st32(c, bda + 12, c->r[1]); c->msr &= ~0x600u; st32(c, bda + 4, c->msr);
    c->r[1] = ld32(c, bda + 8); c->pc = vec;
}
static void exit_pk(cx *x)
{
    ppc *c = &x->c; u32 icw, ns, bda = x->bda; c->res_on = 0; x->nswitch++; x->nomachsc = 1; c->ctr = ld32(c, bda + 12);
    if (x->vInt) {
        ns = BD(NEWST); icw = (BD(ICW) & ~0xf0000u) | (ns & 0xf0000);
        if (ns == 0x20000) c->cr = (c->cr & ~0xf00000u) | (icw & 15) << 20;
        else if (icw & BD(TESTM)) { x->nomachsc = 0; st32(c, bda + 12, c->r[1]); c->r[1] = ld32(c, bda + 8); c->pc = x->vPend; return; }
        BDW(ICW, icw);
    }
    c->msr = (c->msr & ~0xf00u) | (ld32(c, bda + 4) & 0xf00); c->pc = ld32(c, bda);
}
static void notify(cx *x)      /* bbSetRupt */
{
    ppc *c = &x->c; u32 icw = BD(ICW), st = icw >> 16 & 15, bda = x->bda; c->res_on = 0; x->nnotify++;
    if (st == 2) { c->cr |= BD(POSTM); return; }
    if (st == 3) {
        icw = (icw & ~0xf0000u) | 0x10000; BDW(ICW, icw); st32(c, bda, c->pc); c->pc = x->vInt; st32(c, bda + 12, c->r[1]); c->r[1] = ld32(c, bda + 8);
        st32(c, bda + 4, c->msr); c->msr &= ~0x600u; x->nomachsc = 0;
    }
    if (st >= 1 && st <= 5) BDW(ICW, icw | (BD(POSTM) >> 20 & 15));
}

static int is_host(ppc *c, u32 pc)
{
    if (pc < 0x40000000u) return 0;
#define IN_PK(a) ((a) >= 0x5e008e00u && (a) < 0x5e00b200u)
    if (pc >= 0x5e002000u && pc < 0x5e07c25cu) return (!IN_PK(pc) && IN_PK(c->lr)) || pc == 0x5e00aa98u;      /* the pseudo-kernel calls the rest of the program */
    if (pc >= 0x68000000u && pc < 0x69100000u) return 0;
    if (pc >= ROM_BASE) return 0;
    if (pc >= 0x41000000u && pc < 0x41002000u) return 0;
    if (pc >= 0x5fffe000u && pc < 0x5ffff000u) return 0;
    return 1;
}
static void dump(cx *x)
{
    ppc *c = &x->c; int i; LOG("processor %d: pc %08x lr %08x ctr %08x cr %08x icw %08x | calls %llu switches %llu exc %llu ints %llu instrs %lluM\n", x->slot, c->pc, c->lr, c->ctr, c->cr, x->bttd ? BD(ICW) : 0, x->ncalls, x->nswitch, x->nexc, x->nnotify, c->icount / 1000000);
    for (i = 0; i < 32; i += 8) LOG("r%-2d %08x %08x %08x %08x %08x %08x %08x %08x\n", i, c->r[i], c->r[i+1], c->r[i+2], c->r[i+3], c->r[i+4], c->r[i+5], c->r[i+6], c->r[i+7]);
}
#ifdef PROFILE
extern u64 prof_op[2048 + 64], prof_reg[32], prof_blk, prof_ind;
static void prof_dump(void)
{
    int i, k; for (i = 0; i < 32; i += 8) LOG("reg r%d: %llu %llu %llu %llu %llu %llu %llu %llu (M)\n", i, prof_reg[i]>>20, prof_reg[i+1]>>20, prof_reg[i+2]>>20, prof_reg[i+3]>>20, prof_reg[i+4]>>20, prof_reg[i+5]>>20, prof_reg[i+6]>>20, prof_reg[i+7]>>20);
    LOG("taken branches %lluM, in 68k emulator %lluM\n", prof_blk>>20, prof_ind>>20);
    { static char u[2112]; memset(u, 0, sizeof u); for (k = 0; k < 90; k++) { int b = 0; for (i = 0; i < 2112; i++) if (!u[i] && prof_op[i] > prof_op[b]) b = i; if (!prof_op[b]) break; u[b] = 1; LOG("op %d.%d: %lluK\n", b < 64 ? b : b < 1088 ? 31 : b < 1600 ? 19 : 63, b < 64 ? 0 : (b - 64) & (b < 1088 ? 1023 : 511), prof_op[b] >> 10); } }
}
#else
#define prof_dump()
#endif
/* a setting: from the environment or the settings file of the shim */
static const char *setting(const char *k)
{
    static char l[256]; const char *v = getenv(k); FILE *f; size_t n = strlen(k); if (v) return v;
    if (!(v = getenv("CLASSICUS_CONF")) || !(f = fopen(v, "r"))) return 0;
    while (fgets(l, sizeof l, f)) if (!strncmp(l, k, n) && l[n] == '=') { fclose(f); l[strcspn(l, "\r\n")] = 0; return l + n + 1; }
    fclose(f); return 0;
}
static void *watch(void *a) { int s = atoi(setting("CLASSICUS_WATCH")), i; for (;;) { sleep(s); for (i = 0; i < CTL_SLOTS; i++) if (cxs[i]) dump(cxs[i]); prof_dump(); hstats(); } return a; }

static volatile int asked; static void ask(int s) { asked = 1; }     /* kill -INFO: where is Mac OS 9? */
static void where(void)
{
    int i, k; cx *x = cxs[0]; if (!x) return; asked = 0; ring_dump(); hstats();
    for (k = 0; k < 40; k++) { ppc *c = &x->c; LOG("  pc %08x lr %08x r1 %08x r2 %08x r12 %08x r14 %08x r24 %08x\n", c->pc, c->lr, c->r[1], c->r[2], c->r[12], c->r[14], c->r[24]); usleep(3000 + k * 37); }
    for (i = 0; i < CTL_SLOTS; i++) if (cxs[i]) dump(cxs[i]);
    hstats();
}

static void run(cx *x)
{
    ppc *c = &x->c;
    /* once is enough, and saves a system call each time */
    if (sigsetjmp(x->jb, 1)) { x->in_guest = 0; jit_sync(c); exception(x, 1, mem[CTL_NOW + (x->fault_ea >> 15)] >> (x->fault_ea >> 12 & 7) & 1 ? 2 : 1, x->fault_ea, 3); }
    for (;;) {
        x->in_guest = 1; ppc_run_fast(c, 100000000); x->in_guest = 0;
        switch (c->ex) {
        case EX_STOP: case EX_ICBI: case EX_POLL: break;
        case EX_HOST:
            if (c->pc == 0xdead0000u) { CTW(C_R + 12, c->r[3]); LOG("processor %d returned %x\n", x->slot, c->r[3]); CTW(C_REQ, 3); CTW(C_STATE, 1); if (CT(C_WAITP)) semaphore_signal(x->semP); return; }
            /* TruBlueEnvironment, this program's libraries and Mac OS X's: anything else is a wild jump of a Mac OS 9 program, and that is an exception */
            if (!((c->pc >= 0x5c000000u && c->pc < 0x5f000000u) || (c->pc >= 0x8f000000u && c->pc < 0xf0000000u)) || c->pc & 3) {
                static int n; u32 a = c->pc, f = c->r[1]; int i; if (n++ < 10) { LOG("jump to %08x\n", a); dump(x); LOG("  called from %08x", c->lr); for (i = 0; i < 14 && f > 0x1000 && f < 0x40000000u && !(f & 3); i++) { f = ld32(c, f); if (f > 0x1000 && f < 0x40000000u) fprintf(stderr, " %x", ld32(c, f + 8)); } fprintf(stderr, "\n"); }
                x->fault_ea = a; exception(x, 1, 1, a, 4); break; }
            if (!host_fast(x, c->pc)) host_call(x, c->pc); break;
        case EX_SC:
            if (c->r[0] >= 0xfffffffeu && (x->nomachsc || !x->vInt)) { c->cr = (c->cr & ~0x20000000u) | (x->vInt ? 0 : 0x20000000u); if (c->r[0] == 0xfffffffeu) c->r[0] = CTR(C_TASKENV); c->pc += 4; break; }
            if (x->nomachsc) { c->pc += 4; call_pk(x, x->vSC); break; }
            LOG("system call %x at %08x\n", c->r[0], c->pc); c->pc += 4; break;
        case EX_TRAP:
            if (c->pc - x->twi <= 64) { if (c->pc - x->twi == 64) exit_pk(x); else call_pk(x, x->vTrap); break; }
            exception(x, 6, 1, c->pc, 7); break;
        case EX_PRIV: exception(x, 2, 3, c->pc, 7); break;
        case EX_ILLEGAL: exception(x, 2, 2, c->pc, 7); break;
        }
        if (!x->slot && *c->pollp) { CTW(C_NOTIFY, 0); __sync_synchronize(); notify(x); }
    }
}
extern u32 dbg_addr, dbg_val, dbg_ring[256]; extern int dbg_pos; extern void (*dbg_hit)(ppc *, u32);
static void hit(ppc *c, u32 pc)
{
    static int n; int i; if (n++ > 40) return; LOG("*** %04x stored at %x by %08x\n", dbg_val, dbg_addr, pc); dump(c->user);
    { char l[1024] = ""; for (i = 0; i < 96; i++) sprintf(l + strlen(l), " %08x", dbg_ring[(dbg_pos - 96 + i) & 255]); LOG("branches:%s\n", l); }
    { u32 a7 = c->r[1]; char l[1024] = ""; for (i = 0; i < 80; i++) sprintf(l + strlen(l), " %08x", ld32(c, a7 + 4 * i)); LOG("stack:%s\n", l); }
}
extern u32 dbg_pc[8]; extern void (*dbg_brk)(ppc *);
static void hexl(ppc *c, const char *n, u32 a, int words)
{
    char l[2048] = ""; int i; if (a > 0x3ffff000u) return;
    for (i = 0; i < words; i++) sprintf(l + strlen(l), " %08x", ld32(c, a + 4 * i)); LOG("  %s %08x:%s\n", n, a, l);
}
static void onbrk(ppc *c)
{
    static int n; char *s = getenv("CLASSICUS_BRKN"); if (n++ > (s && *s ? atoi(s) : 60)) return;
    LOG("--- at %08x\n", c->pc); dump(c->user); hexl(c, "stack", c->r[1], 64);
    if (getenv("CLASSICUS_BRKH") && *getenv("CLASSICUS_BRKH")) { u32 h = strtoul(getenv("CLASSICUS_BRKH"), 0, 16), p = ld32(c, c->r[1] + h); hexl(c, "arg", p, 16); hexl(c, "arg*", ld32(c, p), 16); hexl(c, "arg**", ld32(c, ld32(c, p)), 32); }
}
static void *processor(void *a)
{
    int slot = (int)(long)a, i; cx *x = calloc(1, sizeof *x); ppc *c = &x->c; kern_return_t e; mach_msg_type_name_t acq; stack_t ss;
    pthread_setspecific(key, x); ss.ss_sp = malloc(65536); ss.ss_size = 65536; ss.ss_flags = 0; sigaltstack(&ss, 0);
    x->slot = slot; x->ctl = CTL_ADDR + slot * 0x1000; c->mem = mem; c->user = x; x->th = pthread_self();
    if ((e = mach_port_extract_right(ptask, CTR(C_SEME), MACH_MSG_TYPE_COPY_SEND, &x->semE, &acq)) || (e = mach_port_extract_right(ptask, CTR(C_SEMP), MACH_MSG_TYPE_COPY_SEND, &x->semP, &acq))) { LOG("semaphores: %s\n", mach_error_string(e)); exit(1); }
    c->pollp = (u32 *)(mem + x->ctl + C_NOTIFY);
    for (i = 0; i < 32; i++) c->r[i] = CTR(C_R + 4 * i);
    c->pc = CTR(C_PC); c->lr = CTR(C_PC + 4); c->msr = 0xd030; ppc_set_rounding(c);
    x->twi = CTR(C_TWI); x->bda = CTR(C_DESC); x->bttd = x->bda & ~0xfffu; x->vTrap = BD(TRAPV); x->vSC = BD(SCV); x->vInt = BD(INTV); x->vPend = BD(PENDV); cxs[slot] = x;
    LOG("processor %d starts: pc %08x r1 %08x traps %08x descriptor %08x vectors %x %x %x %x\n", slot, c->pc, c->r[1], x->twi, x->bda, x->vTrap, x->vSC, x->vInt, x->vPend);
    if (!slot && getenv("CLASSICUS_DEBUG_STORE") && *getenv("CLASSICUS_DEBUG_STORE")) { sscanf(getenv("CLASSICUS_DEBUG_STORE"), "%x,%x", &dbg_addr, &dbg_val); dbg_hit = hit; }
    if (!slot && getenv("CLASSICUS_BRK") && *getenv("CLASSICUS_BRK")) { sscanf(getenv("CLASSICUS_BRK"), "%x,%x,%x,%x", &dbg_pc[0], &dbg_pc[1], &dbg_pc[2], &dbg_pc[3]); dbg_brk = onbrk; }
    run(x); cxs[slot] = 0; if (!slot) { int st; waitpid(child, &st, 0); exit(0); }
    return 0;
}

#ifdef __i386__
/* A 32-bit process has 4 GB for itself and for the PowerPC's 4 GB. That works because neither uses all of it: everything that Mac OS 9
   uses is at address + MEM_AT here (counted round the end), and falls between the places that belong to this process:
       PowerPC 00000000-6ddfffff  here 22000000-8fdfffff    Mac OS 9's memory, TruBlueEnvironment, Classicus
               6e000000-9defffff       90000000-bfefffff    Mac OS X's libraries, with strings that Mac OS 9 gets to see (OpenGL's names)
               9e000000-ddbfffff       c0000000-ffbfffff    the libraries' data, stacks
               f0000000-ffffffff       12000000-21ffffff    pictures, the ROM
   This program, its memory and the translated code are below 12000000 (the PowerPC's e0000000, where there is nothing), dyld is at 8fe00000
   (6de00000: nothing) and the stack of the first thread below c0000000: of its 8 MB only the last one is left (9df00000).
   Mac OS X's shared libraries would be at 90000000-afffffff, so the program starts itself again without them there (alone).
   Memory that belongs to nobody yet is taken here, so that nothing of this process gets there. */
static void alone(char **argv)
{
    char p[1024]; uint32_t n = sizeof p; if (getenv("CLASSICUS_ALONE")) { unsetenv("CLASSICUS_ALONE"); unsetenv("DYLD_SHARED_REGION"); return; }
    if (_NSGetExecutablePath(p, &n)) return; setenv("CLASSICUS_ALONE", "1", 1); setenv("DYLD_SHARED_REGION", "avoid", 1); execv(p, argv); unsetenv("CLASSICUS_ALONE"); unsetenv("DYLD_SHARED_REGION");
}
static void room(void)
{
    static const u32 r[][2] = { { 0x12000000, 0x8fe00000 }, { 0x90000000, 0xbff00000 }, { 0xc0000000, 0xffc00000 } }; int i; vm_prot_t c, m;
    map_over(0xbc000000, 0x3f00000, 0, 0, &c, &m);     /* the first thread needs little stack */
    if ((u32)&mach_msg < 0x90000000u) { kern_return_t e = map_over(0x90000000, 0x20000000, 0, 0, &c, &m); if (e) LOG("the shared libraries stay: %s\n", mach_error_string(e)); }     /* theirs, which nothing uses now */
    else LOG("with the shared libraries\n");
    for (i = 0; i < 3; i++) { u32 a = r[i][0], n;
        for (; a < r[i][1]; a += n) { mach_vm_address_t t = a, q = a; mach_vm_size_t z; vm_region_basic_info_data_64_t in; mach_msg_type_number_t k = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t o; kern_return_t e;
            if (mach_vm_region(mach_task_self(), &q, &z, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&in, &k, &o)) q = r[i][1];
            if (q <= a) { n = (u32)(q + z - a); if (in.protection) LOG("%08x+%x is in use here\n", a, n); continue; }
            n = (q < r[i][1] ? (u32)q : r[i][1]) - a;
            if ((e = mach_vm_map(mach_task_self(), &t, n, 0, VM_FLAGS_FIXED, 0, 0, FALSE, VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_NONE))) LOG("can't reserve %08x+%x: %s\n", a, n, mach_error_string(e)); } }
}
void thread(void *(*fn)(void *), void *arg)       /* with its stack below 12000000: Mac OS X would put it at b0000000 */
{
    pthread_t th; pthread_attr_t at; mach_vm_address_t a = 0; if (mach_vm_allocate(mach_task_self(), &a, 0x80000, VM_FLAGS_ANYWHERE)) { LOG("no room for a thread\n"); exit(1); }
    pthread_attr_init(&at); pthread_attr_setstack(&at, (void *)(u32)a, 0x80000); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); if (pthread_create(&th, &at, fn, arg)) { LOG("no thread\n"); exit(1); }
}
/* On 10.4 and 10.5 in a virtual machine, the first use of a page can stay in the kernel for ever, without the signal that maps it: seen with
   MEM_AT 21000000 and 21800000 at the PowerPC's address 0, not with multiples of 32 MB. Another signal mostly gets it going, so whoever is at
   the same instruction a second later gets one. */
static void nudged(int s) { }
static void nudge(void)
{
    static u32 was[CTL_SLOTS]; int i;
    for (i = 0; i < CTL_SLOTS; i++) { cx *x = cxs[i]; i386_thread_state_t t; mach_msg_type_number_t n = i386_THREAD_STATE_COUNT; u32 pc = 0;
        if (x && !thread_get_state(pthread_mach_thread_np(x->th), i386_THREAD_STATE, (thread_state_t)&t, &n)) { pc = t.REG(eip); if (pc == was[i]) pthread_kill(x->th, SIGUSR2); }
        was[i] = pc; }
}
#define pthread_create(t, at, fn, arg) thread(fn, arg)
#define pthread_detach(t)
#endif
struct msg { mach_msg_header_t h; mach_msg_body_t b; mach_msg_port_descriptor_t d; char trailer[64]; };
int main(int argc, char **argv)
{
    char name[64]; mach_port_t bp, sp; kern_return_t e; struct msg m; mach_vm_address_t a; mach_msg_type_name_t acq; struct sigaction sa; int i; pthread_t th; (void)th;
    if (argc < 2) return 2;
#ifdef __i386__
    alone(argv); room();
#endif
    { const char *v = setting("CLASSICUS_CODE_MB"); if (v) setenv("CLASSICUS_CODE_MB", v, 1); }
    setvbuf(stderr, 0, _IOLBF, 0); if (getenv("CLASSICUS_ENGINE_LOG")) logl = atoi(getenv("CLASSICUS_ENGINE_LOG"));
    snprintf(name, sizeof name, "net.classicus.engine.%d", getpid()); task_get_bootstrap_port(mach_task_self(), &bp);
    mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &sp); mach_port_insert_right(mach_task_self(), sp, sp, MACH_MSG_TYPE_MAKE_SEND);
    if ((e = bootstrap_register(bp, name, sp))) { LOG("bootstrap_register: %s\n", bootstrap_strerror(e)); return 1; }
    { extern int net_start(void); int nf = net_start(); child = fork(); if (child && nf >= 0) close(nf); }     /* Mac OS 9's network: net.c */
    if (!child) { setenv("CLASSICUS_ENGINE", name, 1); if (getenv("CLASSICUS_LIBS")) setenv("DYLD_INSERT_LIBRARIES", getenv("CLASSICUS_LIBS"), 1); execv(argv[1], argv + 1); perror(argv[1]); _exit(127); }
    for (;;) {
        m.h.msgh_size = sizeof m; m.h.msgh_local_port = sp;
        e = mach_msg(&m.h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof m, sp, 1000, 0); if (!e) break;
        if (e != MACH_RCV_TIMED_OUT) { LOG("mach_msg: %x\n", e); return 1; }
        if (waitpid(child, &i, WNOHANG) == child) { LOG("TruBlueEnvironment ended before Mac OS 9 started (status %x)\n", i); return 1; }
    }
    ptask = m.d.name; a = 0;
#ifdef __i386__
    mem = (u8 *)MEM_AT;
#else
    if ((e = mach_vm_allocate(mach_task_self(), &a, 0x100010000ull, VM_FLAGS_ANYWHERE))) { LOG("no room: %x\n", e); return 1; }
    mach_vm_protect(mach_task_self(), a, 0x100010000ull, 0, 0); mem = (u8 *)a;
#endif
    pthread_key_create(&key, 0); ppc_timebase = timebase; ppc_is_host = is_host;
    memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_fault; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0);
    if (!map_page(CTL_ADDR)) return 1;
    { cx main_, *x = &main_; semaphore_t semM; x->ctl = CTL_ADDR; if ((e = mach_port_extract_right(ptask, CTR(C_SEMM), MACH_MSG_TYPE_COPY_SEND, &semM, &acq))) return 1;
      if (setting("CLASSICUS_WATCH")) pthread_create(&th, 0, watch, 0);
      pthread_create(&th, 0, forgetter, 0); pthread_create(&th, 0, processor, 0);
      signal(SIGINFO, ask);
#ifdef __i386__
      signal(SIGUSR2, nudged);
#endif
      for (;;) { mach_timespec_t t = { 1, 0 }; e = semaphore_timedwait(semM, t); if (asked) where();
#ifdef __i386__
          if (e) nudge();
#endif
          if (!e && CTR(C_NEW)) { long n = CTR(C_NEW); CTW(C_NEW, 0); pthread_create(&th, 0, processor, (void *)n); pthread_detach(th); }
          if (waitpid(child, &i, WNOHANG) == child) { LOG("TruBlueEnvironment ended (status %x)\n", i); exit(0); } } }
}
