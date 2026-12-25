/* Classicus on Intel Macs: loaded into TruBlueEnvironment, which runs under Rosetta. Hands Mac OS 9 to the engine and works for it. */
#include "ctl.h"
#include <CoreServices/CoreServices.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern void sys_icache_invalidate(void *, size_t);
#define WS(k, o) (*(volatile UInt32 *)(CTL_ADDR + (k) * 0x1000 + (o)))
#define W(o) WS(0, o)
static pthread_t blue; static mach_port_t port[CTL_SLOTS]; static UInt32 task[CTL_SLOTS]; static pthread_key_t slotkey; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static semaphore_t semM; static int serving;
static int slot_of_port(mach_port_t p) { int i; if (serving) for (i = 0; i < CTL_SLOTS; i++) if (port[i] == p) return i; return -1; }
#define LOG(...) fprintf(stderr, "[rhost] " __VA_ARGS__)
/* long callgate(UInt32 *r, double *f, void *fn): runs fn with Mac OS 9's registers on its own stack */
asm(".text\n.align 2\n.globl _callgate\n_callgate:\n mflr r0\n stw r0,8(r1)\n stmw r13,-76(r1)\n mfcr r0\n stw r0,4(r1)\n stwu r1,-160(r1)\n"
    " mr r31,r1\n mr r30,r3\n mr r29,r4\n mtctr r5\n lfd f1,8(r4)\n lfd f2,16(r4)\n lfd f3,24(r4)\n lfd f4,32(r4)\n lfd f5,40(r4)\n lfd f6,48(r4)\n lfd f7,56(r4)\n lfd f8,64(r4)\n"
    " lfd f9,72(r4)\n lfd f10,80(r4)\n lfd f11,88(r4)\n lfd f12,96(r4)\n lfd f13,104(r4)\n mr r12,r5\n lwz r1,4(r3)\n lwz r2,8(r3)\n lwz r4,16(r3)\n lwz r5,20(r3)\n lwz r6,24(r3)\n lwz r7,28(r3)\n lwz r8,32(r3)\n lwz r9,36(r3)\n"
    " lwz r10,40(r3)\n lwz r11,44(r3)\n lwz r3,12(r3)\n bctrl\n mr r1,r31\n stw r3,12(r30)\n stw r4,16(r30)\n stfd f1,8(r29)\n"
    " addi r1,r1,160\n lwz r0,8(r1)\n mtlr r0\n lwz r0,4(r1)\n mtcrf 255,r0\n lmw r13,-76(r1)\n blr\n");
extern void callgate(volatile UInt32 *r, volatile double *f, void *fn);

/* the kernel's thread_get_state/thread_set_state know nothing about Mac OS 9's registers */
static kern_return_t my_get_state(thread_act_t t, thread_state_flavor_t fl, thread_state_t s, mach_msg_type_number_t *n)
{
    UInt32 *o = (UInt32 *)s; int i, k = slot_of_port(t);
    if (k < 0) return thread_get_state(t, fl, s, n);
    if (fl == 3) { o[0] = WS(k, C_EXC + 12); o[1] = WS(k, C_EXC + 16); o[2] = WS(k, C_EXC + 20); for (i = 3; i < 8; i++) o[i] = 0; *n = 8; return 0; }
    if (fl == 1) { for (i = 0; i < 40; i++) o[i] = WS(k, C_TS + 4 * i); *n = 40; return 0; }
    if (fl == 2) { for (i = 0; i < 64; i++) o[i] = WS(k, C_F + 4 * i); o[64] = 0; o[65] = WS(k, C_PC + 24); *n = 66; return 0; }
    LOG("thread_get_state flavor %d\n", fl); memset(o, 0, *n * 4); return 0;
}
static kern_return_t my_set_state(thread_act_t t, thread_state_flavor_t fl, thread_state_t s, mach_msg_type_number_t n)
{
    UInt32 *o = (UInt32 *)s; int i, k = slot_of_port(t);
    if (k < 0) return thread_set_state(t, fl, s, n);
    if (fl == 1) for (i = 0; i < 40; i++) WS(k, C_TS + 4 * i) = o[i]; else if (fl == 2) for (i = 0; i < 64; i++) WS(k, C_F + 4 * i) = o[i]; else LOG("thread_set_state flavor %d\n", fl);
    return 0;
}
#define INTERPOSE(n, o) __attribute__((used)) static struct { const void *a, *b; } _ip_##o __attribute__((section("__DATA,__interpose"))) = { (const void *)&n, (const void *)&o };
/* The engine maps this process's memory. When a part goes away or changes its protection, it must look again. */
#include <mach/mach_vm.h>
#include <sys/mman.h>
#include <dlfcn.h>
static pthread_mutex_t vmlock = PTHREAD_MUTEX_INITIALIZER; static semaphore_t semV, semW;
static void forget(UInt32 a, UInt32 n, int now)     /* now: 0 normal, 1 write-protected, 2 as before */
{
    UInt32 e = (a + n + 0xfff) & ~0xfff, p, any = 0; volatile UInt8 *b = (volatile UInt8 *)CTL_NOW; if (!n) return; a &= ~0xfff;
    pthread_mutex_lock(&vmlock);
    if (now < 2) for (p = a; p != e; ) { UInt32 i = p >> 12; if (!(i & 7) && e - p >= 0x8000) { b[i >> 3] = now ? 255 : 0; p += 0x8000; } else { if (now) b[i >> 3] |= 1 << (i & 7); else b[i >> 3] &= ~(1 << (i & 7)); p += 0x1000; } }
    for (p = a >> 20; p <= (e - 1) >> 20; p++) any |= ((volatile UInt8 *)CTL_MAPPED)[p];
    if (any && serving) { W(C_VOP) = 0; W(C_VA) = a; W(C_VN) = e - a; __asm__ volatile("sync"); semaphore_signal(semV); while (semaphore_wait(semW) == KERN_ABORTED); }
    pthread_mutex_unlock(&vmlock);
}
/* for the shim: 1 and the part of a picture that has changed since the last time (bytes and rows), or 0 */
__attribute__((visibility("default"))) int classicus_picture_diff(void *base, UInt32 rowbytes, UInt32 width, UInt32 height, UInt32 *r)        /* r: where to look, and the answer */
{
    int i; if (!serving) return -1; pthread_mutex_lock(&vmlock); W(C_VOP) = 1; W(C_VA) = (UInt32)base; W(C_VN) = rowbytes; W(C_VW) = width; W(C_VH) = height; W(C_VX) = r[0]; W(C_VY) = r[1]; W(C_VRW) = r[2] - r[0]; W(C_VRH) = r[3] - r[1]; __asm__ volatile("sync");
    semaphore_signal(semV); while (semaphore_wait(semW) == KERN_ABORTED); for (i = 0; i < 4; i++) r[i] = W(C_VR + 4 * i); pthread_mutex_unlock(&vmlock); return r[3] > r[1];
}
static kern_return_t my_vm_deallocate(vm_map_t t, vm_address_t a, vm_size_t n) { kern_return_t e = mach_vm_deallocate(t, a, n); if (!e && t == mach_task_self()) forget(a, n, 0); return e; }
static kern_return_t my_vm_protect(vm_map_t t, vm_address_t a, vm_size_t n, boolean_t m, vm_prot_t p) { kern_return_t e = mach_vm_protect(t, a, n, m, p); if (!e && !m && t == mach_task_self()) forget(a, n, p && !(p & VM_PROT_WRITE)); return e; }
static int my_munmap(void *p, size_t n) { kern_return_t e = mach_vm_deallocate(mach_task_self(), (UInt32)p, (n + 0xfff) & ~0xfff); if (e) { errno = EINVAL; return -1; } forget((UInt32)p, n, 0); return 0; }
static void my_flush(UInt32 a, UInt32 n) { sys_icache_invalidate((void *)a, n); forget(a, n, 2); }    /* new code in memory */
/* 10.4 doesn't allow changes in its system libraries at all: put a copy of these two pages there instead. Nothing else runs yet. */
static kern_return_t own_pages(UInt32 p)
{
    mach_vm_address_t w = 0; kern_return_t e, e2; char *b = malloc(0x2000); if (!b) return KERN_RESOURCE_SHORTAGE;
    mach_vm_allocate(mach_task_self(), &w, 0x1000, 1); mach_vm_deallocate(mach_task_self(), w, 0x1000);      /* so that Rosetta has these translated */
    memcpy(b, (void *)p, 0x2000); w = p; e = mach_vm_deallocate(mach_task_self(), p, 0x2000); e2 = mach_vm_allocate(mach_task_self(), &w, 0x2000, 0); if (!e && !e2) memcpy((void *)p, b, 0x2000);
    free(b); return e ? e : e2;
}
static void redirect(const char *name, void *to)    /* also for the calls inside the system library (malloc) */
{
    UInt32 *f = dlsym(RTLD_DEFAULT, name), t = (UInt32)to; kern_return_t e;
    if (!f || ((e = mach_vm_protect(mach_task_self(), (UInt32)f & ~0xfff, 0x2000, 0, VM_PROT_ALL | VM_PROT_COPY)) != 0 && (e = own_pages((UInt32)f & ~0xfff)) != 0)) { LOG("can't redirect %s\n", name); return; }
    f[0] = 0x3d800000 | t >> 16; f[1] = 0x618c0000 | (t & 0xffff); f[2] = 0x7d8903a6; f[3] = 0x4e800420; sys_icache_invalidate(f, 16);
    mach_vm_protect(mach_task_self(), (UInt32)f & ~0xfff, 0x2000, 0, VM_PROT_READ | VM_PROT_EXECUTE);
}
/* root is only needed for the kernel features that the engine replaces */
static int my_seteuid(uid_t u) { return u && geteuid() != u ? seteuid(u) : 0; }
static kern_return_t my_wire(host_priv_t h, vm_map_t t, vm_address_t a, vm_size_t n, vm_prot_t p) { return 0; }
/* Mac OS 9 gets one processor, as in most Macs that ran Classic. With two, QuickDraw 3D draws in tasks of its own, and in the
   engine those are still at work when the picture is thrown away (Nanosaur ended Classic that way). */
static kern_return_t my_host_info(host_t h, host_flavor_t f, host_info_t i, mach_msg_type_number_t *n)
{
    kern_return_t e = host_info(h, f, i, n); host_basic_info_t b = (host_basic_info_t)i;
    if (!e && f == HOST_BASIC_INFO) b->avail_cpus = b->max_cpus = 1;
    return e;
}
INTERPOSE(my_host_info, host_info)
INTERPOSE(my_seteuid, seteuid)
INTERPOSE(my_wire, vm_wire)
INTERPOSE(my_get_state, thread_get_state)
INTERPOSE(my_set_state, thread_set_state)

/* The device tree of a PowerPC Mac, as far as TruBlueEnvironment reads it: with a G3, or with a G4 and AltiVec. */
static int g4(void) { static int v = -1; if (v < 0) { const char *e = getenv("CLASSICUS_G4"); v = e && atoi(e); } return v; }
#include <IOKit/IOKitLib.h>
#include <sys/socket.h>
#include <ifaddrs.h>
#include <net/if_dl.h>
enum { F_CPUS = 0x00f0cc01, F_CPU, F_ROOT, F_ALIAS, F_ENET, F_IT0, F_IT1 };
static io_registry_entry_t my_from_path(mach_port_t m, const io_string_t p)
{
    if (!strcmp(p, "IODeviceTree:/cpus")) return F_CPUS; if (!strcmp(p, "IODeviceTree:/")) return F_ROOT;
    if (!strcmp(p, "IODeviceTree:/aliases")) return F_ALIAS; if (!strcmp(p, "IODeviceTree:/classicus-enet")) return F_ENET;
    return IORegistryEntryFromPath(m, p);
}
static int it_pos;
static kern_return_t my_children(io_registry_entry_t e, const io_name_t pl, io_iterator_t *it) { if (e != F_CPUS) return IORegistryEntryGetChildIterator(e, pl, it); it_pos = 0; *it = F_IT0; return 0; }
static io_object_t my_next(io_iterator_t it) { return it != F_IT0 ? IOIteratorNext(it) : it_pos++ ? 0 : F_CPU; }
static kern_return_t my_release(io_object_t o) { return o >= F_CPUS && o <= F_IT1 ? 0 : IOObjectRelease(o); }
static kern_return_t my_name(io_registry_entry_t e, io_name_t n) { if (e != F_CPU) return IORegistryEntryGetName(e, n); strcpy(n, g4() ? "PowerPC,G4" : "PowerPC,G3"); return 0; }
static CFTypeRef my_prop(io_registry_entry_t e, CFStringRef k, CFAllocatorRef a, IOOptionBits o)
{
    static const struct { const char *n; UInt32 v; } cpu[] = { { "cpu-version", 0x00082214 }, { "clock-frequency", 1000000000 }, { "bus-frequency", 100000000 }, { "timebase-frequency", 1000000000 },
        { "d-cache-size", 0x8000 }, { "i-cache-size", 0x8000 }, { "reservation-granule-size", 32 }, { "i-cache-block-size", 32 }, { "d-cache-block-size", 32 }, { "i-cache-line-size", 32 }, { "d-cache-line-size", 32 },
        { "i-cache-sets", 128 }, { "d-cache-sets", 128 }, { "tlb-size", 128 }, { "tlb-sets", 64 }, { "dcbz", 32 }, { 0, 0 } };
    char n[64] = ""; int i;
    if (e < F_CPUS || e > F_IT1) return IORegistryEntryCreateCFProperty(e, k, a, o);
    CFStringGetCString(k, n, sizeof n, kCFStringEncodingUTF8);
    if (e == F_CPU) { if (!strcmp(n, "device_type")) return CFDataCreate(0, (UInt8 *)"cpu", 4);
        if (g4() && !strcmp(n, "altivec")) return CFDataCreate(0, (UInt8 *)"", 0); if (g4() && !strcmp(n, "cpu-version")) { UInt32 v = 0x000c0209; return CFDataCreate(0, (UInt8 *)&v, 4); } for (i = 0; cpu[i].n; i++) if (!strcmp(n, cpu[i].n)) return CFDataCreate(0, (UInt8 *)&cpu[i].v, 4); }
    if (e == F_ROOT && !strcmp(n, "compatible")) return CFDataCreate(0, (UInt8 *)"PowerBook5,8\0MacRISC\0MacRISC2\0Power Macintosh", 46);
    if (e == F_ALIAS && !strcmp(n, "enet")) return CFDataCreate(0, (UInt8 *)"/classicus-enet", 16);
    if (e == F_ENET && !strcmp(n, "local-mac-address")) { struct ifaddrs *l, *p; UInt8 mac[6] = { 2, 0, 0, 0, 0, 1 };
        if (!getifaddrs(&l)) { for (p = l; p; p = p->ifa_next) if (!strcmp(p->ifa_name, "en0") && p->ifa_addr && p->ifa_addr->sa_family == AF_LINK) memcpy(mac, LLADDR((struct sockaddr_dl *)p->ifa_addr), 6); freeifaddrs(l); }
        return CFDataCreate(0, mac, 6); }
    return 0;
}
INTERPOSE(my_from_path, IORegistryEntryFromPath)
INTERPOSE(my_children, IORegistryEntryGetChildIterator)
INTERPOSE(my_next, IOIteratorNext)
INTERPOSE(my_release, IOObjectRelease)
INTERPOSE(my_name, IORegistryEntryGetName)
INTERPOSE(my_prop, IORegistryEntryCreateCFProperty)

static long my_enable(UInt32 id, UInt32 twi, UInt32 desc)
{
    int k = pthread_equal(pthread_self(), blue) ? 0 : -1;
    if (k) { pthread_mutex_lock(&lock); for (k = 1; k < CTL_SLOTS && port[k]; k++); if (k < CTL_SLOTS) port[k] = mach_thread_self(); pthread_mutex_unlock(&lock); if (k == CTL_SLOTS) { LOG("too many processors\n"); return 5; }
        semaphore_create(mach_task_self(), (semaphore_t *)&WS(k, C_SEME), SYNC_POLICY_FIFO, 0); semaphore_create(mach_task_self(), (semaphore_t *)&WS(k, C_SEMP), SYNC_POLICY_FIFO, 0); pthread_setspecific(slotkey, (void *)k); }
    LOG("processor %d: task %lx, traps %lx, descriptor %lx\n", k, id, twi, desc);
    WS(k, C_TWI) = twi; WS(k, C_DESC) = desc; WS(k, C_STATE) = WS(k, C_NOTIFY) = WS(k, C_TASKENV) = 0; task[k] = id; return 0;
}
static void gone(void *v)       /* its thread has ended */
{
    int k = (int)v; LOG("processor %d: thread ends\n", k); WS(k, C_STATE) = 3; __asm__ volatile("sync"); semaphore_signal(WS(k, C_SEME)); port[k] = 0; task[k] = 0;
}
static long my_disable(void) { return 0; }
static long my_settaskenv(UInt32 id, UInt32 env) { int k; for (k = 0; k < CTL_SLOTS; k++) if (task[k] == id && id) { WS(k, C_TASKENV) = env; return 0; } return -1; }
static long my_notify(void)
{
    if (serving && pthread_equal(pthread_self(), blue)) { UInt32 *b = (UInt32 *)(W(C_DESC) & ~0xfff); b[8] |= b[11] >> 20 & 15; return 0; }
    W(C_NOTIFY) = 1; return 0;
}
static void connect_engine(void)
{
    struct { mach_msg_header_t h; mach_msg_body_t b; mach_msg_port_descriptor_t d; } m; mach_port_t sp, bp; kern_return_t e; const char *n = getenv("CLASSICUS_ENGINE");
    task_get_bootstrap_port(mach_task_self(), &bp);
    if (!n || (e = bootstrap_look_up(bp, (char *)n, &sp))) { LOG("no engine %s\n", n ? n : ""); exit(1); }
    memset(&m, 0, sizeof m); m.h.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | MACH_MSGH_BITS_COMPLEX; m.h.msgh_size = sizeof m; m.h.msgh_remote_port = sp;
    m.b.msgh_descriptor_count = 1; m.d.name = mach_task_self(); m.d.disposition = MACH_MSG_TYPE_COPY_SEND; m.d.type = MACH_MSG_PORT_DESCRIPTOR;
    if ((e = mach_msg(&m.h, MACH_SEND_MSG, sizeof m, 0, 0, 0, 0))) { LOG("mach_msg to the engine: %x\n", e); exit(1); }
}
/* debugging: where is a call that takes very long? Rosetta hides the registers, so look at the stack below its start */
static volatile UInt32 calls, cur_fn, cur_sp;
static UInt32 rd(UInt32 a) { UInt32 v = 0; vm_size_t n = 4; return (a & 3) || vm_read_overwrite(mach_task_self(), a, 4, (vm_address_t)&v, &n) ? 0 : v; }
static void name_of(UInt32 lr) { Dl_info d; if (dladdr((void *)lr, &d) && d.dli_sname) LOG("  %08lx %s+%lx (%s)\n", lr, d.dli_sname, lr - (UInt32)d.dli_saddr, strrchr(d.dli_fname, '/') + 1); else LOG("  %08lx\n", lr); }
static void show_stack(UInt32 top)
{
    UInt32 *m, s, best = 0, lo = top - 0x4000; vm_size_t got = 0; int n, bn = 0;
    if (!(m = malloc(0x4000)) || vm_read_overwrite(mach_task_self(), lo, 0x4000, (vm_address_t)m, &got)) { free(m); return; }
#define AT(a) ((a) == top ? 0 : m[((a) - lo) >> 2])
    for (s = lo; s < top; s += 16) { UInt32 p = s; n = 0; while (p < top && n < 200) { UInt32 q = AT(p); if (q <= p || (q & 15) || q > top) break; p = q; n++; } if (p == top && n > bn) { bn = n; best = s; } }
    LOG("stack from %lx (top %lx):\n", best, top);
    for (s = best; s && s < top; s = AT(s)) name_of(rd(AT(s) + 8));
    free(m);
}
#include <signal.h>
#include <sys/ucontext.h>
static void crashed(int s, siginfo_t *si, void *u)
{
    UInt32 *ss = (UInt32 *)&((ucontext_t *)u)->uc_mcontext->ss; int i; signal(SIGSEGV, SIG_DFL); signal(SIGBUS, SIG_DFL); signal(SIGILL, SIG_DFL); signal(SIGTRAP, SIG_DFL);
    LOG("signal %d, address %p, in call %lx; registers\n", s, si->si_addr, cur_fn);
    for (i = 0; i < 40; i += 8) LOG("  %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n", ss[i], ss[i+1], ss[i+2], ss[i+3], ss[i+4], ss[i+5], ss[i+6], ss[i+7]);
    { UInt32 p = ss[3]; int n; name_of(ss[36]); for (n = 0; n < 30 && p > 0x1000; n++) { UInt32 q = rd(p); if (q <= p) break; name_of(rd(q + 8)); p = q; } }
    if (cur_fn && pthread_equal(pthread_self(), blue)) show_stack(cur_sp); else show_stack((ss[3] + 0x8000) & ~15);
}
static void where(int s, siginfo_t *si, void *u)      /* debugging: what this thread is doing */
{
    UInt32 *ss = (UInt32 *)&((ucontext_t *)u)->uc_mcontext->ss, p = ss[3]; int n; Dl_info d;
    LOG("thread %x: srr0 %lx lr %lx r1 %lx\n", mach_thread_self(), ss[0], ss[36], p);
    if (dladdr((void *)ss[36], &d) && d.dli_sname) LOG("  lr %s+%lx\n", d.dli_sname, ss[36] - (UInt32)d.dli_saddr);
    for (n = 0; n < 40 && p > 0x1000; n++) { UInt32 q = rd(p); if (q <= p) break; name_of(rd(q + 8)); p = q; }
}
#define __pthread_kill(p, s) syscall(328, p, s)
static void hottest(void)
{
    thread_act_array_t l; mach_msg_type_number_t n, i, k; static int t[256]; int best = -1, bu = 0, pass; mach_port_t me = mach_thread_self(); if (task_threads(mach_task_self(), &l, &n)) return;
    for (pass = 0; pass < 2; pass++) { for (i = 0; i < n && i < 256; i++) { thread_basic_info_data_t b; k = THREAD_BASIC_INFO_COUNT; if (l[i] != me && !thread_info(l[i], THREAD_BASIC_INFO, (thread_info_t)&b, &k)) {
        int u = b.user_time.seconds * 1000000 + b.user_time.microseconds + b.system_time.seconds * 1000000 + b.system_time.microseconds; if (pass && u - t[i] > bu) { bu = u - t[i]; best = i; } t[i] = u; } } if (!pass) usleep(300000); }
    if (best >= 0) { LOG("hottest thread: %x (%d of %d), %d%%\n", l[best], best, n, bu / 3000); __pthread_kill(l[best], SIGUSR2); }
}
static void *stalls(void *v)
{
    { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = where; sa.sa_flags = SA_SIGINFO | SA_RESTART; sigaction(SIGUSR2, &sa, 0); }
    UInt32 last = 0; int same = 0;
    for (;;) { sleep(2); if (!access("/tmp/classicus-hot", F_OK)) { unlink("/tmp/classicus-hot"); hottest(); usleep(300000); hottest(); usleep(300000); hottest(); } if (!cur_fn || calls != last) { last = calls; same = 0; continue; } if (++same != 3) continue;
        LOG("call of %lx has taken long\n", cur_fn); show_stack(cur_sp); }
    return 0;
}
typedef long (*exc_fn)(mach_port_t, mach_port_t, UInt32 *, int, UInt32 *, int); typedef long (*mpexc_fn)(UInt32 *, mach_port_t, mach_port_t, int, UInt32 *, int, UInt32);
/* runs a function of the pseudo-kernel (which enters Mac OS 9) in the engine; this thread does its Mac OS X work */
static long engine_run(int k, UInt32 fn, UInt32 a, UInt32 b)
{
    int i; UInt32 sp = (UInt32)__builtin_frame_address(0);
#define X(o) WS(k, o)
    for (i = 0; i < 32; i++) X(C_R + 4 * i) = 0;
    X(C_R + 4) = (sp - 0x4000) & ~15; *(UInt32 *)X(C_R + 4) = 0; X(C_R + 12) = a; X(C_R + 16) = b; X(C_PC) = fn; X(C_PC + 4) = 0xdead0000; X(C_STATE) = 0;
    if (!k) { port[0] = mach_thread_self(); serving = 1; connect_engine(); }
    else { while (W(C_NEW)) usleep(1000); W(C_NEW) = k; __asm__ volatile("sync"); semaphore_signal(semM); }
    for (;;) {
        for (i = 0; i < 2000; i++) if (X(C_STATE) == 1) goto got;
        X(C_WAITP) = 1; __asm__ volatile("sync");
        while (X(C_STATE) != 1) { mach_timespec_t t = { 0, 200000000 }; if (getppid() == 1) exit(1); semaphore_timedwait(X(C_SEMP), t); }
        X(C_WAITP) = 0;
    got: X(C_STATE) = 0; __asm__ volatile("sync");
        if (X(C_REQ) == 1) { if (!k) { calls++; cur_sp = X(C_R + 4); cur_fn = X(C_FN); } callgate(&X(C_R), (volatile double *)(CTL_ADDR + k * 0x1000 + C_F), (void *)X(C_FN)); if (!k) cur_fn = 0; }
        else if (X(C_REQ) == 2) { UInt32 code[2]; code[0] = X(C_EXC + 4); code[1] = X(C_EXC + 8);
            X(C_R + 12) = k ? ((mpexc_fn)0x5e00bf80)((UInt32 *)(CTL_ADDR + k * 0x1000 + C_TS), port[k], mach_task_self(), X(C_EXC), code, 2, X(C_R + 0))
                            : ((exc_fn)0x5e00c7ec)(port[0], mach_task_self(), (UInt32 *)(CTL_ADDR + C_TS), X(C_EXC), code, 2); }
        else break;
        __asm__ volatile("sync"); X(C_STATE) = 2; __asm__ volatile("sync");
        if (X(C_WAITE)) semaphore_signal(X(C_SEME));
    }
    return X(C_R + 12);
}
static long blue_run(UInt32 a, UInt32 b) { long r = engine_run(0, 0x5e04bc24, a, b); serving = 0; return r; }      /* in place of 0x5e04bc24, which enters Mac OS 9 */
static long mp_run(UInt32 a) { int k = (int)pthread_getspecific(slotkey); return k ? engine_run(k, 0x5e00b018, a, 0) : -1; }
static void branch(UInt32 at, void *to, int link)
{
    long d = (long)to - (long)at; if (d < -0x2000000 || d >= 0x2000000) { LOG("%p is too far away\n", to); exit(1); }
    *(UInt32 *)at = 0x48000000 | (d & 0x3fffffc) | link; sys_icache_invalidate((void *)at, 4);
}
/* debugging: log the result of the call at an address */
#define TR(site, target) static long tr_##site(long a, long b, long c, long d, long e, long f, long g, long h) { long r = ((long (*)(long, long, long, long, long, long, long, long))0x##target)(a, b, c, d, e, f, g, h); LOG("trace " #site " -> " #target "(%lx, %lx, %lx, %lx) = %lx\n", a, b, c, d, r); return r; }
TR(5e04f788, 5e054074) TR(5e04f7bc, 5e07e38c) TR(5e04f860, 5e05a6fc) TR(5e04f880, 5e05ccf8) TR(5e05a714, 5e07ed7c) TR(5e05a72c, 5e07ed6c) TR(5e05a73c, 5e05acd0) TR(5e05cd30, 5e07e0fc) TR(5e05cd88, 5e07ee4c)
#define TRON(site) branch(0x##site, tr_##site, 1);
__attribute__((constructor)) static void init(void)
{
    vm_address_t a = CTL_ADDR; kern_return_t e;
    if (*(UInt32 *)0x5e00aaac != 0x38006005) return;      /* not TruBlueEnvironment */
    blue = pthread_self();
    if ((e = vm_allocate(mach_task_self(), &a, CTL_SIZE, 0))) { LOG("control page: %x\n", e); exit(1); }
    semaphore_create(mach_task_self(), (semaphore_t *)&W(C_SEME), SYNC_POLICY_FIFO, 0); semaphore_create(mach_task_self(), (semaphore_t *)&W(C_SEMP), SYNC_POLICY_FIFO, 0); semaphore_create(mach_task_self(), &semM, SYNC_POLICY_FIFO, 0); W(C_SEMM) = semM; semaphore_create(mach_task_self(), &semV, SYNC_POLICY_FIFO, 0); semaphore_create(mach_task_self(), &semW, SYNC_POLICY_FIFO, 0); W(C_SEMV) = semV; W(C_SEMW) = semW; pthread_key_create(&slotkey, gone);
    vm_deallocate(mach_task_self(), 0, 0x1000); a = 0; if ((e = vm_allocate(mach_task_self(), &a, 0x1000, 0))) LOG("page 0: %x\n", e);
    if ((e = vm_protect(mach_task_self(), 0x5e002000, 0x80000, 0, 7))) { LOG("vm_protect: %x\n", e); exit(1); }
    redirect("vm_deallocate", my_vm_deallocate); redirect("vm_protect", my_vm_protect); redirect("munmap", my_munmap);
    branch(0x5e04bbe0, my_flush, 0); branch(0x5e00aaac, my_enable, 0); branch(0x5e00aac0, my_disable, 0); branch(0x5e00aad4, my_settaskenv, 0); branch(0x5e00aa98, my_notify, 0);
    branch(0x5e0067fc, blue_run, 1); branch(0x5e040204, mp_run, 1);
    /* no Classic Startup window yet: "Update" the System Folder without asking */
    *(UInt32 *)0x5e015294 = 0x38000001; sys_icache_invalidate((void *)0x5e015294, 4);
    if (getenv("CLASSICUS_STALLS")) { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = crashed; { stack_t st; st.ss_sp = malloc(0x20000); st.ss_size = 0x20000; st.ss_flags = 0; sigaltstack(&st, 0); } sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGTRAP, &sa, 0);
      TRON(5e04f788) TRON(5e04f7bc) TRON(5e04f860) TRON(5e04f880) TRON(5e05a714) TRON(5e05a72c) TRON(5e05a73c) TRON(5e05cd30) TRON(5e05cd88) }
    if (getenv("CLASSICUS_STALLS")) { pthread_t th; pthread_create(&th, 0, stalls, 0); }
    unsetenv("DYLD_INSERT_LIBRARIES");      /* not for the Mac OS X programs that Mac OS 9 opens */
    LOG("ready in pid %d\n", getpid());
}
/* found by name (tbepatch.py makes these imports dynamic): gone in 10.6 */
__attribute__((visibility("default"))) long _FSSetBlueBoxVolume(long v) { return 0; }
__attribute__((visibility("default"))) long CPLAddPrinterToClassic(long a, long b, long c, long d)
{
    void *pc = dlopen("/System/Library/Frameworks/ApplicationServices.framework/Frameworks/PrintCore.framework/PrintCore", RTLD_LAZY); void (*ch)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "classicus_choose_driver");
    long (*o)(long, long, long, long) = pc ? (long (*)(long, long, long, long))dlsym(pc, "CPLAddPrinterToClassic") : 0, (*f)(long) = (long (*)(long))dlsym(RTLD_DEFAULT, "classicus_add_printer"), r;
    if (o == CPLAddPrinterToClassic) o = 0;
    r = o ? o(a, b, c, d) : f ? f(a) : -1; if (o) LOG("Mac OS 9 has a printer of Mac OS X (%ld)\n", r);
    if (ch) ch(); return r;
}
